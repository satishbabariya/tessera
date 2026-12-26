#ifndef TESSERA_NOINST_COMPACTED_LIST_HPP
#define TESSERA_NOINST_COMPACTED_LIST_HPP

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include <tessera/util/assert.hpp>

namespace tessera {
namespace _impl {

/// What ChangesetCompactor knows about a list at one point in the history, while
/// it goes from the newest change to the oldest.
///
/// It is about two versions of the list at that point: the *original* one, as the
/// history that has not been rewritten yet makes it, and the *rewritten* one, as
/// the rewritten later part of the history needs it. They differ in that the
/// rewritten one
///
///  - does not have the elements that are erased later, and
///  - has elements that are moved later in their final place already.
///
/// All other elements are in both, in the same order. So both can be kept in one
/// sequence, where an element that is in different places has two entries. The
/// sequence is a balanced tree (a treap), so that every operation takes
/// logarithmic time.
///
/// Elements that nothing is known about are kept together in runs, so it does not
/// matter how long the list is.
///
/// \tparam State What the user of this class knows about a single element.
template <class State>
class CompactedList {
public:
    /// \param num_tracked Is kept up to date with the number of entries. Must
    /// stay in place for as long as this object exists.
    explicit CompactedList(std::size_t& num_tracked) noexcept
        : m_num_tracked{num_tracked}
    {
    }

    ~CompactedList()
    {
        destroy(m_root);
    }

    CompactedList(const CompactedList&) = delete;
    CompactedList& operator=(const CompactedList&) = delete;

    /// Must be called before each of the three functions that undo something,
    /// with the size of the original list at this point.
    ///
    /// If it is not the expected one, the list was made anew by something that is
    /// not a change to the list itself. At that point it was empty, so nothing is
    /// known about the list from before.
    void set_size(std::uint32_t size)
    {
        if (!m_is_size_known) {
            Node* last = m_root;
            while (last && last->right)
                last = last->right;
            std::size_t size_before_last = last ? m_root->num_original - last->length : 0;
            TESSERA_ASSERT_RELEASE(size_before_last <= size);
            if (last) {
                last->length = size - size_before_last;
                update_up(last);
                if (last->length == 0)
                    remove_and_destroy(last);
            }
            else if (size != 0) {
                m_root = create(size); // Throws
            }
            m_is_size_known = true;
            return;
        }
        if (num_original() == size)
            return;
        reset();
        set_size(size); // Throws
    }

    /// Go back to before the insertion of the element that is now at `index`.
    /// Returns its index in the rewritten list, or nothing if it is erased later.
    std::optional<std::uint32_t> undo_insert(std::uint32_t index)
    {
        Node* node = isolate(index); // Throws
        std::optional<std::uint32_t> result = get_rewritten_index(node);
        if (node->twin)
            remove_and_destroy(node->twin);
        remove_and_destroy(node);
        return result;
    }

    /// Go back to before an element was erased from `index`.
    void undo_erase(std::uint32_t index)
    {
        TESSERA_ASSERT_RELEASE(index <= num_original());
        Node* node = create(1); // Throws
        node->in_rewritten = false;
        update(node);
        insert(node, index);
    }

    /// Go back to before the element that is now at `to` was moved from `from`.
    void undo_move(std::uint32_t from, std::uint32_t to)
    {
        TESSERA_ASSERT_RELEASE(from < num_original());
        Node* node = isolate(to); // Throws
        if (node->in_rewritten) {
            // Leave the entry for the rewritten list where it is
            Node* original = create(1); // Throws
            original->in_rewritten = false;
            original->twin = node;
            original->state = std::move(node->state);
            node->in_original = false;
            node->twin = original;
            update_up(node);
            node = original;
        }
        else {
            remove(node);
        }
        update(node);
        insert(node, from);
    }

    struct Element {
        std::uint32_t rewritten_index;
        std::unique_ptr<State>& state;
    };

    /// Find an element by its index in the original list. Returns nothing if it
    /// is erased later.
    std::optional<Element> find(std::uint32_t index)
    {
        if (m_is_size_known && index >= num_original()) {
            // Made anew, see set_size()
            reset();
        }
        if (!m_is_size_known && !m_root)
            m_root = create(std::numeric_limits<std::uint32_t>::max()); // Throws
        Node* node = isolate(index);                                    // Throws
        if (auto rewritten_index = get_rewritten_index(node))
            return Element{*rewritten_index, node->state};
        return std::nullopt;
    }

    /// The size of the rewritten list, given that of the original list.
    std::uint32_t get_rewritten_size(std::uint32_t size) const noexcept
    {
        std::size_t num_erased_later = m_root ? m_root->num_original - m_root->num_rewritten : 0;
        TESSERA_ASSERT_RELEASE(num_erased_later <= size);
        return std::uint32_t(size - num_erased_later);
    }

    /// Get the changes that make the original list into the rewritten one.
    ///
    /// \param erase Called with an index and the size before.
    ///
    /// \param move Called with the two indexes and the size.
    template <class Erase, class Move>
    void get_differences(Erase&& erase, Move&& move) const
    {
        std::vector<const Node*> nodes = get_nodes(); // Throws
        std::size_t size = num_original();
        std::size_t index = size;
        for (auto i = nodes.rbegin(); i != nodes.rend(); ++i) {
            const Node& node = **i;
            if (!node.in_original)
                continue;
            index -= node.length;
            if (!node.in_rewritten && !node.twin)
                erase(std::uint32_t(index), std::uint32_t(size--)); // Throws
        }

        // Each entry's number of elements, in a tree that can sum them up to any
        // entry (a Fenwick tree).
        std::vector<std::size_t> sums(nodes.size() + 1); // Throws
        auto add = [&](std::size_t i, std::size_t n) {
            // Subtraction works too, because it wraps around
            for (++i; i < sums.size(); i += i & (~i + 1))
                sums[i] += n;
        };
        auto sum_before = [&](std::size_t i) {
            std::size_t sum = 0;
            for (; i > 0; i -= i & (~i + 1))
                sum += sums[i];
            return sum;
        };
        std::vector<std::pair<const Node*, std::size_t>> moved;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const Node& node = *nodes[i];
            if (node.in_original && (node.in_rewritten || node.twin))
                add(i, node.length);
            if (node.twin) {
                node.position = i;
                if (node.in_rewritten)
                    moved.emplace_back(&node, i); // Throws
            }
        }
        for (auto [node, i] : moved) {
            std::size_t j = node->twin->position;
            std::size_t from = sum_before(j);
            add(j, std::size_t(-1));
            std::size_t to = sum_before(i);
            add(i, 1);
            if (from != to)
                move(std::uint32_t(from), std::uint32_t(to), std::uint32_t(size)); // Throws
        }
    }

    /// Call `func` with the index in the rewritten list and the state, for each
    /// element that has one.
    template <class F>
    void for_each_state(F&& func) const
    {
        for (const Node* node : get_nodes()) { // Throws
            if (node->state) {
                if (auto index = get_rewritten_index(node))
                    func(*index, *node->state); // Throws
            }
        }
    }

private:
    // One element, or a run of elements that are in both lists and have no state
    struct Node {
        std::size_t length;
        bool in_original = true;
        bool in_rewritten = true;
        // The other entry of an element that has two
        Node* twin = nullptr;
        // Is with the entry for the original list if there are two
        std::unique_ptr<State> state;

        Node* parent = nullptr;
        Node* left = nullptr;
        Node* right = nullptr;
        std::uint_fast32_t priority;
        // Number of elements in this subtree
        std::size_t num_original;
        std::size_t num_rewritten;

        // Used by get_differences()
        mutable std::size_t position = 0;
    };

    std::size_t& m_num_tracked;
    Node* m_root = nullptr;
    // As long as it is not, the last run is longer than any list
    bool m_is_size_known = false;
    std::minstd_rand m_random;

    std::size_t num_original() const noexcept
    {
        return m_root ? m_root->num_original : 0;
    }

    void reset()
    {
        // If there were a difference here, it could not be made up for any more
        TESSERA_ASSERT_RELEASE(!has_differences());
        destroy(m_root);
        m_root = nullptr;
        m_is_size_known = false;
    }

    bool has_differences() const
    {
        for (const Node* node : get_nodes()) { // Throws
            if (!node->in_original || !node->in_rewritten)
                return true;
        }
        return false;
    }

    Node* create(std::size_t length)
    {
        Node* node = new Node; // Throws
        ++m_num_tracked;
        node->length = length;
        node->priority = m_random();
        update(node);
        return node;
    }

    void destroy(Node* node) noexcept
    {
        if (!node)
            return;
        destroy(node->left);
        destroy(node->right);
        --m_num_tracked;
        delete node;
    }

    static void update(Node* node) noexcept
    {
        node->num_original = node->in_original ? node->length : 0;
        node->num_rewritten = node->in_rewritten ? node->length : 0;
        for (Node* child : {node->left, node->right}) {
            if (child) {
                child->parent = node;
                node->num_original += child->num_original;
                node->num_rewritten += child->num_rewritten;
            }
        }
    }

    static void update_up(Node* node) noexcept
    {
        for (; node; node = node->parent)
            update(node);
    }

    static Node* merge(Node* a, Node* b) noexcept
    {
        if (!a)
            return b;
        if (!b)
            return a;
        if (a->priority > b->priority) {
            a->right = merge(a->right, b);
            update(a);
            return a;
        }
        b->left = merge(a, b->left);
        update(b);
        return b;
    }

    // Split the tree after `n` elements of the original list. If that is inside a
    // run, the run is split too.
    std::pair<Node*, Node*> split(Node* node, std::size_t n)
    {
        if (!node)
            return {nullptr, nullptr};
        std::size_t num_left = node->left ? node->left->num_original : 0;
        std::size_t num_own = node->in_original ? node->length : 0;
        node->parent = nullptr;
        if (n <= num_left) {
            auto [a, b] = split(node->left, n); // Throws
            node->left = b;
            update(node);
            return {detach(a), node};
        }
        if (n >= num_left + num_own) {
            auto [a, b] = split(node->right, n - num_left - num_own); // Throws
            node->right = a;
            update(node);
            return {node, detach(b)};
        }
        TESSERA_ASSERT(!node->state && !node->twin);
        Node* rest = create(num_left + num_own - n); // Throws
        node->length = n - num_left;
        Node* right = std::exchange(node->right, nullptr);
        update(node);
        return {node, detach(merge(rest, right))};
    }

    static Node* detach(Node* node) noexcept
    {
        if (node)
            node->parent = nullptr;
        return node;
    }

    void insert(Node* node, std::size_t index)
    {
        auto [a, b] = split(m_root, index); // Throws
        m_root = detach(merge(merge(a, node), b));
    }

    // Get the entry of a single element of the original list
    Node* isolate(std::size_t index)
    {
        TESSERA_ASSERT_RELEASE(index < num_original());
        Node* node = m_root;
        std::size_t offset = index;
        for (;;) {
            std::size_t num_left = node->left ? node->left->num_original : 0;
            if (offset < num_left) {
                node = node->left;
                continue;
            }
            offset -= num_left;
            std::size_t num_own = node->in_original ? node->length : 0;
            if (offset < num_own)
                break;
            offset -= num_own;
            node = node->right;
        }
        if (node->length == 1)
            return node;
        auto [a, b] = split(m_root, index); // Throws
        auto [c, d] = split(b, 1);          // Throws
        m_root = detach(merge(merge(a, c), d));
        return isolate(index);
    }

    void remove(Node* node) noexcept
    {
        Node* parent = node->parent;
        Node* rest = detach(merge(node->left, node->right));
        if (!parent)
            m_root = rest;
        else if (parent->left == node)
            parent->left = rest;
        else
            parent->right = rest;
        update_up(parent);
        node->parent = node->left = node->right = nullptr;
    }

    void remove_and_destroy(Node* node) noexcept
    {
        remove(node);
        destroy(node);
    }

    static std::optional<std::uint32_t> get_rewritten_index(const Node* node) noexcept
    {
        if (!node->in_rewritten)
            node = node->twin;
        if (!node)
            return std::nullopt;
        std::size_t index = node->left ? node->left->num_rewritten : 0;
        for (; node->parent; node = node->parent) {
            const Node* parent = node->parent;
            if (parent->right == node) {
                index += parent->num_rewritten - node->num_rewritten;
            }
        }
        return std::uint32_t(index);
    }

    std::vector<const Node*> get_nodes() const
    {
        std::vector<const Node*> nodes;
        std::vector<const Node*> path;
        for (const Node* node = m_root; node || !path.empty();) {
            for (; node; node = node->left)
                path.push_back(node); // Throws
            node = path.back();
            path.pop_back();
            nodes.push_back(node); // Throws
            node = node->right;
        }
        return nodes;
    }
};

} // namespace _impl
} // namespace tessera

#endif // TESSERA_NOINST_COMPACTED_LIST_HPP

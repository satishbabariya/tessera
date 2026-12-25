#ifndef TESSERA_NOINST_CHANGESET_COMPACTOR_HPP
#define TESSERA_NOINST_CHANGESET_COMPACTOR_HPP

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <tessera/merge/changeset.hpp>
#include <tessera/replication.hpp>

namespace tessera {
namespace _impl {

/// Removes the instructions of a history that later instructions of the same
/// history have made redundant.
///
/// The changesets must be passed to compact() from the newest to the oldest,
/// because whether an instruction is redundant depends only on what comes after
/// it. Applying the rewritten history to an empty database gives the same result
/// as applying the original one.
///
/// That also holds if only the newest changesets of the history have been
/// passed so far, once the adjustments returned by take_adjustments() have been
/// applied. So the rewriting can be stopped and committed after any changeset.
///
/// What is removed:
///
///  - A write to a property that a later write replaces, and everything done
///    inside the value it held.
///  - Everything done to an object that is later deleted, except the last
///    deletion.
///  - Changes to the contents of a collection that is later cleared.
///  - Every increment of an integer but the last one since it was last set. The
///    last one gets the sum.
///
/// Schema instructions are never removed.
class ChangesetCompactor {
public:
    using version_type = Replication::version_type;
    using Instruction = sync::Instruction;

    /// Amounts to be added to increments in one changeset that has already been
    /// passed to compact(). The key identifies the object and the property.
    using Adjustments = std::map<std::string, std::int64_t>;

    /// \param max_tracked How many objects and properties to remember. When
    /// there are more, all are forgotten before the next changeset. The result
    /// is still correct, but some redundant instructions stay.
    explicit ChangesetCompactor(std::size_t max_tracked = 500'000) noexcept
        : m_max_tracked{max_tracked}
    {
    }

    /// Remove the redundant instructions of \a changeset, which must be older
    /// than every changeset passed earlier. Returns true if it was modified.
    bool compact(sync::Changeset& changeset, version_type version);

    /// The adjustments needed to changesets that were passed to compact()
    /// before the latest call of this function. These must be saved together
    /// with the changesets that compact() modified.
    std::map<version_type, Adjustments> take_adjustments() noexcept;

    static void apply_adjustments(sync::Changeset&, const Adjustments&);

    /// Forget every changeset seen so far, such as when one of them could not be
    /// read. It is as if the history ended before the next one.
    void forget() noexcept;

private:
    struct Property {
        // A later instruction replaces the whole value.
        bool value_replaced = false;
        // A later instruction clears the collection.
        bool contents_replaced = false;
        // Version of the changeset holding a later increment, or zero.
        version_type increment_version = 0;
        // Version of the changeset holding the latest seen instruction that
        // increments cannot be moved across, or zero.
        version_type barrier_version = 0;
    };

    struct Object {
        // A later instruction deletes the object.
        bool erased = false;
        std::unordered_map<std::string, Property> properties;
    };

    std::size_t m_max_tracked;
    std::size_t m_num_tracked = 0;
    std::unordered_map<std::string, Object> m_objects;
    std::map<version_type, Adjustments> m_adjustments;

    // Version of the latest seen changeset that removes a table or a column
    version_type m_barrier_version = 0;

    bool is_redundant(const sync::Changeset&, const Instruction&, version_type);
    Object& get_object(const std::string& key);
};

} // namespace _impl
} // namespace tessera

#endif // TESSERA_NOINST_CHANGESET_COMPACTOR_HPP

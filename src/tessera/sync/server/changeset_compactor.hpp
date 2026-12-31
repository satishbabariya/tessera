#ifndef TESSERA_NOINST_CHANGESET_COMPACTOR_HPP
#define TESSERA_NOINST_CHANGESET_COMPACTOR_HPP

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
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
/// passed so far, once the adjustments returned by take_adjustments() and the
/// instructions added by add_pending() are in place. So the rewriting can be
/// stopped and committed after any changeset.
///
/// What is removed:
///
///  - A write to a property, a list element or a dictionary key that a later
///    write replaces, and everything done inside the value it held.
///  - Everything done to an object that is later deleted, except the last
///    deletion. That one is a leftover, see remove_leftovers().
///  - Changes to the contents of a collection that is later cleared.
///  - Everything done to a list element that is later erased, with the erasure.
///  - Movements of list elements. The elements are inserted in their final place.
///  - Every insertion or erasure of a value in a set but the last one.
///  - Every increment of an integer property but the last one since it was last
///    set. The last one gets the sum. This is not done inside embedded objects.
///
/// Schema instructions are never removed.
class ChangesetCompactor {
public:
    using version_type = Replication::version_type;
    using Instruction = sync::Instruction;

    /// Amounts to be added to increments in one changeset that has already been
    /// passed to compact(). The key identifies the object and the property.
    using Adjustments = std::map<std::string, std::int64_t>;

    /// \param max_tracked How many objects, properties and list elements to
    /// remember. When there are more, all are forgotten before the next
    /// changeset. The result is still correct, but some redundant instructions
    /// stay.
    explicit ChangesetCompactor(std::size_t max_tracked = 500'000);
    ~ChangesetCompactor();
    ChangesetCompactor(ChangesetCompactor&&) noexcept;
    ChangesetCompactor& operator=(ChangesetCompactor&&) noexcept;

    /// Remove the redundant instructions of \a changeset, which must be older
    /// than every changeset passed earlier. Returns true if it was modified.
    bool compact(sync::Changeset& changeset, version_type version);

    /// The adjustments needed to changesets that were passed to compact()
    /// before the latest call of this function. These must be saved together
    /// with the changesets that compact() modified.
    std::map<version_type, Adjustments> take_adjustments() noexcept;

    static void apply_adjustments(sync::Changeset&, const Adjustments&);

    /// The erasure and movement of a list element disappear from the history
    /// only together with its insertion. Where that has not been seen yet, the
    /// erasure or movement has to be done before anything that has been
    /// rewritten. This function adds the instructions for that at the beginning
    /// of \a changeset, which must be the one that was last passed to compact(),
    /// as it was left by that. Returns how many there are.
    ///
    /// They must be taken out again with remove_pending() if compact() is called
    /// for another changeset.
    std::size_t add_pending(sync::Changeset& changeset) const;
    bool has_pending() const;
    static void remove_pending(sync::Changeset& changeset, std::size_t num_instructions);

    /// The last deletion of an object, a dictionary key or a value in a set has to
    /// stay as long as something older can still create what it deletes. When the
    /// oldest changeset of the history has been passed to compact(), nothing does
    /// any more. Then this function removes the deletions from \a changeset, which
    /// must be one that was passed to compact() for \a version.
    ///
    /// Those that have to stay for another reason are kept, such as when forget()
    /// was called.
    void remove_leftovers(sync::Changeset& changeset, version_type version) const;

    /// Whether there is anything that remove_leftovers() may remove.
    static bool has_leftovers(const sync::Changeset& changeset);

    /// Forget every changeset seen so far, such as when one of them could not be
    /// read. It is as if the history ended before the next one. What
    /// add_pending() adds has to stay in this case.
    void forget() noexcept;

private:
    struct Value;
    struct Object;
    class PendingBuilder;

    std::size_t m_max_tracked;
    // Has an address that does not change when the compactor is moved
    std::unique_ptr<std::size_t> m_num_tracked;
    std::unordered_map<std::string, Object> m_objects;
    std::map<version_type, Adjustments> m_adjustments;

    // Version of the latest seen changeset that removes a table or a column
    version_type m_barrier_version = 0;

    // The version last passed to compact()
    version_type m_oldest_version = 0;
    // What is older than this has not been passed to compact() before everything
    // was forgotten for the last time. Zero if nothing was ever forgotten.
    version_type m_forgotten_version = 0;
    // Some set has been seen to hold both decimal and other numbers.
    bool m_has_sets_with_mixed_numbers = false;

    enum class Action { keep, modified, remove };

    Action process(const sync::Changeset&, Instruction&, version_type);
    Action process_in_value(const sync::Changeset&, Instruction&, Value& property, version_type);
    std::vector<Instruction> get_pending(sync::Changeset&) const;
};

} // namespace _impl
} // namespace tessera

#endif // TESSERA_NOINST_CHANGESET_COMPACTOR_HPP

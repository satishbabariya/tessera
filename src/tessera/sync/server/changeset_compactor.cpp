#include <tessera/sync/server/changeset_compactor.hpp>

#include <cstring>
#include <utility>

#include <tessera/util/overload.hpp>

using namespace tessera;
using namespace tessera::sync;
using _impl::ChangesetCompactor;

namespace {

void append_string(std::string& key, StringData string)
{
    // The length goes first, so that two strings in a row cannot be confused
    // with two others that have the same concatenation.
    std::uint64_t size = string.size();
    key.append(reinterpret_cast<const char*>(&size), sizeof size); // Throws
    key.append(string.data(), string.size());                      // Throws
}

std::string make_object_key(const Changeset& changeset, const Instruction::ObjectInstruction& instr)
{
    std::string key;
    append_string(key, changeset.get_string(instr.table)); // Throws
    key.push_back(char(instr.object.index()));             // Throws
    auto append_raw = [&](const auto& value) {
        key.append(reinterpret_cast<const char*>(&value), sizeof value); // Throws
    };
    mpark::visit(util::overload{
                     [](mpark::monostate) {},
                     [&](std::int64_t value) {
                         append_raw(value);
                     },
                     [&](const GlobalKey& value) {
                         append_raw(value.hi());
                         append_raw(value.lo());
                     },
                     [&](InternString value) {
                         append_string(key, changeset.get_string(value));
                     },
                     [&](const ObjectId& value) {
                         append_raw(value.to_bytes());
                     },
                     [&](const UUID& value) {
                         append_raw(value.to_bytes());
                     },
                 },
                 instr.object); // Throws
    return key;
}

std::string make_property_key(const Changeset& changeset, const Instruction::PathInstruction& instr)
{
    std::string key = make_object_key(changeset, instr);   // Throws
    append_string(key, changeset.get_string(instr.field)); // Throws
    return key;
}

const Instruction::PathInstruction* get_path_instruction(const Instruction& instr) noexcept
{
    return instr.get_if<Instruction::PathInstruction>();
}

// Whether an Update instruction leaves nothing of what the property held.
bool replaces_value(const Instruction::Update& instr) noexcept
{
    if (instr.path.size() != 0)
        return false;
    // A default value loses to any other concurrent write, so it cannot stand in
    // for an earlier write that was not a default value.
    if (instr.is_default)
        return false;
    using Type = Instruction::Payload::Type;
    switch (instr.value.type) {
        // These keep what is there if it is already of the right kind.
        case Type::ObjectValue:
        case Type::Dictionary:
        case Type::List:
        case Type::Set:
        case Type::Erased:
            return false;
        default:
            return true;
    }
}

} // unnamed namespace


void ChangesetCompactor::forget() noexcept
{
    m_objects.clear();
    m_num_tracked = 0;
}


auto ChangesetCompactor::take_adjustments() noexcept -> std::map<version_type, Adjustments>
{
    return std::exchange(m_adjustments, {});
}


auto ChangesetCompactor::get_object(const std::string& key) -> Object&
{
    auto [i, inserted] = m_objects.try_emplace(key); // Throws
    if (inserted)
        ++m_num_tracked;
    return i->second;
}


bool ChangesetCompactor::is_redundant(const Changeset& changeset, const Instruction& instr, version_type version)
{
    if (instr.get_if<Instruction::EraseTable>() || instr.get_if<Instruction::EraseColumn>()) {
        // What comes before is about another table or column of the same name.
        forget();
        m_barrier_version = version;
        return false;
    }

    auto object_instr = instr.get_if<Instruction::ObjectInstruction>();
    if (!object_instr)
        return false;

    Object& object = get_object(make_object_key(changeset, *object_instr)); // Throws
    if (object.erased)
        return true;

    if (instr.get_if<Instruction::EraseObject>()) {
        // The deletion itself stays. A client that made the same object while
        // offline has to learn about it.
        m_num_tracked -= object.properties.size();
        object.properties.clear();
        object.erased = true;
        return false;
    }

    auto path_instr = get_path_instruction(instr);
    if (!path_instr)
        return false; // CreateObject

    auto [i, inserted] = object.properties.try_emplace(changeset.get_string(path_instr->field)); // Throws
    if (inserted)
        ++m_num_tracked;
    Property& property = i->second;

    if (property.value_replaced)
        return true;

    bool is_set_instr = (instr.get_if<Instruction::SetInsert>() || instr.get_if<Instruction::SetErase>());
    bool is_clear = bool(instr.get_if<Instruction::Clear>());
    bool about_contents = (path_instr->path.size() != 0 || is_set_instr || is_clear);
    if (property.contents_replaced && about_contents)
        return true;

    if (about_contents) {
        if (is_clear && path_instr->path.size() == 0)
            property.contents_replaced = true;
        return false;
    }

    if (auto update = instr.get_if<Instruction::Update>()) {
        if (replaces_value(*update))
            property.value_replaced = true;
        else {
            // An increment after this write cannot take over one from before it.
            property.increment_version = 0;
            property.barrier_version = version;
        }
        return false;
    }

    if (auto add = instr.get_if<Instruction::AddInteger>()) {
        if (property.increment_version == 0) {
            // apply_adjustments() finds an increment by its property alone, so
            // only the last one in a changeset can take over earlier ones.
            if (property.barrier_version != version && m_barrier_version != version)
                property.increment_version = version;
            return false;
        }
        // Increments wrap around, so the order of addition does not matter.
        std::int64_t& sum =
            m_adjustments[property.increment_version][make_property_key(changeset, *path_instr)]; // Throws
        sum = std::int64_t(std::uint64_t(sum) + std::uint64_t(add->value));
        return true;
    }

    return false;
}


bool ChangesetCompactor::compact(Changeset& changeset, version_type version)
{
    if (m_num_tracked >= m_max_tracked)
        forget();

    std::vector<Changeset::iterator> positions;
    for (auto i = changeset.begin(); i != changeset.end(); ++i) {
        if (*i)
            positions.push_back(i); // Throws
    }

    bool modified = false;
    for (auto i = positions.rbegin(); i != positions.rend(); ++i) {
        if (is_redundant(changeset, ***i, version)) { // Throws
            changeset.erase_stable(*i);
            modified = true;
        }
    }

    // Increments whose last one is in this very changeset
    auto i = m_adjustments.find(version);
    if (i != m_adjustments.end()) {
        apply_adjustments(changeset, i->second); // Throws
        m_adjustments.erase(i);
    }
    return modified;
}


void ChangesetCompactor::apply_adjustments(Changeset& changeset, const Adjustments& adjustments)
{
    // A changeset can hold increments of the same property on either side of a
    // write to it. The last one is the one that takes over the others.
    std::map<std::string, Instruction::AddInteger*> last;
    for (Instruction* instr : changeset) {
        if (!instr)
            continue;
        auto add = instr->get_if<Instruction::AddInteger>();
        if (add && add->path.size() == 0) {
            std::string key = make_property_key(changeset, *add); // Throws
            if (adjustments.count(key) != 0)
                last[std::move(key)] = add; // Throws
        }
    }
    TESSERA_ASSERT_RELEASE(last.size() == adjustments.size());
    for (const auto& [key, amount] : adjustments) {
        std::int64_t& value = last[key]->value;
        value = std::int64_t(std::uint64_t(value) + std::uint64_t(amount));
    }
}

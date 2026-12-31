#include <tessera/sync/server/changeset_compactor.hpp>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <optional>
#include <unordered_set>
#include <utility>

#include <tessera/sync/server/compacted_list.hpp>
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

void append_primary_key(std::string& key, const Changeset& changeset, const Instruction::PrimaryKey& primary_key)
{
    key.push_back(char(primary_key.index())); // Throws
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
                 primary_key); // Throws
}

std::string make_object_key(const Changeset& changeset, const Instruction::ObjectInstruction& instr)
{
    std::string key;
    append_string(key, changeset.get_string(instr.table)); // Throws
    append_primary_key(key, changeset, instr.object);      // Throws
    return key;
}

// Whether an Update instruction leaves nothing of what was there.
bool replaces_value(const Instruction::Update& instr) noexcept
{
    // A default value loses to any other concurrent write, so it cannot stand in
    // for an earlier write that was not a default value.
    if (!instr.is_array_update() && instr.is_default)
        return false;
    using Type = Instruction::Payload::Type;
    switch (instr.value.type) {
        // These keep what is there if it is already of the right kind.
        case Type::ObjectValue:
        case Type::Dictionary:
        case Type::List:
        case Type::Set:
            return false;
        default:
            return true;
    }
}

// The deletion of something that need not exist
bool is_leftover(const Instruction& instr) noexcept
{
    if (instr.get_if<Instruction::EraseObject>() || instr.get_if<Instruction::SetErase>())
        return true;
    auto update = instr.get_if<Instruction::Update>();
    return update && update->value.type == Instruction::Payload::Type::Erased;
}

bool is_numeric(Instruction::Payload::Type type) noexcept
{
    using Type = Instruction::Payload::Type;
    return type == Type::Int || type == Type::Float || type == Type::Double || type == Type::Decimal;
}

Mixed get_number(const Instruction::Payload& value) noexcept
{
    using Type = Instruction::Payload::Type;
    switch (value.type) {
        case Type::Int:
            return value.data.integer;
        case Type::Float:
            return value.data.fnum;
        case Type::Double:
            return value.data.dnum;
        case Type::Decimal:
            return value.data.decimal;
        default:
            TESSERA_UNREACHABLE();
    }
}

// Two values with the same key are the same to a set. Only numbers can be the same
// without having the same key.
std::string make_set_value_key(const Changeset& changeset, const Instruction::Payload& value)
{
    using Type = Instruction::Payload::Type;
    std::string key;
    key.push_back(char(value.type)); // Throws
    auto append_raw = [&](const auto& data) {
        key.append(reinterpret_cast<const char*>(&data), sizeof data); // Throws
    };
    const auto& data = value.data;
    switch (value.type) {
        case Type::Int:
            append_raw(data.integer);
            break;
        case Type::Bool:
            append_raw(data.boolean);
            break;
        case Type::String:
            append_string(key, changeset.get_string(data.str)); // Throws
            break;
        case Type::Binary:
            append_string(key, changeset.get_string(data.binary)); // Throws
            break;
        case Type::Timestamp:
            append_raw(data.timestamp.get_seconds());
            append_raw(data.timestamp.get_nanoseconds());
            break;
        case Type::Float:
            append_raw(data.fnum);
            break;
        case Type::Double:
            append_raw(data.dnum);
            break;
        case Type::Decimal:
            append_raw(*data.decimal.raw());
            break;
        case Type::Link:
            append_string(key, changeset.get_string(data.link.target_table)); // Throws
            append_primary_key(key, changeset, data.link.target);             // Throws
            break;
        case Type::ObjectId:
            append_raw(data.object_id.to_bytes());
            break;
        case Type::UUID:
            append_raw(data.uuid.to_bytes());
            break;
        case Type::GlobalKey:
            append_raw(data.key.hi());
            append_raw(data.key.lo());
            break;
        case Type::Null:
        case Type::Erased:
        case Type::ObjectValue:
        case Type::Dictionary:
        case Type::List:
        case Type::Set:
            break;
    }
    return key;
}

} // unnamed namespace


// What later instructions do to a property, or to anything inside it that has a
// path of its own.
struct ChangesetCompactor::Value {
    explicit Value(std::size_t& num_tracked)
        : num_tracked{num_tracked}
    {
        ++num_tracked;
    }
    ~Value()
    {
        num_tracked -= 1 + later_set_values.size() + later_set_numbers.size();
    }
    Value(const Value&) = delete;
    Value& operator=(const Value&) = delete;

    std::size_t& num_tracked;

    // A later instruction replaces the whole value.
    bool replaced = false;
    // A later instruction clears the collection.
    bool contents_replaced = false;

    // Version of the changeset holding a later increment that earlier ones can be
    // added to, or zero.
    version_type increment_version = 0;
    // The number of instructions after that increment in the changeset
    std::size_t increment_position = 0;

    // By dictionary key, or by property of an embedded object
    std::unordered_map<std::string, std::unique_ptr<Value>> children;
    std::unique_ptr<CompactedList<Value>> list;

    // Values that are later inserted into the set or erased from it, other than
    // numbers
    std::unordered_set<std::string> later_set_values;
    // The same for numbers. A set regards 1 and 1.0 as the same value, but keeps
    // the one that came first. So for a number that is not later erased, this has
    // the key of the oldest later insertion. Otherwise it has an empty string.
    std::map<Mixed, std::string> later_set_numbers;
    // Decimal numbers are compared with the others less exactly than those are with
    // each other, so there is only one of the two kinds in the map at a time.
    bool has_set_decimals = false;

    void forget_contents() noexcept
    {
        children.clear();
        list.reset();
        num_tracked -= later_set_values.size() + later_set_numbers.size();
        later_set_values.clear();
        later_set_numbers.clear();
    }

    // An increment after this point cannot take over one from before it. That goes
    // for everything inside the value too.
    void forget_increments()
    {
        increment_version = 0;
        for (auto& entry : children)
            entry.second->forget_increments();
        if (list) {
            list->for_each_state([](std::uint32_t, Value& element) {
                element.forget_increments();
            });
        }
    }

    Value& get_child(StringData key)
    {
        std::unique_ptr<Value>& child = children[key]; // Throws
        if (!child)
            child = std::make_unique<Value>(num_tracked); // Throws
        return *child;
    }

    CompactedList<Value>& get_list()
    {
        if (!list)
            list = std::make_unique<CompactedList<Value>>(num_tracked); // Throws
        return *list;
    }

    // Returns false if a later instruction makes this one redundant
    bool add_set_value(const Changeset& changeset, const Instruction::Payload& value, bool erase, bool& mixed_numbers)
    {
        std::string key = make_set_value_key(changeset, value); // Throws
        if (!is_numeric(value.type)) {
            bool inserted = later_set_values.insert(std::move(key)).second; // Throws
            num_tracked += inserted;
            return inserted;
        }
        bool is_decimal = (value.type == Instruction::Payload::Type::Decimal);
        if (is_decimal != has_set_decimals) {
            if (!later_set_numbers.empty())
                mixed_numbers = true;
            num_tracked -= later_set_numbers.size();
            later_set_numbers.clear();
            has_set_decimals = is_decimal;
        }
        if (erase)
            key.clear();
        auto [i, inserted] = later_set_numbers.try_emplace(get_number(value), key); // Throws
        if (inserted) {
            ++num_tracked;
            return true;
        }
        if (i->second.empty() || i->second == key)
            return false;
        // An insertion of the same number with another type, or an erasure that
        // makes room for the later insertion
        i->second = std::move(key);
        return true;
    }
};


struct ChangesetCompactor::Object {
    // A later instruction deletes the object.
    bool erased = false;
    std::unordered_map<std::string, std::unique_ptr<Value>> properties;

    // The identity of the object, where `primary_key_string` is used if the
    // primary key is a string.
    std::string table;
    Instruction::PrimaryKey primary_key;
    std::string primary_key_string;
};


// Makes the instructions that turn the lists as they are before a changeset into
// what the rewritten history needs.
class ChangesetCompactor::PendingBuilder {
public:
    PendingBuilder(Changeset& changeset)
        : m_changeset{changeset}
    {
    }

    void add_object(const Object& object)
    {
        for (const auto& [name, value] : object.properties) {
            m_table = &object.table;
            m_object = &object;
            m_field = &name;
            add_value(*value); // Throws
        }
    }

    std::vector<Instruction> instructions;

private:
    Changeset& m_changeset;
    std::unordered_map<std::string, InternString> m_strings;
    const std::string* m_table = nullptr;
    const Object* m_object = nullptr;
    const std::string* m_field = nullptr;
    // Dictionary keys are not turned into interned strings before they are needed
    std::vector<mpark::variant<const std::string*, std::uint32_t>> m_path;

    // Changeset::intern_string() is slow
    InternString intern(const std::string& string)
    {
        auto [i, inserted] = m_strings.try_emplace(string); // Throws
        if (inserted)
            i->second = m_changeset.intern_string(string); // Throws
        return i->second;
    }

    template <class T>
    T make_instruction(std::uint32_t index)
    {
        T instr{};
        instr.table = intern(*m_table); // Throws
        instr.object = m_object->primary_key;
        if (mpark::holds_alternative<InternString>(instr.object))
            instr.object = intern(m_object->primary_key_string); // Throws
        instr.field = intern(*m_field);                          // Throws
        instr.path.reserve(m_path.size() + 1);                   // Throws
        for (const auto& element : m_path) {
            if (auto key = mpark::get_if<const std::string*>(&element))
                instr.path.push_back(intern(**key)); // Throws
            else
                instr.path.push_back(mpark::get<std::uint32_t>(element)); // Throws
        }
        instr.path.push_back(index); // Throws
        return instr;
    }

    void add_value(const Value& value)
    {
        for (const auto& [key, child] : value.children) {
            m_path.emplace_back(&key); // Throws
            add_value(*child);         // Throws
            m_path.pop_back();
        }
        if (!value.list)
            return;
        value.list->get_differences(
            [&](std::uint32_t index, std::uint32_t prior_size) {
                auto instr = make_instruction<Instruction::ArrayErase>(index); // Throws
                instr.prior_size = prior_size;
                instructions.push_back(std::move(instr)); // Throws
            },
            [&](std::uint32_t from, std::uint32_t to, std::uint32_t prior_size) {
                auto instr = make_instruction<Instruction::ArrayMove>(from); // Throws
                instr.ndx_2 = to;
                instr.prior_size = prior_size;
                instructions.push_back(std::move(instr)); // Throws
            });                                           // Throws
        // The elements have their new indexes now
        value.list->for_each_state([&](std::uint32_t index, const Value& element) {
            m_path.emplace_back(index); // Throws
            add_value(element);         // Throws
            m_path.pop_back();
        }); // Throws
    }
};


ChangesetCompactor::ChangesetCompactor(std::size_t max_tracked)
    : m_max_tracked{std::max(max_tracked, std::size_t(1))}
    , m_num_tracked{std::make_unique<std::size_t>(0)} // Throws
{
}

ChangesetCompactor::~ChangesetCompactor() = default;
ChangesetCompactor::ChangesetCompactor(ChangesetCompactor&&) noexcept = default;

ChangesetCompactor& ChangesetCompactor::operator=(ChangesetCompactor&& other) noexcept
{
    // The objects refer to the counter
    m_objects = std::move(other.m_objects);
    m_num_tracked = std::move(other.m_num_tracked);
    m_max_tracked = other.m_max_tracked;
    m_adjustments = std::move(other.m_adjustments);
    m_first_hash = other.m_first_hash;
    m_last_hash = other.m_last_hash;
    m_oldest_version = other.m_oldest_version;
    m_forgotten_version = other.m_forgotten_version;
    m_forgotten_objects = std::move(other.m_forgotten_objects);
    m_has_sets_with_mixed_numbers = other.m_has_sets_with_mixed_numbers;
    return *this;
}


void ChangesetCompactor::forget() noexcept
{
    m_objects.clear();
    *m_num_tracked = 0;
    if (m_forgotten_version == 0 || m_oldest_version < m_forgotten_version)
        m_forgotten_version = m_oldest_version;
}


bool ChangesetCompactor::next_pass() noexcept
{
    if (m_last_hash == std::size_t(-1))
        return false;
    m_objects.clear();
    *m_num_tracked = 0;
    m_first_hash = m_last_hash + 1;
    m_last_hash = std::size_t(-1);
    return true;
}


// Forget objects until there are few enough. What has to be done to their lists is
// added at the beginning of the changeset, and stays there. Returns true if there
// is any of that.
bool ChangesetCompactor::forget_some(Changeset& changeset)
{
    PendingBuilder builder{changeset};
    std::hash<std::string> hash;
    while (*m_num_tracked >= m_max_tracked) {
        std::vector<std::size_t> hashes;
        hashes.reserve(m_objects.size()); // Throws
        for (const auto& entry : m_objects)
            hashes.push_back(hash(entry.first));
        auto middle = hashes.begin() + hashes.size() / 2;
        std::nth_element(hashes.begin(), middle, hashes.end());
        bool can_split = (*std::min_element(hashes.begin(), hashes.end()) < *middle);
        if (!can_split) {
            // One object with very many properties, keys or elements
            for (auto& [key, object] : m_objects) {
                builder.add_object(object); // Throws
                object.properties.clear();
                auto i = m_forgotten_objects.try_emplace(key, m_oldest_version).first; // Throws
                i->second = std::min(i->second, m_oldest_version);
            }
            break;
        }
        for (auto i = m_objects.begin(); i != m_objects.end();) {
            if (hash(i->first) < *middle) {
                ++i;
                continue;
            }
            builder.add_object(i->second); // Throws
            i = m_objects.erase(i);
            --*m_num_tracked;
        }
        m_last_hash = *middle - 1;
    }
    auto& instructions = builder.instructions;
    changeset.insert(changeset.begin(), instructions.begin(), instructions.end()); // Throws
    return !instructions.empty();
}


auto ChangesetCompactor::take_adjustments() noexcept -> std::map<version_type, Adjustments>
{
    return std::exchange(m_adjustments, {});
}


auto ChangesetCompactor::get_pending(Changeset& changeset) const -> std::vector<Instruction>
{
    PendingBuilder builder{changeset};
    for (const auto& entry : m_objects)
        builder.add_object(entry.second); // Throws
    return std::move(builder.instructions);
}


std::size_t ChangesetCompactor::add_pending(Changeset& changeset) const
{
    std::vector<Instruction> instructions = get_pending(changeset);                // Throws
    changeset.insert(changeset.begin(), instructions.begin(), instructions.end()); // Throws
    return instructions.size();
}


bool ChangesetCompactor::has_pending() const
{
    Changeset changeset;
    return !get_pending(changeset).empty(); // Throws
}


void ChangesetCompactor::remove_pending(Changeset& changeset, std::size_t num_instructions)
{
    auto i = changeset.begin();
    for (std::size_t n = 0; n < num_instructions; ++n) {
        TESSERA_ASSERT_RELEASE(i != changeset.end() && *i);
        changeset.erase_stable(i++);
    }
}


auto ChangesetCompactor::process(const Changeset& changeset, Instruction& instr, version_type version,
                                 std::size_t num_after) -> Action
{
    auto object_instr = instr.get_if<Instruction::ObjectInstruction>();
    if (!object_instr)
        return Action::keep;

    std::string key = make_object_key(changeset, *object_instr); // Throws
    std::size_t hash = std::hash<std::string>{}(key);
    if (hash > m_last_hash)
        return Action::keep;
    if (hash < m_first_hash)
        return is_leftover(instr) && is_removable(instr, key, version) ? Action::remove : Action::keep;

    auto [i, inserted] = m_objects.try_emplace(std::move(key)); // Throws
    Object& object = i->second;
    if (inserted) {
        ++*m_num_tracked;
        object.table = changeset.get_string(object_instr->table); // Throws
        object.primary_key = object_instr->object;
        if (auto string = mpark::get_if<InternString>(&object.primary_key))
            object.primary_key_string = changeset.get_string(*string); // Throws
    }
    if (object.erased)
        return Action::remove;

    if (instr.get_if<Instruction::EraseObject>()) {
        // The deletion itself stays until remove_leftovers()
        object.properties.clear();
        object.erased = true;
        return Action::keep;
    }

    auto path_instr = instr.get_if<Instruction::PathInstruction>();
    if (!path_instr)
        return Action::keep; // CreateObject

    std::unique_ptr<Value>& property = object.properties[changeset.get_string(path_instr->field)]; // Throws
    if (!property)
        property = std::make_unique<Value>(*m_num_tracked);                   // Throws
    return process_in_value(changeset, instr, *property, version, num_after); // Throws
}


auto ChangesetCompactor::process_in_value(const Changeset& changeset, Instruction& instr, Value& property,
                                          version_type version, std::size_t num_after) -> Action
{
    auto& path = instr.get_if<Instruction::PathInstruction>()->path;
    auto insert = instr.get_if<Instruction::ArrayInsert>();
    auto move = instr.get_if<Instruction::ArrayMove>();
    auto erase = instr.get_if<Instruction::ArrayErase>();
    bool changes_list = (insert || move || erase);

    // Find what the instruction is about, and change the indexes on the way to
    // those in the rewritten lists.
    Action action = Action::keep;
    auto set_number = [&](std::uint32_t& number, std::uint32_t value) {
        if (number != value) {
            number = value;
            action = Action::modified;
        }
    };
    Value* value = &property;
    std::size_t path_size = path.size() - (changes_list ? 1 : 0);
    for (std::size_t i = 0; i < path_size; ++i) {
        if (value->replaced || value->contents_replaced)
            return Action::remove;
        if (auto key = mpark::get_if<InternString>(&path[i])) {
            value = &value->get_child(changeset.get_string(*key)); // Throws
            continue;
        }
        auto& index = mpark::get<std::uint32_t>(path[i]);
        CompactedList<Value>& list = value->get_list(); // Throws
        auto update = instr.get_if<Instruction::Update>();
        bool is_array_update = (update && i + 1 == path_size);
        if (is_array_update)
            list.set_size(update->prior_size); // Throws
        auto element = list.find(index);       // Throws
        if (!element)
            return Action::remove; // Erased later
        set_number(index, element->rewritten_index);
        if (is_array_update)
            set_number(update->prior_size, list.get_rewritten_size(update->prior_size));
        if (!element->state)
            element->state = std::make_unique<Value>(*m_num_tracked); // Throws
        value = element->state.get();
    }
    if (value->replaced)
        return Action::remove;

    if (changes_list) {
        if (value->contents_replaced)
            return Action::remove;
        CompactedList<Value>& list = value->get_list(); // Throws
        if (erase) {
            list.set_size(erase->prior_size - 1); // Throws
            list.undo_erase(erase->index());      // Throws
            return Action::remove;
        }
        if (move) {
            list.set_size(move->prior_size);            // Throws
            list.undo_move(move->index(), move->ndx_2); // Throws
            return Action::remove;
        }
        list.set_size(insert->prior_size + 1);          // Throws
        auto index = list.undo_insert(insert->index()); // Throws
        if (!index)
            return Action::remove;
        set_number(insert->index(), *index);
        set_number(insert->prior_size, list.get_rewritten_size(insert->prior_size));
        return action;
    }

    if (instr.get_if<Instruction::Clear>()) {
        if (value->contents_replaced)
            return Action::remove;
        value->contents_replaced = true;
        value->forget_contents();
        return action;
    }

    auto set_insert = instr.get_if<Instruction::SetInsert>();
    auto set_erase = instr.get_if<Instruction::SetErase>();
    if (set_insert || set_erase) {
        const Instruction::Payload& set_value = (set_insert ? set_insert->value : set_erase->value);
        if (value->contents_replaced || !value->add_set_value(changeset, set_value, set_erase != nullptr,
                                                              m_has_sets_with_mixed_numbers)) // Throws
            return Action::remove;
        return action;
    }

    if (auto update = instr.get_if<Instruction::Update>()) {
        if (replaces_value(*update)) {
            value->replaced = true;
            value->forget_contents();
        }
        else {
            value->forget_increments();
        }
        return action;
    }

    if (auto add = instr.get_if<Instruction::AddInteger>()) {
        if (value->increment_version == 0) {
            value->increment_version = version;
            value->increment_position = num_after;
            return action;
        }
        // Increments wrap around, so the order of addition does not matter.
        std::int64_t& sum = m_adjustments[value->increment_version][value->increment_position]; // Throws
        sum = std::int64_t(std::uint64_t(sum) + std::uint64_t(add->value));
        return Action::remove;
    }

    return action;
}


bool ChangesetCompactor::has_leftovers(const Changeset& changeset)
{
    for (const Instruction* instr : changeset) {
        if (instr && is_leftover(*instr))
            return true;
    }
    return false;
}


// Whether nothing older can create what the instruction deletes.
bool ChangesetCompactor::is_removable(const Instruction& leftover, const std::string& object_key,
                                      version_type version) const
{
    if (m_forgotten_version != 0 && version >= m_forgotten_version)
        return false;
    if (m_has_sets_with_mixed_numbers) {
        auto set_erase = leftover.get_if<Instruction::SetErase>();
        if (set_erase && is_numeric(set_erase->value.type))
            return false;
    }
    auto i = m_forgotten_objects.find(object_key);
    return i == m_forgotten_objects.end() || version < i->second;
}


void ChangesetCompactor::remove_leftovers(Changeset& changeset, version_type version) const
{
    for (auto i = changeset.begin(); i != changeset.end();) {
        const Instruction* instr = *i;
        if (instr && is_leftover(*instr)) {
            std::string key = make_object_key(changeset, *instr->get_if<Instruction::ObjectInstruction>()); // Throws
            if (std::hash<std::string>{}(key) <= m_last_hash && is_removable(*instr, key, version)) {
                i = changeset.erase_stable(i); // Throws
                continue;
            }
        }
        ++i;
    }
}


bool ChangesetCompactor::compact(Changeset& changeset, version_type version)
{
    m_oldest_version = version;

    std::vector<Instruction> instructions;
    for (Instruction* instr : changeset) {
        if (instr)
            instructions.push_back(std::move(*instr)); // Throws
    }

    // From the last to the first
    std::vector<Instruction> result;
    bool modified = false;
    for (auto i = instructions.rbegin(); i != instructions.rend(); ++i) {
        if (i->get_if<Instruction::EraseTable>() || i->get_if<Instruction::EraseColumn>()) {
            // What comes before is about another table or column of the same name.
            std::vector<Instruction> pending = get_pending(changeset);               // Throws
            std::move(pending.rbegin(), pending.rend(), std::back_inserter(result)); // Throws
            modified = modified || !pending.empty();
            forget();
        }
        Action action = process(changeset, *i, version, result.size()); // Throws
        if (action != Action::keep)
            modified = true;
        if (action != Action::remove)
            result.push_back(std::move(*i)); // Throws
    }
    changeset.clear();
    changeset.insert(changeset.end(), std::make_move_iterator(result.rbegin()),
                     std::make_move_iterator(result.rend())); // Throws

    // Increments whose last one is in this very changeset
    auto i = m_adjustments.find(version);
    if (i != m_adjustments.end()) {
        apply_adjustments(changeset, i->second); // Throws
        m_adjustments.erase(i);
    }

    if (*m_num_tracked >= m_max_tracked && forget_some(changeset)) // Throws
        modified = true;
    return modified;
}


void ChangesetCompactor::apply_adjustments(Changeset& changeset, const Adjustments& adjustments)
{
    std::vector<Instruction*> instructions;
    for (Instruction* instr : changeset) {
        if (instr)
            instructions.push_back(instr); // Throws
    }
    for (const auto& [num_after, amount] : adjustments) {
        TESSERA_ASSERT_RELEASE(num_after < instructions.size());
        auto add = instructions[instructions.size() - 1 - num_after]->get_if<Instruction::AddInteger>();
        TESSERA_ASSERT_RELEASE(add);
        add->value = std::int64_t(std::uint64_t(add->value) + std::uint64_t(amount));
    }
}

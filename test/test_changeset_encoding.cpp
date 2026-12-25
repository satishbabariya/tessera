#include "test.hpp"

#include <tessera/merge/changeset.hpp>
#include <tessera/merge/changeset_encoder.hpp>
#include <tessera/merge/changeset_parser.hpp>
#include <tessera/merge/instructions.hpp>
#include <tessera/merge/integer_codec.hpp>

using namespace tessera;
using namespace tessera::sync::instr;
using tessera::sync::Changeset;
using tessera::sync::Instruction;

namespace {
Changeset encode_then_parse(const Changeset& changeset)
{
    using tessera::util::SimpleInputStream;

    sync::ChangesetEncoder::Buffer buffer;
    encode_changeset(changeset, buffer);
    SimpleInputStream stream{buffer};
    Changeset parsed;
    parse_changeset(stream, parsed);
    return parsed;
}

TEST(ChangesetEncoding_AddTable)
{
    Changeset changeset;
    AddTable instr;
    instr.table = changeset.intern_string("Foo");
    instr.type = AddTable::TopLevelTable{
        changeset.intern_string("pk"),
        Payload::Type::Int,
        true,
        false,
    };
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_AddTable_Asymmetric)
{
    Changeset changeset;
    AddTable instr;
    instr.table = changeset.intern_string("Foo");
    instr.type = AddTable::TopLevelTable{
        changeset.intern_string("pk"), Payload::Type::Int, true,
        true, // is_asymmetric
    };
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_EraseTable)
{
    Changeset changeset;
    EraseTable instr;
    instr.table = changeset.intern_string("Foo");
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_AddColumn)
{
    Changeset changeset;
    AddColumn instr;
    instr.table = changeset.intern_string("Foo");
    instr.field = changeset.intern_string("foo");
    instr.type = Payload::Type::Link;
    instr.collection_type = Instruction::CollectionType::List;
    instr.nullable = false;
    instr.link_target_table = changeset.intern_string("Bar");
    instr.key_type = Payload::Type::Null;
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_EraseColumn)
{
    Changeset changeset;
    EraseColumn instr;
    instr.table = changeset.intern_string("Foo");
    instr.field = changeset.intern_string("foo");
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_CreateObject)
{
    Changeset changeset;
    CreateObject instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{123};
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_Update_Field)
{
    Changeset changeset;
    sync::instr::Update instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{123};
    instr.field = changeset.intern_string("bar");
    instr.is_default = true;
    CHECK(!instr.is_array_update());
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_Update_Deep)
{
    Changeset changeset;
    sync::instr::Update instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{123};
    instr.field = changeset.intern_string("bar");
    instr.is_default = true;
    instr.path.push_back(changeset.intern_string("baz"));
    instr.path.push_back(changeset.intern_string("lol"));
    instr.path.push_back(changeset.intern_string("boo"));
    CHECK(!instr.is_array_update());
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_Update_ArrayUpdate)
{
    Changeset changeset;
    sync::instr::Update instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{123};
    instr.field = changeset.intern_string("bar");
    instr.prior_size = 500;
    instr.path.push_back(123);
    CHECK(instr.is_array_update());
    CHECK_EQUAL(instr.index(), 123);
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_Update_ArrayUpdate_Deep)
{
    Changeset changeset;
    sync::instr::Update instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{123};
    instr.field = changeset.intern_string("bar");
    instr.prior_size = 500;
    instr.path.push_back(changeset.intern_string("baz"));
    instr.path.push_back(changeset.intern_string("lol"));
    instr.path.push_back(changeset.intern_string("boo"));
    instr.path.push_back(123);
    CHECK(instr.is_array_update());
    CHECK_EQUAL(instr.index(), 123);
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_AddInteger)
{
    Changeset changeset;
    AddInteger instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{123};
    instr.field = changeset.intern_string("bar");
    instr.value = 500;
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_ArrayInsert)
{
    Changeset changeset;
    ArrayInsert instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{mpark::monostate{}};
    instr.field = changeset.intern_string("foo");
    instr.path.push_back(123);
    instr.path.push_back(234);
    instr.path.push_back(changeset.intern_string("lol"));
    instr.path.push_back(5);
    instr.value = Payload{changeset.append_string("Hello, World!")};
    instr.prior_size = 123;
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_ArrayMove)
{
    Changeset changeset;
    ArrayMove instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{mpark::monostate{}};
    instr.field = changeset.intern_string("foo");
    instr.path.push_back(123);
    instr.path.push_back(234);
    instr.path.push_back(changeset.intern_string("lol"));
    instr.path.push_back(5);
    instr.prior_size = 123;
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_ArrayErase)
{
    Changeset changeset;
    ArrayErase instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{mpark::monostate{}};
    instr.field = changeset.intern_string("foo");
    instr.path.push_back(123);
    instr.path.push_back(234);
    instr.path.push_back(changeset.intern_string("lol"));
    instr.path.push_back(5);
    instr.prior_size = 123;
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_Clear)
{
    Changeset changeset;
    Clear instr;
    instr.table = changeset.intern_string("Foo");
    instr.object = PrimaryKey{mpark::monostate{}};
    instr.field = changeset.intern_string("foo");
    instr.path.push_back(123);
    instr.path.push_back(234);
    instr.path.push_back(changeset.intern_string("lol"));
    instr.path.push_back(5);
    instr.collection_type = Instruction::CollectionType::List;
    changeset.push_back(instr);

    auto parsed = encode_then_parse(changeset);
    CHECK_EQUAL(changeset, parsed);
    CHECK(**changeset.begin() == instr);
}

TEST(ChangesetEncoding_AccentWords)
{
    sync::ChangesetEncoder encoder;

    encoder.intern_string("Prógram");
    encoder.intern_string("Program");
    // Bug #5193 caused "Program" to not be found as an intern string
    // although it was just created before.
    encoder.intern_string("Program");
    auto& buffer = encoder.buffer();

    using tessera::util::SimpleInputStream;
    SimpleInputStream stream{buffer};
    Changeset parsed;
    // This will throw if a string is interned twice.
    CHECK_NOTHROW(parse_changeset(stream, parsed));
}

void encode_instruction(util::AppendBuffer<char>& buffer, char instr)
{
    buffer.append(&instr, 1);
}

void encode_int(util::AppendBuffer<char>& buffer, int64_t value)
{
    char buf[_impl::encode_int_max_bytes<int64_t>()];
    size_t written = _impl::encode_int(buf, value);
    buffer.append(buf, written);
}

void encode_string(util::AppendBuffer<char>& buffer, uint32_t index, std::string_view value)
{
    encode_instruction(buffer, sync::InstrTypeInternString);
    encode_int(buffer, index);        // Index
    encode_int(buffer, value.size()); // String length
    buffer.append(value.data(), value.size());
}

#define CHECK_BADCHANGESET(buffer, msg)                                                                              \
    do {                                                                                                             \
        const auto& input = buffer; /* May be a temporary */                                                         \
        util::SimpleInputStream stream{input};                                                                       \
        Changeset parsed;                                                                                            \
        CHECK_THROW_EX(parse_changeset(stream, parsed), sync::BadChangesetError,                                     \
                       StringData(e.what()).contains(msg));                                                          \
    } while (0)

TEST(ChangesetParser_BadInstruction)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, 0x3e);
    CHECK_BADCHANGESET(buffer, "Unknown instruction type");
}

TEST(ChangesetParser_GoodInternString)
{
    util::AppendBuffer<char> buffer;
    encode_string(buffer, 0, "a");
    encode_string(buffer, 1, "b");

    util::SimpleInputStream stream{buffer};
    Changeset parsed;
    CHECK_NOTHROW(parse_changeset(stream, parsed));
}

TEST(ChangesetParser_BadInternString_MissingIndex)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, sync::InstrTypeInternString);
    CHECK_BADCHANGESET(buffer, "bad changeset - integer decoding failure");
}

TEST(ChangesetParser_BadInternString_IndexTooLarge)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, sync::InstrTypeInternString);
    encode_int(buffer, std::numeric_limits<int64_t>::max()); // Index
    encode_int(buffer, 0);                                   // String length
    CHECK_BADCHANGESET(buffer, "bad changeset - integer decoding failure");
}

TEST(ChangesetParser_BadInternString_UnorderedIndex)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, sync::InstrTypeInternString);
    encode_int(buffer, 1); // Index
    CHECK_BADCHANGESET(buffer, "Unexpected intern index");
}

TEST(ChangesetParser_BadInternString_MissingLength)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, sync::InstrTypeInternString);
    encode_int(buffer, 1); // Index
    CHECK_BADCHANGESET(buffer, "Unexpected intern index");
}

TEST(ChangesetParser_BadInternString_LengthTooLong)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, sync::InstrTypeInternString);
    encode_int(buffer, 0);                          // Index
    encode_int(buffer, Table::max_string_size + 1); // String length
    CHECK_BADCHANGESET(buffer, "string too long");
}

TEST(ChangesetParser_BadInternString_NegativeLength)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, sync::InstrTypeInternString);
    encode_int(buffer, 0);  // Index
    encode_int(buffer, -1); // String length
    CHECK_BADCHANGESET(buffer, "bad changeset - integer decoding failure");
}

TEST(ChangesetParser_BadInternString_TruncatedLength)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, sync::InstrTypeInternString);
    encode_int(buffer, 0); // Index

    char buf[_impl::encode_int_max_bytes<uint32_t>()];
    size_t written = _impl::encode_int(buf, Table::max_string_size);
    buffer.append(buf, written - 1);

    CHECK_BADCHANGESET(buffer, "bad changeset - integer decoding failure");
}

TEST(ChangesetParser_BadInternString_MissingBody)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, sync::InstrTypeInternString);
    encode_int(buffer, 0); // Index
    encode_int(buffer, 1); // String length
    CHECK_BADCHANGESET(buffer, "truncated input");
}

TEST(ChangesetParser_BadInternString_RepeatedIndex)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, sync::InstrTypeInternString);
    encode_string(buffer, 0, "a");
    encode_string(buffer, 0, "b");
    CHECK_BADCHANGESET(buffer, "Unexpected intern index");
}

TEST(ChangesetParser_BadInternString_RepeatedBody)
{
    util::AppendBuffer<char> buffer;
    encode_string(buffer, 0, "a");
    encode_string(buffer, 1, "a");
    CHECK_BADCHANGESET(buffer, "Unexpected intern string");
}

TEST(ChangesetParser_BadInternString_InvalidUse)
{
    util::AppendBuffer<char> buffer;
    encode_instruction(buffer, char(sync::Instruction::Type::CreateObject));
    encode_int(buffer, 0); // Index
    CHECK_BADCHANGESET(buffer, "Invalid interned string");
}

namespace {

// An Update of field f of object 0 of table T, up to where the value starts.
util::AppendBuffer<char> encode_update_header()
{
    util::AppendBuffer<char> buffer;
    encode_string(buffer, 0, "T");
    encode_string(buffer, 1, "f");
    encode_instruction(buffer, char(sync::Instruction::Type::Update));
    encode_int(buffer, 0);                                              // Table
    encode_int(buffer, int64_t(sync::Instruction::Payload::Type::Int)); // Primary key
    encode_int(buffer, 0);
    encode_int(buffer, 1); // Field
    encode_int(buffer, 0); // Path length
    return buffer;
}

} // unnamed namespace

TEST(ChangesetParser_BadTimestamp)
{
    auto encode = [](int64_t seconds, int64_t nanoseconds) {
        auto buffer = encode_update_header();
        encode_int(buffer, int64_t(sync::Instruction::Payload::Type::Timestamp));
        encode_int(buffer, seconds);
        encode_int(buffer, nanoseconds);
        encode_int(buffer, 0); // Is default
        return buffer;
    };
    for (auto [seconds, nanoseconds] : {std::pair{1, 999'999'999}, {-1, -999'999'999}, {0, 5}, {0, -5}}) {
        auto buffer = encode(seconds, nanoseconds);
        util::SimpleInputStream stream{buffer};
        Changeset parsed;
        CHECK_NOTHROW(parse_changeset(stream, parsed));
    }
    CHECK_BADCHANGESET(encode(1, 1'000'000'000), "timestamp out of range");
    CHECK_BADCHANGESET(encode(-1, -1'000'000'000), "timestamp out of range");
    CHECK_BADCHANGESET(encode(0, std::numeric_limits<int64_t>::min()), "timestamp out of range");
    CHECK_BADCHANGESET(encode(1, -1), "opposite signs");
    CHECK_BADCHANGESET(encode(-1, 1), "opposite signs");
}

// The length must not be believed before the bytes are there: this one is more
// than can be allocated.
TEST(ChangesetParser_BinaryLengthTooLong)
{
    auto buffer = encode_update_header();
    encode_int(buffer, int64_t(sync::Instruction::Payload::Type::Binary));
    encode_int(buffer, std::numeric_limits<int64_t>::max());
    buffer.append("abc", 3);
    CHECK_BADCHANGESET(buffer, "truncated input");
}

TEST(ChangesetParser_BadPathIndex)
{
    util::AppendBuffer<char> buffer;
    encode_string(buffer, 0, "T");
    encode_string(buffer, 1, "f");
    encode_instruction(buffer, char(sync::Instruction::Type::ArrayErase));
    encode_int(buffer, 0);
    encode_int(buffer, int64_t(sync::Instruction::Payload::Type::Int));
    encode_int(buffer, 0);
    encode_int(buffer, 1);
    encode_int(buffer, 1);                // Path length
    encode_int(buffer, int64_t(1) << 32); // Would be index 0 if truncated
    encode_int(buffer, 1);                // Prior size
    CHECK_BADCHANGESET(buffer, "path index out of range");
}

TEST(ChangesetParser_BadColumnType)
{
    using Type = sync::Instruction::Payload::Type;
    auto encode = [](Type type, bool nullable) {
        util::AppendBuffer<char> buffer;
        encode_string(buffer, 0, "T");
        encode_string(buffer, 1, "f");
        encode_instruction(buffer, char(sync::Instruction::Type::AddColumn));
        encode_int(buffer, 0);
        encode_int(buffer, 1);
        encode_int(buffer, int64_t(type));
        encode_int(buffer, nullable);
        encode_int(buffer, int64_t(sync::Instruction::CollectionType::Single));
        return buffer;
    };
    for (Type type : {Type::GlobalKey, Type::Erased, Type::Set, Type::List, Type::Dictionary, Type::ObjectValue})
        CHECK_BADCHANGESET(encode(type, true), "Invalid column type");
    CHECK_BADCHANGESET(encode(Type::Null, false), "not nullable");
}

// What the server records after removing an asymmetric table's instructions
// from a changeset: the strings only those instructions used must not be in
// the encoding, and the instructions that remain must decode unchanged.
TEST(ChangesetEncoding_WithoutUnreferencedStrings)
{
    Changeset changeset;
    CreateObject secret;
    secret.table = changeset.intern_string("Reading");
    secret.object = PrimaryKey{changeset.intern_string("secret-device-id")};
    changeset.push_back(secret);

    sync::instr::Update kept;
    kept.table = changeset.intern_string("Foo");
    kept.object = PrimaryKey{changeset.intern_string("visible-key")};
    kept.field = changeset.intern_string("bar");
    kept.value = Payload{changeset.append_string("visible value")};
    changeset.push_back(kept);

    changeset.erase_stable(changeset.begin());

    sync::ChangesetEncoder encoder;
    encoder.encode_single_without_unreferenced_strings(changeset);
    auto buffer = encoder.release();
    std::string bytes(buffer.data(), buffer.size());
    CHECK(bytes.find("secret-device-id") == std::string::npos);
    CHECK(bytes.find("Reading") == std::string::npos);

    // encode_changeset() keeps them, which is why the server does not use it
    // here.
    sync::ChangesetEncoder::Buffer plain;
    encode_changeset(changeset, plain);
    CHECK(std::string(plain.data(), plain.size()).find("secret-device-id") != std::string::npos);

    using tessera::util::SimpleInputStream;
    SimpleInputStream stream{buffer};
    Changeset parsed;
    parse_changeset(stream, parsed);
    CHECK_EQUAL(parsed.size(), 1);
    auto& instr = (*parsed.begin())->get_as<sync::instr::Update>();
    CHECK_EQUAL(parsed.get_string(instr.table), "Foo");
    CHECK_EQUAL(parsed.get_string(instr.field), "bar");
    CHECK_EQUAL(parsed.get_string(mpark::get<sync::InternString>(instr.object)), "visible-key");
    CHECK_EQUAL(parsed.get_string(instr.value.data.str), "visible value");
    CHECK_EQUAL(parsed.interned_strings().size(), 3);
}

} // namespace

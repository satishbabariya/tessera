/*************************************************************************
 *
 * Copyright 2026 The Tessera Authors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 **************************************************************************/

#include <tessera/c/internal.hpp>

#include <tessera/decimal128.hpp>
#include <tessera/error_codes.hpp>
#include <tessera/util/logger.hpp>
#include <tessera/version.hpp>

#include <cstdlib>
#include <cstring>

using namespace tessera;
using namespace tessera::c;

namespace {

/// The message is kept in a buffer that is always there, so that running out of memory can be reported too.
struct LastError {
    std::string message;
    const char* text = "";
};
thread_local LastError t_last_error;

tessera_errno_e set_last_error(tessera_errno_e error, std::string_view message) noexcept
{
    try {
        t_last_error.message = message;
        t_last_error.text = t_last_error.message.c_str();
    }
    catch (...) {
        t_last_error.text = "Out of memory while reporting an error";
    }
    return error;
}

class CallbackLogger : public util::Logger {
public:
    CallbackLogger(tessera_log_func_t callback, Userdata userdata)
        : m_callback(callback)
        , m_userdata(std::move(userdata))
    {
    }

private:
    const tessera_log_func_t m_callback;
    const Userdata m_userdata;

    void do_log(const util::LogCategory& category, Level level, const std::string& message) override
    {
        m_callback(m_userdata.get(), tessera_log_level_e(level), category.get_name().c_str(), message.c_str());
    }
};

static_assert(int(util::Logger::Level::all) == TESSERA_LOG_ALL);
static_assert(int(util::Logger::Level::info) == TESSERA_LOG_INFO);
static_assert(int(util::Logger::Level::off) == TESSERA_LOG_OFF);
static_assert(sizeof(tessera_value_t) == 24, "The layout of a value is part of the ABI");
static_assert(TESSERA_DECIMAL128_STRING_SIZE > 43); // -1.234567890123456789012345678901234E+6144

} // namespace

namespace tessera::c {

tessera_errno_e set_last_error() noexcept
{
    try {
        throw;
    }
    catch (const Exception& e) {
        return ::set_last_error(tessera_errno_e(e.code()), e.reason());
    }
    catch (const std::bad_alloc&) {
        return ::set_last_error(TESSERA_ERR_OUT_OF_MEMORY, "Out of memory");
    }
    catch (const std::exception& e) {
        return ::set_last_error(TESSERA_ERR_UNKNOWN, e.what());
    }
    catch (...) {
        return ::set_last_error(TESSERA_ERR_UNKNOWN, "Unknown error");
    }
}

void throw_null_argument(const char* name)
{
    throw InvalidArgument(util::format("'%1' must not be NULL", name));
}

char* copy_string(const std::string& string)
{
    auto copy = static_cast<char*>(std::malloc(string.size() + 1));
    if (!copy)
        throw std::bad_alloc();
    std::memcpy(copy, string.c_str(), string.size() + 1);
    return copy;
}

StringData from_c(tessera_string_t string)
{
    if (string.data)
        return StringData(string.data, string.size);
    if (string.size)
        throw_null_argument("data");
    return StringData("", 0); // and not null
}

tessera_string_t to_c(StringData string) noexcept
{
    return {string.data(), string.size()};
}

Mixed from_c(const tessera_value_t& value)
{
    switch (value.type) {
        case TESSERA_VALUE_NULL:
            return Mixed();
        case TESSERA_VALUE_INT:
            return value.as.integer;
        case TESSERA_VALUE_BOOL:
            return value.as.boolean;
        case TESSERA_VALUE_STRING:
            return from_c(value.as.string);
        case TESSERA_VALUE_BINARY: {
            auto& binary = value.as.binary;
            if (binary.data)
                return BinaryData(reinterpret_cast<const char*>(binary.data), binary.size);
            if (binary.size)
                throw_null_argument("data");
            return BinaryData("", 0);
        }
        case TESSERA_VALUE_TIMESTAMP: {
            auto [seconds, nanoseconds] = value.as.timestamp;
            constexpr int32_t limit = Timestamp::nanoseconds_per_second;
            if (nanoseconds <= -limit || nanoseconds >= limit || (seconds > 0 && nanoseconds < 0) ||
                (seconds < 0 && nanoseconds > 0)) {
                throw InvalidArgument("The nanoseconds of a timestamp must be less than a second, and must have the "
                                      "same sign as the seconds");
            }
            return Timestamp(seconds, nanoseconds);
        }
        case TESSERA_VALUE_FLOAT:
            return value.as.float_number;
        case TESSERA_VALUE_DOUBLE:
            return value.as.double_number;
        case TESSERA_VALUE_DECIMAL128: {
            Decimal128::Bid128 bid;
            std::memcpy(bid.w, value.as.decimal128.words, sizeof bid.w);
            return Decimal128(bid);
        }
        case TESSERA_VALUE_OBJECT_ID: {
            ObjectId::ObjectIdBytes bytes;
            std::memcpy(bytes.data(), value.as.object_id.bytes, bytes.size());
            return ObjectId(bytes);
        }
        case TESSERA_VALUE_UUID: {
            UUID::UUIDBytes bytes;
            std::memcpy(bytes.data(), value.as.uuid.bytes, bytes.size());
            return UUID(bytes);
        }
        case TESSERA_VALUE_LINK: {
            ObjLink link(TableKey(value.as.link.class_key), ObjKey(value.as.link.object_key));
            if (!link) // Would be taken for a null
                throw KeyNotFound("A link to nothing");
            return link;
        }
        case TESSERA_VALUE_LIST:
        case TESSERA_VALUE_DICTIONARY:
            throw InvalidArgument("A collection is not written as a value: use the functions named *_set_list, "
                                  "*_insert_list, *_set_dictionary and *_insert_dictionary");
    }
    throw InvalidArgument(util::format("Unknown type of value: %1", int(value.type)));
}

tessera_value_t to_c(const Mixed& mixed, TableKey target)
{
    tessera_value_t value{}; // All bytes are the same for the same value
    if (mixed.is_null())
        return value;
    if (mixed.is_type(type_List)) {
        value.type = TESSERA_VALUE_LIST;
        return value;
    }
    if (mixed.is_type(type_Dictionary)) {
        value.type = TESSERA_VALUE_DICTIONARY;
        return value;
    }
    switch (mixed.get_type()) {
        case DataType::Type::Int:
            value.type = TESSERA_VALUE_INT;
            value.as.integer = mixed.get_int();
            return value;
        case DataType::Type::Bool:
            value.type = TESSERA_VALUE_BOOL;
            value.as.boolean = mixed.get_bool();
            return value;
        case DataType::Type::String:
            value.type = TESSERA_VALUE_STRING;
            value.as.string = to_c(mixed.get_string());
            return value;
        case DataType::Type::Binary: {
            auto binary = mixed.get_binary();
            value.type = TESSERA_VALUE_BINARY;
            value.as.binary = {reinterpret_cast<const uint8_t*>(binary.data()), binary.size()};
            return value;
        }
        case DataType::Type::Timestamp: {
            auto timestamp = mixed.get_timestamp();
            value.type = TESSERA_VALUE_TIMESTAMP;
            value.as.timestamp.seconds = timestamp.get_seconds();
            value.as.timestamp.nanoseconds = timestamp.get_nanoseconds();
            return value;
        }
        case DataType::Type::Float:
            value.type = TESSERA_VALUE_FLOAT;
            value.as.float_number = mixed.get_float();
            return value;
        case DataType::Type::Double:
            value.type = TESSERA_VALUE_DOUBLE;
            value.as.double_number = mixed.get_double();
            return value;
        case DataType::Type::Decimal:
            value.type = TESSERA_VALUE_DECIMAL128;
            std::memcpy(value.as.decimal128.words, mixed.get<Decimal128>().raw()->w, sizeof value.as.decimal128);
            return value;
        case DataType::Type::ObjectId: {
            auto bytes = mixed.get<ObjectId>().to_bytes();
            value.type = TESSERA_VALUE_OBJECT_ID;
            std::memcpy(value.as.object_id.bytes, bytes.data(), bytes.size());
            return value;
        }
        case DataType::Type::UUID: {
            auto bytes = mixed.get<UUID>().to_bytes();
            value.type = TESSERA_VALUE_UUID;
            std::memcpy(value.as.uuid.bytes, bytes.data(), bytes.size());
            return value;
        }
        case DataType::Type::Link:
            TESSERA_ASSERT_RELEASE(target);
            value.type = TESSERA_VALUE_LINK;
            value.as.link.object_key = mixed.get<ObjKey>().value;
            value.as.link.class_key = target.value;
            return value;
        case DataType::Type::TypedLink: {
            auto link = mixed.get_link();
            if (link.is_unresolved()) // The object was deleted, or did not arrive yet
                return value;
            value.type = TESSERA_VALUE_LINK;
            value.as.link.object_key = link.get_obj_key().value;
            value.as.link.class_key = link.get_table_key().value;
            return value;
        }
        case DataType::Type::Mixed:
            break;
    }
    TESSERA_UNREACHABLE();
}

} // namespace tessera::c

TESSERA_C_API void tessera_release(void* handle)
{
    delete static_cast<HandleBase*>(handle);
}

TESSERA_C_API void tessera_free(void* memory)
{
    std::free(memory);
}

TESSERA_C_API const char* tessera_version(void)
{
    return TESSERA_VERSION_STRING;
}

TESSERA_C_API const char* tessera_last_error_message(void)
{
    return t_last_error.text;
}

TESSERA_C_API const char* tessera_error_name(tessera_errno_e error)
{
    // These are string literals, so they are zero-terminated
    return ErrorCodes::error_string(ErrorCodes::Error(error)).data();
}

TESSERA_C_API unsigned tessera_error_categories(tessera_errno_e error)
{
    if (error == TESSERA_ERR_NONE)
        return 0;
    return unsigned(ErrorCodes::error_categories(ErrorCodes::Error(error)).value());
}

TESSERA_C_API tessera_errno_e tessera_set_logger(tessera_log_level_e level, tessera_log_func_t callback,
                                                 void* userdata, tessera_free_userdata_func_t free_userdata)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        if (level < TESSERA_LOG_ALL || level > TESSERA_LOG_OFF)
            throw InvalidArgument(util::format("Unknown log level: %1", int(level)));
        std::shared_ptr<util::Logger> logger;
        if (callback)
            logger = std::make_shared<CallbackLogger>(callback, std::move(data));
        else
            logger = std::make_shared<util::StderrLogger>();
        util::LogCategory::database.set_default_level_threshold(util::Logger::Level(level));
        logger->set_level_threshold(util::Logger::Level(level));
        util::Logger::set_default_logger(std::move(logger));
    });
}

TESSERA_C_API tessera_errno_e tessera_decimal128_from_string(const char* string, tessera_decimal128_t* out_decimal)
{
    return guard([&] {
        auto& out = TESSERA_C_DEREF(out_decimal);
        StringData input(TESSERA_C_STRING(string));
        bool is_nan = input == "NaN"; // Which tessera_decimal128_to_string() writes, but core does not read
        if (!is_nan && !Decimal128::is_valid_str(input))
            throw InvalidArgument(util::format("Not a decimal number: '%1'", input));
        auto decimal = is_nan ? Decimal128::nan("0") : Decimal128(input);
        std::memcpy(out.words, decimal.raw()->w, sizeof out.words);
    });
}

TESSERA_C_API tessera_errno_e tessera_decimal128_to_string(tessera_decimal128_t decimal, char* buffer,
                                                           size_t buffer_size)
{
    return guard([&] {
        TESSERA_C_DEREF(buffer);
        Decimal128::Bid128 bid;
        std::memcpy(bid.w, decimal.words, sizeof bid.w);
        auto string = Decimal128(bid).to_string();
        if (string.size() >= buffer_size)
            throw InvalidArgument("The buffer is too small");
        std::memcpy(buffer, string.c_str(), string.size() + 1);
    });
}

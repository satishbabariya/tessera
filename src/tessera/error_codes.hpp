/*************************************************************************
 *
 * Copyright 2021 Realm Inc.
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

#pragma once

#include <cstdint>
#include <type_traits>
#include <string>
#include <vector>
#include <tessera/error_codes.h>

namespace tessera {

// ErrorExtraInfo subclasses:

struct ErrorCategory {
    enum Type {
        logic_error = TESSERA_ERR_CAT_LOGIC,
        runtime_error = TESSERA_ERR_CAT_RUNTIME,
        invalid_argument = TESSERA_ERR_CAT_INVALID_ARG,
        file_access = TESSERA_ERR_CAT_FILE_ACCESS,
        system_error = TESSERA_ERR_CAT_SYSTEM_ERROR,
        websocket_error = TESSERA_ERR_CAT_WEBSOCKET_ERROR,
        sync_error = TESSERA_ERR_CAT_SYNC_ERROR,
    };
    constexpr ErrorCategory() = default;
    constexpr bool test(Type cat)
    {
        return (m_value & cat) != 0;
    }
    constexpr ErrorCategory& set(Type cat)
    {
        m_value |= cat;
        return *this;
    }
    constexpr void reset(Type cat)
    {
        m_value &= ~cat;
    }
    constexpr bool operator==(const ErrorCategory& other) const
    {
        return m_value == other.m_value;
    }
    constexpr bool operator!=(const ErrorCategory& other) const
    {
        return m_value != other.m_value;
    }
    constexpr int value() const
    {
        return m_value;
    }

private:
    unsigned m_value = 0;
};

class ErrorCodes {
public:
    // Explicitly 32-bits wide so that non-symbolic values,
    // like uassert codes, are valid.
    enum Error : std::int32_t {
        OK = TESSERA_ERR_NONE,
        RuntimeError = TESSERA_ERR_RUNTIME,
        RangeError = TESSERA_ERR_RANGE_ERROR,
        BrokenInvariant = TESSERA_ERR_BROKEN_INVARIANT,
        OutOfMemory = TESSERA_ERR_OUT_OF_MEMORY,
        OutOfDiskSpace = TESSERA_ERR_OUT_OF_DISK_SPACE,
        AddressSpaceExhausted = TESSERA_ERR_ADDRESS_SPACE_EXHAUSTED,
        MaximumFileSizeExceeded = TESSERA_ERR_MAXIMUM_FILE_SIZE_EXCEEDED,
        IncompatibleSession = TESSERA_ERR_INCOMPATIBLE_SESSION,
        IncompatibleLockFile = TESSERA_ERR_INCOMPATIBLE_LOCK_FILE,
        UnsupportedFileFormatVersion = TESSERA_ERR_UNSUPPORTED_FILE_FORMAT_VERSION,
        MultipleSyncAgents = TESSERA_ERR_MULTIPLE_SYNC_AGENTS,
        ObjectAlreadyExists = TESSERA_ERR_OBJECT_ALREADY_EXISTS,
        BadChangeset = TESSERA_ERR_BAD_CHANGESET,
        FileOperationFailed = TESSERA_ERR_FILE_OPERATION_FAILED,
        PermissionDenied = TESSERA_ERR_FILE_PERMISSION_DENIED,
        FileNotFound = TESSERA_ERR_FILE_NOT_FOUND,
        FileAlreadyExists = TESSERA_ERR_FILE_ALREADY_EXISTS,
        InvalidDatabase = TESSERA_ERR_INVALID_DATABASE,
        DecryptionFailed = TESSERA_ERR_DECRYPTION_FAILED,
        IncompatibleHistories = TESSERA_ERR_INCOMPATIBLE_HISTORIES,
        FileFormatUpgradeRequired = TESSERA_ERR_FILE_FORMAT_UPGRADE_REQUIRED,
        BadVersion = TESSERA_ERR_BAD_VERSION,
        OperationAborted = TESSERA_ERR_OPERATION_ABORTED,

        AuthError = TESSERA_ERR_AUTH_ERROR,
        AutoClientResetFailed = TESSERA_ERR_AUTO_CLIENT_RESET_FAILED,
        BadServerPath = TESSERA_ERR_BAD_SERVER_PATH,
        ConnectionClosed = TESSERA_ERR_CONNECTION_CLOSED,
        SyncChangesNotRecovered = TESSERA_ERR_SYNC_CHANGES_NOT_RECOVERED,
        SyncClientResetRequired = TESSERA_ERR_SYNC_CLIENT_RESET_REQUIRED,
        SyncConnectFailed = TESSERA_ERR_SYNC_CONNECT_FAILED,
        SyncConnectTimeout = TESSERA_ERR_SYNC_CONNECT_TIMEOUT,
        SyncPermissionDenied = TESSERA_ERR_SYNC_PERMISSION_DENIED,
        SyncProtocolInvariantFailed = TESSERA_ERR_SYNC_PROTOCOL_INVARIANT_FAILED,
        SyncProtocolNegotiationFailed = TESSERA_ERR_SYNC_PROTOCOL_NEGOTIATION_FAILED,
        TlsHandshakeFailed = TESSERA_ERR_TLS_HANDSHAKE_FAILED,
        SyncLocalClockBeforeEpoch = TESSERA_ERR_SYNC_LOCAL_CLOCK_BEFORE_EPOCH,

        SystemError = TESSERA_ERR_SYSTEM_ERROR,

        LogicError = TESSERA_ERR_LOGIC,
        NotSupported = TESSERA_ERR_NOT_SUPPORTED,
        BrokenPromise = TESSERA_ERR_BROKEN_PROMISE,
        CrossTableLinkTarget = TESSERA_ERR_CROSS_TABLE_LINK_TARGET,
        KeyAlreadyUsed = TESSERA_ERR_KEY_ALREADY_USED,
        WrongTransactionState = TESSERA_ERR_WRONG_TRANSACTION_STATE,
        WrongThread = TESSERA_ERR_WRONG_THREAD,
        IllegalOperation = TESSERA_ERR_ILLEGAL_OPERATION,
        SerializationError = TESSERA_ERR_SERIALIZATION_ERROR,
        StaleAccessor = TESSERA_ERR_STALE_ACCESSOR,
        InvalidatedObject = TESSERA_ERR_INVALIDATED_OBJECT,
        ReadOnlyDB = TESSERA_ERR_READ_ONLY_DB,
        DeleteOnOpenDatabase = TESSERA_ERR_DELETE_OPENED_DATABASE,
        MismatchedConfig = TESSERA_ERR_MISMATCHED_CONFIG,
        ClosedDatabase = TESSERA_ERR_CLOSED_DATABASE,
        InvalidTableRef = TESSERA_ERR_INVALID_TABLE_REF,
        SchemaValidationFailed = TESSERA_ERR_SCHEMA_VALIDATION_FAILED,
        SchemaMismatch = TESSERA_ERR_SCHEMA_MISMATCH,
        InvalidSchemaVersion = TESSERA_ERR_INVALID_SCHEMA_VERSION,
        InvalidSchemaChange = TESSERA_ERR_INVALID_SCHEMA_CHANGE,
        MigrationFailed = TESSERA_ERR_MIGRATION_FAILED,
        InvalidQuery = TESSERA_ERR_INVALID_QUERY,

        BadServerUrl = TESSERA_ERR_BAD_SERVER_URL,
        MalformedJson = TESSERA_ERR_MALFORMED_JSON,
        InvalidArgument = TESSERA_ERR_INVALID_ARGUMENT,
        TypeMismatch = TESSERA_ERR_PROPERTY_TYPE_MISMATCH,
        PropertyNotNullable = TESSERA_ERR_PROPERTY_NOT_NULLABLE,
        ReadOnlyProperty = TESSERA_ERR_READ_ONLY_PROPERTY,
        MissingPropertyValue = TESSERA_ERR_MISSING_PROPERTY_VALUE,
        MissingPrimaryKey = TESSERA_ERR_MISSING_PRIMARY_KEY,
        UnexpectedPrimaryKey = TESSERA_ERR_UNEXPECTED_PRIMARY_KEY,
        ModifyPrimaryKey = TESSERA_ERR_MODIFY_PRIMARY_KEY,
        SyntaxError = TESSERA_ERR_INVALID_QUERY_STRING,
        InvalidProperty = TESSERA_ERR_INVALID_PROPERTY,
        InvalidName = TESSERA_ERR_INVALID_NAME,
        InvalidDictionaryKey = TESSERA_ERR_INVALID_DICTIONARY_KEY,
        InvalidDictionaryValue = TESSERA_ERR_INVALID_DICTIONARY_VALUE,
        InvalidSortDescriptor = TESSERA_ERR_INVALID_SORT_DESCRIPTOR,
        InvalidEncryptionKey = TESSERA_ERR_INVALID_ENCRYPTION_KEY,
        InvalidQueryArg = TESSERA_ERR_INVALID_QUERY_ARG,
        KeyNotFound = TESSERA_ERR_NO_SUCH_OBJECT,
        OutOfBounds = TESSERA_ERR_INDEX_OUT_OF_BOUNDS,
        LimitExceeded = TESSERA_ERR_LIMIT_EXCEEDED,
        ObjectTypeMismatch = TESSERA_ERR_OBJECT_TYPE_MISMATCH,
        NoSuchTable = TESSERA_ERR_NO_SUCH_TABLE,
        TableNameInUse = TESSERA_ERR_TABLE_NAME_IN_USE,
        IllegalCombination = TESSERA_ERR_ILLEGAL_COMBINATION,
        TopLevelObject = TESSERA_ERR_TOP_LEVEL_OBJECT,

        CallbackFailed = TESSERA_ERR_CALLBACK,
        UnknownError = TESSERA_ERR_UNKNOWN,
    };

    static ErrorCategory error_categories(Error code);
    static std::string_view error_string(Error code);
    static Error from_string(std::string_view str);
    static std::vector<Error> get_all_codes();
    static std::vector<std::string_view> get_all_names();
    static std::vector<std::pair<std::string_view, ErrorCodes::Error>> get_error_list();
};

std::ostream& operator<<(std::ostream& stream, ErrorCodes::Error code);

} // namespace tessera

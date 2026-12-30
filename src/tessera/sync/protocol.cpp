#include <tessera/sync/protocol.hpp>


namespace tessera::sync {

const char* get_protocol_error_message(int error_code) noexcept
{
    // FIXME: These human-readable messages are phrased from the perspective of the client, but they may occur on the
    // server side as well.

    switch (ProtocolError(error_code)) {
        case ProtocolError::connection_closed:
            return "Connection closed (no error)";
        case ProtocolError::other_error:
            return "Other connection level error";
        case ProtocolError::bad_syntax:
            return "Bad syntax in a message, or unknown message";
        case ProtocolError::limits_exceeded:
            return "Limits exceeded in a message";
        case ProtocolError::bad_session_ident:
            return "The server has forgotten about this session (Bad session identifier in input message). "
                   "Restart the client to resume synchronization";
        case ProtocolError::reuse_of_session_ident:
            return "An existing synchronization session exists with this session identifier (Overlapping reuse of "
                   "session identifier (BIND)).";
        case ProtocolError::bound_in_other_session:
            return "An existing synchronization session exists for this client-side file (Client file bound in other "
                   "session (IDENT))";
        case ProtocolError::bad_message_order:
            return "Bad input message order";

        case ProtocolError::other_session_error:
            return "Other session level error";
        case ProtocolError::token_expired:
            return "Access token expired";
        case ProtocolError::illegal_server_path:
            return "Illegal server path (BIND)";
        case ProtocolError::permission_denied:
            return "Permission denied (BIND)";
        case ProtocolError::bad_client_file_ident:
            return "The server has forgotten about this client-side file (Bad client file identifier (IDENT)). "
                   "Please wipe the file on the client to resume synchronization";
        case ProtocolError::bad_server_version:
            return "The client is ahead of the server (Bad server version (IDENT, UPLOAD)). Please wipe the file on "
                   "the client to resume synchronization";
        case ProtocolError::bad_client_version:
            return "The server claimed to have received changesets from this client that the client has not produced "
                   "yet (Bad client version (IDENT, UPLOAD)). Please wipe the file on the client to resume "
                   "synchronization";
        case ProtocolError::diverging_histories:
            return "The client and server disagree about the history (Diverging histories (IDENT)). Please wipe the "
                   "file on the client to resume synchronization";
        case ProtocolError::bad_changeset:
            return "The server sent a changeset that could not be integrated (Bad changeset (UPLOAD, ERROR)). This "
                   "is likely due to corruption of the client-side file. Please restore the file on the client by "
                   "wiping it and resuming synchronization";
        case ProtocolError::client_file_expired:
            return "Client file has expired due to log compaction. Please wipe the file on the client to resume "
                   "synchronization";
        case ProtocolError::bad_progress:
            return "Bad progress information (DOWNLOAD)";
    }
    return nullptr;
}

std::ostream& operator<<(std::ostream& os, ProtocolError error)
{
    if (auto str = get_protocol_error_message(static_cast<int>(error))) {
        return os << str;
    }
    return os << "Unknown protocol error " << static_cast<int>(error);
}

Status protocol_error_to_status(ProtocolError error_code, std::string_view msg)
{
    auto translated_error_code = [&] {
        switch (error_code) {
            case ProtocolError::connection_closed:
                return ErrorCodes::ConnectionClosed;
            case ProtocolError::other_error:
            case ProtocolError::other_session_error:
                return ErrorCodes::RuntimeError;
            case ProtocolError::bad_syntax:
            case ProtocolError::limits_exceeded:
            case ProtocolError::bad_session_ident:
            case ProtocolError::reuse_of_session_ident:
            case ProtocolError::bound_in_other_session:
            case ProtocolError::bad_message_order:
            case ProtocolError::bad_progress:
                return ErrorCodes::SyncProtocolInvariantFailed;
            case ProtocolError::token_expired:
                return ErrorCodes::AuthError;
            case ProtocolError::illegal_server_path:
                return ErrorCodes::BadServerPath;
            case ProtocolError::permission_denied:
                return ErrorCodes::SyncPermissionDenied;
            case ProtocolError::bad_client_file_ident:
            case ProtocolError::bad_server_version:
            case ProtocolError::bad_client_version:
            case ProtocolError::diverging_histories:
            case ProtocolError::client_file_expired:
                return ErrorCodes::SyncClientResetRequired;
            case ProtocolError::bad_changeset:
                return ErrorCodes::BadChangeset;
        }
        // The number comes from the peer, so it can be any. See
        // docs/findings/0b-client-terminates-on-errors.md.
        return ErrorCodes::UnknownError;
    }();

    if (translated_error_code == ErrorCodes::UnknownError) {
        return {ErrorCodes::UnknownError,
                util::format("Unknown sync protocol error code %1: %2", static_cast<int>(error_code), msg)};
    }
    return {translated_error_code, msg};
}

} // namespace tessera::sync

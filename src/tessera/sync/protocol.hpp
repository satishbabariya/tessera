#ifndef TESSERA_SYNC_PROTOCOL_HPP
#define TESSERA_SYNC_PROTOCOL_HPP

#include <cstdint>
#include <system_error>

#include <tessera/error_codes.h>
#include <tessera/mixed.hpp>
#include <tessera/replication.hpp>
#include <tessera/util/tagged_bool.hpp>


// NOTE: The protocol specification is in `/docs/protocol.md`


namespace tessera {
namespace sync {

// Protocol versions, specified in `/docs/protocol.md`:
//
//   2 No compatibility with version 1, which nobody used. BIND lost the user
//     token, which was always empty, and the subserver flag, which was always
//     off. The changesets of UPLOAD lost the origin file identifier, which was
//     always zero. ERROR is the only error message, the same in both
//     directions; JSON_ERROR is gone, and so are the error codes and
//     instructions that no Tessera server sent. The access token goes in the
//     Authorization header where possible. A peer refuses what it does not
//     understand, and anything left over at the end of a message.
//
//   1 Tessera's first protocol: version 14 of realm-sync without everything
//     that only flexible sync used. The numbering was restarted, because the
//     WebSocket subprotocol identifier changed, too.
//
constexpr int get_current_protocol_version() noexcept
{
    return 2;
}

constexpr std::string_view get_websocket_protocol_prefix() noexcept
{
    // Tessera: upstream used "com.mongodb.realm-sync#". This is a wire
    // identifier -- client and server must agree on it -- so changing it is a
    // deliberate protocol break, which a clean-break fork with no deployed
    // peers can make freely. A project that is not MongoDB's should not
    // advertise com.mongodb on the wire.
    return "io.tessera.sync#";
}

/// Supported protocol envelopes:
///
///                                                             Alternative (*)
///      Name     Envelope          URL scheme   Default port   default port
///     ------------------------------------------------------------------------
///      realm    WebSocket         realm:       7800           80
///      realms   WebSocket + SSL   realms:      7801           443
///      ws       WebSocket         ws:          80
///      wss      WebSocket + SSL   wss:         443
///
///       *) When Client::Config::enable_default_port_hack is true
///
enum class ProtocolEnvelope { realm, realms, ws, wss };

inline bool is_ssl(ProtocolEnvelope protocol) noexcept
{
    switch (protocol) {
        case ProtocolEnvelope::realm:
        case ProtocolEnvelope::ws:
            break;
        case ProtocolEnvelope::realms:
        case ProtocolEnvelope::wss:
            return true;
    }
    return false;
}

inline std::string_view to_string(ProtocolEnvelope protocol) noexcept
{
    switch (protocol) {
        case ProtocolEnvelope::realm:
            return "realm://";
        case ProtocolEnvelope::realms:
            return "realms://";
        case ProtocolEnvelope::ws:
            return "ws://";
        case ProtocolEnvelope::wss:
            return "wss://";
    }
    return "";
}


// These integer types are selected so that they accomodate the requirements of
// the protocol specification (`/docs/protocol.md`).
//
// clang-format off
using file_ident_type    = std::uint_fast64_t;
using version_type       = Replication::version_type;
using salt_type          = std::int_fast64_t;
using timestamp_type     = std::uint_fast64_t;
using session_ident_type = std::uint_fast64_t;
using request_ident_type = std::uint_fast64_t;
using milliseconds_type  = std::int_fast64_t;
// clang-format on

constexpr file_ident_type get_max_file_ident()
{
    return 0x0'7FFF'FFFF'FFFF'FFFF;
}


struct SaltedFileIdent {
    file_ident_type ident;
    /// History divergence and identity spoofing protection.
    salt_type salt;
};

struct SaltedVersion {
    version_type version;
    /// History divergence protection.
    salt_type salt;
};


/// \brief A client's reference to a position in the server-side history.
///
/// A download cursor refers to a position in the server-side history. If
/// `server_version` is zero, the position is at the beginning of the history,
/// otherwise the position is after the entry whose changeset produced that
/// version. In general, positions are to be understood as places between two
/// adjacent history entries.
///
/// `last_integrated_client_version` is the version produced on the client by
/// the last changeset that was sent to the server and integrated into the
/// server-side Realm state at the time indicated by the history position
/// specified by `server_version`, or zero if no changesets from the client were
/// integrated by the server at that point in time.
struct DownloadCursor {
    version_type server_version;
    version_type last_integrated_client_version;
};

/// Checks that `dc.last_integrated_client_version` is zero if
/// `dc.server_version` is zero.
bool is_consistent(DownloadCursor dc) noexcept;

/// Checks that `a.last_integrated_client_version` and
/// `b.last_integrated_client_version` are equal, if `a.server_version` and
/// `b.server_version` are equal. Otherwise checks that
/// `a.last_integrated_client_version` is less than, or equal to
/// `b.last_integrated_client_version`, if `a.server_version` is less than
/// `b.server_version`. Otherwise checks that `a.last_integrated_client_version`
/// is greater than, or equal to `b.last_integrated_client_version`.
bool are_mutually_consistent(DownloadCursor a, DownloadCursor b) noexcept;


/// \brief The server's reference to a position in the client-side history.
///
/// An upload cursor refers to a position in the client-side history. If
/// `client_version` is zero, the position is at the beginning of the history,
/// otherwise the position is after the entry whose changeset produced that
/// version. In general, positions are to be understood as places between two
/// adjacent history entries.
///
/// `last_integrated_server_version` is the version produced on the server by
/// the last changeset that was sent to the client and integrated into the
/// client-side Realm state at the time indicated by the history position
/// specified by `client_version`, or zero if no changesets from the server were
/// integrated by the client at that point in time.
struct UploadCursor {
    version_type client_version;
    version_type last_integrated_server_version;
};

/// Checks that `uc.last_integrated_server_version` is zero if
/// `uc.client_version` is zero.
bool is_consistent(UploadCursor uc) noexcept;

/// Checks that `a.last_integrated_server_version` and
/// `b.last_integrated_server_version` are equal, if `a.client_version` and
/// `b.client_version` are equal. Otherwise checks that
/// `a.last_integrated_server_version` is less than, or equal to
/// `b.last_integrated_server_version`, if `a.client_version` is less than
/// `b.client_version`. Otherwise checks that `a.last_integrated_server_version`
/// is greater than, or equal to `b.last_integrated_server_version`.
bool are_mutually_consistent(UploadCursor a, UploadCursor b) noexcept;


/// A client's record of the current point of progress of the synchronization
/// process. The client must store this persistently in the local Realm file.
struct SyncProgress {
    /// The last server version that the client has heard about.
    SaltedVersion latest_server_version = {0, 0};

    /// The last server version integrated, or about to be integrated by the
    /// client.
    DownloadCursor download = {0, 0};

    /// The last client version integrated by the server.
    UploadCursor upload = {0, 0};
};

/// A change that was not uploaded yet, and that a client reset could not keep.
struct UnrecoveredChangeInfo {
    /// Empty if the changes are unreadable, so that there is no telling what they were about.
    std::string object_name;
    OwnedMixed primary_key;
    /// Empty if the change is not about one property, but creates or erases the
    /// object, or if all changes to the object are lost.
    std::string property;
    std::string reason;
};

struct ResumptionDelayInfo {
    // This is the maximum delay between trying to resume a session/connection.
    std::chrono::milliseconds max_resumption_delay_interval = std::chrono::minutes{5};
    // The initial delay between trying to resume a session/connection.
    std::chrono::milliseconds resumption_delay_interval = std::chrono::seconds{1};
    // After each failure of the same type, the last delay will be multiplied by this value
    // until it is greater-than-or-equal to the max_resumption_delay_interval.
    int resumption_delay_backoff_multiplier = 2;
    // When calculating a new delay interval, a random value betwen zero and the result off
    // dividing the current delay value by the delay_jitter_divisor will be subtracted from the
    // delay interval. The default is to subtract up to 25% of the current delay interval.
    //
    // This is to reduce the likelyhood of a connection storm if the server goes down and
    // all clients attempt to reconnect at once.
    int delay_jitter_divisor = 4;
};

class IsFatalTag {};
using IsFatal = util::TaggedBool<class IsFatalTag>;

struct ProtocolErrorInfo {
    enum class Action {
        NoAction,
        ProtocolViolation,
        ApplicationBug,
        Warning,
        Transient,
        DeleteRealm,
        ClientReset,
        ClientResetNoRecovery,
        // The RefreshUser/LogOutUser actions are currently generated internally when the
        // sync websocket is closed with specific error codes.
        RefreshUser,
        LogOutUser,
    };

    ProtocolErrorInfo() = default;
    ProtocolErrorInfo(int error_code, const std::string& msg, IsFatal is_fatal)
        : raw_error_code(error_code)
        , message(msg)
        , is_fatal(is_fatal)
    {
    }
    int raw_error_code = 0;
    std::string message;
    IsFatal is_fatal = IsFatal{true};
    std::vector<UnrecoveredChangeInfo> unrecovered_changes;
    Action server_requests_action = Action::NoAction;
};


/// \brief Protocol errors discovered by the server, and reported to the client
/// by way of ERROR messages.
///
/// These errors will be reported to the client-side application via the error
/// handlers of the affected sessions.
///
/// The numbers that are missing were errors that no Tessera server sends. They are
/// listed in `/docs/protocol.md`, and must not be used for something else.
enum class ProtocolError {
    // clang-format off

    // Connection level errors, from 100 to 199
    connection_closed      = RLM_SYNC_ERR_CONNECTION_CONNECTION_CLOSED,      // Connection closed (no error)
    other_error            = RLM_SYNC_ERR_CONNECTION_OTHER_ERROR,            // Other connection level error
    bad_syntax             = RLM_SYNC_ERR_CONNECTION_BAD_SYNTAX,             // Bad syntax in a message, or unknown message
    limits_exceeded        = RLM_SYNC_ERR_CONNECTION_LIMITS_EXCEEDED,        // Limits exceeded in a message
    bad_session_ident      = RLM_SYNC_ERR_CONNECTION_BAD_SESSION_IDENT,      // Bad session identifier in a message
    reuse_of_session_ident = RLM_SYNC_ERR_CONNECTION_REUSE_OF_SESSION_IDENT, // Overlapping reuse of session identifier (BIND)
    bound_in_other_session = RLM_SYNC_ERR_CONNECTION_BOUND_IN_OTHER_SESSION, // Client file bound in other session (IDENT)
    bad_message_order      = RLM_SYNC_ERR_CONNECTION_BAD_MESSAGE_ORDER,      // Bad message order

    // Session level errors, from 200 to 299
    other_session_error    = RLM_SYNC_ERR_SESSION_OTHER_SESSION_ERROR,       // Other session level error
    token_expired          = RLM_SYNC_ERR_SESSION_TOKEN_EXPIRED,             // Access token expired (BIND, UPLOAD)
    illegal_server_path    = RLM_SYNC_ERR_SESSION_ILLEGAL_SERVER_PATH,       // Illegal server path (BIND)
    permission_denied      = RLM_SYNC_ERR_SESSION_PERMISSION_DENIED,         // Permission denied (BIND, UPLOAD)
    bad_client_file_ident  = RLM_SYNC_ERR_SESSION_BAD_CLIENT_FILE_IDENT,     // Bad client file identifier (IDENT)
    bad_server_version     = RLM_SYNC_ERR_SESSION_BAD_SERVER_VERSION,        // Bad server version (IDENT, UPLOAD)
    bad_client_version     = RLM_SYNC_ERR_SESSION_BAD_CLIENT_VERSION,        // Bad client version (IDENT, UPLOAD)
    diverging_histories    = RLM_SYNC_ERR_SESSION_DIVERGING_HISTORIES,       // Diverging histories (IDENT)
    bad_changeset          = RLM_SYNC_ERR_SESSION_BAD_CHANGESET,             // Bad changeset (UPLOAD, DOWNLOAD)
    client_file_expired    = RLM_SYNC_ERR_SESSION_CLIENT_FILE_EXPIRED,       // Client file has expired (IDENT, UPLOAD)
    bad_progress           = RLM_SYNC_ERR_SESSION_BAD_PROGRESS,              // Bad progress information (DOWNLOAD)

    // clang-format on
};

Status protocol_error_to_status(ProtocolError raw_error_code, std::string_view msg);

constexpr bool is_session_level_error(ProtocolError);

/// Returns null if the specified protocol error code is not defined by
/// ProtocolError.
const char* get_protocol_error_message(int error_code) noexcept;
std::ostream& operator<<(std::ostream&, ProtocolError protocol_error);

// Implementation

inline bool is_consistent(DownloadCursor dc) noexcept
{
    return (dc.server_version != 0 || dc.last_integrated_client_version == 0);
}

inline bool are_mutually_consistent(DownloadCursor a, DownloadCursor b) noexcept
{
    if (a.server_version < b.server_version)
        return (a.last_integrated_client_version <= b.last_integrated_client_version);
    if (a.server_version > b.server_version)
        return (a.last_integrated_client_version >= b.last_integrated_client_version);
    return (a.last_integrated_client_version == b.last_integrated_client_version);
}

inline bool is_consistent(UploadCursor uc) noexcept
{
    return (uc.client_version != 0 || uc.last_integrated_server_version == 0);
}

inline bool are_mutually_consistent(UploadCursor a, UploadCursor b) noexcept
{
    if (a.client_version < b.client_version)
        return (a.last_integrated_server_version <= b.last_integrated_server_version);
    if (a.client_version > b.client_version)
        return (a.last_integrated_server_version >= b.last_integrated_server_version);
    return (a.last_integrated_server_version == b.last_integrated_server_version);
}

constexpr bool is_session_level_error(ProtocolError error)
{
    return int(error) >= 200 && int(error) <= 299;
}

inline std::ostream& operator<<(std::ostream& o, ProtocolErrorInfo::Action action)
{
    switch (action) {
        case ProtocolErrorInfo::Action::NoAction:
            return o << "NoAction";
        case ProtocolErrorInfo::Action::ProtocolViolation:
            return o << "ProtocolViolation";
        case ProtocolErrorInfo::Action::ApplicationBug:
            return o << "ApplicationBug";
        case ProtocolErrorInfo::Action::Warning:
            return o << "Warning";
        case ProtocolErrorInfo::Action::Transient:
            return o << "Transient";
        case ProtocolErrorInfo::Action::DeleteRealm:
            return o << "DeleteRealm";
        case ProtocolErrorInfo::Action::ClientReset:
            return o << "ClientReset";
        case ProtocolErrorInfo::Action::ClientResetNoRecovery:
            return o << "ClientResetNoRecovery";
        case ProtocolErrorInfo::Action::RefreshUser:
            return o << "RefreshUser";
        case ProtocolErrorInfo::Action::LogOutUser:
            return o << "LogOutUser";
    }
    return o << "Invalid error action: " << int64_t(action);
}

} // namespace sync
} // namespace tessera

#endif // TESSERA_SYNC_PROTOCOL_HPP

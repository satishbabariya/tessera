/*************************************************************************
 *
 * Copyright 2023 Realm Inc.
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

#include "tessera/error_codes.h"

#include <ostream>

namespace tessera::sync::websocket {

enum class WebSocketError {
    websocket_ok = TESSERA_ERR_WEBSOCKET_OK,
    websocket_going_away = TESSERA_ERR_WEBSOCKET_GOING_AWAY,
    websocket_protocol_error = TESSERA_ERR_WEBSOCKET_PROTOCOL_ERROR,
    websocket_unsupported_data = TESSERA_ERR_WEBSOCKET_UNSUPPORTED_DATA,
    websocket_reserved = TESSERA_ERR_WEBSOCKET_RESERVED,
    websocket_no_status_received = TESSERA_ERR_WEBSOCKET_NO_STATUS_RECEIVED,
    websocket_abnormal_closure = TESSERA_ERR_WEBSOCKET_ABNORMAL_CLOSURE,
    websocket_invalid_payload_data = TESSERA_ERR_WEBSOCKET_INVALID_PAYLOAD_DATA,
    websocket_policy_violation = TESSERA_ERR_WEBSOCKET_POLICY_VIOLATION,
    websocket_message_too_big = TESSERA_ERR_WEBSOCKET_MESSAGE_TOO_BIG,
    websocket_invalid_extension = TESSERA_ERR_WEBSOCKET_INVALID_EXTENSION,
    websocket_internal_server_error = TESSERA_ERR_WEBSOCKET_INTERNAL_SERVER_ERROR,
    websocket_tls_handshake_failed = TESSERA_ERR_WEBSOCKET_TLS_HANDSHAKE_FAILED, // Used by default WebSocket

    // WebSocket Errors - reported by server
    websocket_unauthorized = TESSERA_ERR_WEBSOCKET_UNAUTHORIZED,
    websocket_forbidden = TESSERA_ERR_WEBSOCKET_FORBIDDEN,
    websocket_moved_permanently = TESSERA_ERR_WEBSOCKET_MOVED_PERMANENTLY,

    websocket_resolve_failed = TESSERA_ERR_WEBSOCKET_RESOLVE_FAILED,
    websocket_connection_failed = TESSERA_ERR_WEBSOCKET_CONNECTION_FAILED,
    websocket_read_error = TESSERA_ERR_WEBSOCKET_READ_ERROR,
    websocket_write_error = TESSERA_ERR_WEBSOCKET_WRITE_ERROR,
    websocket_retry_error = TESSERA_ERR_WEBSOCKET_RETRY_ERROR,
    websocket_fatal_error = TESSERA_ERR_WEBSOCKET_FATAL_ERROR,
};

std::ostream& operator<<(std::ostream& os, WebSocketError code);

} // namespace tessera::sync::websocket

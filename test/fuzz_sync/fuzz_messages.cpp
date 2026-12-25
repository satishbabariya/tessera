// Feeds bytes from the network to the code that turns them into messages, on
// both ends of a sync connection: HTTP requests and responses, WebSocket
// frames, and the messages of the sync protocol.
//
// The first byte of the input selects the parser. What the parsers make of the
// rest is thrown away; that they survive it is the point.

#include "fuzz_target.hpp"

#include <tessera/sync/network/http.hpp>
#include <tessera/sync/network/websocket.hpp>
#include <tessera/sync/noinst/protocol_codec.hpp>
#include <tessera/util/compression.hpp>
#include <tessera/util/misc_ext_errors.hpp>

#include <algorithm>
#include <numeric>
#include <random>
#include <string_view>

using namespace tessera;
using namespace tessera::sync;

namespace {

enum Parser : char { server_messages, client_messages, http_request, http_response, websocket_frames, num_parsers };

const std::shared_ptr<util::Logger>& null_logger()
{
    static const std::shared_ptr<util::Logger> logger = std::make_shared<util::NullLogger>();
    return logger;
}

// Inputs refused since the last time this was reset.
int num_refused = 0;

// Accepts whatever a protocol parser delivers. Reads all of it, so that a view
// of memory that was never received is noticed.
struct MessageSink {
    util::Logger& logger = *null_logger();

    template <class T>
    void read(const T& value)
    {
        if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, std::string_view>)
            sum = std::accumulate(value.begin(), value.end(), sum);
    }
    void read(BinaryData value)
    {
        sum = std::accumulate(value.data(), value.data() + value.size(), sum);
    }
    void read(const std::vector<_impl::ServerProtocol::UploadChangeset>& changesets)
    {
        for (auto& changeset : changesets)
            read(changeset.changeset);
    }
    void read(const _impl::ClientProtocol::DownloadMessage& message)
    {
        for (auto& changeset : message.changesets)
            read(changeset.data.get_first_chunk());
    }

#define SINK(name)                                                                                                   \
    template <class... Args>                                                                                         \
    void name(const Args&... args)                                                                                   \
    {                                                                                                                \
        (read(args), ...);                                                                                           \
    }
    SINK(receive_appservices_request_id)
    SINK(receive_bind_message)
    SINK(receive_download_message)
    SINK(receive_error_message)
    SINK(receive_ident_message)
    SINK(receive_mark_message)
    SINK(receive_ping)
    SINK(receive_pong)
    SINK(receive_server_log_message)
    SINK(receive_unbind_message)
    SINK(receive_unbound_message)
    SINK(receive_upload_message)
#undef SINK

    void handle_protocol_error(const Status&)
    {
        ++num_refused;
    }

    volatile int sum_out = 0;
    int sum = 0;
    ~MessageSink()
    {
        sum_out = sum;
    }
};

// A stream that delivers the input and then ends. Handlers are run by run(),
// never from within the read they belong to, which is what the real streams
// promise.
class InputStream {
public:
    using Handler = websocket::ReadCompletionHandler;

    explicit InputStream(std::string_view input)
        : m_input(input)
    {
    }

    void async_read(char* buffer, size_t size, Handler handler)
    {
        // The other end could have sent this much, so all of it has to fit.
        std::fill_n(buffer, size, '\0');
        size_t n = std::min(size, m_input.size());
        deliver(buffer, n, n == size ? std::error_code{} : util::MiscExtErrors::end_of_input, std::move(handler));
    }

    void async_read_until(char* buffer, size_t size, char delim, Handler handler)
    {
        std::fill_n(buffer, size, '\0');
        size_t at = m_input.substr(0, size).find(delim);
        if (at != std::string_view::npos)
            return deliver(buffer, at + 1, {}, std::move(handler));
        if (m_input.size() >= size)
            return deliver(buffer, size, util::MiscExtErrors::delim_not_found, std::move(handler));
        deliver(buffer, m_input.size(), util::MiscExtErrors::end_of_input, std::move(handler));
    }

    void async_write(const char*, size_t size, Handler handler)
    {
        m_pending.push_back([handler = std::move(handler), size]() mutable {
            handler({}, size);
        });
    }

    void run()
    {
        while (!m_pending.empty()) {
            auto next = std::move(m_pending.front());
            m_pending.erase(m_pending.begin());
            next();
        }
    }

private:
    std::string_view m_input;
    std::vector<util::UniqueFunction<void()>> m_pending;

    void deliver(char* buffer, size_t n, std::error_code ec, Handler handler)
    {
        std::copy_n(m_input.data(), n, buffer);
        m_input.remove_prefix(n);
        m_pending.push_back([handler = std::move(handler), ec, n]() mutable {
            handler(ec, n);
        });
    }
};

struct WebSocketEnd final : websocket::Config {
    InputStream stream;
    std::mt19937_64 random;
    MessageSink sink;

    explicit WebSocketEnd(std::string_view input)
        : stream(input)
    {
    }

    const std::shared_ptr<util::Logger>& websocket_get_logger() noexcept override
    {
        return null_logger();
    }
    std::mt19937_64& websocket_get_random() noexcept override
    {
        return random;
    }
    void async_write(const char* data, size_t size, websocket::WriteCompletionHandler handler) override
    {
        stream.async_write(data, size, std::move(handler));
    }
    void async_read(char* buffer, size_t size, websocket::ReadCompletionHandler handler) override
    {
        stream.async_read(buffer, size, std::move(handler));
    }
    void async_read_until(char* buffer, size_t size, char delim, websocket::ReadCompletionHandler handler) override
    {
        stream.async_read_until(buffer, size, delim, std::move(handler));
    }
    void websocket_handshake_completion_handler(const HTTPHeaders&) override {}
    void websocket_read_error_handler(std::error_code) override {}
    void websocket_write_error_handler(std::error_code) override {}
    void websocket_handshake_error_handler(std::error_code, const HTTPHeaders*, std::string_view) override {}
    void websocket_protocol_error_handler(std::error_code) override
    {
        ++num_refused;
    }
    bool websocket_text_message_received(const char* data, size_t size) override
    {
        return receive(data, size);
    }
    bool websocket_binary_message_received(const char* data, size_t size) override
    {
        return receive(data, size);
    }
    bool websocket_close_message_received(websocket::WebSocketError, std::string_view message) override
    {
        return receive(message.data(), message.size());
    }
    bool websocket_ping_message_received(const char* data, size_t size) override
    {
        return receive(data, size);
    }
    bool websocket_pong_message_received(const char* data, size_t size) override
    {
        return receive(data, size);
    }
    bool receive(const char* data, size_t size)
    {
        sink.read(BinaryData{data, size});
        return true;
    }
};

// A client frame, masked with a fixed key.
std::string frame(websocket::Opcode opcode, bool fin, std::string_view payload)
{
    std::string out;
    out += char((fin ? 0x80 : 0) | int(opcode));
    if (payload.size() <= 125) {
        out += char(0x80 | payload.size());
    }
    else if (payload.size() <= 0xffff) {
        out += char(0x80 | 126);
        out += char(payload.size() >> 8);
        out += char(payload.size() & 0xff);
    }
    else {
        out += char(0x80 | 127);
        for (int shift = 56; shift >= 0; shift -= 8)
            out += char((uint64_t(payload.size()) >> shift) & 0xff);
    }
    constexpr std::string_view key = "key!";
    out += key;
    for (size_t i = 0; i < payload.size(); ++i)
        out += char(payload[i] ^ key[i % 4]);
    return out;
}

} // namespace

std::vector<std::string> fuzz_seeds()
{
    std::vector<std::string> seeds;
    auto add = [&](Parser parser, std::string input) {
        seeds.push_back(char(parser) + std::move(input));
    };
    auto add_message = [&](Parser parser, auto&& make) {
        util::ResettableExpandableBufferOutputStream out;
        make(out);
        add(parser, {out.data(), out.size()});
    };

    _impl::ClientProtocol client;
    std::string changeset(3000, 'c');
    add_message(server_messages, [&](auto& out) {
        client.make_pbs_bind_message(get_current_protocol_version(), out, 1, "/path", "token", true, false);
    });
    add_message(server_messages, [&](auto& out) {
        client.make_pbs_ident_message(out, 1, {2, 3}, SyncProgress{});
    });
    add_message(server_messages, [&](auto& out) {
        auto builder = client.make_upload_message_builder();
        builder.add_changeset(2, 1, 1000, 0, BinaryData{"abc", 3});
        builder.make_upload_message(get_current_protocol_version(), out, 1, 2, 1, 0);
    });
    add_message(server_messages, [&](auto& out) { // Large enough to be sent compressed
        auto builder = client.make_upload_message_builder();
        builder.add_changeset(2, 1, 1000, 0, BinaryData{changeset});
        builder.add_changeset(3, 1, 1000, 0, BinaryData{changeset});
        builder.make_upload_message(get_current_protocol_version(), out, 1, 3, 1, 0);
    });
    add_message(server_messages, [&](auto& out) {
        client.make_unbind_message(out, 1);
    });
    add_message(server_messages, [&](auto& out) {
        client.make_mark_message(out, 1, 7);
    });
    add_message(server_messages, [&](auto& out) {
        client.make_ping(out, 1000, 10);
    });
    add_message(server_messages, [&](auto& out) {
        client.make_json_error_message(out, 1, 100, "{}");
    });

    _impl::ServerProtocol server;
    add_message(client_messages, [&](auto& out) {
        server.make_ident_message(get_current_protocol_version(), out, 1, 2, 3);
    });
    add_message(client_messages, [&](auto& out) {
        server.make_unbound_message(out, 1);
    });
    add_message(client_messages, [&](auto& out) {
        server.make_mark_message(out, 1, 7);
    });
    add_message(client_messages, [&](auto& out) {
        server.make_pong(out, 1000);
    });
    add_message(client_messages, [&](auto& out) {
        server.make_error_message(get_current_protocol_version(), out, ProtocolError::bad_syntax, "bad", 3, false, 1);
    });
    add_message(client_messages, [&](auto& out) {
        server.make_log_message(out, util::Logger::Level::info, "text", 1, "id");
    });
    std::string body =
        "2 1 1000 3 " + std::to_string(changeset.size()) + " " + std::to_string(changeset.size()) + " " + changeset;
    std::vector<char> compressed;
    util::compression::CompressMemoryArena arena;
    util::compression::allocate_and_compress(arena, body, compressed);
    for (bool compress : {false, true}) {
        add_message(client_messages, [&](auto& out) {
            server.make_download_message(get_current_protocol_version(), out, 1, 2, 1, 2, 3, 1, 1, 0, 1,
                                         compress ? compressed.data() : body.data(), body.size(), compressed.size(),
                                         compress, *null_logger());
        });
    }
    std::string json = R"({"tryAgain":false,"message":"m","logURL":"u","shouldClientReset":false,)"
                       R"("isRecoveryModeDisabled":false,"action":"Warning","backoffIntervalSec":1,)"
                       R"("backoffMaxDelaySec":2,"backoffMultiplier":3,"rejectedClientVersion":4,)"
                       R"("compensatingWriteServerVersion":5,)"
                       R"("rejectedUpdates":[{"reason":"r","table":"t","pk":"AQI="}]})";
    add(client_messages, "json_error 231 " + std::to_string(json.size()) + " 1\n" + json);

    add(http_request, "GET /path HTTP/1.1\r\nHost: h\r\nUpgrade: websocket\r\n\r\n");
    add(http_request, "POST /path HTTP/1.1\r\nHost: h\r\nContent-Length: 4\r\n\r\nbody");
    add(http_request, "POST /path HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nbody\r\n0\r\n\r\n");
    add(http_response, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n\r\n");
    add(http_response, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody");
    add(http_response, "HTTP/1.1 404 Not Found\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nbody\r\n0\r\n\r\n");

    using websocket::Opcode;
    add(websocket_frames, frame(Opcode::binary, true, "hello") + frame(Opcode::ping, true, "1 2\n") +
                              frame(Opcode::pong, true, "") + frame(Opcode::close, true, "\x03\xe8 bye"));
    add(websocket_frames, frame(Opcode::text, false, "he") + frame(Opcode::ping, true, "") +
                              frame(Opcode::continuation, false, "ll") + frame(Opcode::continuation, true, "o"));
    add(websocket_frames, frame(Opcode::binary, true, std::string(300, 'x')));
    add(websocket_frames, frame(Opcode::binary, true, std::string(70000, 'x')));

    // The seeds are honest, so refusing one means this file is wrong.
    for (const std::string& seed : seeds) {
        num_refused = 0;
        LLVMFuzzerTestOneInput(reinterpret_cast<const uint8_t*>(seed.data()), seed.size());
        FUZZ_REQUIRE(num_refused == 0);
    }
    return seeds;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size == 0)
        return 0;
    std::string_view input(reinterpret_cast<const char*>(data) + 1, size - 1);
    switch (Parser(data[0] % num_parsers)) {
        case server_messages: {
            MessageSink sink;
            _impl::ServerProtocol protocol;
            protocol.parse_message_received(sink, input);
            break;
        }
        case client_messages: {
            MessageSink sink;
            _impl::ClientProtocol protocol;
            protocol.parse_message_received(sink, input);
            break;
        }
        case http_request: {
            InputStream stream(input);
            HTTPServer<InputStream> server(stream, null_logger());
            server.async_receive_request([](HTTPRequest, std::error_code ec) {
                num_refused += bool(ec);
            });
            stream.run();
            break;
        }
        case http_response: {
            InputStream stream(input);
            HTTPClient<InputStream> client(stream, null_logger());
            client.async_request({}, [](HTTPResponse, std::error_code ec) {
                num_refused += bool(ec);
            });
            stream.run();
            break;
        }
        case websocket_frames: {
            WebSocketEnd end(input);
            websocket::Socket socket(end);
            socket.initiate_server_websocket_after_handshake();
            end.stream.run();
            break;
        }
        case num_parsers:
            break;
    }
    return 0;
}

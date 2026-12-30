#include "test.hpp"

#include <tessera/sync/network/http.hpp>
#include <tessera/sync/network/network.hpp>

#include <sstream>
#include <thread>

using namespace tessera;
using namespace tessera::sync;

namespace {

struct BufferedSocket : network::Socket {
    BufferedSocket(network::Service& service)
        : network::Socket(service)
    {
    }

    BufferedSocket(network::Service& service, const network::StreamProtocol& protocol,
                   native_handle_type native_handle)
        : network::Socket(service, protocol, native_handle)
    {
    }


    template <class H>
    void async_read_until(char* buffer, std::size_t size, char delim, H handler)
    {
        network::Socket::async_read_until(buffer, size, delim, m_read_buffer, std::move(handler));
    }

    template <class H>
    void async_read(char* buffer, std::size_t size, H handler)
    {
        network::Socket::async_read(buffer, size, m_read_buffer, std::move(handler));
    }

private:
    network::ReadAheadBuffer m_read_buffer;
};

} // anonymous namespace

TEST(HTTP_ParseAuthorization)
{
    {
        auto auth = parse_authorization("");
        CHECK(auth.scheme == "");
        CHECK_EQUAL(auth.values.size(), 0);
    }

    {
        auto auth = parse_authorization("      ");
        CHECK(auth.scheme == "");
        CHECK_EQUAL(auth.values.size(), 0);
    }

    {
        auto auth = parse_authorization("Super-Scheme    ");
        CHECK(auth.scheme == "Super-Scheme");
        CHECK_EQUAL(auth.values.size(), 0);
    }

    {
        auto auth = parse_authorization("Super-Scheme key");
        CHECK(auth.scheme == "Super-Scheme");
        CHECK_EQUAL(auth.values.size(), 0);
    }

    {
        auto auth = parse_authorization("Super-Scheme key   ");
        CHECK(auth.scheme == "Super-Scheme");
        CHECK_EQUAL(auth.values.size(), 0);
    }

    {
        auto auth = parse_authorization("Super-Scheme key=");
        CHECK(auth.scheme == "Super-Scheme");
        CHECK_EQUAL(auth.values.size(), 1);
        CHECK(auth.values.count("key") > 0);
        CHECK(auth.values["key"] == "");
    }

    {
        auto auth = parse_authorization("Super-Scheme key=   ");
        CHECK(auth.scheme == "Super-Scheme");
        CHECK_EQUAL(auth.values.size(), 1);
        CHECK(auth.values.count("key"));
        CHECK(auth.values["key"] == "");
    }

    {
        auto auth = parse_authorization("Super-Scheme key=val");
        CHECK(auth.scheme == "Super-Scheme");
        CHECK_EQUAL(auth.values.size(), 1);
        CHECK(auth.values.count("key"));
        CHECK(auth.values["key"] == "val");
    }

    {
        auto auth = parse_authorization("Super-Scheme key=val   ");
        CHECK(auth.scheme == "Super-Scheme");
        CHECK_EQUAL(auth.values.size(), 1);
        CHECK(auth.values.count("key"));
        CHECK(auth.values["key"] == "val");
    }

    {
        auto auth = parse_authorization("Super-Scheme key1=val1 omitted empty= key2=val2");
        CHECK(auth.scheme == "Super-Scheme");
        CHECK_EQUAL(auth.values.size(), 3);
        CHECK(auth.values["key1"] == "val1");
        CHECK(auth.values["key2"] == "val2");
        CHECK(!auth.values.count("omitted"));
        CHECK(auth.values.count("empty"));
        CHECK(auth.values["empty"] == "");
    }
}

TEST(HTTP_RequestResponse)
{
    network::Service server;
    network::Acceptor acceptor{server};
    network::Endpoint ep;
    acceptor.open(ep.protocol());
    acceptor.bind(ep);
    ep = acceptor.local_endpoint();
    acceptor.listen();

    util::Optional<HTTPRequest> received_request;
    util::Optional<HTTPResponse> received_response;

    std::thread server_thread{[&] {
        BufferedSocket c(server);
        HTTPServer<BufferedSocket> http(c, test_context.logger);
        acceptor.async_accept(c, [&](std::error_code ec) {
            CHECK(!ec);
            http.async_receive_request([&](HTTPRequest req, std::error_code ec) {
                CHECK(!ec);
                received_request = std::move(req);
                HTTPResponse res;
                res.status = HTTPStatus::Ok;
                res.headers["X-database-Foo "] = "Bar";
                res.headers["Content-Type"] = "\tapplication/json";
                res.headers["Content-Length"] = "2";
                res.body = std::string("{}");
                http.async_send_response(res, [&](std::error_code ec) {
                    CHECK(!ec);
                    server.stop();
                });
            });
        });
        server.run();
    }};

    {
        network::Service client;
        BufferedSocket c(client);
        HTTPClient<BufferedSocket> http(c, test_context.logger);
        c.async_connect(ep, [&](std::error_code ec) {
            CHECK(!ec);
            HTTPRequest req;
            req.path = "/hello/world/?http=1";
            req.method = HTTPMethod::Get;
            req.headers[" X-database-Foo"] = "Bar";
            req.headers["Content-Type"] = "application/json";
            http.async_request(req, [&](HTTPResponse res, std::error_code ec) {
                CHECK(!ec);
                received_response = std::move(res);
            });
        });
        client.run();
    }
    server_thread.join();

    CHECK(received_request);
    CHECK(received_response);

    CHECK(received_request->method == HTTPMethod::Get);
    CHECK(!received_request->body);
    CHECK_EQUAL(received_request->path, "/hello/world/?http=1");
    CHECK_EQUAL(received_request->headers["X-database-Foo"], "Bar");
    CHECK_EQUAL(received_request->headers["Content-Type"], "application/json");

    CHECK(received_response->status == HTTPStatus::Ok);
    CHECK_EQUAL(*received_response->body, "{}");
    CHECK_EQUAL(received_response->headers["Content-Length"], "2");
    CHECK_EQUAL(received_response->headers["X-database-Foo"], "Bar");
    CHECK_EQUAL(received_response->headers["Content-Type"], "application/json");
}

TEST(HTTPHeaders_CaseInsensitive)
{
    HTTPHeaders headers;
    headers["a"] = "foo";
    headers["A"] = "bar";
    CHECK_EQUAL(headers.size(), 1);
    CHECK_EQUAL(headers["a"], "bar");
    headers["bA"] = "bbb";
    headers["Ba"] = "BBB";
    CHECK_EQUAL(headers.size(), 2);
    CHECK_EQUAL(headers["ba"], "BBB");
    CHECK_EQUAL(headers["BA"], "BBB");
    CHECK_EQUAL(headers["bA"], "BBB");
}

TEST(HTTPParser_RequestLine)
{
    HTTPMethod m;
    StringData uri;

    StringData input[] = {
        "GET / HTTP/1.1",
        "GET HTTP/1.1",
        "POST /",
        "GET  /  HTTP/1.1",
        "GET /  HTTP/1.1",
        "GET  / HTTP/1.1",
        "FOO / HTTP/1.1",
        "get / http/1.1",
        "GET path_without_leading_slash HTTP/1.1",
        "GET path?with=query HTTP/1.1",
        "GET",
    };
    constexpr size_t num_inputs = sizeof(input) / sizeof(input[0]);
    struct expect_t {
        bool success;
        HTTPMethod method;
        StringData uri;
        expect_t(bool s)
            : success(s)
        {
        }
        expect_t(bool s, HTTPMethod m, StringData u)
            : success(s)
            , method(m)
            , uri(u)
        {
        }
    };
    expect_t expectations[num_inputs] = {
        {true, HTTPMethod::Get, "/"},
        {false},
        {false},
        {false},
        {false},
        {false},
        {false},
        {false},
        {true, HTTPMethod::Get, "path_without_leading_slash"},
        {true, HTTPMethod::Get, "path?with=query"},
        {false},
    };

    for (size_t i = 0; i < num_inputs; ++i) {
        bool result = HTTPParserBase::parse_first_line_of_request(input[i], m, uri);
        CHECK_EQUAL(result, expectations[i].success);
        if (expectations[i].success) {
            CHECK_EQUAL(m, expectations[i].method);
            CHECK_EQUAL(uri, expectations[i].uri);
        }
    }
}

TEST(HTTPParser_ResponseLine)
{
    auto& logger = *test_context.logger;
    HTTPStatus s;
    struct expect_t {
        bool success;
        HTTPStatus status;
        StringData reason;
        expect_t(bool s)
            : success(s)
        {
        }
        expect_t(bool s, HTTPStatus status, StringData reason)
            : success(s)
            , status(status)
            , reason(reason)
        {
        }
    };

    StringData input[] = {"HTTP/1.1 200 OK", "HTTP 200 OK",  "HTTP/1.1 500 Detailed Reason",
                          "HTTP/1.1",        "HTTP/1.1 200", "HTTP/1.1 non-integer OK"};
    constexpr size_t num_inputs = sizeof(input) / sizeof(input[0]);
    expect_t expectations[num_inputs] = {
        {true, HTTPStatus::Ok, "OK"},
        {false},
        {true, HTTPStatus::InternalServerError, "Detailed Reason"},
        {false},
        {true, HTTPStatus::Ok, ""}, // Status without Reason-Phrase is not
                                    // allowed according to HTTP/1.1, but some
                                    // proxies do it anyway.
        {false},
    };

    for (size_t i = 0; i < num_inputs; ++i) {
        StringData reason = "";
        bool result = HTTPParserBase::parse_first_line_of_response(input[i], s, reason, logger);
        CHECK_EQUAL(result, expectations[i].success);
        if (expectations[i].success) {
            CHECK_EQUAL(s, expectations[i].status);
            CHECK_EQUAL(reason, expectations[i].reason);
        }
    }
}

struct FakeHTTPParser : HTTPParserBase {
    StringData key;
    StringData value;
    StringData body;
    std::error_code error;

    FakeHTTPParser(const std::shared_ptr<util::Logger>& logger_ptr)
        : HTTPParserBase{logger_ptr}
    {
    }

    std::error_code on_first_line(StringData) override
    {
        return std::error_code{};
    }
    void on_header(StringData k, StringData v) override
    {
        key = k;
        value = v;
    }
    void on_body(StringData b) override
    {
        body = b;
    }
    void on_complete(std::error_code ec) override
    {
        error = ec;
    }
};

TEST(HTTPParser_ParseHeaderLine)
{
    FakeHTTPParser p{test_context.logger};

    struct expect {
        bool success;
        StringData key;
        StringData value;

        expect(bool s)
            : success(s)
        {
        }
        expect(StringData k, StringData v)
            : success(true)
            , key(k)
            , value(v)
        {
        }
    };

    StringData input[] = {
        "My-Header: Value", ":", "", "Header: Value", "Header:", ": Just a value",
    };

    constexpr size_t num_inputs = sizeof(input) / sizeof(input[0]);
    expect expectations[num_inputs] = {
        {"My-Header", "Value"}, {false}, {false}, {"Header", "Value"}, {"Header", ""}, {false},
    };

    for (size_t i = 0; i < num_inputs; ++i) {
        std::copy(input[i].data(), input[i].data() + input[i].size(), p.m_read_buffer.get());
        bool r = p.parse_header_line(input[i].size());
        CHECK_EQUAL(r, expectations[i].success);
        if (expectations[i].success) {
            CHECK_EQUAL(p.key, expectations[i].key);
            CHECK_EQUAL(p.value, expectations[i].value);
        }
    }
}

template <typename Socket>
struct ChunkedEncodingHTTPParser : public HTTPParser<Socket> {
    StringData key;
    StringData value;
    std::string body;
    std::error_code error;

    ChunkedEncodingHTTPParser(Socket& socket, const std::shared_ptr<util::Logger>& logger_ptr)
        : HTTPParser<Socket>{socket, logger_ptr}
    {
        this->m_has_chunked_encoding = true;
        this->m_chunked_encoding_ss.emplace(std::stringstream());
    }

    std::error_code on_first_line(StringData) override
    {
        return std::error_code{};
    }
    void on_header(StringData k, StringData v) override
    {
        key = k;
        value = v;
    }
    void on_body(StringData b) override
    {
        body = b;
    }
    void on_complete(std::error_code ec) override
    {
        error = ec;
    }

    void modify_buffer(const std::string& str)
    {
        // +1 to append null termination
        this->m_read_buffer.reset(static_cast<char*>(std::calloc(str.size() + 1, sizeof(char))));
        for (size_t i = 0; i < str.size() + 1; i++) {
            this->m_read_buffer.get()[i] = str[i];
        }
    }
};

struct MockedSocket : network::Socket {
    MockedSocket(network::Service& service)
        : network::Socket(service)
    {
    }

    MockedSocket(network::Service& service, const network::StreamProtocol& protocol, native_handle_type native_handle)
        : network::Socket(service, protocol, native_handle)
    {
    }

    void shift_left(char* str, size_t x)
    {
        if (str == nullptr || x == 0) {
            return;
        }

        size_t length = strlen(str);
        if (x >= length) {
            str[0] = '\0';
        }
        else {
            memmove(str, str + x, length - x + 1);
        }
    }

    int index_of_char(const char* str, char target)
    {
        if (str == nullptr) {
            return -1;
        }

        for (int i = 0; str[i] != '\0'; ++i) {
            if (str[i] == target) {
                return i;
            }
        }

        return -1;
    }

    template <class H>
    void async_read_until(char* buffer, std::size_t, char delim, H handler)
    {
        if (m_run_count > 0) {
            shift_left(buffer, m_prev_index);
        }
        size_t index_of = index_of_char(buffer, delim) + 1;
        m_prev_index = index_of;
        m_run_count++;
        handler(std::error_code(), index_of);
    }

    template <class H>
    void async_read(char* buffer, std::size_t length, H handler)
    {
        if (m_run_count > 0) {
            shift_left(buffer, m_prev_index);
        }
        m_prev_index = length;
        handler(std::error_code(), length);
    }

private:
    size_t m_run_count = 0;
    size_t m_prev_index = 0;
};

TEST(HTTPParser_ChunkedEncoding)
{
    network::Service server;

    auto parser_with_body = [this, &server](const std::string& input) {
        MockedSocket socket(server);
        auto parser = ChunkedEncodingHTTPParser<MockedSocket>(socket, test_context.logger);
        parser.modify_buffer(input);
        parser.read_body();
        return parser.body;
    };

    // Single line
    CHECK(parser_with_body("1e\r\nI am posting this information.\r\n0\r\n\r\n\0") ==
          "I am posting this information.");
    // Multiline
    CHECK(parser_with_body("1E\r\nI am posting this information.\r\n15\r\nThis is another line.\r\n0\r\n\r\n\0") ==
          "I am posting this information.This is another line.");
    // Multiline with CRLR
    CHECK(parser_with_body("7\r\nMongoDB\r\n8\r\n Realm i\r\nB\r\nn \r\nchunks.\r\n0\r\n\r\n\0") ==
          "MongoDB Realm in \r\nchunks.");
    // Empty
    CHECK(parser_with_body("0\r\n\r\n0\r\n\r\n\0") == "");
}

// Bytes a peer could send, over a real socket: the mocked one above ignores the
// size it is given, so it cannot notice a read past the end of the buffer.
TEST(HTTPParser_HostileChunkedEncoding)
{
    auto receive = [&](const std::string& body) {
        network::Service service;
        network::Acceptor acceptor{service};
        network::Endpoint ep;
        acceptor.open(ep.protocol());
        acceptor.bind(ep);
        ep = acceptor.local_endpoint();
        acceptor.listen();

        std::thread client_thread{[&] {
            network::Service client_service;
            network::Socket socket{client_service};
            std::error_code ec;
            socket.connect(ep, ec);
            std::string msg = "GET / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n" + body;
            // The server may hang up before it has read everything.
            socket.write(msg.data(), msg.size(), ec);
        }};

        BufferedSocket socket(service);
        HTTPServer<BufferedSocket> http(socket, test_context.logger);
        std::pair<std::error_code, util::Optional<std::string>> result;
        acceptor.async_accept(socket, [&](std::error_code ec) {
            CHECK_NOT(ec);
            http.async_receive_request([&](HTTPRequest req, std::error_code ec) {
                result = {ec, req.body};
                service.stop();
            });
        });
        service.run();
        socket.close();
        client_thread.join();
        return result;
    };

    auto ok = receive("5\r\nhello\r\n0\r\n");
    CHECK_NOT(ok.first);
    CHECK_EQUAL(ok.second.value_or(""), "hello");

    // The largest chunk that fits, and one byte more.
    std::string fits(8190, 'a');
    ok = receive("1FFE\r\n" + fits + "\r\n0\r\n");
    CHECK_NOT(ok.first);
    CHECK(ok.second == fits);
    CHECK_EQUAL(receive("1FFF\r\n" + fits + "a\r\n0\r\n").first, HTTPParserError::ContentTooLong);

    // A chunk far larger than the buffer it is read into.
    CHECK_EQUAL(receive("FFFFFF\r\n" + std::string(70000, 'A')).first, HTTPParserError::ContentTooLong);

    // Chunks that are each acceptable but never stop.
    std::string endless;
    for (int i = 0; i < 129; ++i)
        endless += "1FFE\r\n" + fits + "\r\n";
    CHECK_EQUAL(receive(endless).first, HTTPParserError::ContentTooLong);

    // Lines that are not a size.
    for (const char* line : {"\n", "\r\n", "xyz\r\n", "-1\r\n", "5 5\r\n"})
        CHECK_EQUAL(receive(line).first, HTTPParserError::BadRequest);

    // The peer hangs up inside a chunk.
    CHECK(receive("5\r\nhe").first);
    CHECK(receive("5").first);
}

TEST(HTTP_LoggableRequestHidesCredentials)
{
    auto log = [](const HTTPRequest& req) {
        std::ostringstream ss;
        ss << LoggableHTTPRequest{req};
        return ss.str();
    };

    HTTPRequest req;
    req.path = "/tessera-sync?access_token=SECRET:SIG&x=1&access_token=SECRET2";
    req.headers["Host"] = "example.com";
    req.headers["authorization"] = "Bearer SECRET3";
    req.headers["Proxy-Authorization"] = "Basic SECRET4";
    req.headers["Content-Length"] = "7";
    req.body = std::string("SECRET5");
    std::string out = log(req);
    CHECK_EQUAL(out.find("SECRET"), std::string::npos);
    CHECK_EQUAL(out.find("SIG"), std::string::npos);
    // What is left still has to be useful for diagnosing a bad handshake.
    CHECK_NOT_EQUAL(out.find("GET /tessera-sync?access_token=<redacted>&x=1&access_token=<redacted> HTTP/1.1"),
                    std::string::npos);
    CHECK_NOT_EQUAL(out.find("Host: example.com"), std::string::npos);

    // The wire form must keep the token, or no client could authenticate.
    std::ostringstream wire;
    wire << req;
    CHECK_NOT_EQUAL(wire.str().find("access_token=SECRET:SIG&"), std::string::npos);

    // A peer may send a CONNECT with no Host. Serializing one for the wire
    // aborts, and logging one used to go through the same function.
    HTTPRequest connect;
    connect.method = HTTPMethod::Connect;
    connect.path = "x";
    CHECK_EQUAL(log(connect), "CONNECT x HTTP/1.1\r\n");

    // What a peer sends must not be able to rewrite the line it is logged on.
    HTTPRequest control;
    control.path = "/a\rb";
    control.headers["X\x1b"] = "\x7f[2J";
    CHECK_EQUAL(log(control), "GET /a\\x0db HTTP/1.1\r\nX\\x1b: \\x7f[2J\r\n");
}

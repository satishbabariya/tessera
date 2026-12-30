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

#include "testsettings.hpp"
#include "test.hpp"

#include <tessera/sync/noinst/protocol_codec.hpp>

#include <string>
#include <memory>

using namespace tessera;
using namespace tessera::util;

using TestContext = test_util::unit_test::TestContext;

template <class A, class B>
void compare_out_string(const A& expected, const B& out, TestContext& test_context)
{
    CHECK_EQUAL(std::string_view(expected.data(), expected.size()), std::string_view(out.data(), out.size()));
}

TEST(Protocol_Codec_Bind)
{
    auto protocol = _impl::ClientProtocol();
    auto out = _impl::ClientProtocol::OutputBuffer();

    std::string expected_out_string = "bind 888234 0 1\n";
    protocol.make_bind_message(out, 888234, "", true);
    compare_out_string(expected_out_string, out, test_context);

    out.reset();
    expected_out_string = "bind 999123 11 0\nserver/path";
    protocol.make_bind_message(out, 999123, "server/path", false);
    compare_out_string(expected_out_string, out, test_context);
}

TEST(Protocol_Codec_Ident)
{
    auto protocol = _impl::ClientProtocol();
    auto out = _impl::ClientProtocol::OutputBuffer();

    auto file_ident = _impl::ClientProtocol::SaltedFileIdent{999123, 123999};
    auto progress = _impl::ClientProtocol::SyncProgress{{1, 2}, {3, 4}, {5, 6}};

    std::string expected_out_string = "ident 234888 999123 123999 3 4 1 2\n";
    protocol.make_ident_message(out, 234888, file_ident, progress);
    compare_out_string(expected_out_string, out, test_context);
}

TEST(Protocol_Codec_Error)
{
    auto out = _impl::ClientProtocol::OutputBuffer();
    _impl::ClientProtocol client;
    client.make_error_message(out, 234888, sync::ProtocolError::bad_changeset, false, "It is\nbad");
    compare_out_string(std::string("error 234888 212 0 9\nIt is\nbad"), out, test_context);

    // The same in the other direction
    out.reset();
    _impl::ServerProtocol server;
    server.make_error_message(out, 0, sync::ProtocolError::connection_closed, true, "");
    compare_out_string(std::string("error 0 100 1 0\n"), out, test_context);
}

namespace {

// Records what the parsers make of a message
struct MessageRecorder {
    util::Logger& logger;
    std::string last;

    void handle_protocol_error(Status status)
    {
        last = "refused: " + status.reason();
    }
    void receive_bind_message(sync::session_ident_type session_ident, std::string path, bool need_client_file_ident)
    {
        last = util::format("bind %1 %2 %3", session_ident, path, need_client_file_ident);
    }
    void receive_error_message(sync::session_ident_type session_ident, int error_code, std::string_view message)
    {
        last = util::format("error %1 %2 %3", session_ident, error_code, message);
    }
    void receive_error_message(const sync::ProtocolErrorInfo& info, sync::session_ident_type session_ident)
    {
        last =
            util::format("error %1 %2 %3 %4", session_ident, info.raw_error_code, info.message, bool(info.is_fatal));
    }
    void receive_connection_id(std::string_view id)
    {
        last = util::format("connection %1", id);
    }
    void receive_server_log_message(sync::session_ident_type session_ident, util::Logger::Level level,
                                    std::string_view message)
    {
        last += util::format(" log %1 %2 %3", session_ident, level, message);
    }
    template <class... Args>
    void receive_upload_message(sync::session_ident_type session_ident, Args&&...)
    {
        last = util::format("upload %1", session_ident);
    }
    template <class... Args>
    void receive_download_message(Args&&...)
    {
    }
    template <class... Args>
    void receive_ident_message(Args&&...)
    {
    }
    template <class... Args>
    void receive_mark_message(Args&&...)
    {
        last = "mark";
    }
    template <class... Args>
    void receive_ping(Args&&...)
    {
        last = "ping";
    }
    template <class... Args>
    void receive_pong(Args&&...)
    {
    }
    template <class... Args>
    void receive_unbind_message(Args&&...)
    {
        last = "unbind";
    }
    template <class... Args>
    void receive_unbound_message(Args&&...)
    {
    }
};

} // unnamed namespace

TEST(Protocol_Codec_ServerRefusesWhatIsNotAMessage)
{
    MessageRecorder recorder{*test_context.logger, {}};
    _impl::ServerProtocol protocol;
    auto parse = [&](std::string_view message) {
        recorder.last.clear();
        protocol.parse_message_received(recorder, message);
        return recorder.last;
    };
    auto refuses = [&](std::string_view message) {
        return parse(message).substr(0, 9) == "refused: ";
    };

    CHECK_EQUAL(parse("bind 1 5 1\n/path"), "bind 1 /path true");
    CHECK_EQUAL(parse("error 1 212 0 3\nbad"), "error 1 212 bad");
    CHECK_EQUAL(parse("upload 1 0 0 0 0 0 0\n"), "upload 1");
    CHECK_EQUAL(parse("upload 1 0 12 0 2 1 0\n2 1 1000 3 abc"),
                "refused: Body size of upload message is 14, not 12 as declared");
    CHECK_EQUAL(parse("upload 1 0 14 0 2 1 0\n2 1 1000 3 abc"), "upload 1");
    CHECK_EQUAL(parse("mark 1 2\n"), "mark");
    CHECK_EQUAL(parse("ping 1 2\n"), "ping");
    CHECK_EQUAL(parse("unbind 1\n"), "unbind");

    // Something left over
    CHECK(refuses("bind 1 5 1\n/path/2"));
    CHECK(refuses("error 1 212 0 3\nbad!"));
    CHECK(refuses("mark 1 2\n3"));
    CHECK(refuses("ping 1 2\n3"));
    CHECK(refuses("unbind 1\n2"));
    // Something missing
    CHECK(refuses("bind 1 5 1\n/pat"));
    CHECK(refuses("bind 1 5\n/path"));
    CHECK(refuses("mark 1\n"));
    // Neither yes nor no
    CHECK(refuses("bind 1 5 2\n/path"));
    // Messages of version 1, and those that never were
    CHECK(refuses("bind 1 5 0 1 0\n/path"));
    CHECK(refuses("json_error 212 2 1\n{}"));
    CHECK(refuses("hello 1\n"));
}

TEST(Protocol_Codec_ClientReadsErrorAndLog)
{
    MessageRecorder recorder{*test_context.logger, {}};
    _impl::ClientProtocol protocol;
    auto parse = [&](std::string_view message) {
        recorder.last.clear();
        protocol.parse_message_received(recorder, message);
        return recorder.last;
    };
    CHECK_EQUAL(parse("error 0 100 1 3\nbye"), "error 0 100 bye false");
    CHECK_EQUAL(parse("error 7 208 0 0\n"), "error 7 208  true");
    CHECK_EQUAL(parse("error 7 208 0 0\nx").substr(0, 9), "refused: ");

    auto log = [&](std::string_view json) {
        return parse(util::format("log_message 0 %1\n%2", json.size(), json));
    };
    // Keys that the client does not know are for servers that are newer
    CHECK_EQUAL(log(R"({"connection_id":"a1","level":"info","message":"hi","new":[1]})"),
                util::format("connection a1 log 0 %1 hi", util::Logger::Level::info));
    CHECK_EQUAL(log("{}"), "");
}

TEST(Protocol_Codec_Upload)
{
    auto protocol = _impl::ClientProtocol();
    auto out = _impl::ClientProtocol::OutputBuffer();
    {
        auto upload_message_builder = protocol.make_upload_message_builder(); // Throws
        std::string data1 = "AABBCCDDEEFFGGHHIIJJKKLLMMNNOOPP";
        std::string data2 = "EEFFGGHHIIJJKKLLMMNNOOPPQQRRSSTT";

        std::string expected_out_string =
            "upload 999123 0 108 0 30 17 10\n29 18 259604001718 32 AABBCCDDEEFFGGHHIIJJKKLLMMNNOOPP30 19 "
            "259604001850 32 EEFFGGHHIIJJKKLLMMNNOOPPQQRRSSTT";
        upload_message_builder.add_changeset(29, 18, 259604001718, BinaryData(data1.c_str(), data1.length()));
        upload_message_builder.add_changeset(30, 19, 259604001850, BinaryData(data2.c_str(), data2.length()));
        upload_message_builder.make_upload_message(7, out, 999123, 30, 17, 10);
        compare_out_string(expected_out_string, out, test_context);
    }

    {
        out.reset();
        auto upload_message_builder = protocol.make_upload_message_builder(); // Throws
        // Create a changeset that exceeds the compression threshold (1024 bytes)
        std::string data1 = std::string(512, 'A') + std::string(512, 'B') + std::string(512, 'C');
        std::string data2 = std::string(util::format("4 2 259609999999 %1 ", data1.length())) + data1;

        std::vector<char> expected_data;
        std::vector<char> compressed;
        util::compression::CompressMemoryArena cmp_memory_arena;
        CHECK_NOT(
            util::compression::allocate_and_compress(cmp_memory_arena, {data2.c_str(), data2.length()}, compressed));
        std::string expected_out_string =
            util::format("upload 888123 1 %1 %2 4 2 0\n", data2.length(), compressed.size());
        expected_data.insert(expected_data.begin(), expected_out_string.begin(), expected_out_string.end());
        expected_data.insert(expected_data.end(), compressed.begin(), compressed.end());

        upload_message_builder.add_changeset(4, 2, 259609999999, BinaryData(data1.c_str(), data1.size()));
        upload_message_builder.make_upload_message(7, out, 888123, 4, 2, 0);
        compare_out_string(expected_data, out, test_context);

        // Find the compressed changeset and uncompress - first look for the newline
        auto out_span = out.as_span();
        int nl_break = [&out_span] {
            int i = 0;
            for (auto pos = out_span.begin(); pos != out_span.end(); ++pos, i++) {
                if (*pos == '\n')
                    return i;
            }
            return -1;
        }();
        CHECK_GREATER_EQUAL(nl_break, 0);

        // create a new span with the changeset contents
        auto changeset = out_span.last(out_span.size() - (nl_break + 1));
        CHECK_EQUAL(changeset.size(), compressed.size());
        Buffer<char> decompressed_buf(data2.length());
        CHECK_NOT(util::compression::decompress(changeset, decompressed_buf));
        compare_out_string(data2, decompressed_buf, test_context);
    }
}

TEST(Protocol_Codec_Unbind)
{
    auto protocol = _impl::ClientProtocol();
    auto out = _impl::ClientProtocol::OutputBuffer();

    std::string expected_out_string = "unbind 234888\n";
    protocol.make_unbind_message(out, 234888);
    compare_out_string(expected_out_string, out, test_context);
}

TEST(Protocol_Codec_Mark)
{
    auto protocol = _impl::ClientProtocol();
    auto out = _impl::ClientProtocol::OutputBuffer();

    std::string expected_out_string = "mark 234888 888234\n";
    protocol.make_mark_message(out, 234888, 888234);
    compare_out_string(expected_out_string, out, test_context);
}

TEST(Protocol_Codec_Ping)
{
    auto protocol = _impl::ClientProtocol();
    auto out = _impl::ClientProtocol::OutputBuffer();

    std::string expected_out_string = "ping 1234567890 23\n";
    protocol.make_ping(out, 1234567890, 23);
    compare_out_string(expected_out_string, out, test_context);
}

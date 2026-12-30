#include <thread>
#include <mutex>
#include <condition_variable>

#include <tessera/binary_data.hpp>
#include <tessera/sync/socket_provider.hpp>
#include <tessera/sync/server/crypto_server.hpp>
#include <tessera/sync/client.hpp>
#include <tessera/sync/server/access_token.hpp>
#include <tessera/sync/server/access_control.hpp>

#include <tessera/db.hpp>
#include <tessera/sync/noinst/client_history_impl.hpp>
#include <tessera/util/base64.hpp>
#include "test.hpp"
#include "sync_fixtures.hpp"

using namespace tessera;
using namespace tessera::util;
using namespace tessera::sync;

namespace {

// As in test_sync.cpp: a client-side database with replication, on a test path.
#define TEST_CLIENT_DB(name)                                                                                         \
    SHARED_GROUP_TEST_PATH(name##_path);                                                                             \
    auto name = DB::create(make_client_replication(), name##_path);


#if !TESSERA_MOBILE

TEST(Sync_Auth_JWTAccessToken)
{
    AccessToken tok;
    AccessToken::ParseError error = AccessToken::ParseError::none;

    PKey pk1 = PKey::load_public(test_util::get_test_resource_path() + "test_pubkey2.pem");
    AccessControl ctrl(std::move(pk1));

    AccessToken::Verifier& verifier = ctrl.verifier();
    auto exampleJWT =
        "eyJhbGciOiJSUzI1NiIsInR5cCI6IkpXVCJ9."
        "eyJhcHBJZCI6ImlvLnJlYWxtLkF1dGgiLCJhY2Nlc3MiOlsiZG93bmxvYWQiLCJ1cGxvYWQiXSwic3ViIjoiZGYyZjE4NjBjMTk1MjFiYjk0"
        "NjM0OTRjOTI1MTYyZjciLCJwYXRoIjoiL2RlZmF1bHQvX19wYXJ0aWFsL2RmMmYxODYwYzE5NTIxYmI5NDYzNDk0YzkyNTE2MmY3LzBlYzNj"
        "NjdlMTFjNzFkYmU1ZTgzYmZiNDE3MTViZmJlMGQ5ODNmODYiLCJzeW5jX2xhYmVsIjoiZGVmYXVsdCIsInNhbHQiOiIyY2FmZjhlMCIsImlh"
        "dCI6MTU2NDczNzY1NiwiZXhwIjo0NzIwNDExNjE1LCJhdWQiOiJyZWFsbSIsImlzcyI6InJlYWxtIiwianRpIjoiYmM3MTlkY2ItOTA2Ny00"
        "ZTQ4LWI1NmItYTQ3MzMxZDNmZDgxIn0.SGFUR8A-"
        "XXn2i7LFGcWuUlrfcPgUYRj58ZClZrjsW7NSiE1tI5zZSbrEL7vyTPtwbMbMe1qMgdoB1ZdSzt-HAB9RCIrRk40XlHw7flb8jk_"
        "q0hdqPnKbxEMz9wWzzUGOshXj2Yso1NVEX0q04k-ndpAODtuMDiU5T_3vF1czUFA-WXOMDr9dpX_Wn8KeEO0uOvb4_1AvDM_"
        "wK3RF5D9IsJGuvE2Sqbq5j2DPGCgTkBsTcKJPQPcgEDC270nSb9SfitzLEzxoQbhF9M82MQJqhfj4ZThImG6ed7hjUIqdgBFuyBQ4WaMQgPD"
        "vA5KRPYymC5owAHBmGht9wpUFzAbnBg";
    auto result = AccessToken::parseJWT(StringData(exampleJWT), tok, error, &verifier);

    CHECK(result);
    CHECK(error == AccessToken::ParseError::none);
    CHECK_EQUAL(tok.expires, 4720411615);
    CHECK_EQUAL(tok.identity, "df2f1860c19521bb9463494c925162f7");
    CHECK_EQUAL(tok.sync_label, "default");
}


// The token every sync test presents, and the key every sync test configures the
// server with. Nothing has ever checked that the one verifies against the other,
// because the server never verifies anything -- it logs the token and discards
// it. See docs/findings/0b-server-has-no-auth.md.
//
// This has to hold before the server can be made to verify: if the suite's own
// token does not check out against the suite's own key, turning verification on
// fails 461 tests for a reason unrelated to the change.
TEST(Sync_Auth_TheSuitesOwnTokenVerifiesAgainstTheSuitesOwnKey)
{
    PKey key = PKey::load_public(fixtures::test_server_key_path());
    AccessControl control(std::move(key));

    AccessToken token;
    AccessToken::ParseError error = AccessToken::ParseError::none;
    bool ok = AccessToken::parse(StringData(fixtures::g_signed_test_user_token), token, error, &control.verifier());

    CHECK(ok);
    CHECK(error == AccessToken::ParseError::none);
    CHECK_EQUAL(token.identity, "test");

    // Download and upload, on any path, forever: the token carries no path and
    // no expiry. That is the right shape for a test fixture and the wrong shape
    // for anything else.
    CHECK_NOT(bool(token.path));
    CHECK_EQUAL(token.expires, 0);
    CHECK(control.can(token, Privilege::Download, "/any/path"));
    CHECK(control.can(token, Privilege::Upload, "/any/path"));
}


// The same token against a key that did not sign it.
TEST(Sync_Auth_AWrongKeyRejectsTheToken)
{
    PKey wrong = PKey::load_public(test_util::get_test_resource_path() + "test_pubkey2.pem");
    AccessControl control(std::move(wrong));

    AccessToken token;
    AccessToken::ParseError error = AccessToken::ParseError::none;
    bool ok = AccessToken::parse(StringData(fixtures::g_signed_test_user_token), token, error, &control.verifier());

    CHECK_NOT(ok);
    CHECK(error == AccessToken::ParseError::invalid_signature);
}


// Changing keys: for a while the server has to accept both what the old key
// signed and what the new one signs. Which of them comes first must not matter.
TEST(Sync_Auth_AnyOfSeveralKeysVerifiesTheToken)
{
    auto right = [] {
        return PKey::load_public(fixtures::test_server_key_path());
    };
    auto wrong = [] {
        return PKey::load_public(test_util::get_test_resource_path() + "test_pubkey2.pem");
    };
    auto check = [&](AccessControl& control, AccessToken::ParseError expected) {
        AccessToken::ParseError error = AccessToken::ParseError::none;
        auto token = control.verify_access_token(fixtures::g_signed_test_user_token, &error);
        CHECK_EQUAL(bool(token), expected == AccessToken::ParseError::none);
        CHECK(error == expected);
    };
    {
        AccessControl control(wrong());
        check(control, AccessToken::ParseError::invalid_signature);
        control.add_public_key(right());
        check(control, AccessToken::ParseError::none);
    }
    {
        AccessControl control(right());
        control.add_public_key(wrong());
        check(control, AccessToken::ParseError::none);
    }
    {
        AccessControl control(wrong());
        control.add_public_key(wrong());
        check(control, AccessToken::ParseError::invalid_signature);
    }
    {
        // A longer key, for which the signature has the wrong length. A crypto
        // library may report that as an error rather than as a mismatch.
        const std::string pem = "-----BEGIN PUBLIC KEY-----\n"
                                "MIIBojANBgkqhkiG9w0BAQEFAAOCAY8AMIIBigKCAYEAo2EwUd82zpUqR79U4hGg\n"
                                "ccF0as2z1dCiU3Gkk8TB9a7833h4fDBUsSkyRPzXtYyHxR9CaK7S4drlwqlx+9X2\n"
                                "CeHRn7ugC6A0+LggkNRK9SCCPFoFU/k9h08EIOG8ZbKz/jZCn4eglWTi5vEV9Ar2\n"
                                "LYBVWfyalxKGW/98t7kmVpCMC26Z1/e6dYeMCICuLe9MwFrpnUDyuMTu63ukyOqN\n"
                                "5iXRCBRKwzr2OH6i7uBI+O1Mk8dGFDVIn24uMQPu/tmucJfVy8MGVQKpeW/Nf7wz\n"
                                "43vzD4yLmppB25Vblla0DnOb1XQecbosY2fLOCsV10oXxNNeI03S9HNUKSjIROcN\n"
                                "94SwhPzMHYeQYCPzPpBBrItGykS+RaPXAV+JZWzqsZoLIzxV06p7Tvw3SO3nGKrd\n"
                                "/Oan5pDjg1hx7+B20/fFxqOBxmVsZhxbFN2VuQlEawqDFkwod/Xf5MMs+0JWa4nC\n"
                                "KYkTm68gc1+rmepLyZAeZOmY1FFOZQeFEyJyuQbTWjO7AgMBAAE=\n"
                                "-----END PUBLIC KEY-----\n";
        AccessControl control(PKey::load_public(BinaryData(pem.data(), pem.size())));
        check(control, AccessToken::ParseError::invalid_signature);
        control.add_public_key(right());
        check(control, AccessToken::ParseError::none);
    }
    {
        AccessControl control(util::none);
        CHECK_NOT(control.has_public_key());
        control.add_public_key(wrong());
        CHECK(control.has_public_key());
        check(control, AccessToken::ParseError::invalid_signature);
    }
}


// The signature is whatever the client put there, so one that no key could have
// made has to be a refusal, not an error raised in the server, and must not
// keep the next key from being tried.
TEST(Sync_Auth_AMalformedSignatureIsOnlyRefused)
{
    AccessControl control(PKey::load_public(fixtures::test_server_key_path()));
    control.add_public_key(PKey::load_public(test_util::get_test_resource_path() + "test_pubkey2.pem"));

    const std::string good = fixtures::g_signed_test_user_token;
    const std::string payload = good.substr(0, good.find(':') + 1);
    for (size_t size : {0, 1, 255, 256, 257, 512, 100000}) {
        for (char fill : {'\0', '\xff'}) {
            std::string signature(size, fill), encoded(util::base64_encoded_size(size), '\0');
            encoded.resize(util::base64_encode(signature, encoded));
            AccessToken::ParseError error = AccessToken::ParseError::none;
            CHECK_NOT(control.verify_access_token(payload + encoded, &error));
            CHECK(error != AccessToken::ParseError::none);
        }
    }
}


TEST(Sync_Auth_KeysAreAddedBeforeTheServerStarts)
{
    TEST_DIR(dir);
    Server::Config config;
    config.logger = test_context.logger;
    config.listen_address = "localhost";
    config.listen_port = "0";
    Server server(dir, util::none, config);
    server.add_public_key(PKey::load_public(fixtures::test_server_key_path()));
    server.start();
    CHECK_THROW(server.add_public_key(PKey::load_public(fixtures::test_server_key_path())), LogicError);
}


// AccessToken::parse must reject malformed input rather than abort. An empty
// token is what a client that has not been given one sends, and what anyone
// probing an exposed port sends first.
//
// This was found by making the server verify tokens: base64_decode calls
// Span::back() on the input, which asserts on an empty span, so parse("")
// terminated the process. A server that authenticates is a server that parses
// hostile input, and the parser had never been given any.
TEST(Sync_Auth_MalformedTokensAreRejectedNotFatal)
{
    PKey key = PKey::load_public(fixtures::test_server_key_path());
    AccessControl control(std::move(key));

    const char* malformed[] = {
        "",                       // no token at all
        ":",                      // separator only
        ":abc",                   // empty payload
        "abc:",                   // empty signature
        "not-base64!:also-not",   // invalid alphabet
        "eyJ9",                   // one part, no signature
    };

    for (const char* t : malformed) {
        AccessToken token;
        AccessToken::ParseError error = AccessToken::ParseError::none;
        bool ok = AccessToken::parse(StringData(t), token, error, &control.verifier());
        CHECK_NOT(ok);
        CHECK(error != AccessToken::ParseError::none);
    }
}


// The server verifies the credential on the WebSocket handshake. Until that
// existed nothing checked a token at all, and the fixtures below -- a signature
// that does not verify, and a token past its expiry -- had no test to belong to.
// See docs/findings/0b-tokens-without-tests.md.
//
// A suite that only asserts acceptance cannot tell a system that accepts the
// right things from one that accepts everything. These are the complement.

TEST(Sync_Auth_HandshakeRejectsABadSignature)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();

        // The suite's own token with one character of its signature changed.
        // Everything else about it is valid, so a server that rejects this is
        // checking the signature rather than the shape.
        std::string corrupted = fixtures::g_signed_test_user_token;
        corrupted[corrupted.size() - 1] = (corrupted[corrupted.size() - 1] == 'A' ? 'B' : 'A');

        Session session = fixture.make_bound_session(db, "/test", corrupted);
        session.wait_for_download_complete_or_client_stopped();
    }
    CHECK(did_fail);
}


TEST(Sync_Auth_HandshakeRejectsAnExpiredToken)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();

        // g_signed_test_user_token_expiration_specified expires at 3000000000.
        // The server reads the clock the fixture gives it, so move that past the
        // expiry rather than waiting until 2065.
        fixture.set_fake_token_expiration_time(3000000001);

        Session session =
            fixture.make_bound_session(db, "/test", fixtures::g_signed_test_user_token_expiration_specified);
        session.wait_for_download_complete_or_client_stopped();
    }
    CHECK(did_fail);
}


// The complement of the two above: the same fixture, an untouched token, and no
// clock movement must still connect. Without this, both tests above would pass
// against a server that refused everything.
TEST(Sync_Auth_HandshakeAcceptsAValidToken)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();
        Session session = fixture.make_bound_session(db, "/test");
        session.wait_for_download_complete_or_client_stopped();
    }
    CHECK_NOT(did_fail);
}


// g_signed_test_user_token_for_path carries "path": "/valid". It has been in
// sync_fixtures.hpp with no test to belong to since the authorization check was
// removed upstream in 2022. These are the two halves of what it is for.

TEST(Sync_Auth_APathScopedTokenIsRefusedElsewhere)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();
        Session session =
            fixture.make_bound_session(db, "/other", fixtures::g_signed_test_user_token_for_path);
        session.wait_for_download_complete_or_client_stopped();
    }
    CHECK(did_fail);
}


// The token is normally in the Authorization header. If the application needs
// that header for something else, such as a proxy with a password, or if it is a
// browser that cannot set it, the token is in the URL.
TEST(Sync_Auth_TheTokenGoesInTheUrlIfTheHeaderIsTaken)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();
        Session::Config config;
        config.signed_user_token = fixtures::g_signed_test_user_token_for_path;
        config.custom_http_headers["authorization"] = "Basic dXNlcjpwYXNzd29yZA==";
        Session session = fixture.make_session(db, "/valid", std::move(config));
        session.wait_for_download_complete_or_client_stopped();
    }
    CHECK_NOT(did_fail);
}


TEST(Sync_Auth_PathWithAccessToken)
{
    WebSocketEndpoint endpoint;
    endpoint.path = "/tessera-sync";
    CHECK_EQUAL(endpoint.path_with_access_token(), "/tessera-sync");
    endpoint.access_token = "abc";
    CHECK_EQUAL(endpoint.path_with_access_token(), "/tessera-sync?access_token=abc");
    endpoint.path = "/tessera-sync?a=b";
    CHECK_EQUAL(endpoint.path_with_access_token(), "/tessera-sync?a=b&access_token=abc");
}


TEST(Sync_Auth_APathScopedTokenWorksOnItsOwnPath)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();
        Session session =
            fixture.make_bound_session(db, "/valid", fixtures::g_signed_test_user_token_for_path);
        session.wait_for_download_complete_or_client_stopped();

        // The same path, written without its first slash.
        TEST_CLIENT_DB(db_2);
        Session session_2 = fixture.make_bound_session(db_2, "valid", fixtures::g_signed_test_user_token_for_path);
        session_2.wait_for_download_complete_or_client_stopped();
    }
    CHECK_NOT(did_fail);
}


// g_signed_test_user_token_readonly grants ["download"] and not upload. It has
// been in sync_fixtures.hpp since before the authorization check was removed
// upstream, and until now a session presenting it could write freely.

TEST(Sync_Auth_AReadOnlyTokenCannotUpload)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();
        Session session =
            fixture.make_bound_session(db, "/test", fixtures::g_signed_test_user_token_readonly);

        // Binding is allowed -- a read-only session is a legitimate thing. It is
        // the changeset that must be refused.
        {
            WriteTransaction wt{db};
            wt.get_group().add_table_with_primary_key("class_foo", type_Int, "id"); // Throws
            wt.commit();
        }
        session.wait_for_upload_complete_or_client_stopped();
    }
    CHECK(did_fail);
}


TEST(Sync_Auth_AReadOnlyTokenMayStillBindAndDownload)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();
        Session session =
            fixture.make_bound_session(db, "/test", fixtures::g_signed_test_user_token_readonly);
        session.wait_for_download_complete_or_client_stopped();
    }
    CHECK_NOT(did_fail);
}

#endif // !TESSERA_MOBILE

} // unnamed namespace


// A server given no public key can verify nothing, so it authenticates nobody.
// It must therefore not demand a token either -- and the case that matters is
// not an unsigned token but *no* token, because a client whose access token is
// being refreshed has none to show.
//
// This is the shape that hung ObjectStoreTests. The keyless branch used to be
// reached by way of the invalid_signature that verify_access_token reports when
// it holds no key, which only happens for a token that parses. An empty string
// does not parse, so the branch was skipped and the server answered 401 to a
// connection it was never meant to authenticate. The client retried, forever:
// every job in the CI matrix died at the 60-minute timeout with no output.
// Sync_RunServerWithoutPublicKey did not catch it because it presents an
// unsigned token, which parses.
TEST(Sync_Auth_AKeylessServerAcceptsAClientWithNoToken)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture::Config config;
        config.server_public_key_path = {}; // keyless
        fixtures::ClientServerFixture fixture(dir, test_context, std::move(config));
        fixture.default_the_user_token = false;
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();
        Session session = fixture.make_bound_session(db, "/test", "");
        session.wait_for_download_complete_or_client_stopped();
    }
    CHECK_NOT(did_fail);
}


// The complement, and the reason the branch above is conditional rather than
// unconditional: a server that *was* given a public key must refuse a client
// presenting nothing. Without this, the test above would pass against a server
// that had simply stopped authenticating.
TEST(Sync_Auth_AVerifyingServerRejectsAClientWithNoToken)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context); // default: keyed
        fixture.default_the_user_token = false;
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();
        Session session = fixture.make_bound_session(db, "/test", "");
        session.wait_for_download_complete_or_client_stopped();
    }
    CHECK(did_fail);
}


// The handshake can only answer "is this token valid *now*". A connection then
// stays open, and until these tests the answer was never asked again: a session
// bound with a token expiring a second later kept every privilege it had for as
// long as the socket lived. The credential travels in the WebSocket handshake
// rather than in a protocol message -- upstream removed REFRESH in realm-core #5151 --
// so nothing after the upgrade had any reason to look at the clock.
//
// Sending token_expired is only survivable because of the mapping added in
// docs/findings/0b-client-terminates-on-errors.md. Before that, this error fell
// through to TESSERA_UNREACHABLE() and a server enforcing expiry would have
// aborted the client instead of disconnecting it.
TEST(Sync_Auth_ATokenThatExpiresMidSessionCannotUpload)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();

        // Bind while the token is still good. g_signed_test_user_token_expiration_specified
        // expires at 3000000000, and the fixture's clock starts before it.
        Session session =
            fixture.make_bound_session(db, "/test", fixtures::g_signed_test_user_token_expiration_specified);
        session.wait_for_download_complete_or_client_stopped();
        CHECK_NOT(did_fail);

        // The connection is established and authorised. Now let the token lapse
        // underneath it.
        fixture.set_fake_token_expiration_time(3000000001);

        {
            WriteTransaction wt{db};
            wt.get_group().add_table_with_primary_key("class_foo", type_Int, "id"); // Throws
            wt.commit();
        }
        session.wait_for_upload_complete_or_client_stopped();
    }
    CHECK(did_fail);
}


// The complement. Identical but for the clock, which does not move: the same
// session, the same write, the same upload must go through. Without this, the
// test above would pass against a server that refused every upload.
TEST(Sync_Auth_ATokenThatHasNotExpiredMayStillUpload)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db);
    bool did_fail = false;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status, bool) {
            did_fail = true;
            fixture.stop();
        });
        fixture.start();
        Session session =
            fixture.make_bound_session(db, "/test", fixtures::g_signed_test_user_token_expiration_specified);
        session.wait_for_download_complete_or_client_stopped();
        {
            WriteTransaction wt{db};
            wt.get_group().add_table_with_primary_key("class_foo", type_Int, "id"); // Throws
            wt.commit();
        }
        session.wait_for_upload_complete_or_client_stopped();
    }
    CHECK_NOT(did_fail);
}


// Sessions are multiplexed over one connection, so a connection that has been
// open long enough for its token to lapse can still be asked to bind a new
// session. The handshake cannot catch that -- it ran once, before the token
// expired -- so the check has to be at BIND.
//
// The assertion is on the error code, not merely on failure. An expired token
// presented to a *fresh* connection is refused by the handshake with HTTP 401,
// which also fails; only ErrorCodes::AuthError carried by a protocol ERROR
// message shows the rejection came from BIND on the live connection. The server
// log for this case reads:
//
//     Session[2]: Rejected: BIND(path='/b') -- the access token has expired
//     Session[2]: Protocol error: Access token expired (error_code=202)
TEST(Sync_Auth_ASecondSessionOnALiveConnectionSeesTheExpiry)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db1);
    TEST_CLIENT_DB(db2);
    util::Optional<ErrorCodes::Error> failure;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status status, bool) {
            failure = status.code();
            fixture.stop();
        });
        fixture.start();

        Session first =
            fixture.make_bound_session(db1, "/a", fixtures::g_signed_test_user_token_expiration_specified);
        first.wait_for_download_complete_or_client_stopped();
        CHECK_NOT(failure);

        // The connection is now established and its token verified. Let it lapse,
        // then ask the same connection for another session.
        fixture.set_fake_token_expiration_time(3000000001);

        Session second =
            fixture.make_bound_session(db2, "/b", fixtures::g_signed_test_user_token_expiration_specified);
        second.wait_for_download_complete_or_client_stopped();
    }
    CHECK(failure);
    if (failure)
        CHECK_EQUAL(ErrorCodes::AuthError, *failure);
}


// The complement: the same two sessions on the same connection, with the clock
// left alone. Both must bind. Without this the test above would pass against a
// server that refused every second session.
TEST(Sync_Auth_ASecondSessionBindsWhileTheTokenIsStillGood)
{
    TEST_DIR(dir);
    TEST_CLIENT_DB(db1);
    TEST_CLIENT_DB(db2);
    util::Optional<ErrorCodes::Error> failure;
    {
        fixtures::ClientServerFixture fixture(dir, test_context);
        fixture.set_client_side_error_handler([&](Status status, bool) {
            failure = status.code();
            fixture.stop();
        });
        fixture.start();
        Session first =
            fixture.make_bound_session(db1, "/a", fixtures::g_signed_test_user_token_expiration_specified);
        first.wait_for_download_complete_or_client_stopped();
        Session second =
            fixture.make_bound_session(db2, "/b", fixtures::g_signed_test_user_token_expiration_specified);
        second.wait_for_download_complete_or_client_stopped();
    }
    CHECK_NOT(failure);
}

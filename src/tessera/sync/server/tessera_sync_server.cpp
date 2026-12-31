// A server you can run.
//
// Until this file existed, "self-hostable" meant linking Tessera::SyncServer
// and writing the program below yourself. The library was the hard part and was
// finished long before; what was missing was twenty lines and a decision about
// what to do when nobody supplies a public key.
//
// That decision is the only interesting thing here. A Server built with no
// public key verifies no signature, so it demands no token, stores none, and
// skips authorization entirely -- see docs/findings/0b-keyless-still-demanded-a-token.md.
// That mode exists for tests. A binary that entered it silently, on a port, in
// production, would be the exact failure this project spent a day removing from
// the server itself, reintroduced at the command line. So it must be asked for
// by name.

#include <tessera/sync/server/command_line.hpp>
#include <tessera/sync/server/server.hpp>
#include <tessera/sync/server/crypto_server.hpp>
#include <tessera/util/logger.hpp>
#include <tessera/util/optional.hpp>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace tessera;

void usage(const char* argv0)
{
    std::fprintf(stderr,
                 "usage: %s --root DIR [options]\n"
                 "\n"
                 "  --root DIR             where the server keeps its databases (required)\n"
                 "  --public-key PATH      PEM public key used to verify access tokens. Give it more\n"
                 "                         than once to accept tokens from any of several keys,\n"
                 "                         such as an old one and its replacement\n"
                 "  --listen ADDR          address to bind (default: localhost)\n"
                 "  --tls-cert PATH        PEM certificate chain; enables TLS\n"
                 "  --tls-key PATH         PEM private key for --tls-cert\n"
                 "  --port PORT            port to bind, empty for a system-assigned one\n"
                 "                         (default: 7800)\n"
                 "  --history-retention DAYS\n"
                 "                         how long a client can be away and still continue where\n"
                 "                         it was. After that it has to reset. Without this, a\n"
                 "                         client that never comes back keeps all history from\n"
                 "                         then on from being made smaller\n"
                 "  --no-history-compaction\n"
                 "                         keep every change, also those that later ones have\n"
                 "                         replaced\n"
                 "  --log-level LEVEL      all, trace, debug, detail, info, warn, error,\n"
                 "                         fatal, off (default: info)\n"
                 "  --authenticate-nobody  run without a public key. The server will then\n"
                 "                         verify nothing, require no token from anyone and\n"
                 "                         apply no permissions. For tests only.\n"
                 "  --allow-cleartext      bind a non-loopback address without TLS. Clients\n"
                 "                         send their token in the WebSocket handshake, so this\n"
                 "                         puts credentials on the wire in the clear.\n"
                 "  -h, --help             this text\n",
                 argv0);
}

bool parse_log_level(const std::string& s, util::Logger::Level& out)
{
    using L = util::Logger::Level;
    if (s == "all")    { out = L::all;    return true; }
    if (s == "trace")  { out = L::trace;  return true; }
    if (s == "debug")  { out = L::debug;  return true; }
    if (s == "detail") { out = L::detail; return true; }
    if (s == "info")   { out = L::info;   return true; }
    if (s == "warn")   { out = L::warn;   return true; }
    if (s == "error")  { out = L::error;  return true; }
    if (s == "fatal")  { out = L::fatal;  return true; }
    if (s == "off")    { out = L::off;    return true; }
    return false;
}

#ifdef _WIN32

std::mutex g_mutex;
sync::Server* g_server = nullptr; // Protected by g_mutex

// Windows calls this on a thread of its own, so it may take locks.
BOOL WINAPI stop_on_console_event(DWORD event)
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_server)
            return FALSE; // Not running yet, or not any more: end the process
        g_server->stop();
    }
    // Windows ends the process when this returns from one of these, or after a few seconds
    // if it does not. main() returns before that, which ends the process too.
    if (event == CTRL_CLOSE_EVENT || event == CTRL_LOGOFF_EVENT || event == CTRL_SHUTDOWN_EVENT)
        Sleep(INFINITE);
    return TRUE;
}

// Stops the server on Ctrl+C, on Ctrl+Break, and when its window is closed.
class StopOnConsoleEvent {
public:
    StopOnConsoleEvent(sync::Server& server)
    {
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_server = &server;
        }
        if (!SetConsoleCtrlHandler(stop_on_console_event, TRUE))
            throw std::runtime_error("Could not handle Ctrl+C");
    }
    ~StopOnConsoleEvent()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_server = nullptr;
    }
};

#else

sync::Server* g_server = nullptr;

// Signals are handled on a thread of their own rather than in a handler.
// Server::stop() takes locks, and calling it from a signal handler would be
// undefined however reliably it appears to work.
void wait_for_signal_then_stop()
{
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    int sig = 0;
    if (sigwait(&set, &sig) == 0 && g_server)
        g_server->stop();
}

#endif

} // unnamed namespace

int main(int argc, char** argv)
{
    _impl::Utf8Arguments utf8_arguments(argc, argv);
    std::string root, listen_address = "localhost", listen_port = "7800";
    std::string tls_cert_path, tls_key_path;
    std::vector<std::string> public_key_paths;
    util::Logger::Level level = util::Logger::Level::info;
    bool authenticate_nobody = false, allow_cleartext = false;
    bool history_compaction = true;
    long history_retention_days = 0;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto value = [&](const char* name) -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s: %s needs a value\n", argv[0], name);
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "--root")                     root = value("--root");
        else if (arg == "--public-key")          public_key_paths.push_back(value("--public-key"));
        else if (arg == "--listen")              listen_address = value("--listen");
        else if (arg == "--port")                listen_port = value("--port");
        else if (arg == "--tls-cert")            tls_cert_path = value("--tls-cert");
        else if (arg == "--tls-key")             tls_key_path = value("--tls-key");
        else if (arg == "--log-level") {
            std::string l = value("--log-level");
            if (!parse_log_level(l, level)) {
                std::fprintf(stderr, "%s: unknown log level '%s'\n", argv[0], l.c_str());
                return 2;
            }
        }
        else if (arg == "--history-retention") {
            std::string v = value("--history-retention");
            char* end = nullptr;
            history_retention_days = std::strtol(v.c_str(), &end, 10);
            // The upper limit is a hundred years
            if (v.empty() || *end != 0 || history_retention_days < 1 || history_retention_days > 36500) {
                std::fprintf(stderr, "%s: --history-retention takes a number of days, from 1 to 36500\n", argv[0]);
                return 2;
            }
        }
        else if (arg == "--no-history-compaction")
            history_compaction = false;
        else if (arg == "--authenticate-nobody") authenticate_nobody = true;
        else if (arg == "--allow-cleartext")     allow_cleartext = true;
        else if (arg == "-h" || arg == "--help") { usage(argv[0]); return 0; }
        else {
            std::fprintf(stderr, "%s: unrecognised argument '%s'\n", argv[0], arg.c_str());
            usage(argv[0]);
            return 2;
        }
    }

    if (root.empty()) {
        std::fprintf(stderr, "%s: --root is required\n", argv[0]);
        usage(argv[0]);
        return 2;
    }

    // The decision this program exists to make.
    if (public_key_paths.empty() && !authenticate_nobody) {
        std::fprintf(stderr,
                     "%s: no --public-key given.\n"
                     "\n"
                     "Without one this server cannot verify a signature, so it would accept\n"
                     "every connection, require no token from anyone, and apply no\n"
                     "permissions to any database it serves.\n"
                     "\n"
                     "Pass --public-key PATH to authenticate clients, or\n"
                     "--authenticate-nobody if that is genuinely what you want.\n",
                     argv[0]);
        return 2;
    }
    if (!public_key_paths.empty() && authenticate_nobody) {
        std::fprintf(stderr, "%s: --public-key and --authenticate-nobody contradict each other\n", argv[0]);
        return 2;
    }

    if (history_retention_days != 0 && !history_compaction) {
        std::fprintf(stderr, "%s: --history-retention has no effect with --no-history-compaction\n", argv[0]);
        return 2;
    }

    // TLS takes a certificate and its key or neither.
    if (tls_cert_path.empty() != tls_key_path.empty()) {
        std::fprintf(stderr, "%s: --tls-cert and --tls-key must be given together\n", argv[0]);
        return 2;
    }
    const bool tls = !tls_cert_path.empty();

    // The second decision, and the same shape as the first. A client sends its
    // access token in the WebSocket handshake, which is how the server
    // authenticates it at all, so a connection without TLS carries the
    // credential across the network in the clear. On loopback that is between a
    // process and itself; on any other interface it is on the wire.
    //
    // So binding a non-loopback address without TLS has to be asked for, in the
    // same way that running without a public key does.
    const bool loopback = listen_address == "localhost" || listen_address == "127.0.0.1" ||
                          listen_address == "::1" || listen_address == "ip6-localhost";
    if (!tls && !loopback && !allow_cleartext) {
        std::fprintf(stderr,
                     "%s: refusing to bind %s without TLS.\n"
                     "\n"
                     "Clients send their access token in the WebSocket handshake, so a connection\n"
                     "without TLS puts credentials on the wire in the clear. On loopback that\n"
                     "is a process talking to itself; on %s it is not.\n"
                     "\n"
                     "Pass --tls-cert PATH --tls-key PATH to serve over TLS, or\n"
                     "--allow-cleartext if that is genuinely what you want.\n",
                     argv[0], listen_address.c_str(), listen_address.c_str());
        return 2;
    }

#ifndef _WIN32
    // Block the signals before any thread exists, so every thread inherits the
    // mask and only the waiter below receives them.
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    if (pthread_sigmask(SIG_BLOCK, &set, nullptr) != 0) {
        std::fprintf(stderr, "%s: could not block signals\n", argv[0]);
        return 1;
    }
#endif

    try {
        auto logger = std::make_shared<util::StderrLogger>();
        logger->set_level_threshold(level);

        sync::Server::Config config;
        config.logger = logger;
        config.listen_address = listen_address;
        config.listen_port = listen_port;
        config.history_compaction = history_compaction;
        config.history_retention = std::chrono::hours(24) * history_retention_days;
        config.ssl = tls;
        if (tls) {
            config.ssl_certificate_path = tls_cert_path;
            config.ssl_certificate_key_path = tls_key_path;
        }

        if (public_key_paths.empty())
            logger->warn("Running with no public key: this server authenticates nobody "
                         "and applies no permissions");

        sync::Server server(root, util::none, std::move(config));
        for (const std::string& path : public_key_paths)
            server.add_public_key(sync::PKey::load_public(path));
        server.start();
        logger->info("Listening on %1:%2 (%3)", listen_address, server.listen_endpoint().port(),
                     tls ? "TLS" : "no TLS");

#ifdef _WIN32
        {
            StopOnConsoleEvent stop_on_console_event(server);
            server.run();
        }
#else
        g_server = &server;
        std::thread signals(wait_for_signal_then_stop);
        try {
            server.run();
        }
        catch (...) {
            // It still waits for a signal, and destroying a thread that has not
            // been joined ends the process without saying what went wrong.
            signals.detach();
            throw;
        }
        signals.join();
#endif
        logger->info("Stopped");
        return 0;
    }
    catch (const std::exception& e) {
        std::fprintf(stderr, "%s: %s\n", argv[0], e.what());
        return 1;
    }
}

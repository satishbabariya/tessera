#ifndef TESSERA_SYNC_SERVER_COMMAND_LINE_HPP
#define TESSERA_SYNC_SERVER_COMMAND_LINE_HPP

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <stdexcept>
#include <string>
#include <vector>
#endif

namespace tessera::_impl {

/// Makes the arguments of main() UTF-8, as every function of Tessera and OpenSSL that
/// takes a path expects. They are on all platforms but Windows, where main() gets them in
/// the code page of the system, with a question mark for each character that is not in it.
///
/// The object owns the arguments, so it has to live as long as they are used.
class Utf8Arguments {
public:
    Utf8Arguments([[maybe_unused]] int& argc, [[maybe_unused]] char**& argv)
    {
#ifdef _WIN32
        int count = 0;
        LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!wide)
            throw std::runtime_error("Could not read the command line");
        for (int i = 0; i < count; ++i) {
            // The size includes the terminating zero
            int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
            std::string arg(size_t(size), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, arg.data(), size, nullptr, nullptr);
            m_strings.push_back(std::move(arg));
        }
        LocalFree(wide);
        for (std::string& arg : m_strings)
            m_pointers.push_back(arg.data());
        m_pointers.push_back(nullptr);
        argc = count;
        argv = m_pointers.data();
#endif
    }

    Utf8Arguments(const Utf8Arguments&) = delete;
    Utf8Arguments& operator=(const Utf8Arguments&) = delete;

#ifdef _WIN32
private:
    std::vector<std::string> m_strings;
    std::vector<char*> m_pointers;
#endif
};

} // namespace tessera::_impl

#endif // TESSERA_SYNC_SERVER_COMMAND_LINE_HPP

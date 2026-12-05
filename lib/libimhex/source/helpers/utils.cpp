#include <hex/helpers/utils.hpp>

#include <hex/api/imhex_api/system.hpp>

#include <hex/helpers/fmt.hpp>
#include <hex/helpers/crypto.hpp>
#include <hex/helpers/auto_reset.hpp>

#include <hex/providers/buffered_reader.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <GLFW/glfw3.h>
#include <hex/api/events/events_lifecycle.hpp>

#include <wolv/utils/string.hpp>

#include <clocale>
#include <sstream>
#include <algorithm>
#include <cwchar>

#if defined(OS_WINDOWS)
    #include <windows.h>
    #include <shellapi.h>
    #include <wchar.h>

    #include <wolv/utils/guards.hpp>
#elif defined(OS_LINUX)
    #include <unistd.h>
    #include <dlfcn.h>
    #include <spawn.h>
    #include <fcntl.h>
    #include <hex/helpers/utils_linux.hpp>
#elif defined(OS_MACOS)
    #include <unistd.h>
    #include <dlfcn.h>
    #include <spawn.h>
    #include <hex/helpers/utils_macos.hpp>
    #include <CoreFoundation/CoreFoundation.h>
    #include <Security/SecTask.h>
#elif defined(OS_WEB)
    #include "emscripten.h"
#endif

namespace hex {

    std::string to_string(u128 value) {
        char data[45] = { 0 };

        u8 index = sizeof(data) - 2;
        while (value != 0 && index != 0) {
            data[index] = static_cast<char>('0' + (value % 10));
            value /= 10;
            index--;
        }

        return { data + index + 1 };
    }

    std::string to_string(i128 value) {
        char data[45] = { 0 };

        u128 unsignedValue = value < 0 ? -value : value;

        u8 index = sizeof(data) - 2;
        while (unsignedValue != 0 && index != 0) {
            data[index] = static_cast<char>('0' + (unsignedValue % 10));
            unsignedValue /= 10;
            index--;
        }

        if (value < 0) {
            data[index] = '-';
            return { data + index };
        } else {
            return { data + index + 1 };
        }
    }

    std::string toLower(std::string string) {
        for (char &c : string)
            c = std::tolower(c);

        return string;
    }

    std::string toUpper(std::string string) {
        for (char &c : string)
            c = std::toupper(c);

        return string;
    }

    std::vector<u8> parseHexString(std::string string) {
        if (string.empty())
            return { };

        // Remove common hex prefixes and commas
        string = wolv::util::replaceStrings(string, "0x", "");
        string = wolv::util::replaceStrings(string, "0X", "");
        string = wolv::util::replaceStrings(string, ",", "");

        // Check for non-hex characters
        bool isValidHexString = std::ranges::find_if(string, [](char c) {
            return !std::isxdigit(c) && !std::isspace(c);
        }) == string.end();

        if (!isValidHexString)
            return { };

        // Remove all whitespace
        std::erase_if(string, [](char c) { return std::isspace(c); });

        // Only parse whole bytes
        if (string.length() % 2 != 0)
            return { };

        // Convert hex string to bytes
        return crypt::decode16(string);
    }

    std::optional<u8> parseBinaryString(const std::string &string) {
        if (string.empty())
            return std::nullopt;

        u8 byte = 0x00;
        for (char c : string) {
            byte <<= 1;

            if (c == '1')
                byte |= 0b01;
            else if (c == '0')
                byte |= 0b00;
            else
                return std::nullopt;
        }

        return byte;
    }

    std::string toByteString(u64 bytes) {
        double value = bytes;
        u8 unitIndex = 0;

        while (value > 1024) {
            value /= 1024;
            unitIndex++;

            if (unitIndex == 6)
                break;
        }

        std::string result;

        if (unitIndex == 0)
            result = fmt::format("{0:}", value);
        else
            result = fmt::format("{0:.2f}", value);

        switch (unitIndex) {
            case 0:
                result += ((value == 1) ? " Byte" : " Bytes");
            break;
            case 1:
                result += " kiB";
            break;
            case 2:
                result += " MiB";
            break;
            case 3:
                result += " GiB";
            break;
            case 4:
                result += " TiB";
            break;
            case 5:
                result += " PiB";
            break;
            case 6:
                result += " EiB";
            break;
            default:
                result = "A lot!";
        }

        return result;
    }

    std::string makeStringPrintable(const std::string &string) {
        std::string result;
        for (char c : string) {
            if (std::isprint(c))
                result += c;
            else
                result += fmt::format("\\x{0:02X}", u8(c));
        }

        return result;
    }

    std::string makePrintable(u8 c) {
        switch (c) {
            case 0:
                return "NUL";
            case 1:
                return "SOH";
            case 2:
                return "STX";
            case 3:
                return "ETX";
            case 4:
                return "EOT";
            case 5:
                return "ENQ";
            case 6:
                return "ACK";
            case 7:
                return "BEL";
            case 8:
                return "BS";
            case 9:
                return "TAB";
            case 10:
                return "LF";
            case 11:
                return "VT";
            case 12:
                return "FF";
            case 13:
                return "CR";
            case 14:
                return "SO";
            case 15:
                return "SI";
            case 16:
                return "DLE";
            case 17:
                return "DC1";
            case 18:
                return "DC2";
            case 19:
                return "DC3";
            case 20:
                return "DC4";
            case 21:
                return "NAK";
            case 22:
                return "SYN";
            case 23:
                return "ETB";
            case 24:
                return "CAN";
            case 25:
                return "EM";
            case 26:
                return "SUB";
            case 27:
                return "ESC";
            case 28:
                return "FS";
            case 29:
                return "GS";
            case 30:
                return "RS";
            case 31:
                return "US";
            case 32:
                return "Space";
            case 127:
                return "DEL";
            default:
                if (c >= 128)
                    return " ";
                else
                    return std::string() + static_cast<char>(c);
        }
    }

    std::string toEngineeringString(double value) {
        constexpr static std::array Suffixes = { "a", "f", "p", "n", "u", "m", "", "k", "M", "G", "T", "P", "E" };

        int8_t suffixIndex = 6;

        const bool negative = value < 0;
        if (negative)
            value = -value;

        while (suffixIndex != 0 && suffixIndex != 12 && (value >= 1000 || value < 1) && value != 0) {
            if (value >= 1000) {
                value /= 1000;
                suffixIndex++;
            } else if (value < 1) {
                value *= 1000;
                suffixIndex--;
            }
        }

        return (negative ? "-" : "") + std::to_string(value).substr(0, 5) + Suffixes[suffixIndex];
    }

    void startProgram(const std::vector<std::string> &command) {
        #if defined(OS_WINDOWS)
            std::ignore = system(fmt::format("start \"\" {0:?}", fmt::join(command, " ")).c_str());
        #elif defined(OS_MACOS)
            std::ignore = system(fmt::format("{0:?}", fmt::join(command, " ")).c_str());
        #elif defined(OS_LINUX)
            std::vector<std::string> xdgCommand = { "xdg-open" };
            xdgCommand.insert(xdgCommand.end(), command.begin(), command.end());
            executeCmd(xdgCommand);
        #elif defined(OS_WEB)
            std::ignore = command;
        #endif
    }

    int executeCommand(const std::string &command) {
        return ::system(command.c_str());
    }

    std::optional<std::string> executeCommandWithOutput(const std::string &command) {
        std::array<char, 256> buffer = {};
        std::string result;

        #if defined(OS_WINDOWS)
            FILE* pipe = _popen(command.c_str(), "r");
        #else
            FILE* pipe = popen(command.c_str(), "r");
        #endif

        if (!pipe) {
            hex::log::error("Failed to open pipe for command: {}", command);
            return std::nullopt;
        }

        try {
            while (fgets(buffer.data(), buffer.size(), pipe) != nullptr) {
                result += buffer.data();
            }
        } catch (const std::exception &e) {
            hex::log::error("Exception while reading command output: {}", e.what());

            #if defined(OS_WINDOWS)
                _pclose(pipe);
            #else
                pclose(pipe);
            #endif

            return std::nullopt;
        }

        #if defined(OS_WINDOWS)
            int exitCode = _pclose(pipe);
        #else
            int exitCode = pclose(pipe);
        #endif

        if (exitCode != 0) {
            hex::log::debug("Command exited with code {}: {}", exitCode, command);
        }

        return result;
    }

    void executeCommandDetach(const std::string &command) {
        #if defined(OS_WINDOWS)
            STARTUPINFOA si = { };
            PROCESS_INFORMATION pi = { };
            si.cb = sizeof(si);

            DWORD flags = CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW;
            std::string cmdCopy = command;

            BOOL result = ::CreateProcessA(
                nullptr,
                cmdCopy.data(),
                nullptr,
                nullptr,
                false,
                flags,
                nullptr,
                nullptr,
                &si,
                &pi
            );

            if (result) {
                ::CloseHandle(pi.hProcess);
                ::CloseHandle(pi.hThread);
            }
        #elif defined(OS_MACOS) || defined(OS_LINUX)
            pid_t pid;
            const char* argv[] = { "sh", "-c", command.c_str(), nullptr };

            ::posix_spawnp(&pid, "sh", nullptr, nullptr, const_cast<char* const*>(argv), nullptr);
        #elif defined(OS_WEB)
            std::ignore = command;
        #endif
    }

    void openWebpage(std::string url) {
        if (!url.contains("://"))
            url = "https://" + url;

        #if defined(OS_WINDOWS)
            ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        #elif defined(OS_MACOS)
            openWebpageMacos(url.c_str());
        #elif defined(OS_LINUX)
            executeCmd({ "xdg-open", url });
        #elif defined(OS_WEB)
            EM_ASM({
                window.open(UTF8ToString($0), '_blank');
            }, url.c_str());
        #else
            #warning "Unknown OS, can't open webpages"
        #endif
    }

    std::optional<u8> hexCharToValue(char c) {
        if (std::isdigit(c))
            return c - '0';
        else if (std::isxdigit(c))
            return std::toupper(c) - 'A' + 0x0A;
        else
            return { };
    }

    std::string escapeByte(u8 byte) {
        switch (byte) {
            case '\\': return "\\\\";
            case '\a': return "\\a";
            case '\b': return "\\b";
            case '\f': return "\\f";
            case '\n': return "\\n";
            case '\r': return "\\r";
            case '\t': return "\\t";
            case '\v': return "\\v";
            default:
                if (std::isprint(byte))
                    return std::string(1, char(byte));

                return fmt::format("\\x{:02X}", byte);
        }
    }

    std::string encodeByteString(const std::vector<u8> &bytes) {
        std::string result;

        for (u8 byte : bytes)
            result += escapeByte(byte);

        return result;
    }

    std::optional<std::vector<u8>> decodeByteString(const std::string &string) {
        u32 offset = 0;
        std::vector<u8> result;

        while (offset < string.length()) {
            auto c = [&] { return string[offset]; };

            if (c() == '\\') {
                if ((offset + 2) > string.length()) return {};

                offset++;

                char escapeChar = c();

                offset++;

                switch (escapeChar) {
                    case 'a':
                        result.push_back('\a');
                    break;
                    case 'b':
                        result.push_back('\b');
                    break;
                    case 'f':
                        result.push_back('\f');
                    break;
                    case 'n':
                        result.push_back('\n');
                    break;
                    case 'r':
                        result.push_back('\r');
                    break;
                    case 't':
                        result.push_back('\t');
                    break;
                    case 'v':
                        result.push_back('\v');
                    break;
                    case '0':
                        result.push_back('\0');
                    break;
                    case '\\':
                        result.push_back('\\');
                    break;
                    case 'x':
                    {
                        u8 byte = 0x00;
                        if ((offset + 1) >= string.length()) return {};

                        for (u8 i = 0; i < 2; i++) {
                            byte <<= 4;
                            if (auto hexValue = hexCharToValue(c()); hexValue.has_value())
                                byte |= hexValue.value();
                            else
                                return {};

                            offset++;
                        }

                        result.push_back(byte);
                    }
                    break;
                    case 'u':
                    case 'U':
                    {
                        // \u names a code point with 4 hex digits, \U with 8.
                        const u8 digitCount = escapeChar == 'u' ? 4 : 8;
                        if ((offset + digitCount) > string.length()) return {};

                        u32 codepoint = 0;
                        for (u8 i = 0; i < digitCount; i++) {
                            const auto hexValue = hexCharToValue(c());
                            if (!hexValue.has_value()) return {};

                            codepoint = (codepoint << 4) | hexValue.value();
                            offset++;
                        }

                        // A surrogate half is not a scalar value, so it has no encoding.
                        if (codepoint >= 0xD800 && codepoint <= 0xDFFF) return {};

                        // utf32ToUtf8() rejects a code point past U+10FFFF for us.
                        const auto encoded = wolv::util::utf32ToUtf8(std::u32string(1, char32_t(codepoint)));
                        if (!encoded.has_value()) return {};

                        result.insert(result.end(), encoded->begin(), encoded->end());
                    }
                    break;
                    default:
                        return {};
                }
            } else {
                result.push_back(c());
                offset++;
            }
        }

        return result;
    }

    std::wstring utf8ToUtf16(const std::string& utf8) {
        std::vector<u32> unicodes;

        for (size_t byteIndex = 0; byteIndex < utf8.size();) {
            u32 unicode = 0;
            size_t unicodeSize = 0;

            u8 ch = utf8[byteIndex];
            byteIndex += 1;

            if (ch <= 0x7F) {
                unicode = ch;
                unicodeSize = 0;
            } else if (ch <= 0xBF) { //NOLINT(bugprone-branch-clone)
                return { };
            } else if (ch <= 0xDF) {
                unicode = ch&0x1F;
                unicodeSize = 1;
            } else if (ch <= 0xEF) {
                unicode = ch&0x0F;
                unicodeSize = 2;
            } else if (ch <= 0xF7) {
                unicode = ch&0x07;
                unicodeSize = 3;
            } else {
                return { };
            }

            for (size_t unicodeByteIndex = 0; unicodeByteIndex < unicodeSize; unicodeByteIndex += 1) {
                if (byteIndex == utf8.size())
                    return { };

                u8 byte = utf8[byteIndex];
                if (byte < 0x80 || byte > 0xBF)
                    return { };

                unicode <<= 6;
                unicode += byte & 0x3F;

                byteIndex += 1;
            }

            if (unicode >= 0xD800 && unicode <= 0xDFFF)
                return { };
            if (unicode > 0x10FFFF)
                return { };

            unicodes.push_back(unicode);
        }

        std::wstring utf16;

        for (auto unicode : unicodes) {
            if (unicode <= 0xFFFF) {
                utf16 += static_cast<wchar_t>(unicode);
            } else {
                unicode -= 0x10000;
                utf16 += static_cast<wchar_t>(((unicode >> 10) + 0xD800));
                utf16 += static_cast<wchar_t>(((unicode & 0x3FF) + 0xDC00));
            }
        }
        return utf16;
    }

    std::string utf16ToUtf8(const std::wstring& utf16) {
        std::vector<u32> unicodes;

        for (size_t index = 0; index < utf16.size();) {
            u32 unicode = 0;

            wchar_t wch = utf16[index];
            index += 1;

            if (wch < 0xD800 || wch > 0xDFFF) {
                unicode = static_cast<u32>(wch); // NOLINT(cert-str34-c)
            } else if (wch >= 0xD800 && wch <= 0xDBFF) {
                if (index == utf16.size())
                    return "";

                wchar_t nextWch = utf16[index];
                index += 1;

                if (nextWch < 0xDC00 || nextWch > 0xDFFF)
                    return "";

                unicode = static_cast<u32>(((wch - 0xD800) << 10) + (nextWch - 0xDC00) + 0x10000);
            } else {
                return "";
            }

            unicodes.push_back(unicode);
        }

        std::string utf8;

        for (auto unicode : unicodes) {
            if (unicode <= 0x7F) {
                utf8 += static_cast<char>(unicode);
            } else if (unicode <= 0x7FF) {
                utf8 += static_cast<char>(0xC0 | ((unicode >> 6) & 0x1F));
                utf8 += static_cast<char>(0x80 | (unicode & 0x3F));
            } else if (unicode <= 0xFFFF) {
                utf8 += static_cast<char>(0xE0 | ((unicode >> 12) & 0x0F));
                utf8 += static_cast<char>(0x80 | ((unicode >> 6) & 0x3F));
                utf8 += static_cast<char>(0x80 | (unicode & 0x3F));
            } else if (unicode <= 0x10FFFF) {
                utf8 += static_cast<char>(0xF0 | ((unicode >> 18) & 0x07));
                utf8 += static_cast<char>(0x80 | ((unicode >> 12) & 0x3F));
                utf8 += static_cast<char>(0x80 | ((unicode >> 6) & 0x3F));
                utf8 += static_cast<char>(0x80 | (unicode & 0x3F));
            } else {
                return "";
            }
        }

        return utf8;
    }

    bool isProcessElevated() {
#if defined(OS_WINDOWS)
        bool elevated = false;
        HANDLE token  = INVALID_HANDLE_VALUE;

        if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
            TOKEN_ELEVATION elevation;
            DWORD elevationSize = sizeof(TOKEN_ELEVATION);

            if (::GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &elevationSize))
                elevated = elevation.TokenIsElevated;
        }

        if (token != INVALID_HANDLE_VALUE)
            ::CloseHandle(token);

        return elevated;
#elif defined(OS_LINUX) || defined(OS_MACOS)
        return getuid() == 0 || getuid() != geteuid();
#else
        return false;
#endif
    }

    std::optional<std::string> getEnvironmentVariable(const std::string &env) {
        auto value = std::getenv(env.c_str());

        if (value == nullptr)
            return std::nullopt;
        else
            return value;
    }

    [[nodiscard]] std::string limitStringLength(const std::string &string, size_t maxLength, bool fromBothEnds) {
        // If the string is shorter than the max length, return it as is
        if (string.size() < maxLength)
            return string;

        // If the string is longer than the max length, find the last space before the max length
        auto it = string.begin() + (fromBothEnds ? maxLength / 2 : maxLength);
        while (it != string.begin() && !std::isspace(*it)) --it;

        // If there's no space before the max length, just cut the string
        if (it == string.begin()) {
            it = string.begin() + maxLength / 2;

            // Try to find a UTF-8 character boundary
            while (it != string.begin() && (*it & 0xC0) == 0x80) --it;
        }

        // If we still didn't find a valid boundary, just return the string as is
        if (it == string.begin())
            return string;

        auto result = std::string(string.begin(), it) + "…";

        if (!fromBothEnds)
            return result;

        // If the string is longer than the max length, find the last space before the max length
        it = string.end() - 1 - maxLength / 2;
        while (it != string.end() && !std::isspace(*it)) ++it;

        // If there's no space before the max length, just cut the string
        if (it == string.end()) {
            it = string.end() - 1 - maxLength / 2;

            // Try to find a UTF-8 character boundary
            while (it != string.end() && (*it & 0xC0) == 0x80) ++it;
        }

        return result + std::string(it, string.end());
    }

    static std::optional<std::fs::path> s_fileToOpen;
    extern "C" void openFile(const char *path) {
        log::info("Opening file: {0}", path);
        s_fileToOpen = path;
    }

    std::optional<std::fs::path> getInitialFilePath() {
        return s_fileToOpen;
    }

    static AutoReset<std::map<std::fs::path, std::string>> s_fonts;
    extern "C" void registerFont(const char *fontName, const char *fontPath) {
        s_fonts->emplace(fontPath, fontName);
    }

    const std::map<std::fs::path, std::string>& getFonts() {
        return s_fonts;
    }

    namespace {

        std::string generateHexViewImpl(u64 offset, auto begin, auto end) {
            constexpr static auto HeaderLine = "Hex View  00 01 02 03 04 05 06 07  08 09 0A 0B 0C 0D 0E 0F\n";
            std::string result;

            const auto size = std::distance(begin, end);
            result.reserve(std::string(HeaderLine).size() * size / 0x10);

            result += HeaderLine;

            u64 address = offset & ~u64(0x0F);
            std::string asciiRow;
            for (auto it = begin; it != end; ++it) {
                u8 byte = *it;

                if ((address % 0x10) == 0) {
                    result += fmt::format(" {}", asciiRow);
                    result += fmt::format("\n{0:08X}  ", address);

                    asciiRow.clear();

                    if (address == (offset & ~u64(0x0F))) {
                        for (u64 i = 0; i < (offset - address); i++) {
                            result += "   ";
                            asciiRow += " ";
                        }

                        if (offset - address >= 8)
                            result += " ";

                        address = offset;
                    }
                }

                result += fmt::format("{0:02X} ", byte);
                asciiRow += std::isprint(byte) ? char(byte) : '.';
                if ((address % 0x10) == 0x07)
                    result += " ";

                address++;
            }

            if ((address % 0x10) != 0x00)
                for (u32 i = 0; i < (0x10 - (address % 0x10)); i++)
                    result += "   ";

            result += fmt::format(" {}", asciiRow);

            return result;
        }

    }

    std::string generateHexView(u64 offset, u64 size, prv::Provider *provider) {
        auto reader = prv::ProviderReader(provider);
        reader.seek(offset);
        reader.setEndAddress((offset + size) - 1);

        return generateHexViewImpl(offset, reader.begin(), reader.end());
    }

    std::string generateHexView(u64 offset, const std::vector<u8> &data) {
        return generateHexViewImpl(offset, data.begin(), data.end());
    }

    std::string formatSystemError(i32 error) {
#if defined(OS_WINDOWS)
        wchar_t *message = nullptr;
        auto wLength = FormatMessageW(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr, error,
            MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
            (wchar_t*)&message, 0,
            nullptr
        );
        ON_SCOPE_EXIT { LocalFree(message); };

        auto length = ::WideCharToMultiByte(CP_UTF8, 0, message, wLength, nullptr, 0, nullptr, nullptr);
        std::string result(length, '\x00');
        ::WideCharToMultiByte(CP_UTF8, 0, message, wLength, result.data(), length, nullptr, nullptr);

        return result;
#else
        return std::system_category().message(error);
#endif
    }


    void* getContainingModule(void* symbol) {
#if defined(OS_WINDOWS)
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(symbol, &mbi, sizeof(mbi)))
            return mbi.AllocationBase;

        return nullptr;
#elif !defined(OS_WEB)
        Dl_info info = {};
        if (dladdr(symbol, &info) == 0)
            return nullptr;

        return dlopen(info.dli_fname, RTLD_LAZY);
#else
        std::ignore = symbol;
        return nullptr;
#endif
    }

    std::optional<ImColor> blendColors(const std::optional<ImColor> &a, const std::optional<ImColor> &b) {
        if (!a.has_value() && !b.has_value())
            return std::nullopt;
        else if (a.has_value() && !b.has_value())
            return a;
        else if (!a.has_value() && b.has_value())
            return b;
        else
            return ImAlphaBlendColors(a.value(), b.value());
    }

    std::optional<std::chrono::system_clock::time_point> parseTime(std::string_view format, const std::string &timeString) {
        std::istringstream input(timeString);
        input.imbue(std::locale::classic());

        std::tm time = {};
        time.tm_isdst = -1;

        const std::string fmt(format);
        input >> std::get_time(&time, fmt.c_str());

        if (input.fail())
            return std::nullopt;

        const auto tt = std::mktime(&time);
        if (tt == static_cast<std::time_t>(-1))
            return std::nullopt;

        return std::chrono::system_clock::from_time_t(tt);
    }

    std::optional<std::string> getOSLanguage() {
        const static auto osLanguage = [] -> std::optional<std::string> {
            #if defined(OS_WINDOWS)
                const auto langId = ::GetUserDefaultUILanguage();
                std::array<wchar_t, LOCALE_NAME_MAX_LENGTH> localeName;
                if (::LCIDToLocaleName(MAKELCID(langId, SORT_DEFAULT), localeName.data(), localeName.size(), 0) > 0) {
                    return utf16ToUtf8(localeName.data());
                }

                return std::nullopt;
            #elif defined(OS_MACOS)
                const auto langs = CFLocaleCopyPreferredLanguages();
                if (langs == nullptr || CFArrayGetCount(langs) == 0)
                    return std::nullopt;

                ON_SCOPE_EXIT { CFRelease(langs); };

                const auto lang = (CFStringRef)CFArrayGetValueAtIndex(langs, 0);
                std::array<char, 256> buffer;
                if (CFStringGetCString(lang, buffer.data(), buffer.size(), kCFStringEncodingUTF8)) {
                    return std::string(buffer.data());
                }

                return std::nullopt;
            #elif defined(OS_LINUX)
                auto lang = getEnvironmentVariable("LC_ALL");
                if (!lang.has_value()) lang = getEnvironmentVariable("LC_MESSAGES");
                if (!lang.has_value()) lang = getEnvironmentVariable("LANG");

                if (lang.has_value() && !lang->empty() && *lang != "C" && *lang != "C.UTF-8") {
                    auto parts = wolv::util::splitString(*lang, ".");
                    if (!parts.empty())
                        return parts[0];
                    else
                        return lang;
                }

                return std::nullopt;
            #elif defined(OS_WEB)
                char *resultRaw = (char*)EM_ASM_PTR({
                    return stringToNewUTF8(navigator.language.length > 0 ? navigator.language : navigator.languages[0]);
                });

                std::string result(resultRaw);
                std::free(resultRaw);

                return result;
            #else
                return std::nullopt;
            #endif
        }();

        return osLanguage;
    }

    bool isSandboxed() {
        #if defined(OS_WINDOWS)
            return false;

        #elif defined(OS_MACOS)
            SecTaskRef task = SecTaskCreateFromSelf(kCFAllocatorDefault);
            if (task == nullptr)
                return false;

            CFTypeRef value = SecTaskCopyValueForEntitlement(
                task,
                CFSTR("com.apple.security.app-sandbox"),
                nullptr
            );

            CFRelease(task);

            if (value == nullptr)
                return false;

            const bool sandboxed =
                CFGetTypeID(value) == CFBooleanGetTypeID() &&
                CFBooleanGetValue(static_cast<CFBooleanRef>(value));

            CFRelease(value);
            return sandboxed;

        #elif defined(OS_LINUX)
            // Flatpak exposes this file inside the sandbox.
            if (std::filesystem::exists("/.flatpak-info"))
                return true;

            // Snap sets SNAP to the package's mounted directory.
            const char* snap = std::getenv("SNAP");
            return snap != nullptr && snap[0] != '\0';
        #elif defined(OS_WEB)
            return true;
        #else
            return false;
        #endif
    }

    extern "C" void macOSCloseButtonPressed() {
        EventCloseButtonPressed::post();
    }

    extern "C" void macosEventDataReceived(const u8 *data, size_t length) {
        EventNativeMessageReceived::post(std::vector<u8>(data, data + length));
    }

    void showErrorMessageBox(const std::string &message) {
        log::fatal("{}", message);
        #if defined(OS_WINDOWS)
            MessageBoxA(nullptr, message.c_str(), "Error", MB_ICONERROR | MB_OK);
        #elif defined (OS_MACOS)
            errorMessageMacos(message.c_str());
        #elif defined(OS_LINUX)
            if (std::system(fmt::format(R"(zenity --error --text="{}")", message).c_str()) != 0) {
                std::ignore = std::system(fmt::format(R"(notify-send -u critical -i "net.werwolv.ImHex" "Error" "{}")", message).c_str());
            }
        #elif defined(OS_WEB)
            EM_ASM({
                alert(UTF8ToString($0));
            }, message.c_str());
        #endif
    }

    void showToastMessage(const std::string &title, const std::string &message) {
        #if defined(OS_WINDOWS)
            const auto wideTitle = wolv::util::utf8ToWstring(title).value_or(L"???");
            const auto wideMessage = wolv::util::utf8ToWstring(message).value_or(L"???");

            WNDCLASS wc = { };
            wc.lpfnWndProc = DefWindowProc;
            wc.hInstance = GetModuleHandle(nullptr);
            wc.lpszClassName = L"ImHex Toast";
            RegisterClass(&wc);

            HWND hwnd = CreateWindow(
                wc.lpszClassName, L"", 0,
                0, 0, 0, 0,
                nullptr, nullptr, wc.hInstance, nullptr);

            NOTIFYICONDATA nid = { };
            nid.cbSize = sizeof(nid);
            nid.hWnd = hwnd;
            nid.uID = 1;
            nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_INFO;
            nid.uCallbackMessage = WM_USER + 1;
            nid.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
            nid.hIcon = LoadIcon(nullptr, IDI_INFORMATION);
            nid.uTimeout = 5000;
            wcsncpy(nid.szTip, L"ImHex", ARRAYSIZE(nid.szTip));
            wcsncpy(nid.szInfoTitle, wideTitle.c_str(), ARRAYSIZE(nid.szInfoTitle));
            wcsncpy(nid.szInfo, wideMessage.c_str(), ARRAYSIZE(nid.szInfo));

            nid.dwInfoFlags = NIIF_INFO;

            Shell_NotifyIcon(NIM_ADD, &nid);

            Sleep(100);

            Shell_NotifyIcon(NIM_DELETE, &nid);
            CloseWindow(hwnd);
            DestroyWindow(hwnd);
        #elif defined(OS_MACOS)
            toastMessageMacos(title.c_str(), message.c_str());
        #elif defined(OS_LINUX)
            if (std::system(fmt::format(R"(notify-send -i "net.werwolv.ImHex" "{}" "{}")", title, message).c_str()) != 0) {
                std::ignore = std::system(fmt::format(R"(zenity --info --title="{}" --text="{}")", title, message).c_str());
            }
        #elif defined(OS_WEB)
            EM_ASM({
                try {
                    const t = UTF8ToString($0);
                    const m = UTF8ToString($1);

                    if (Notification.permission === "granted") {
                        new Notification(t, { body: m });
                    } else if (Notification.permission !== "denied") {
                        Notification.requestPermission().then(function(p) {
                            if (p === "granted") {
                                new Notification(t, { body: m });
                            }
                        });
                    }
                } catch (e) {
                    console.error(e);
                }
            }, title.c_str(), message.c_str());
        #endif
    }

    #if defined(OS_LINUX) || defined(OS_MACOS)
        bool hasControllingTerminal() {
            const int fd = ::open("/dev/tty", O_RDONLY);

            if (fd == -1)
                return false;

            ::close(fd);
            return true;
        }
    #endif

}
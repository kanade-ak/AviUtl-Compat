#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace compat {

inline std::wstring last_error_message(DWORD error) {
    wchar_t* buffer = nullptr;
    const DWORD size = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        error,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&buffer),
        0,
        nullptr);

    std::wstring message;
    if (size != 0 && buffer != nullptr) {
        message.assign(buffer, size);
        while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n')) {
            message.pop_back();
        }
    } else {
        wchar_t fallback[64] = {};
        swprintf_s(fallback, L"Win32 error %lu", error);
        message = fallback;
    }

    if (buffer != nullptr) {
        LocalFree(buffer);
    }
    return message;
}

inline std::wstring module_file_name(HMODULE module) {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD written = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
        if (written == 0) {
            return {};
        }
        if (written < path.size() - 1) {
            path.resize(written);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

inline std::wstring directory_name(const std::wstring& path) {
    const size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return L".";
    }
    if (pos == 2 && path.size() >= 3 && path[1] == L':') {
        return path.substr(0, 3);
    }
    return path.substr(0, pos);
}

inline std::wstring file_name(const std::wstring& path) {
    const size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return path;
    }
    return path.substr(pos + 1);
}

inline std::wstring join_path(const std::wstring& left, const std::wstring& right) {
    if (left.empty()) {
        return right;
    }
    if (right.empty()) {
        return left;
    }
    if (left.back() == L'\\' || left.back() == L'/') {
        return left + right;
    }
    return left + L"\\" + right;
}

inline bool directory_exists(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

inline bool create_directory_tree(std::wstring path) {
    if (path.empty()) {
        return false;
    }

    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (directory_exists(path)) {
        return true;
    }

    std::wstring current;
    size_t start = 0;
    if (path.size() >= 2 && path[1] == L':') {
        current = path.substr(0, 2);
        start = 2;
    } else if (path.rfind(L"\\\\", 0) == 0) {
        const size_t server_end = path.find(L'\\', 2);
        if (server_end == std::wstring::npos) {
            return false;
        }
        const size_t share_end = path.find(L'\\', server_end + 1);
        if (share_end == std::wstring::npos) {
            return directory_exists(path);
        }
        current = path.substr(0, share_end);
        start = share_end;
    }

    while (start < path.size()) {
        while (start < path.size() && path[start] == L'\\') {
            if (current.empty() || current.back() != L'\\') {
                current.push_back(L'\\');
            }
            ++start;
        }

        const size_t next = path.find(L'\\', start);
        const std::wstring part = path.substr(start, next == std::wstring::npos ? std::wstring::npos : next - start);
        if (!part.empty()) {
            if (!current.empty() && current.back() != L'\\') {
                current.push_back(L'\\');
            }
            current += part;
            if (!directory_exists(current)) {
                if (!CreateDirectoryW(current.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
                    return false;
                }
            }
        }
        if (next == std::wstring::npos) {
            break;
        }
        start = next + 1;
    }

    return directory_exists(path);
}

inline std::string wide_to_utf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

inline std::string wide_to_acp(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_ACP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string result(size, '\0');
    WideCharToMultiByte(CP_ACP, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

inline std::wstring utf8_to_wide(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

inline std::wstring acp_bytes_to_wide(const char* bytes, int byte_count) {
    if (bytes == nullptr || byte_count <= 0) {
        return {};
    }
    const UINT ansi_cp = GetACP();
    bool has_high_bit = false;
    for (int i = 0; i < byte_count; ++i) {
        if ((static_cast<unsigned char>(bytes[i]) & 0x80) != 0) {
            has_high_bit = true;
            break;
        }
    }
    if (has_high_bit && ansi_cp != 932) {
        int sjis_size = MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, bytes, byte_count, nullptr, 0);
        if (sjis_size > 0) {
            std::wstring result(sjis_size, L'\0');
            MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, bytes, byte_count, result.data(), sjis_size);
            return result;
        }
    }
    int size = MultiByteToWideChar(CP_ACP, 0, bytes, byte_count, nullptr, 0);
    if (size <= 0) {
        size = MultiByteToWideChar(CP_UTF8, 0, bytes, byte_count, nullptr, 0);
        if (size <= 0) {
            return {};
        }
        std::wstring result(size, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, bytes, byte_count, result.data(), size);
        return result;
    }
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_ACP, 0, bytes, byte_count, result.data(), size);
    return result;
}

inline std::string acp_bytes_to_utf8(const char* bytes, int byte_count) {
    return wide_to_utf8(acp_bytes_to_wide(bytes, byte_count));
}

inline std::string json_escape_utf8(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 16);
    for (unsigned char c : text) {
        switch (c) {
        case '\\':
            out += "\\\\";
            break;
        case '"':
            out += "\\\"";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                char buffer[8] = {};
                snprintf(buffer, sizeof(buffer), "\\u%04x", c);
                out += buffer;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

inline std::string json_string_utf8(const std::string& text) {
    return "\"" + json_escape_utf8(text) + "\"";
}

inline std::string json_string_wide(const std::wstring& text) {
    return json_string_utf8(wide_to_utf8(text));
}

inline int hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

inline std::string bytes_to_hex(const uint8_t* data, size_t size) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string result;
    result.resize(size * 2);
    for (size_t i = 0; i < size; ++i) {
        result[i * 2] = kHex[(data[i] >> 4) & 0x0f];
        result[i * 2 + 1] = kHex[data[i] & 0x0f];
    }
    return result;
}

inline std::string bytes_to_hex(const std::vector<uint8_t>& bytes) {
    return bytes.empty() ? std::string() : bytes_to_hex(bytes.data(), bytes.size());
}

inline bool hex_to_bytes(const std::string& hex, std::vector<uint8_t>& bytes) {
    if ((hex.size() % 2) != 0) {
        return false;
    }
    bytes.clear();
    bytes.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        const int hi = hex_value(hex[i]);
        const int lo = hex_value(hex[i + 1]);
        if (hi < 0 || lo < 0) {
            bytes.clear();
            return false;
        }
        bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
}

inline bool write_file_utf8(const std::wstring& path, const std::string& text, bool append) {
    const DWORD disposition = append ? OPEN_ALWAYS : CREATE_ALWAYS;
    HANDLE file = CreateFileW(
        path.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ,
        nullptr,
        disposition,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    DWORD written = 0;
    const BOOL ok = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    CloseHandle(file);
    return ok != FALSE && written == text.size();
}

inline std::wstring hex_u16(uint16_t value) {
    wchar_t buffer[16] = {};
    swprintf_s(buffer, L"0x%04x", value);
    return buffer;
}

} // namespace compat

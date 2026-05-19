#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <mmreg.h>
#include <shellapi.h>

#include "plugin2.h"
#include "input2.h"
#include "output2.h"
#include "module2.h"
#include "logger2.h"
#include "config2.h"

#include "CompatProtocol.h"
#include "PeReader.h"
#include "WinUtil.h"

#include <algorithm>
#include <cstdlib>
#include <locale>
#include <map>
#include <sstream>
#include <memory>
#include <string>
#include <vector>

namespace {

HMODULE g_module = nullptr;
LOG_HANDLE* g_logger = nullptr;
CONFIG_HANDLE* g_config = nullptr;
HOST_APP_TABLE* g_host = nullptr;
bool g_t_familiar_color_valid = false;
double g_t_familiar_r = 0.0;
double g_t_familiar_g = 0.0;
double g_t_familiar_b = 0.0;
SRWLOCK g_t_familiar_lock = SRWLOCK_INIT;

struct TFamiliarBackgroundState {
    bool valid = false;
    int width = 0;
    int height = 0;
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    std::vector<uint8_t> pixels;
    std::vector<std::wstring> set_color_tokens;
};

TFamiliarBackgroundState g_t_familiar_background;

std::wstring g_plugin_dir;
std::wstring g_logs_dir;
std::wstring g_legacy_plugins_dir;
std::wstring g_legacy_script_dir;
std::wstring g_script_root_dir;
std::wstring g_script_sync_dir;

COMMON_PLUGIN_TABLE g_common_plugin_table = {
    L"AviUtl1Compat",
    L"AviUtl1Compat 32bit DLL compatibility host foundation version 0.1.0"
};

void EnsureLayout();
void LogInfo(const std::wstring& message);
void LogWarn(const std::wstring& message);

struct ProbeMetadata {
    bool ok = false;
    int flag = 0;
    std::wstring plugin_path;
    std::wstring name;
    std::wstring information;
    std::vector<std::wstring> filefilter_items;
    std::string raw_json;
    std::string error;
};

struct OutputProbeMetadata {
    bool ok = false;
    int flag = 0;
    int config_size = 0;
    std::wstring plugin_path;
    std::wstring name;
    std::wstring information;
    std::vector<std::wstring> filefilter_items;
    std::string raw_json;
    std::string error;
};

struct RegisteredInputPlugin {
    INPUT_PLUGIN_TABLE table = {};
    int slot = -1;
    std::wstring plugin_path;
    std::wstring legacy_name;
    std::wstring name;
    std::wstring filefilter;
    std::wstring information;
};

struct RegisteredOutputPlugin {
    OUTPUT_PLUGIN_TABLE table = {};
    int slot = -1;
    std::wstring plugin_path;
    std::wstring legacy_name;
    std::wstring name;
    std::wstring filefilter;
    std::wstring information;
    std::wstring config_text;
};

struct LegacyScriptDllModule {
    std::wstring module_name;
    std::wstring dll_path;
};

struct BrokerInputSession {
    RegisteredInputPlugin* plugin = nullptr;
    PROCESS_INFORMATION process = {};
    HANDLE stdin_write = nullptr;
    HANDLE stdout_read = nullptr;
    std::string pending_stdout;
    std::vector<uint8_t> video_format;
    std::vector<uint8_t> audio_format;
    int info_flag = 0;
    int rate = 0;
    int scale = 0;
    int frame_count = 0;
    int audio_sample_count = 0;
    bool has_info = false;
    bool failed = false;
    std::wstring failure_reason;
    CRITICAL_SECTION lock = {};
    bool lock_initialized = false;
};

struct BrokerOutputRun {
    RegisteredOutputPlugin* plugin = nullptr;
    PROCESS_INFORMATION process = {};
    HANDLE stdin_write = nullptr;
    HANDLE stdout_read = nullptr;
    std::string pending_stdout;
};

void MarkBrokerSessionFailed(BrokerInputSession* session, const std::wstring& reason);

constexpr int kMaxInputPluginSlots = 16;
constexpr int kMaxOutputPluginSlots = 16;
volatile LONG g_mapping_counter = 0;
std::vector<std::unique_ptr<RegisteredInputPlugin>> g_registered_inputs;
std::vector<std::unique_ptr<RegisteredOutputPlugin>> g_registered_outputs;
std::vector<BrokerInputSession*> g_active_sessions;
SRWLOCK g_active_sessions_lock = SRWLOCK_INIT;

std::string JsonArray(const std::vector<std::string>& values) {
    std::ostringstream json;
    json << "[";
    for (size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            json << ", ";
        }
        json << compat::json_string_utf8(values[i]);
    }
    json << "]";
    return json.str();
}

bool HasExport(const compat::PeImageInfo& info, const char* name) {
    for (const auto& value : info.exports) {
        if (value == name) {
            return true;
        }
    }
    return false;
}

void SkipJsonWhitespace(const std::string& json, size_t& pos) {
    while (pos < json.size()) {
        const char c = json[pos];
        if (c != ' ' && c != '\r' && c != '\n' && c != '\t') {
            break;
        }
        ++pos;
    }
}

bool ParseJsonStringAt(const std::string& json, size_t& pos, std::string& value) {
    SkipJsonWhitespace(json, pos);
    if (pos >= json.size() || json[pos] != '"') {
        return false;
    }
    ++pos;
    value.clear();
    while (pos < json.size()) {
        const char c = json[pos++];
        if (c == '"') {
            return true;
        }
        if (c != '\\') {
            value.push_back(c);
            continue;
        }
        if (pos >= json.size()) {
            return false;
        }
        const char escaped = json[pos++];
        switch (escaped) {
        case '"':
        case '\\':
        case '/':
            value.push_back(escaped);
            break;
        case 'b':
            value.push_back('\b');
            break;
        case 'f':
            value.push_back('\f');
            break;
        case 'n':
            value.push_back('\n');
            break;
        case 'r':
            value.push_back('\r');
            break;
        case 't':
            value.push_back('\t');
            break;
        case 'u':
            // The broker currently emits UTF-8 directly for non-ASCII text. Keep
            // escaped unicode rare cases readable enough for diagnostics.
            if (pos + 4 <= json.size()) {
                value += "\\u";
                value.append(json, pos, 4);
                pos += 4;
            }
            break;
        default:
            value.push_back(escaped);
            break;
        }
    }
    return false;
}

bool FindJsonValue(const std::string& json, const char* key, size_t& value_pos) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t key_pos = json.find(needle);
    if (key_pos == std::string::npos) {
        return false;
    }
    key_pos += needle.size();
    SkipJsonWhitespace(json, key_pos);
    if (key_pos >= json.size() || json[key_pos] != ':') {
        return false;
    }
    value_pos = key_pos + 1;
    SkipJsonWhitespace(json, value_pos);
    return true;
}

bool ReadJsonBool(const std::string& json, const char* key, bool& value) {
    size_t pos = 0;
    if (!FindJsonValue(json, key, pos)) {
        return false;
    }
    if (json.compare(pos, 4, "true") == 0) {
        value = true;
        return true;
    }
    if (json.compare(pos, 5, "false") == 0) {
        value = false;
        return true;
    }
    return false;
}

bool ReadJsonInt(const std::string& json, const char* key, int& value) {
    size_t pos = 0;
    if (!FindJsonValue(json, key, pos)) {
        return false;
    }
    char* end = nullptr;
    value = static_cast<int>(strtol(json.c_str() + pos, &end, 10));
    return end != json.c_str() + pos;
}

bool ReadJsonDouble(const std::string& json, const char* key, double& value) {
    size_t pos = 0;
    if (!FindJsonValue(json, key, pos)) {
        return false;
    }
    char* end = nullptr;
    value = strtod(json.c_str() + pos, &end);
    return end != json.c_str() + pos;
}

bool ReadJsonString(const std::string& json, const char* key, std::wstring& value) {
    size_t pos = 0;
    std::string utf8;
    if (!FindJsonValue(json, key, pos) || !ParseJsonStringAt(json, pos, utf8)) {
        return false;
    }
    value = compat::utf8_to_wide(utf8);
    return true;
}

bool ReadJsonStringUtf8(const std::string& json, const char* key, std::string& value) {
    size_t pos = 0;
    return FindJsonValue(json, key, pos) && ParseJsonStringAt(json, pos, value);
}

bool ReadJsonStringArray(const std::string& json, const char* key, std::vector<std::wstring>& values) {
    size_t pos = 0;
    if (!FindJsonValue(json, key, pos) || pos >= json.size() || json[pos] != '[') {
        return false;
    }

    ++pos;
    values.clear();
    for (;;) {
        SkipJsonWhitespace(json, pos);
        if (pos >= json.size()) {
            return false;
        }
        if (json[pos] == ']') {
            ++pos;
            return true;
        }

        std::string item;
        if (!ParseJsonStringAt(json, pos, item)) {
            return false;
        }
        values.push_back(compat::utf8_to_wide(item));

        SkipJsonWhitespace(json, pos);
        if (pos < json.size() && json[pos] == ',') {
            ++pos;
            continue;
        }
        if (pos < json.size() && json[pos] == ']') {
            ++pos;
            return true;
        }
        return false;
    }
}

DWORD FourCC(char a, char b, char c, char d) {
    return static_cast<DWORD>(static_cast<unsigned char>(a)) |
        (static_cast<DWORD>(static_cast<unsigned char>(b)) << 8) |
        (static_cast<DWORD>(static_cast<unsigned char>(c)) << 16) |
        (static_cast<DWORD>(static_cast<unsigned char>(d)) << 24);
}

std::wstring BuildMultiSz(const std::vector<std::wstring>& items) {
    std::wstring result;
    for (const auto& item : items) {
        result += item;
        result.push_back(L'\0');
    }
    result.push_back(L'\0');
    return result;
}

std::wstring BuildLegacyDisplayName(const std::wstring& name) {
    constexpr wchar_t kLegacyPrefix[] = L"[\u7121\u5370]";
    if (name.rfind(kLegacyPrefix, 0) == 0) {
        return name;
    }
    return std::wstring(kLegacyPrefix) + name;
}

std::wstring NormalizeLegacyOutputName(const std::wstring& plugin_path, const std::wstring& name) {
    const std::wstring file = compat::file_name(plugin_path);
    if (_wcsicmp(file.c_str(), L"x264guiEx.auo") == 0 && name.find(L"?? x264 ??(GUI) Ex") != std::wstring::npos) {
        return L"\u62e1\u5f35 x264 \u51fa\u529b(GUI) Ex";
    }
    return name;
}

std::wstring NormalizeLegacyOutputInformation(const std::wstring& plugin_path, const std::wstring& information) {
    const std::wstring file = compat::file_name(plugin_path);
    if (_wcsicmp(file.c_str(), L"x264guiEx.auo") == 0 && information.find(L"?? x264 ??(GUI) Ex") != std::wstring::npos) {
        std::wstring version = L"4.09";
        const size_t pos = information.find(L"(x264guiEx)");
        if (pos != std::wstring::npos) {
            const std::wstring tail = information.substr(pos + wcslen(L"(x264guiEx)"));
            if (!tail.empty()) {
                version = tail;
                while (!version.empty() && version.front() == L' ') {
                    version.erase(version.begin());
                }
            }
        }
        return L"\u62e1\u5f35 x264 \u51fa\u529b(GUI) Ex (x264guiEx) " + version;
    }
    return information;
}

std::wstring SafeConfigFileName(const std::wstring& plugin_path) {
    std::wstring name = compat::file_name(plugin_path);
    for (wchar_t& c : name) {
        switch (c) {
        case L'<':
        case L'>':
        case L':':
        case L'"':
        case L'/':
        case L'\\':
        case L'|':
        case L'?':
        case L'*':
            c = L'_';
            break;
        default:
            break;
        }
    }
    return name + L".config.bin";
}

std::wstring OutputConfigBlobPath(const RegisteredOutputPlugin* plugin) {
    EnsureLayout();
    if (plugin == nullptr) {
        return {};
    }
    return compat::join_path(compat::join_path(g_plugin_dir, L"Legacy\\Config"), SafeConfigFileName(plugin->plugin_path));
}

std::wstring QuoteCommandLineArg(const std::wstring& value) {
    std::wstring quoted = L"\"";
    size_t slash_count = 0;
    for (wchar_t c : value) {
        if (c == L'\\') {
            ++slash_count;
            continue;
        }
        if (c == L'"') {
            quoted.append(slash_count * 2 + 1, L'\\');
            quoted.push_back(c);
            slash_count = 0;
            continue;
        }
        quoted.append(slash_count, L'\\');
        slash_count = 0;
        quoted.push_back(c);
    }
    quoted.append(slash_count * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

std::vector<std::string> SplitCommand(const std::string& line) {
    std::vector<std::string> args;
    size_t pos = 0;
    while (pos < line.size()) {
        while (pos < line.size() && line[pos] == ' ') {
            ++pos;
        }
        if (pos >= line.size()) {
            break;
        }
        const size_t next = line.find(' ', pos);
        args.push_back(line.substr(pos, next == std::string::npos ? std::string::npos : next - pos));
        if (next == std::string::npos) {
            break;
        }
        pos = next + 1;
    }
    return args;
}

bool ParseIntArg(const std::vector<std::string>& args, size_t index, int& value) {
    if (index >= args.size()) {
        return false;
    }
    char* end = nullptr;
    long parsed = strtol(args[index].c_str(), &end, 10);
    if (end == args[index].c_str() || *end != '\0') {
        return false;
    }
    value = static_cast<int>(parsed);
    return true;
}

std::wstring AppDataRoot() {
    if (g_config != nullptr && g_config->app_data_path != nullptr && g_config->app_data_path[0] != L'\0') {
        return g_config->app_data_path;
    }
    return compat::directory_name(compat::directory_name(g_plugin_dir));
}

bool IsLegacyScriptDefinitionExtension(const std::wstring& path) {
    const std::wstring file = compat::file_name(path);
    const size_t dot = file.find_last_of(L'.');
    if (dot == std::wstring::npos) {
        return false;
    }
    const std::wstring ext = file.substr(dot);
    return _wcsicmp(ext.c_str(), L".anm") == 0 ||
        _wcsicmp(ext.c_str(), L".anm2") == 0 ||
        _wcsicmp(ext.c_str(), L".obj") == 0 ||
        _wcsicmp(ext.c_str(), L".obj2") == 0 ||
        _wcsicmp(ext.c_str(), L".cam") == 0 ||
        _wcsicmp(ext.c_str(), L".cam2") == 0 ||
        _wcsicmp(ext.c_str(), L".scn") == 0 ||
        _wcsicmp(ext.c_str(), L".scn2") == 0 ||
        _wcsicmp(ext.c_str(), L".tra") == 0 ||
        _wcsicmp(ext.c_str(), L".tra2") == 0;
}

bool IsLegacyScriptSidecarExtension(const std::wstring& path) {
    const std::wstring file = compat::file_name(path);
    const size_t dot = file.find_last_of(L'.');
    if (dot == std::wstring::npos) {
        return false;
    }
    const std::wstring ext = file.substr(dot);
    return _wcsicmp(ext.c_str(), L".lua") == 0;
}

bool IsLegacyScriptDllExtension(const std::wstring& path) {
    const std::wstring file = compat::file_name(path);
    const size_t dot = file.find_last_of(L'.');
    if (dot == std::wstring::npos) {
        return false;
    }
    const std::wstring ext = file.substr(dot);
    if (_wcsicmp(ext.c_str(), L".dll") != 0) {
        return false;
    }
    return _wcsicmp(file.c_str(), L"lua51.dll") != 0 &&
        _wcsicmp(file.c_str(), L"VCOMP90.DLL") != 0;
}

bool ReadBinaryFile(const std::wstring& path, std::vector<uint8_t>& bytes, std::wstring& error) {
    bytes.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"CreateFileW(read) failed: " + compat::last_error_message(GetLastError());
        return false;
    }

    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > INT_MAX) {
        error = L"GetFileSizeEx failed or file is too large";
        CloseHandle(file);
        return false;
    }

    bytes.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    const BOOL ok = bytes.empty() || ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr);
    CloseHandle(file);
    if (!ok || read != bytes.size()) {
        error = L"ReadFile failed: " + compat::last_error_message(GetLastError());
        bytes.clear();
        return false;
    }
    return true;
}

bool WriteBinaryFile(const std::wstring& path, const std::vector<uint8_t>& bytes, std::wstring& error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"CreateFileW(write) failed: " + compat::last_error_message(GetLastError());
        return false;
    }

    DWORD written = 0;
    const BOOL ok = bytes.empty() || WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    CloseHandle(file);
    if (!ok || written != bytes.size()) {
        error = L"WriteFile failed: " + compat::last_error_message(GetLastError());
        return false;
    }
    return true;
}

bool DecodeScriptText(const std::vector<uint8_t>& bytes, std::wstring& text, bool& utf8, bool& bom) {
    text.clear();
    utf8 = false;
    bom = false;
    if (bytes.empty()) {
        utf8 = true;
        return true;
    }

    size_t offset = 0;
    if (bytes.size() >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf) {
        offset = 3;
        bom = true;
    }

    const char* data = reinterpret_cast<const char*>(bytes.data() + offset);
    const int size = static_cast<int>(bytes.size() - offset);
    int wide_size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, size, nullptr, 0);
    if (wide_size > 0) {
        text.resize(static_cast<size_t>(wide_size));
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, size, text.data(), wide_size);
        utf8 = true;
        return true;
    }

    wide_size = MultiByteToWideChar(932, 0, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), nullptr, 0);
    if (wide_size <= 0) {
        return false;
    }
    text.resize(static_cast<size_t>(wide_size));
    MultiByteToWideChar(932, 0, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), text.data(), wide_size);
    return true;
}

bool EncodeScriptText(const std::wstring& text, bool utf8, bool bom, std::vector<uint8_t>& bytes) {
    bytes.clear();
    const UINT codepage = utf8 ? CP_UTF8 : 932;
    const int size = WideCharToMultiByte(codepage, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size == 0 && !text.empty()) {
        return false;
    }
    if (utf8 && bom) {
        bytes.push_back(0xef);
        bytes.push_back(0xbb);
        bytes.push_back(0xbf);
    }
    const size_t start = bytes.size();
    bytes.resize(start + static_cast<size_t>(size));
    if (size > 0) {
        WideCharToMultiByte(codepage, 0, text.data(), static_cast<int>(text.size()), reinterpret_cast<char*>(bytes.data() + start), size, nullptr, nullptr);
    }
    return true;
}

bool IsLuaSpace(wchar_t ch) {
    return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
}

size_t FindLuaMatchingParen(const std::wstring& text, size_t open) {
    if (open >= text.size() || text[open] != L'(') {
        return std::wstring::npos;
    }

    int depth = 1;
    wchar_t quote = 0;
    bool escape = false;
    for (size_t i = open + 1; i < text.size(); ++i) {
        const wchar_t ch = text[i];
        if (quote != 0) {
            if (escape) {
                escape = false;
            } else if (ch == L'\\') {
                escape = true;
            } else if (ch == quote) {
                quote = 0;
            }
            continue;
        }

        if (ch == L'"' || ch == L'\'') {
            quote = ch;
        } else if (ch == L'(') {
            ++depth;
        } else if (ch == L')') {
            --depth;
            if (depth == 0) {
                return i;
            }
        }
    }
    return std::wstring::npos;
}

bool HasLuaTopLevelComma(const std::wstring& text, size_t start, size_t end) {
    int depth = 0;
    wchar_t quote = 0;
    bool escape = false;
    for (size_t i = start; i < end && i < text.size(); ++i) {
        const wchar_t ch = text[i];
        if (quote != 0) {
            if (escape) {
                escape = false;
            } else if (ch == L'\\') {
                escape = true;
            } else if (ch == quote) {
                quote = 0;
            }
            continue;
        }

        if (ch == L'"' || ch == L'\'') {
            quote = ch;
        } else if (ch == L'(' || ch == L'{' || ch == L'[') {
            ++depth;
        } else if ((ch == L')' || ch == L'}' || ch == L']') && depth > 0) {
            --depth;
        } else if (ch == L',' && depth == 0) {
            return true;
        }
    }
    return false;
}

std::wstring TrimLuaExpression(const std::wstring& text, size_t start, size_t end) {
    while (start < end && IsLuaSpace(text[start])) {
        ++start;
    }
    while (end > start && IsLuaSpace(text[end - 1])) {
        --end;
    }
    return text.substr(start, end - start);
}

void NormalizeLegacyScriptPixelDataApi(std::wstring& text) {
    constexpr wchar_t kGetPixelData[] = L"obj.getpixeldata";
    constexpr wchar_t kPutPixelData[] = L"obj.putpixeldata";

    size_t pos = 0;
    while ((pos = text.find(kGetPixelData, pos)) != std::wstring::npos) {
        size_t open = pos + wcslen(kGetPixelData);
        while (open < text.size() && IsLuaSpace(text[open])) {
            ++open;
        }
        if (open >= text.size() || text[open] != L'(') {
            pos += wcslen(kGetPixelData);
            continue;
        }

        const size_t close = FindLuaMatchingParen(text, open);
        if (close == std::wstring::npos) {
            pos = open + 1;
            continue;
        }
        const std::wstring arg = TrimLuaExpression(text, open + 1, close);
        if (arg.empty()) {
            text.replace(open, close - open + 1, L"(\"object\",\"bgra\")");
            pos = open + 17;
            continue;
        }
        if (!HasLuaTopLevelComma(text, open + 1, close)) {
            const std::wstring replacement = L"(" + arg + L",\"bgra\")";
            text.replace(open, close - open + 1, replacement);
            pos = open + replacement.size();
            continue;
        }
        pos = close + 1;
    }

    pos = 0;
    while ((pos = text.find(kPutPixelData, pos)) != std::wstring::npos) {
        size_t open = pos + wcslen(kPutPixelData);
        while (open < text.size() && IsLuaSpace(text[open])) {
            ++open;
        }
        if (open >= text.size() || text[open] != L'(') {
            pos += wcslen(kPutPixelData);
            continue;
        }

        const size_t close = FindLuaMatchingParen(text, open);
        if (close == std::wstring::npos) {
            pos = open + 1;
            continue;
        }
        if (HasLuaTopLevelComma(text, open + 1, close)) {
            pos = close + 1;
            continue;
        }

        const std::wstring arg = TrimLuaExpression(text, open + 1, close);
        if (arg.empty()) {
            pos = close + 1;
            continue;
        }

        const std::wstring replacement = L"(\"object\"," + arg + L",w,h,\"bgra\")";
        text.replace(open, close - open + 1, replacement);
        pos = open + replacement.size();
    }

    constexpr wchar_t kEmptyColorCheck[] = L"if col==\"\" then";
    constexpr wchar_t kNilOrEmptyColorCheck[] = L"if col==nil or col==\"\" then";
    pos = 0;
    while ((pos = text.find(kEmptyColorCheck, pos)) != std::wstring::npos) {
        text.replace(pos, wcslen(kEmptyColorCheck), kNilOrEmptyColorCheck);
        pos += wcslen(kNilOrEmptyColorCheck);
    }
}

void PrefixLegacyScriptNames(std::wstring& text) {
    constexpr wchar_t kLegacyPrefix[] = L"[\u7121\u5370]";
    size_t line_start = 0;
    while (line_start < text.size()) {
        size_t line_end = text.find_first_of(L"\r\n", line_start);
        if (line_end == std::wstring::npos) {
            line_end = text.size();
        }
        if (line_end > line_start + 1 && text[line_start] == L'@') {
            const size_t name_start = line_start + 1;
            if (text.compare(name_start, wcslen(kLegacyPrefix), kLegacyPrefix) != 0) {
                text.insert(name_start, kLegacyPrefix);
                line_end += wcslen(kLegacyPrefix);
            }
        }
        line_start = line_end;
        while (line_start < text.size() && (text[line_start] == L'\r' || text[line_start] == L'\n')) {
            ++line_start;
        }
    }
}

std::wstring MakeUniqueLegacyScriptEffectKey(std::map<std::wstring, int>& used_effect_keys, const std::wstring& key) {
    auto inserted = used_effect_keys.emplace(key, 1);
    if (inserted.second) {
        return key;
    }

    int serial = ++inserted.first->second;
    for (;;) {
        const std::wstring candidate = key + L" (" + std::to_wstring(serial) + L")";
        if (used_effect_keys.emplace(candidate, 1).second) {
            return candidate;
        }
        ++serial;
        inserted.first->second = serial;
    }
}

void EnsureUniqueLegacyScriptSectionNames(std::wstring& text, std::map<std::wstring, int>& used_effect_keys) {
    size_t line_start = 0;
    while (line_start < text.size()) {
        size_t line_end = text.find_first_of(L"\r\n", line_start);
        if (line_end == std::wstring::npos) {
            line_end = text.size();
        }
        if (line_end > line_start + 1 && text[line_start] == L'@') {
            const size_t name_start = line_start + 1;
            const std::wstring key = text.substr(name_start, line_end - name_start);
            const std::wstring unique_key = MakeUniqueLegacyScriptEffectKey(used_effect_keys, key);
            if (unique_key != key) {
                text.replace(name_start, key.size(), unique_key);
                line_end += unique_key.size() - key.size();
            }
        }
        line_start = line_end;
        while (line_start < text.size() && (text[line_start] == L'\r' || text[line_start] == L'\n')) {
            ++line_start;
        }
    }
}

bool HasLegacyScriptSections(const std::wstring& text) {
    size_t line_start = 0;
    while (line_start < text.size()) {
        size_t line_end = text.find_first_of(L"\r\n", line_start);
        if (line_end == std::wstring::npos) {
            line_end = text.size();
        }
        if (line_end > line_start + 1 && text[line_start] == L'@') {
            return true;
        }
        line_start = line_end;
        while (line_start < text.size() && (text[line_start] == L'\r' || text[line_start] == L'\n')) {
            ++line_start;
        }
    }
    return false;
}

bool LegacyScriptFileNameStartsAt(const std::wstring& relative_path) {
    const std::wstring file = compat::file_name(relative_path);
    return !file.empty() && file.front() == L'@';
}

std::wstring BuildLegacyScriptFileDisplayName(const std::wstring& name, bool multi_script_file) {
    constexpr wchar_t kLegacyPrefix[] = L"[\u7121\u5370]";
    std::wstring result = name;
    size_t prefix_pos = 0;
    if (!result.empty() && result.front() == L'@') {
        prefix_pos = 1;
    } else if (multi_script_file) {
        result.insert(result.begin(), L'@');
        prefix_pos = 1;
    }
    if (result.compare(prefix_pos, wcslen(kLegacyPrefix), kLegacyPrefix) != 0) {
        result.insert(prefix_pos, kLegacyPrefix);
    }
    return result;
}

std::wstring LegacyScriptTargetExtension(const std::wstring& ext) {
    if (_wcsicmp(ext.c_str(), L".anm") == 0 || _wcsicmp(ext.c_str(), L".anm2") == 0) {
        return L".anm2";
    }
    if (_wcsicmp(ext.c_str(), L".obj") == 0 || _wcsicmp(ext.c_str(), L".obj2") == 0) {
        return L".obj2";
    }
    if (_wcsicmp(ext.c_str(), L".cam") == 0 || _wcsicmp(ext.c_str(), L".cam2") == 0) {
        return L".cam2";
    }
    if (_wcsicmp(ext.c_str(), L".scn") == 0 || _wcsicmp(ext.c_str(), L".scn2") == 0) {
        return L".scn2";
    }
    if (_wcsicmp(ext.c_str(), L".tra") == 0 || _wcsicmp(ext.c_str(), L".tra2") == 0) {
        return L".tra2";
    }
    return ext;
}

std::wstring NormalizeLegacyScriptDefinitionTargetName(std::wstring name) {
    const size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos) {
        return name;
    }
    return name.substr(0, dot) + LegacyScriptTargetExtension(name.substr(dot));
}

void SanitizeScriptPathPart(std::wstring& value) {
    for (wchar_t& c : value) {
        switch (c) {
        case L'<':
        case L'>':
        case L':':
        case L'"':
        case L'|':
        case L'?':
        case L'*':
            c = L'_';
            break;
        default:
            break;
        }
    }
    while (!value.empty() && (value.back() == L' ' || value.back() == L'.')) {
        value.pop_back();
    }
    if (value.empty()) {
        value = L"_";
    }
}

std::vector<std::wstring> SplitLegacyRelativePath(const std::wstring& relative_path) {
    std::vector<std::wstring> parts;
    size_t start = 0;
    while (start < relative_path.size()) {
        const size_t sep = relative_path.find_first_of(L"\\/", start);
        std::wstring part = sep == std::wstring::npos ? relative_path.substr(start) : relative_path.substr(start, sep - start);
        if (!part.empty()) {
            SanitizeScriptPathPart(part);
            parts.push_back(part);
        }
        if (sep == std::wstring::npos) {
            break;
        }
        start = sep + 1;
    }
    return parts;
}

std::wstring BuildLegacyScriptTargetFileName(std::wstring file, bool definition_file, bool multi_script_file) {
    bool source_file_starts_at = false;
    if (!file.empty() && file.front() == L'@') {
        source_file_starts_at = true;
        file.erase(file.begin());
    }
    SanitizeScriptPathPart(file);
    if (!definition_file) {
        return file;
    }
    file = NormalizeLegacyScriptDefinitionTargetName(file);
    return BuildLegacyScriptFileDisplayName(file, multi_script_file || source_file_starts_at);
}

std::wstring BuildLegacyScriptTargetFileNameFromRelativePath(const std::wstring& relative_path, bool definition_file, bool multi_script_file = false) {
    if (!definition_file) {
        return BuildLegacyScriptTargetFileName(compat::file_name(relative_path), false, false);
    }

    std::vector<std::wstring> parts = SplitLegacyRelativePath(relative_path);
    if (parts.empty()) {
        return BuildLegacyScriptTargetFileName(relative_path, definition_file, multi_script_file);
    }

    std::wstring file = parts.back();
    parts.pop_back();
    if (definition_file && !file.empty() && file.front() == L'@') {
        file.erase(file.begin());
    }
    while (!parts.empty()) {
        file = parts.back() + L"_" + file;
        parts.pop_back();
    }
    return BuildLegacyScriptTargetFileName(file, definition_file, multi_script_file);
}

std::wstring BuildLegacyScriptTargetPath(const std::wstring& relative_path, bool definition_file, bool multi_script_file = false) {
    return compat::join_path(g_script_sync_dir, BuildLegacyScriptTargetFileNameFromRelativePath(relative_path, definition_file, multi_script_file));
}

std::wstring EnsureUniqueLegacySingleScriptTargetPath(const std::wstring& target_path, std::map<std::wstring, int>& used_effect_keys) {
    const std::wstring directory = compat::directory_name(target_path);
    std::wstring file_name = compat::file_name(target_path);
    const size_t dot = file_name.find_last_of(L'.');
    const std::wstring extension = dot == std::wstring::npos ? std::wstring() : file_name.substr(dot);
    std::wstring stem = dot == std::wstring::npos ? file_name : file_name.substr(0, dot);
    const bool starts_at = !stem.empty() && stem.front() == L'@';
    if (starts_at) {
        stem.erase(stem.begin());
    }

    const std::wstring unique_stem = MakeUniqueLegacyScriptEffectKey(used_effect_keys, stem);
    if (unique_stem == stem) {
        return target_path;
    }

    return compat::join_path(directory, (starts_at ? L"@" : L"") + unique_stem + extension);
}

std::wstring FileStem(const std::wstring& file_name) {
    const size_t dot = file_name.find_last_of(L'.');
    return dot == std::wstring::npos ? file_name : file_name.substr(0, dot);
}

std::string GenerateLuaModuleWrapper(const std::wstring& module_name) {
    const std::string name = compat::wide_to_utf8(module_name);
    if (name == "T_Familiar_Module") {
        return
            "local compat = obj.module(\"AviUtl1Compat\")\n"
            "local M = {}\n"
            "local function save_color(r,g,b)\n"
            "  if r ~= nil then M._r,M._g,M._b = r,g,b end\n"
            "  return r,g,b\n"
            "end\n"
            "function M.SetColor(data,w,h,x,y,ww,hh,show,col,lw)\n"
            "  local r,g,b = compat.lua_module_call_pixel(\"T_Familiar_Module\",\"SetColor\",data,w,h,\"n\",x,\"n\",y,\"n\",ww,\"n\",hh,\"b\",show,\"n\",col,\"n\",lw)\n"
            "  return save_color(r,g,b)\n"
            "end\n"
            "function M.Familiar(data,w,h,p,l,cks,ckv)\n"
            "  local r,g,b = compat.lua_module_call_pixel(\"T_Familiar_Module\",\"Familiar\",data,w,h,\"n\",p,\"n\",l,\"n\",cks,\"n\",ckv)\n"
            "  return save_color(r,g,b)\n"
            "end\n"
            "function M.GetColor()\n"
            "  if M._r ~= nil then return M._r,M._g,M._b end\n"
            "  return save_color(compat.lua_module_call(\"T_Familiar_Module\",\"GetColor\"))\n"
            "end\n"
            "_G.T_Familiar_Module = M\n"
            "return M\n";
    }

    return
        "local compat = obj.module(\"AviUtl1Compat\")\n"
        "local module_name = " + compat::json_string_utf8(name) + "\n"
        "local unpack_args = table.unpack or unpack\n"
        "local M = {}\n"
        "local function append_arg(tokens, value)\n"
        "  local t = type(value)\n"
        "  if t == \"boolean\" then\n"
        "    tokens[#tokens+1] = \"b\"; tokens[#tokens+1] = value\n"
        "  elseif t == \"string\" then\n"
        "    tokens[#tokens+1] = \"s\"; tokens[#tokens+1] = value\n"
        "  elseif t == \"nil\" then\n"
        "    tokens[#tokens+1] = \"nil\"; tokens[#tokens+1] = 0\n"
        "  else\n"
        "    tokens[#tokens+1] = \"n\"; tokens[#tokens+1] = tonumber(value) or 0\n"
        "  end\n"
        "end\n"
        "local function append_range(tokens, args, first)\n"
        "  for i = first, #args do append_arg(tokens, args[i]) end\n"
        "end\n"
        "local function invoke(name, ...)\n"
        "  local args = {...}\n"
        "  local tokens = {}\n"
        "  if type(args[1]) == \"userdata\" and type(args[2]) == \"userdata\" and type(args[3]) == \"number\" and type(args[4]) == \"number\" then\n"
        "    append_range(tokens, args, 5)\n"
        "    return compat.lua_module_call_pixel2(module_name, name, args[1], args[2], args[3], args[4], unpack_args(tokens))\n"
        "  elseif type(args[1]) == \"userdata\" and type(args[2]) == \"number\" and type(args[3]) == \"number\" then\n"
        "    append_range(tokens, args, 4)\n"
        "    return compat.lua_module_call_pixel(module_name, name, args[1], args[2], args[3], unpack_args(tokens))\n"
        "  else\n"
        "    append_range(tokens, args, 1)\n"
        "    return compat.lua_module_call(module_name, name, unpack_args(tokens))\n"
        "  end\n"
        "end\n"
        "setmetatable(M, { __index = function(t, key)\n"
        "  local f = function(...) return invoke(key, ...) end\n"
        "  rawset(t, key, f)\n"
        "  return f\n"
        "end })\n"
        "_G[module_name] = M\n"
        "return M\n";
}

bool RunProcessCaptureStdout(const std::wstring& command_line, const std::wstring& working_dir, DWORD timeout_ms, std::string& output, DWORD& exit_code, std::wstring& error) {
    SECURITY_ATTRIBUTES security = {};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &security, 0)) {
        error = L"CreatePipe failed: " + compat::last_error_message(GetLastError());
        return false;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = write_pipe;
    startup.hStdError = write_pipe;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION process = {};
    std::wstring mutable_command_line = command_line;
    const BOOL created = CreateProcessW(
        nullptr,
        mutable_command_line.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        working_dir.empty() ? nullptr : working_dir.c_str(),
        &startup,
        &process);

    CloseHandle(write_pipe);

    if (!created) {
        error = L"CreateProcessW failed: " + compat::last_error_message(GetLastError());
        CloseHandle(read_pipe);
        return false;
    }

    output.clear();
    char buffer[4096] = {};
    DWORD wait = WAIT_TIMEOUT;
    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    for (;;) {
        DWORD available = 0;
        while (PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
            DWORD read = 0;
            const DWORD to_read = available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
            if (!ReadFile(read_pipe, buffer, to_read, &read, nullptr) || read == 0) {
                break;
            }
            output.append(buffer, buffer + read);
            available = 0;
        }

        wait = WaitForSingleObject(process.hProcess, 20);
        if (wait == WAIT_OBJECT_0) {
            while (PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
                DWORD read = 0;
                const DWORD to_read = available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
                if (!ReadFile(read_pipe, buffer, to_read, &read, nullptr) || read == 0) {
                    break;
                }
                output.append(buffer, buffer + read);
                available = 0;
            }
            break;
        }

        if (GetTickCount64() >= deadline) {
            TerminateProcess(process.hProcess, 124);
            wait = WAIT_TIMEOUT;
            error = L"process timed out";
            break;
        }
    }
    CloseHandle(read_pipe);

    exit_code = 1;
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);

    return wait != WAIT_TIMEOUT;
}

ProbeMetadata RunBrokerProbeInput(const std::wstring& plugin_path) {
    EnsureLayout();

    ProbeMetadata metadata;
    metadata.plugin_path = plugin_path;

    const std::wstring broker_path = compat::join_path(g_plugin_dir, L"CompatBroker32.exe");
    const DWORD attrs = GetFileAttributesW(broker_path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        metadata.error = "CompatBroker32.exe was not found";
        return metadata;
    }

    const std::wstring command_line = QuoteCommandLineArg(broker_path) + L" --probe-input " + QuoteCommandLineArg(plugin_path);
    DWORD exit_code = 1;
    std::wstring run_error;
    if (!RunProcessCaptureStdout(command_line, compat::directory_name(plugin_path), 30000, metadata.raw_json, exit_code, run_error)) {
        metadata.error = compat::wide_to_utf8(run_error);
        return metadata;
    }
    if (exit_code != 0) {
        metadata.error = "broker probe failed with exit code " + std::to_string(exit_code);
        return metadata;
    }

    bool ok = false;
    if (!ReadJsonBool(metadata.raw_json, "ok", ok) || !ok) {
        metadata.error = "broker probe did not return ok=true";
        return metadata;
    }

    metadata.ok = true;
    ReadJsonInt(metadata.raw_json, "flag", metadata.flag);
    ReadJsonString(metadata.raw_json, "name", metadata.name);
    ReadJsonString(metadata.raw_json, "information", metadata.information);
    ReadJsonStringArray(metadata.raw_json, "filefilter", metadata.filefilter_items);
    return metadata;
}

OutputProbeMetadata RunBrokerProbeOutput(const std::wstring& plugin_path) {
    EnsureLayout();

    OutputProbeMetadata metadata;
    metadata.plugin_path = plugin_path;

    const std::wstring broker_path = compat::join_path(g_plugin_dir, L"CompatBroker32.exe");
    const DWORD attrs = GetFileAttributesW(broker_path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        metadata.error = "CompatBroker32.exe was not found";
        return metadata;
    }

    const std::wstring command_line = QuoteCommandLineArg(broker_path) + L" --probe-output " + QuoteCommandLineArg(plugin_path);
    DWORD exit_code = 1;
    std::wstring run_error;
    if (!RunProcessCaptureStdout(command_line, compat::directory_name(plugin_path), 30000, metadata.raw_json, exit_code, run_error)) {
        metadata.error = compat::wide_to_utf8(run_error);
        return metadata;
    }
    if (exit_code != 0) {
        metadata.error = "broker output probe failed with exit code " + std::to_string(exit_code);
        return metadata;
    }

    bool ok = false;
    if (!ReadJsonBool(metadata.raw_json, "ok", ok) || !ok) {
        metadata.error = "broker output probe did not return ok=true";
        return metadata;
    }

    metadata.ok = true;
    ReadJsonInt(metadata.raw_json, "flag", metadata.flag);
    ReadJsonInt(metadata.raw_json, "config_size", metadata.config_size);
    ReadJsonString(metadata.raw_json, "name", metadata.name);
    ReadJsonString(metadata.raw_json, "information", metadata.information);
    ReadJsonStringArray(metadata.raw_json, "filefilter", metadata.filefilter_items);
    return metadata;
}

bool WriteBrokerLineLocked(BrokerInputSession* session, const std::string& line, std::wstring& error) {
    std::string payload = line;
    payload.push_back('\n');
    DWORD written = 0;
    if (!WriteFile(session->stdin_write, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr) || written != payload.size()) {
        error = L"failed to write broker command: " + compat::last_error_message(GetLastError());
        return false;
    }
    return true;
}

bool TryTakePendingLine(BrokerInputSession* session, std::string& line) {
    const size_t newline = session->pending_stdout.find('\n');
    if (newline == std::string::npos) {
        return false;
    }
    line = session->pending_stdout.substr(0, newline);
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    session->pending_stdout.erase(0, newline + 1);
    return true;
}

bool ReadBrokerLineLocked(BrokerInputSession* session, DWORD timeout_ms, std::string& line, std::wstring& error) {
    if (TryTakePendingLine(session, line)) {
        return true;
    }

    char buffer[4096] = {};
    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    for (;;) {
        DWORD available = 0;
        while (PeekNamedPipe(session->stdout_read, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
            DWORD read = 0;
            const DWORD to_read = available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
            if (!ReadFile(session->stdout_read, buffer, to_read, &read, nullptr) || read == 0) {
                break;
            }
            session->pending_stdout.append(buffer, buffer + read);
            if (TryTakePendingLine(session, line)) {
                return true;
            }
            available = 0;
        }

        const DWORD wait = WaitForSingleObject(session->process.hProcess, 20);
        if (wait == WAIT_OBJECT_0) {
            DWORD exit_code = 0;
            if (GetExitCodeProcess(session->process.hProcess, &exit_code)) {
                error = L"broker process exited; exit_code=" + std::to_wstring(exit_code);
            } else {
                error = L"broker process exited";
            }
            return false;
        }

        if (GetTickCount64() >= deadline) {
            error = L"broker response timed out";
            return false;
        }
    }
}

bool BrokerRequest(BrokerInputSession* session, const std::string& command, std::string& response, std::wstring& error, DWORD timeout_ms = 30000) {
    EnterCriticalSection(&session->lock);
    bool ok = false;
    if (session->failed) {
        error = session->failure_reason.empty() ? L"broker session is already failed" : session->failure_reason;
    } else {
        ok = WriteBrokerLineLocked(session, command, error) &&
            ReadBrokerLineLocked(session, timeout_ms, response, error);
    }
    LeaveCriticalSection(&session->lock);
    return ok;
}

bool ResponseOk(const std::string& response) {
    bool ok = false;
    return ReadJsonBool(response, "ok", ok) && ok;
}

int ResponseInt(const std::string& response, const char* key, int fallback = 0) {
    int value = fallback;
    ReadJsonInt(response, key, value);
    return value;
}

std::wstring ResponseMessage(const std::string& response) {
    std::wstring message;
    if (!ReadJsonString(response, "message", message)) {
        message = L"unknown broker error";
    }
    return message;
}

bool RefreshInputInfo(BrokerInputSession* session, INPUT_INFO* out_info) {
    if (session == nullptr) {
        return false;
    }

    std::string response;
    std::wstring error;
    const bool request_ok = BrokerRequest(session, "INFO", response, error);
    if (!request_ok || !ResponseOk(response)) {
        if (error.empty()) {
            error = ResponseMessage(response);
        }
        LogWarn(L"legacy input info failed: " + error);
        if (!request_ok) {
            MarkBrokerSessionFailed(session, error);
        }
        return false;
    }

    int format_size = 0;
    int audio_format_size = 0;
    std::string format_hex;
    std::string audio_format_hex;
    session->info_flag = ResponseInt(response, "flag");
    session->rate = ResponseInt(response, "rate");
    session->scale = ResponseInt(response, "scale");
    session->frame_count = ResponseInt(response, "n");
    ReadJsonInt(response, "format_size", format_size);
    ReadJsonStringUtf8(response, "format_hex", format_hex);
    session->audio_sample_count = ResponseInt(response, "audio_n");
    ReadJsonInt(response, "audio_format_size", audio_format_size);
    ReadJsonStringUtf8(response, "audio_format_hex", audio_format_hex);

    compat::hex_to_bytes(format_hex, session->video_format);
    compat::hex_to_bytes(audio_format_hex, session->audio_format);
    session->has_info = true;

    if (format_size != static_cast<int>(session->video_format.size()) || audio_format_size != static_cast<int>(session->audio_format.size())) {
        LogWarn(L"legacy input info format size mismatch");
    }

    if (out_info != nullptr) {
        out_info->flag = session->info_flag & (INPUT_INFO::FLAG_VIDEO | INPUT_INFO::FLAG_AUDIO);
        out_info->rate = session->rate;
        out_info->scale = session->scale;
        out_info->n = session->frame_count;
        out_info->format_size = static_cast<int>(session->video_format.size());
        out_info->format = session->video_format.empty() ? nullptr : reinterpret_cast<BITMAPINFOHEADER*>(session->video_format.data());
        out_info->audio_n = session->audio_sample_count;
        out_info->audio_format_size = static_cast<int>(session->audio_format.size());
        out_info->audio_format = session->audio_format.empty() ? nullptr : reinterpret_cast<WAVEFORMATEX*>(session->audio_format.data());
    }

    return true;
}

bool EnsureInputInfo(BrokerInputSession* session) {
    return session != nullptr && (session->has_info || RefreshInputInfo(session, nullptr));
}

int CalculateVideoFrameBytes(const std::vector<uint8_t>& format) {
    if (format.size() < sizeof(BITMAPINFOHEADER)) {
        return 0;
    }

    const auto* bih = reinterpret_cast<const BITMAPINFOHEADER*>(format.data());
    const int width = bih->biWidth;
    const int height = bih->biHeight < 0 ? -bih->biHeight : bih->biHeight;
    if (width <= 0 || height <= 0) {
        return 0;
    }

    if (bih->biSizeImage > 0 && bih->biCompression != BI_RGB) {
        return static_cast<int>(bih->biSizeImage);
    }

    const DWORD compression = bih->biCompression;
    const int bit_count = bih->biBitCount;
    uint64_t size = 0;
    if (compression == FourCC('Y', 'U', 'Y', '2') || compression == FourCC('U', 'Y', 'V', 'Y')) {
        size = static_cast<uint64_t>(width) * height * 2;
    } else if (compression == FourCC('Y', 'C', '4', '8') || bit_count == 48) {
        size = static_cast<uint64_t>(width) * height * 6;
    } else if (compression == FourCC('P', 'A', '6', '4') || compression == FourCC('H', 'F', '6', '4') || bit_count == 64) {
        size = static_cast<uint64_t>(width) * height * 8;
    } else if (compression == BI_RGB || compression == 0) {
        const uint64_t stride = ((static_cast<uint64_t>(width) * bit_count + 31) / 32) * 4;
        size = stride * height;
    } else if (bih->biSizeImage > 0) {
        size = bih->biSizeImage;
    }

    if (size == 0 || size > static_cast<uint64_t>(INT_MAX)) {
        return 0;
    }
    return static_cast<int>(size);
}

int CalculateAudioBytes(const std::vector<uint8_t>& format, int length) {
    if (length < 0 || format.size() < sizeof(WAVEFORMATEX)) {
        return 0;
    }
    const auto* wf = reinterpret_cast<const WAVEFORMATEX*>(format.data());
    const int block_align = wf->nBlockAlign;
    if (block_align <= 0) {
        return 0;
    }
    const uint64_t size = static_cast<uint64_t>(length) * block_align;
    if (size > static_cast<uint64_t>(INT_MAX)) {
        return 0;
    }
    return static_cast<int>(size);
}

int CalculateOutputVideoBytes(int width, int height, DWORD format) {
    if (width <= 0 || height <= 0) {
        return 0;
    }

    uint64_t size = 0;
    if (format == BI_RGB || format == 0) {
        const uint64_t stride = ((static_cast<uint64_t>(width) * 24 + 31) / 32) * 4;
        size = stride * static_cast<uint64_t>(height);
    } else if (format == FourCC('Y', 'U', 'Y', '2') || format == FourCC('U', 'Y', 'V', 'Y')) {
        size = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 2;
    } else if (format == FourCC('Y', 'C', '4', '8') || format == FourCC('L', 'W', '4', '8')) {
        size = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 6;
    } else if (format == FourCC('P', 'A', '6', '4') || format == FourCC('H', 'F', '6', '4')) {
        size = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 8;
    }

    if (size == 0 || size > static_cast<uint64_t>(INT_MAX)) {
        return 0;
    }
    return static_cast<int>(size);
}

int CalculateOutputAudioBytes(int samples, int channels, DWORD format) {
    if (samples < 0 || channels <= 0) {
        return 0;
    }

    const int bytes_per_sample = format == 3 ? 4 : 2;
    const uint64_t size = static_cast<uint64_t>(samples) * static_cast<uint64_t>(channels) * static_cast<uint64_t>(bytes_per_sample);
    if (size > static_cast<uint64_t>(INT_MAX)) {
        return 0;
    }
    return static_cast<int>(size);
}

bool SafeCopyMemory(void* dest, const void* source, int size) {
    if (size <= 0) {
        return true;
    }
    if (dest == nullptr || source == nullptr) {
        return false;
    }
    __try {
        CopyMemory(dest, source, static_cast<SIZE_T>(size));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct MappingTransfer {
    HANDLE mapping = nullptr;
    void* view = nullptr;
    std::wstring name;
    int size = 0;

    ~MappingTransfer() {
        if (view != nullptr) {
            UnmapViewOfFile(view);
        }
        if (mapping != nullptr) {
            CloseHandle(mapping);
        }
    }
};

bool CreateMappingTransfer(int size, MappingTransfer& transfer, std::wstring& error) {
    if (size <= 0) {
        error = L"invalid transfer size";
        return false;
    }

    const LONG id = InterlockedIncrement(&g_mapping_counter);
    transfer.name = L"Local\\AviUtl1Compat_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(id);
    transfer.size = size;
    transfer.mapping = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        static_cast<DWORD>(size),
        transfer.name.c_str());
    if (transfer.mapping == nullptr) {
        error = L"CreateFileMappingW failed: " + compat::last_error_message(GetLastError());
        return false;
    }

    transfer.view = MapViewOfFile(transfer.mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, static_cast<SIZE_T>(size));
    if (transfer.view == nullptr) {
        error = L"MapViewOfFile failed: " + compat::last_error_message(GetLastError());
        return false;
    }

    ZeroMemory(transfer.view, static_cast<SIZE_T>(size));
    return true;
}

struct MappedWriteView {
    HANDLE mapping = nullptr;
    void* view = nullptr;
    int size = 0;

    ~MappedWriteView() {
        if (view != nullptr) {
            UnmapViewOfFile(view);
        }
        if (mapping != nullptr) {
            CloseHandle(mapping);
        }
    }
};

bool OpenMappedWriteView(const std::string& mapping_name_utf8, int size, MappedWriteView& transfer, std::wstring& error) {
    if (size <= 0) {
        error = L"invalid mapped write size";
        return false;
    }

    const std::wstring mapping_name = compat::utf8_to_wide(mapping_name_utf8);
    transfer.mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, mapping_name.c_str());
    if (transfer.mapping == nullptr) {
        error = L"OpenFileMappingW failed: " + compat::last_error_message(GetLastError());
        return false;
    }

    transfer.view = MapViewOfFile(transfer.mapping, FILE_MAP_WRITE, 0, 0, static_cast<SIZE_T>(size));
    if (transfer.view == nullptr) {
        error = L"MapViewOfFile failed: " + compat::last_error_message(GetLastError());
        return false;
    }

    transfer.size = size;
    return true;
}

bool FindLegacyScriptDllRecursive(const std::wstring& directory, const std::wstring& file_name, std::wstring& found_path) {
    WIN32_FIND_DATAW find_data = {};
    const std::wstring pattern = compat::join_path(directory, L"*");
    HANDLE find = FindFirstFileW(pattern.c_str(), &find_data);
    if (find == INVALID_HANDLE_VALUE) {
        return false;
    }

    do {
        if (wcscmp(find_data.cFileName, L".") == 0 || wcscmp(find_data.cFileName, L"..") == 0) {
            continue;
        }
        const std::wstring path = compat::join_path(directory, find_data.cFileName);
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (FindLegacyScriptDllRecursive(path, file_name, found_path)) {
                FindClose(find);
                return true;
            }
            continue;
        }
        if (_wcsicmp(find_data.cFileName, file_name.c_str()) == 0) {
            found_path = path;
            FindClose(find);
            return true;
        }
    } while (FindNextFileW(find, &find_data));

    FindClose(find);
    return false;
}

std::wstring FindLegacyScriptDll(const std::wstring& module_name) {
    EnsureLayout();
    std::wstring found;
    FindLegacyScriptDllRecursive(g_legacy_script_dir, module_name + L".dll", found);
    return found;
}

std::wstring ScriptParamString(SCRIPT_MODULE_PARAM* param, int index) {
    if (param == nullptr || param->get_param_string == nullptr) {
        return {};
    }
    const char* value = param->get_param_string(index);
    return value == nullptr ? std::wstring() : compat::utf8_to_wide(value);
}

std::wstring NumberToken(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    out << "n:" << value;
    return compat::utf8_to_wide(out.str());
}

std::wstring BoolToken(bool value) {
    return value ? L"b:1" : L"b:0";
}

std::wstring PointerToken(int offset) {
    if (offset <= 0) {
        return L"p";
    }
    return L"p:" + std::to_wstring(offset);
}

void ResetTFamiliarState() {
    AcquireSRWLockExclusive(&g_t_familiar_lock);
    g_t_familiar_color_valid = false;
    g_t_familiar_r = 0.0;
    g_t_familiar_g = 0.0;
    g_t_familiar_b = 0.0;
    g_t_familiar_background = {};
    ReleaseSRWLockExclusive(&g_t_familiar_lock);
}

bool FileExists(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring AviUtl2InstallRoot() {
    const std::wstring app_data_root = AppDataRoot();
    return app_data_root.empty() ? std::wstring() : compat::directory_name(app_data_root);
}

std::wstring LuaModuleBrokerWorkingDir(const std::wstring& dll_path) {
    const std::wstring install_root = AviUtl2InstallRoot();
    if (!install_root.empty() && FileExists(compat::join_path(install_root, L"VCOMP90.DLL"))) {
        return install_root;
    }
    return compat::directory_name(dll_path);
}

void EnsureLuaModuleVc90OpenMpAssembly(const std::wstring& dll_path) {
    const std::wstring install_root = AviUtl2InstallRoot();
    if (install_root.empty()) {
        return;
    }

    const std::wstring source_dll = compat::join_path(install_root, L"VCOMP90.DLL");
    if (!FileExists(source_dll)) {
        return;
    }

    const std::wstring assembly_name = L"Microsoft.VC90.OpenMP";
    const std::wstring assembly_dir = compat::join_path(compat::directory_name(dll_path), assembly_name);
    compat::create_directory_tree(assembly_dir);

    const std::wstring target_dll = compat::join_path(assembly_dir, L"VCOMP90.DLL");
    if (!CopyFileW(source_dll.c_str(), target_dll.c_str(), FALSE)) {
        LogWarn(L"failed to stage VCOMP90.DLL for legacy Lua module: " + compat::last_error_message(GetLastError()));
        return;
    }

    const std::string manifest =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">\n"
        "  <noInheritable/>\n"
        "  <assemblyIdentity type=\"win32\" name=\"Microsoft.VC90.OpenMP\" version=\"9.0.21022.8\" processorArchitecture=\"x86\" publicKeyToken=\"1fc8b3b9a1e18e3b\"/>\n"
        "  <file name=\"VCOMP90.DLL\"/>\n"
        "</assembly>\n";
    const std::wstring manifest_path = compat::join_path(assembly_dir, assembly_name + L".manifest");
    if (!compat::write_file_utf8(manifest_path, manifest, false)) {
        LogWarn(L"failed to write VC90 OpenMP private assembly manifest: " + manifest_path);
    }
}

bool RunLuaModuleBrokerCall(
    const std::wstring& module_name,
    const std::wstring& function_name,
    void* pixel_data,
    int width,
    int height,
    const std::vector<std::wstring>& arg_tokens,
    std::string& response,
    std::wstring& error,
    const void* prefix_data = nullptr,
    int prefix_bytes = 0,
    void* suffix_data = nullptr,
    int suffix_bytes = 0) {
    EnsureLayout();

    const std::wstring broker_path = compat::join_path(g_plugin_dir, L"CompatBroker32.exe");
    const std::wstring dll_path = FindLegacyScriptDll(module_name);
    if (dll_path.empty()) {
        error = L"legacy script DLL was not found: " + module_name + L".dll";
        return false;
    }
    EnsureLuaModuleVc90OpenMpAssembly(dll_path);

    const int pixel_bytes = pixel_data != nullptr && width > 0 && height > 0 ? width * height * 4 : 0;
    if (prefix_bytes < 0 || (prefix_bytes > 0 && prefix_data == nullptr) ||
        suffix_bytes < 0 || (suffix_bytes > 0 && suffix_data == nullptr)) {
        error = L"invalid Lua module transfer";
        return false;
    }
    MappingTransfer transfer;
    std::wstring mapping_name = L"-";
    int mapping_size = 0;
    if (pixel_bytes > 0 || prefix_bytes > 0 || suffix_bytes > 0) {
        mapping_size = prefix_bytes + pixel_bytes + suffix_bytes;
        if (!CreateMappingTransfer(mapping_size, transfer, error)) {
            return false;
        }
        if (prefix_bytes > 0) {
            CopyMemory(transfer.view, prefix_data, static_cast<SIZE_T>(prefix_bytes));
        }
        if (pixel_bytes > 0) {
            CopyMemory(static_cast<uint8_t*>(transfer.view) + prefix_bytes, pixel_data, static_cast<SIZE_T>(pixel_bytes));
        }
        if (suffix_bytes > 0) {
            CopyMemory(static_cast<uint8_t*>(transfer.view) + prefix_bytes + pixel_bytes, suffix_data, static_cast<SIZE_T>(suffix_bytes));
        }
        mapping_name = transfer.name;
    }

    std::wstring command_line = QuoteCommandLineArg(broker_path) + L" --lua-module-call " +
        QuoteCommandLineArg(dll_path) + L" " +
        QuoteCommandLineArg(module_name) + L" " +
        QuoteCommandLineArg(function_name) + L" " +
        QuoteCommandLineArg(mapping_name) + L" " +
        QuoteCommandLineArg(std::to_wstring(mapping_size));

    for (const std::wstring& token : arg_tokens) {
        command_line += L" ";
        command_line += QuoteCommandLineArg(token);
    }

    DWORD exit_code = 1;
    if (!RunProcessCaptureStdout(command_line, LuaModuleBrokerWorkingDir(dll_path), 30000, response, exit_code, error)) {
        return false;
    }
    if (exit_code != 0) {
        error = L"CompatBroker32 lua module call failed with exit code " + std::to_wstring(exit_code) +
            L": " + compat::utf8_to_wide(response);
        return false;
    }

    bool ok = false;
    if (!ReadJsonBool(response, "ok", ok) || !ok) {
        std::wstring message;
        ReadJsonString(response, "message", message);
        error = message.empty() ? L"CompatBroker32 lua module call returned ok=false" : message;
        return false;
    }

    if (pixel_bytes > 0) {
        CopyMemory(pixel_data, static_cast<uint8_t*>(transfer.view) + prefix_bytes, static_cast<SIZE_T>(pixel_bytes));
    }
    if (suffix_bytes > 0) {
        CopyMemory(suffix_data, static_cast<uint8_t*>(transfer.view) + prefix_bytes + pixel_bytes, static_cast<SIZE_T>(suffix_bytes));
    }
    return true;
}

std::vector<std::wstring> BuildLuaModuleTokensFromPairs(SCRIPT_MODULE_PARAM* param, int start_index) {
    std::vector<std::wstring> tokens;
    if (param == nullptr || param->get_param_num == nullptr) {
        return tokens;
    }
    const int num = param->get_param_num();
    for (int i = start_index; i + 1 < num; i += 2) {
        const std::wstring type = ScriptParamString(param, i);
        if (_wcsicmp(type.c_str(), L"b") == 0 || _wcsicmp(type.c_str(), L"bool") == 0) {
            const bool value = param->get_param_boolean != nullptr && param->get_param_boolean(i + 1);
            tokens.push_back(value ? L"b:1" : L"b:0");
        } else if (_wcsicmp(type.c_str(), L"s") == 0 || _wcsicmp(type.c_str(), L"string") == 0) {
            tokens.push_back(L"s:" + ScriptParamString(param, i + 1));
        } else if (_wcsicmp(type.c_str(), L"nil") == 0 || _wcsicmp(type.c_str(), L"z") == 0) {
            tokens.push_back(L"z");
        } else {
            const double value = param->get_param_double != nullptr ? param->get_param_double(i + 1) : 0.0;
            tokens.push_back(NumberToken(value));
        }
    }
    return tokens;
}

struct LuaModuleDataResult {
    int offset = 0;
    void* data = nullptr;
};

void PushLuaModuleResults(SCRIPT_MODULE_PARAM* param, const std::string& response, const std::vector<LuaModuleDataResult>& data_results = {}) {
    if (param == nullptr) {
        return;
    }
    int result_count = 0;
    ReadJsonInt(response, "result_count", result_count);
    if (result_count < 0) {
        result_count = 0;
    }
    if (result_count > 16) {
        result_count = 16;
    }
    for (int i = 0; i < result_count; ++i) {
        char key[16] = {};
        sprintf_s(key, "t%d", i);
        std::string type;
        ReadJsonStringUtf8(response, key, type);

        if (type == "data" && param->push_result_data != nullptr) {
            sprintf_s(key, "d%d", i);
            int offset = 0;
            if (ReadJsonInt(response, key, offset)) {
                for (const LuaModuleDataResult& result : data_results) {
                    if (result.offset == offset && result.data != nullptr) {
                        param->push_result_data(result.data);
                        break;
                    }
                }
            }
            continue;
        }
        if (type == "string" && param->push_result_string != nullptr) {
            sprintf_s(key, "s%d", i);
            std::string value;
            if (ReadJsonStringUtf8(response, key, value)) {
                param->push_result_string(value.c_str());
            }
            continue;
        }
        if (type == "bool" && param->push_result_boolean != nullptr) {
            sprintf_s(key, "b%d", i);
            bool value = false;
            if (ReadJsonBool(response, key, value)) {
                param->push_result_boolean(value);
            }
            continue;
        }

        if (param->push_result_double == nullptr) {
            continue;
        }
        sprintf_s(key, "r%d", i);
        double value = 0.0;
        if (ReadJsonDouble(response, key, value)) {
            param->push_result_double(value);
        }
    }
}

void ScriptLuaModuleCall(SCRIPT_MODULE_PARAM* param) {
    const std::wstring module_name = ScriptParamString(param, 0);
    const std::wstring function_name = ScriptParamString(param, 1);
    std::string response;
    std::wstring error;
    if (module_name.empty() || function_name.empty()) {
        if (param != nullptr && param->set_error != nullptr) {
            param->set_error("module/function name is empty");
        }
        return;
    }

    if (_wcsicmp(module_name.c_str(), L"T_Familiar_Module") == 0 &&
        _wcsicmp(function_name.c_str(), L"GetColor") == 0) {
        double r = 0.0;
        double g = 0.0;
        double b = 0.0;
        bool color_valid = false;
        AcquireSRWLockShared(&g_t_familiar_lock);
        color_valid = g_t_familiar_color_valid;
        if (color_valid) {
            r = g_t_familiar_r;
            g = g_t_familiar_g;
            b = g_t_familiar_b;
        }
        ReleaseSRWLockShared(&g_t_familiar_lock);
        if (color_valid) {
            if (param != nullptr && param->push_result_double != nullptr) {
                param->push_result_double(r);
                param->push_result_double(g);
                param->push_result_double(b);
            }
            return;
        }
    }

    const std::vector<std::wstring> tokens = BuildLuaModuleTokensFromPairs(param, 2);
    if (!RunLuaModuleBrokerCall(module_name, function_name, nullptr, 0, 0, tokens, response, error)) {
        if (param != nullptr && param->set_error != nullptr) {
            const std::string utf8 = compat::wide_to_utf8(error);
            param->set_error(utf8.c_str());
        }
        return;
    }
    PushLuaModuleResults(param, response);
}

void ScriptLuaModuleCallPixel(SCRIPT_MODULE_PARAM* param) {
    const std::wstring module_name = ScriptParamString(param, 0);
    const std::wstring function_name = ScriptParamString(param, 1);
    void* data = param != nullptr && param->get_param_data != nullptr ? param->get_param_data(2) : nullptr;
    const int width = param != nullptr && param->get_param_int != nullptr ? param->get_param_int(3) : 0;
    const int height = param != nullptr && param->get_param_int != nullptr ? param->get_param_int(4) : 0;
    std::string response;
    std::wstring error;
    std::wstring broker_function_name = function_name;

    if (module_name.empty() || function_name.empty() || data == nullptr || width <= 0 || height <= 0) {
        if (param != nullptr && param->set_error != nullptr) {
            param->set_error("invalid lua_module_call_pixel parameters");
        }
        return;
    }

    const bool t_familiar = _wcsicmp(module_name.c_str(), L"T_Familiar_Module") == 0;
    const bool t_familiar_set_color = t_familiar && _wcsicmp(function_name.c_str(), L"SetColor") == 0;
    const bool t_familiar_familiar = t_familiar && _wcsicmp(function_name.c_str(), L"Familiar") == 0;
    const int pixel_bytes = width * height * 4;
    std::vector<uint8_t> set_color_pixels;
    if (t_familiar_set_color) {
        set_color_pixels.resize(static_cast<size_t>(pixel_bytes));
        CopyMemory(set_color_pixels.data(), data, static_cast<SIZE_T>(pixel_bytes));
    }

    const std::vector<std::wstring> extra_tokens = BuildLuaModuleTokensFromPairs(param, 5);
    TFamiliarBackgroundState background;
    bool use_background = false;
    bool use_cached_color = false;
    double cached_r = 0.0;
    double cached_g = 0.0;
    double cached_b = 0.0;
    if (t_familiar_familiar) {
        AcquireSRWLockShared(&g_t_familiar_lock);
        if (g_t_familiar_background.valid && !g_t_familiar_background.pixels.empty()) {
            background = g_t_familiar_background;
            use_background = true;
        } else if (g_t_familiar_color_valid) {
            cached_r = g_t_familiar_r;
            cached_g = g_t_familiar_g;
            cached_b = g_t_familiar_b;
            use_cached_color = true;
        }
        ReleaseSRWLockShared(&g_t_familiar_lock);
    }

    std::vector<std::wstring> tokens;
    tokens.push_back(NumberToken(width));
    tokens.push_back(NumberToken(height));
    const void* prefix_data = nullptr;
    int prefix_bytes = 0;
    if (t_familiar_familiar && use_background) {
        broker_function_name = L"FamiliarWithBackground";
        prefix_data = background.pixels.data();
        prefix_bytes = static_cast<int>(background.pixels.size());
        tokens.push_back(NumberToken(prefix_bytes));
        tokens.push_back(NumberToken(0));
        tokens.push_back(NumberToken(background.width));
        tokens.push_back(NumberToken(background.height));
        tokens.insert(tokens.end(), background.set_color_tokens.begin(), background.set_color_tokens.end());
    } else if (t_familiar_familiar && use_cached_color) {
        broker_function_name = L"FamiliarWithColor";
        tokens.push_back(NumberToken(cached_r));
        tokens.push_back(NumberToken(cached_g));
        tokens.push_back(NumberToken(cached_b));
    } else if (t_familiar_familiar) {
        return;
    }
    tokens.insert(tokens.end(), extra_tokens.begin(), extra_tokens.end());
    if (!RunLuaModuleBrokerCall(module_name, broker_function_name, data, width, height, tokens, response, error, prefix_data, prefix_bytes)) {
        if (param != nullptr && param->set_error != nullptr) {
            const std::string utf8 = compat::wide_to_utf8(error);
            param->set_error(utf8.c_str());
        }
        return;
    }

    if (t_familiar && (t_familiar_set_color || broker_function_name != function_name)) {
        double r = 0.0;
        double g = 0.0;
        double b = 0.0;
        if (ReadJsonDouble(response, "r0", r) && ReadJsonDouble(response, "r1", g) && ReadJsonDouble(response, "r2", b)) {
            AcquireSRWLockExclusive(&g_t_familiar_lock);
            g_t_familiar_color_valid = true;
            g_t_familiar_r = r;
            g_t_familiar_g = g;
            g_t_familiar_b = b;
            if (t_familiar_set_color && !set_color_pixels.empty()) {
                g_t_familiar_background.valid = true;
                g_t_familiar_background.width = width;
                g_t_familiar_background.height = height;
                g_t_familiar_background.r = r;
                g_t_familiar_background.g = g;
                g_t_familiar_background.b = b;
                g_t_familiar_background.pixels = std::move(set_color_pixels);
                g_t_familiar_background.set_color_tokens = extra_tokens;
            }
            ReleaseSRWLockExclusive(&g_t_familiar_lock);
        }
    }
    PushLuaModuleResults(param, response, { { 0, data } });
}

void ScriptLuaModuleCallPixel2(SCRIPT_MODULE_PARAM* param) {
    const std::wstring module_name = ScriptParamString(param, 0);
    const std::wstring function_name = ScriptParamString(param, 1);
    void* data1 = param != nullptr && param->get_param_data != nullptr ? param->get_param_data(2) : nullptr;
    void* data2 = param != nullptr && param->get_param_data != nullptr ? param->get_param_data(3) : nullptr;
    const int width = param != nullptr && param->get_param_int != nullptr ? param->get_param_int(4) : 0;
    const int height = param != nullptr && param->get_param_int != nullptr ? param->get_param_int(5) : 0;
    std::string response;
    std::wstring error;

    if (module_name.empty() || function_name.empty() || data1 == nullptr || data2 == nullptr || width <= 0 || height <= 0) {
        if (param != nullptr && param->set_error != nullptr) {
            param->set_error("invalid lua_module_call_pixel2 parameters");
        }
        return;
    }

    const int pixel_bytes = width * height * 4;
    std::vector<std::wstring> tokens;
    tokens.push_back(PointerToken(pixel_bytes));
    tokens.push_back(NumberToken(width));
    tokens.push_back(NumberToken(height));

    const std::vector<std::wstring> extra_tokens = BuildLuaModuleTokensFromPairs(param, 6);
    tokens.insert(tokens.end(), extra_tokens.begin(), extra_tokens.end());

    if (!RunLuaModuleBrokerCall(module_name, function_name, data1, width, height, tokens, response, error, nullptr, 0, data2, pixel_bytes)) {
        if (param != nullptr && param->set_error != nullptr) {
            const std::string utf8 = compat::wide_to_utf8(error);
            param->set_error(utf8.c_str());
        }
        return;
    }

    PushLuaModuleResults(param, response, { { 0, data1 }, { pixel_bytes, data2 } });
}

SCRIPT_MODULE_FUNCTION g_script_module_functions[] = {
    { L"lua_module_call", ScriptLuaModuleCall },
    { L"lua_module_call_pixel", ScriptLuaModuleCallPixel },
    { L"lua_module_call_pixel2", ScriptLuaModuleCallPixel2 },
    { nullptr, nullptr }
};

SCRIPT_MODULE_TABLE g_script_module_table = {
    L"AviUtl1Compat legacy 32bit script DLL bridge",
    g_script_module_functions
};

void RegisterActiveSession(BrokerInputSession* session) {
    if (session == nullptr) {
        return;
    }
    AcquireSRWLockExclusive(&g_active_sessions_lock);
    g_active_sessions.push_back(session);
    ReleaseSRWLockExclusive(&g_active_sessions_lock);
}

void UnregisterActiveSession(BrokerInputSession* session) {
    if (session == nullptr) {
        return;
    }
    AcquireSRWLockExclusive(&g_active_sessions_lock);
    auto end = std::remove(g_active_sessions.begin(), g_active_sessions.end(), session);
    g_active_sessions.erase(end, g_active_sessions.end());
    ReleaseSRWLockExclusive(&g_active_sessions_lock);
}

void MarkBrokerSessionFailed(BrokerInputSession* session, const std::wstring& reason) {
    if (session == nullptr) {
        return;
    }

    EnterCriticalSection(&session->lock);
    if (!session->failed) {
        session->failed = true;
        session->failure_reason = reason.empty() ? L"broker session failed" : reason;
        if (session->process.hProcess != nullptr) {
            DWORD exit_code = STILL_ACTIVE;
            if (GetExitCodeProcess(session->process.hProcess, &exit_code) && exit_code == STILL_ACTIVE) {
                TerminateProcess(session->process.hProcess, 126);
            }
        }
    }
    LeaveCriticalSection(&session->lock);
}

void DestroyBrokerSession(BrokerInputSession* session, bool graceful, bool unregister = true) {
    if (session == nullptr) {
        return;
    }

    if (unregister) {
        UnregisterActiveSession(session);
    }

    if (graceful && !session->failed && session->stdin_write != nullptr && session->stdout_read != nullptr && session->process.hProcess != nullptr) {
        std::string response;
        std::wstring error;
        BrokerRequest(session, "CLOSE", response, error, 5000);
        BrokerRequest(session, "SHUTDOWN", response, error, 5000);
        WaitForSingleObject(session->process.hProcess, 5000);
    }

    if (session->process.hProcess != nullptr) {
        DWORD exit_code = STILL_ACTIVE;
        if (GetExitCodeProcess(session->process.hProcess, &exit_code) && exit_code == STILL_ACTIVE) {
            TerminateProcess(session->process.hProcess, 125);
        }
    }

    if (session->stdin_write != nullptr) {
        CloseHandle(session->stdin_write);
    }
    if (session->stdout_read != nullptr) {
        CloseHandle(session->stdout_read);
    }
    if (session->process.hThread != nullptr) {
        CloseHandle(session->process.hThread);
    }
    if (session->process.hProcess != nullptr) {
        CloseHandle(session->process.hProcess);
    }
    if (session->lock_initialized) {
        DeleteCriticalSection(&session->lock);
    }
    delete session;
}

void ShutdownAllBrokerSessions(bool graceful) {
    std::vector<BrokerInputSession*> sessions;
    AcquireSRWLockExclusive(&g_active_sessions_lock);
    sessions.swap(g_active_sessions);
    ReleaseSRWLockExclusive(&g_active_sessions_lock);

    if (!sessions.empty()) {
        LogInfo(L"shutting down active broker sessions: " + std::to_wstring(sessions.size()));
    }

    for (BrokerInputSession* session : sessions) {
        DestroyBrokerSession(session, graceful, false);
    }
}

bool StartBrokerSession(RegisteredInputPlugin* plugin, BrokerInputSession* session, std::wstring& error) {
    EnsureLayout();

    SECURITY_ATTRIBUTES security = {};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE child_stdin_read = nullptr;
    HANDLE child_stdin_write = nullptr;
    HANDLE child_stdout_read = nullptr;
    HANDLE child_stdout_write = nullptr;

    if (!CreatePipe(&child_stdin_read, &child_stdin_write, &security, 0) ||
        !CreatePipe(&child_stdout_read, &child_stdout_write, &security, 0)) {
        error = L"CreatePipe failed: " + compat::last_error_message(GetLastError());
        if (child_stdin_read) CloseHandle(child_stdin_read);
        if (child_stdin_write) CloseHandle(child_stdin_write);
        if (child_stdout_read) CloseHandle(child_stdout_read);
        if (child_stdout_write) CloseHandle(child_stdout_write);
        return false;
    }

    SetHandleInformation(child_stdin_write, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(child_stdout_read, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = child_stdin_read;
    startup.hStdOutput = child_stdout_write;
    startup.hStdError = child_stdout_write;

    const std::wstring broker_path = compat::join_path(g_plugin_dir, L"CompatBroker32.exe");
    std::wstring command_line = QuoteCommandLineArg(broker_path) + L" --session-input " + QuoteCommandLineArg(plugin->plugin_path);

    session->plugin = plugin;
    session->stdin_write = child_stdin_write;
    session->stdout_read = child_stdout_read;
    InitializeCriticalSection(&session->lock);
    session->lock_initialized = true;

    const BOOL created = CreateProcessW(
        nullptr,
        command_line.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        compat::directory_name(plugin->plugin_path).c_str(),
        &startup,
        &session->process);

    CloseHandle(child_stdin_read);
    CloseHandle(child_stdout_write);

    if (!created) {
        error = L"CreateProcessW failed: " + compat::last_error_message(GetLastError());
        session->stdin_write = nullptr;
        session->stdout_read = nullptr;
        CloseHandle(child_stdin_write);
        CloseHandle(child_stdout_read);
        return false;
    }

    std::string ready;
    if (!ReadBrokerLineLocked(session, 30000, ready, error) || !ResponseOk(ready)) {
        if (error.empty()) {
            error = L"broker was not ready: " + ResponseMessage(ready);
        }
        return false;
    }

    return true;
}

RegisteredInputPlugin* InputPluginBySlot(int slot) {
    if (slot < 0 || slot >= static_cast<int>(g_registered_inputs.size())) {
        return nullptr;
    }
    RegisteredInputPlugin* plugin = g_registered_inputs[slot].get();
    return plugin != nullptr && plugin->slot == slot ? plugin : nullptr;
}

INPUT_HANDLE InputOpenBySlot(int slot, LPCWSTR file) {
    RegisteredInputPlugin* plugin = InputPluginBySlot(slot);
    if (plugin == nullptr || file == nullptr) {
        return nullptr;
    }

    auto* session = new BrokerInputSession();
    std::wstring error;
    if (!StartBrokerSession(plugin, session, error)) {
        LogWarn(L"failed to start broker session for " + plugin->name + L": " + error);
        DestroyBrokerSession(session, false);
        return nullptr;
    }

    const std::string path_utf8 = compat::wide_to_utf8(file);
    const std::string command = "OPEN " + compat::bytes_to_hex(reinterpret_cast<const uint8_t*>(path_utf8.data()), path_utf8.size());
    std::string response;
    if (!BrokerRequest(session, command, response, error) || !ResponseOk(response)) {
        if (error.empty()) {
            error = ResponseMessage(response);
        }
        LogWarn(L"legacy input open failed for " + std::wstring(file) + L": " + error);
        DestroyBrokerSession(session, true);
        return nullptr;
    }

    LogInfo(L"legacy input open succeeded: " + std::wstring(file));
    RegisterActiveSession(session);
    return session;
}

#define DEFINE_INPUT_OPEN_SLOT(n) INPUT_HANDLE InputOpenSlot##n(LPCWSTR file) { return InputOpenBySlot(n, file); }
DEFINE_INPUT_OPEN_SLOT(0)
DEFINE_INPUT_OPEN_SLOT(1)
DEFINE_INPUT_OPEN_SLOT(2)
DEFINE_INPUT_OPEN_SLOT(3)
DEFINE_INPUT_OPEN_SLOT(4)
DEFINE_INPUT_OPEN_SLOT(5)
DEFINE_INPUT_OPEN_SLOT(6)
DEFINE_INPUT_OPEN_SLOT(7)
DEFINE_INPUT_OPEN_SLOT(8)
DEFINE_INPUT_OPEN_SLOT(9)
DEFINE_INPUT_OPEN_SLOT(10)
DEFINE_INPUT_OPEN_SLOT(11)
DEFINE_INPUT_OPEN_SLOT(12)
DEFINE_INPUT_OPEN_SLOT(13)
DEFINE_INPUT_OPEN_SLOT(14)
DEFINE_INPUT_OPEN_SLOT(15)
#undef DEFINE_INPUT_OPEN_SLOT

INPUT_HANDLE(*const kInputOpenSlots[kMaxInputPluginSlots])(LPCWSTR) = {
    InputOpenSlot0, InputOpenSlot1, InputOpenSlot2, InputOpenSlot3,
    InputOpenSlot4, InputOpenSlot5, InputOpenSlot6, InputOpenSlot7,
    InputOpenSlot8, InputOpenSlot9, InputOpenSlot10, InputOpenSlot11,
    InputOpenSlot12, InputOpenSlot13, InputOpenSlot14, InputOpenSlot15
};

bool InputConfigBySlot(int slot, HWND) {
    RegisteredInputPlugin* plugin = InputPluginBySlot(slot);
    if (plugin == nullptr) {
        return false;
    }

    const std::wstring broker_path = compat::join_path(g_plugin_dir, L"CompatBroker32.exe");
    const DWORD attrs = GetFileAttributesW(broker_path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        LogWarn(L"CompatBroker32.exe was not found for config bridge");
        return false;
    }

    const std::wstring command_line = QuoteCommandLineArg(broker_path) + L" --config-input " + QuoteCommandLineArg(plugin->plugin_path);
    std::string response;
    DWORD exit_code = 1;
    std::wstring error;
    if (!RunProcessCaptureStdout(command_line, compat::directory_name(plugin->plugin_path), 30 * 60 * 1000, response, exit_code, error)) {
        LogWarn(L"legacy input config failed for " + plugin->name + L": " + error);
        return false;
    }

    if (exit_code != 0 || !ResponseOk(response)) {
        const std::wstring message = ResponseMessage(response);
        LogWarn(L"legacy input config returned failure for " + plugin->name + L": " + message);
        return false;
    }

    LogInfo(L"legacy input config completed: " + plugin->name);
    return true;
}

#define DEFINE_INPUT_CONFIG_SLOT(n) bool InputConfigSlot##n(HWND hwnd, HINSTANCE) { return InputConfigBySlot(n, hwnd); }
DEFINE_INPUT_CONFIG_SLOT(0)
DEFINE_INPUT_CONFIG_SLOT(1)
DEFINE_INPUT_CONFIG_SLOT(2)
DEFINE_INPUT_CONFIG_SLOT(3)
DEFINE_INPUT_CONFIG_SLOT(4)
DEFINE_INPUT_CONFIG_SLOT(5)
DEFINE_INPUT_CONFIG_SLOT(6)
DEFINE_INPUT_CONFIG_SLOT(7)
DEFINE_INPUT_CONFIG_SLOT(8)
DEFINE_INPUT_CONFIG_SLOT(9)
DEFINE_INPUT_CONFIG_SLOT(10)
DEFINE_INPUT_CONFIG_SLOT(11)
DEFINE_INPUT_CONFIG_SLOT(12)
DEFINE_INPUT_CONFIG_SLOT(13)
DEFINE_INPUT_CONFIG_SLOT(14)
DEFINE_INPUT_CONFIG_SLOT(15)
#undef DEFINE_INPUT_CONFIG_SLOT

bool(*const kInputConfigSlots[kMaxInputPluginSlots])(HWND, HINSTANCE) = {
    InputConfigSlot0, InputConfigSlot1, InputConfigSlot2, InputConfigSlot3,
    InputConfigSlot4, InputConfigSlot5, InputConfigSlot6, InputConfigSlot7,
    InputConfigSlot8, InputConfigSlot9, InputConfigSlot10, InputConfigSlot11,
    InputConfigSlot12, InputConfigSlot13, InputConfigSlot14, InputConfigSlot15
};

RegisteredOutputPlugin* OutputPluginBySlot(int slot) {
    if (slot < 0 || slot >= static_cast<int>(g_registered_outputs.size())) {
        return nullptr;
    }
    RegisteredOutputPlugin* plugin = g_registered_outputs[slot].get();
    return plugin != nullptr && plugin->slot == slot ? plugin : nullptr;
}

bool WriteOutputBrokerLine(BrokerOutputRun* run, const std::string& line, std::wstring& error) {
    std::string payload = line;
    payload.push_back('\n');
    DWORD written = 0;
    if (run == nullptr || run->stdin_write == nullptr ||
        !WriteFile(run->stdin_write, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr) ||
        written != payload.size()) {
        error = L"failed to write output broker command: " + compat::last_error_message(GetLastError());
        return false;
    }
    return true;
}

bool TryTakeOutputPendingLine(BrokerOutputRun* run, std::string& line) {
    const size_t newline = run->pending_stdout.find('\n');
    if (newline == std::string::npos) {
        return false;
    }
    line = run->pending_stdout.substr(0, newline);
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    run->pending_stdout.erase(0, newline + 1);
    return true;
}

bool ReadOutputBrokerLine(BrokerOutputRun* run, DWORD timeout_ms, std::string& line, std::wstring& error) {
    if (run == nullptr || run->stdout_read == nullptr || run->process.hProcess == nullptr) {
        error = L"output broker is not running";
        return false;
    }
    if (TryTakeOutputPendingLine(run, line)) {
        return true;
    }

    char buffer[4096] = {};
    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    for (;;) {
        DWORD available = 0;
        while (PeekNamedPipe(run->stdout_read, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
            DWORD read = 0;
            const DWORD to_read = available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
            if (!ReadFile(run->stdout_read, buffer, to_read, &read, nullptr) || read == 0) {
                break;
            }
            run->pending_stdout.append(buffer, buffer + read);
            if (TryTakeOutputPendingLine(run, line)) {
                return true;
            }
            available = 0;
        }

        const DWORD wait = WaitForSingleObject(run->process.hProcess, 20);
        if (wait == WAIT_OBJECT_0) {
            if (TryTakeOutputPendingLine(run, line)) {
                return true;
            }
            DWORD exit_code = 0;
            if (GetExitCodeProcess(run->process.hProcess, &exit_code)) {
                error = L"output broker process exited; exit_code=" + std::to_wstring(exit_code);
            } else {
                error = L"output broker process exited";
            }
            return false;
        }

        if (GetTickCount64() >= deadline) {
            error = L"output broker response timed out";
            return false;
        }
    }
}

void DestroyOutputBrokerRun(BrokerOutputRun* run, bool terminate) {
    if (run == nullptr) {
        return;
    }

    if (run->process.hProcess != nullptr) {
        DWORD exit_code = STILL_ACTIVE;
        if (GetExitCodeProcess(run->process.hProcess, &exit_code) && exit_code == STILL_ACTIVE && terminate) {
            TerminateProcess(run->process.hProcess, 127);
        }
    }

    if (run->stdin_write != nullptr) {
        CloseHandle(run->stdin_write);
        run->stdin_write = nullptr;
    }
    if (run->stdout_read != nullptr) {
        CloseHandle(run->stdout_read);
        run->stdout_read = nullptr;
    }
    if (run->process.hThread != nullptr) {
        CloseHandle(run->process.hThread);
        run->process.hThread = nullptr;
    }
    if (run->process.hProcess != nullptr) {
        CloseHandle(run->process.hProcess);
        run->process.hProcess = nullptr;
    }
}

bool StartOutputBrokerRun(RegisteredOutputPlugin* plugin, BrokerOutputRun* run, std::wstring& error) {
    EnsureLayout();
    if (plugin == nullptr || run == nullptr) {
        error = L"invalid output broker start request";
        return false;
    }

    SECURITY_ATTRIBUTES security = {};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE child_stdin_read = nullptr;
    HANDLE child_stdin_write = nullptr;
    HANDLE child_stdout_read = nullptr;
    HANDLE child_stdout_write = nullptr;

    if (!CreatePipe(&child_stdin_read, &child_stdin_write, &security, 0) ||
        !CreatePipe(&child_stdout_read, &child_stdout_write, &security, 0)) {
        error = L"CreatePipe failed: " + compat::last_error_message(GetLastError());
        if (child_stdin_read) CloseHandle(child_stdin_read);
        if (child_stdin_write) CloseHandle(child_stdin_write);
        if (child_stdout_read) CloseHandle(child_stdout_read);
        if (child_stdout_write) CloseHandle(child_stdout_write);
        return false;
    }

    SetHandleInformation(child_stdin_write, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(child_stdout_read, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = child_stdin_read;
    startup.hStdOutput = child_stdout_write;
    startup.hStdError = child_stdout_write;

    const std::wstring broker_path = compat::join_path(g_plugin_dir, L"CompatBroker32.exe");
    const std::wstring config_path = OutputConfigBlobPath(plugin);
    std::wstring command_line = QuoteCommandLineArg(broker_path) + L" --run-output " +
        QuoteCommandLineArg(plugin->plugin_path) + L" " + QuoteCommandLineArg(config_path);

    run->plugin = plugin;
    run->stdin_write = child_stdin_write;
    run->stdout_read = child_stdout_read;

    const BOOL created = CreateProcessW(
        nullptr,
        command_line.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        compat::directory_name(plugin->plugin_path).c_str(),
        &startup,
        &run->process);

    CloseHandle(child_stdin_read);
    CloseHandle(child_stdout_write);

    if (!created) {
        error = L"CreateProcessW failed: " + compat::last_error_message(GetLastError());
        run->stdin_write = nullptr;
        run->stdout_read = nullptr;
        CloseHandle(child_stdin_write);
        CloseHandle(child_stdout_read);
        return false;
    }

    std::string ready;
    if (!ReadOutputBrokerLine(run, 30000, ready, error) || !ResponseOk(ready)) {
        if (error.empty()) {
            error = L"output broker was not ready: " + ResponseMessage(ready);
        }
        return false;
    }

    return true;
}

bool WriteOutputBrokerError(BrokerOutputRun* run, int request_id, std::wstring& error) {
    return WriteOutputBrokerLine(run, "ERR " + std::to_string(request_id), error);
}

bool HandleOutputVideoRequest(BrokerOutputRun* run, OUTPUT_INFO* oip, const std::vector<std::string>& args, std::wstring& error) {
    int request_id = 0;
    int frame = 0;
    int format_int = 0;
    int size = 0;
    if (args.size() != 6 ||
        !ParseIntArg(args, 1, request_id) ||
        !ParseIntArg(args, 2, frame) ||
        !ParseIntArg(args, 3, format_int) ||
        !ParseIntArg(args, 5, size)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    if (oip == nullptr || oip->func_get_video == nullptr) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    const DWORD format = static_cast<DWORD>(format_int);
    const int expected_size = CalculateOutputVideoBytes(oip->w, oip->h, format);
    if (expected_size <= 0 || size <= 0 || size > expected_size) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    void* source = oip->func_get_video(frame, format);
    if (source == nullptr) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    MappedWriteView transfer;
    if (!OpenMappedWriteView(args[4], size, transfer, error)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    if (!SafeCopyMemory(transfer.view, source, size)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    return WriteOutputBrokerLine(run, "OK " + std::to_string(request_id) + " " + std::to_string(size), error);
}

bool HandleOutputAudioRequest(BrokerOutputRun* run, OUTPUT_INFO* oip, const std::vector<std::string>& args, std::wstring& error) {
    int request_id = 0;
    int start = 0;
    int length = 0;
    int format_int = 0;
    int size = 0;
    if (args.size() != 7 ||
        !ParseIntArg(args, 1, request_id) ||
        !ParseIntArg(args, 2, start) ||
        !ParseIntArg(args, 3, length) ||
        !ParseIntArg(args, 4, format_int) ||
        !ParseIntArg(args, 6, size)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    if (oip == nullptr || oip->func_get_audio == nullptr || length < 0) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    const DWORD format = static_cast<DWORD>(format_int);
    const int expected_size = CalculateOutputAudioBytes(length, oip->audio_ch, format);
    if (size <= 0 || expected_size < 0 || size > (expected_size > 0 ? expected_size : 1)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    int readed = 0;
    void* source = nullptr;
    if (length > 0) {
        source = oip->func_get_audio(start, length, &readed, format);
    }

    if (readed < 0 || readed > length) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    const int read_bytes = CalculateOutputAudioBytes(readed, oip->audio_ch, format);
    if (read_bytes < 0 || read_bytes > size || (read_bytes > 0 && source == nullptr)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    MappedWriteView transfer;
    if (!OpenMappedWriteView(args[5], size, transfer, error)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    if (read_bytes > 0 && !SafeCopyMemory(transfer.view, source, read_bytes)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    return WriteOutputBrokerLine(
        run,
        "OK " + std::to_string(request_id) + " " + std::to_string(read_bytes) + " " + std::to_string(readed),
        error);
}

bool HandleOutputAbortRequest(BrokerOutputRun* run, OUTPUT_INFO* oip, const std::vector<std::string>& args, std::wstring& error) {
    int request_id = 0;
    if (args.size() != 2 || !ParseIntArg(args, 1, request_id)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    const bool aborting = oip != nullptr && oip->func_is_abort != nullptr && oip->func_is_abort();
    return WriteOutputBrokerLine(run, "OK " + std::to_string(request_id) + " " + (aborting ? "1" : "0"), error);
}

bool HandleOutputRestRequest(BrokerOutputRun* run, OUTPUT_INFO* oip, const std::vector<std::string>& args, std::wstring& error) {
    int request_id = 0;
    int now = 0;
    int total = 0;
    if (args.size() != 4 ||
        !ParseIntArg(args, 1, request_id) ||
        !ParseIntArg(args, 2, now) ||
        !ParseIntArg(args, 3, total)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    if (oip != nullptr && oip->func_rest_time_disp != nullptr) {
        oip->func_rest_time_disp(now, total);
    }
    return WriteOutputBrokerLine(run, "OK " + std::to_string(request_id), error);
}

bool HandleOutputFlagRequest(BrokerOutputRun* run, const std::vector<std::string>& args, std::wstring& error) {
    int request_id = 0;
    int frame = 0;
    if (args.size() != 3 ||
        !ParseIntArg(args, 1, request_id) ||
        !ParseIntArg(args, 2, frame)) {
        return WriteOutputBrokerError(run, request_id, error);
    }

    return WriteOutputBrokerLine(run, "OK " + std::to_string(request_id) + " 0", error);
}

bool HandleOutputBrokerRequest(BrokerOutputRun* run, OUTPUT_INFO* oip, const std::string& line, std::wstring& error) {
    const std::vector<std::string> args = SplitCommand(line);
    if (args.empty()) {
        return true;
    }
    if (args[0] == "REQ_VIDEO") {
        return HandleOutputVideoRequest(run, oip, args, error);
    }
    if (args[0] == "REQ_AUDIO") {
        return HandleOutputAudioRequest(run, oip, args, error);
    }
    if (args[0] == "REQ_ABORT") {
        return HandleOutputAbortRequest(run, oip, args, error);
    }
    if (args[0] == "REQ_REST") {
        return HandleOutputRestRequest(run, oip, args, error);
    }
    if (args[0] == "REQ_FLAG") {
        return HandleOutputFlagRequest(run, args, error);
    }

    int request_id = 0;
    ParseIntArg(args, 1, request_id);
    return WriteOutputBrokerError(run, request_id, error);
}

bool RunOutputBySlot(RegisteredOutputPlugin* plugin, OUTPUT_INFO* oip) {
    if (plugin == nullptr || oip == nullptr || oip->savefile == nullptr) {
        return false;
    }
    if ((oip->flag & OUTPUT_INFO::FLAG_VIDEO) != 0 && oip->func_get_video == nullptr) {
        LogWarn(L"legacy output missing AviUtl2 video callback: " + plugin->name);
        return false;
    }
    if ((oip->flag & OUTPUT_INFO::FLAG_AUDIO) != 0 && oip->func_get_audio == nullptr) {
        LogWarn(L"legacy output missing AviUtl2 audio callback: " + plugin->name);
        return false;
    }

    BrokerOutputRun run;
    std::wstring error;
    if (!StartOutputBrokerRun(plugin, &run, error)) {
        LogWarn(L"failed to start output broker for " + plugin->name + L": " + error);
        DestroyOutputBrokerRun(&run, true);
        return false;
    }

    const std::string savefile_utf8 = compat::wide_to_utf8(oip->savefile);
    const std::string savefile_hex = compat::bytes_to_hex(reinterpret_cast<const uint8_t*>(savefile_utf8.data()), savefile_utf8.size());
    const int legacy_flag = oip->flag & (OUTPUT_INFO::FLAG_VIDEO | OUTPUT_INFO::FLAG_AUDIO);

    std::ostringstream command;
    command << "RUN " << legacy_flag
            << " " << oip->w
            << " " << oip->h
            << " " << oip->rate
            << " " << oip->scale
            << " " << oip->n
            << " " << oip->audio_rate
            << " " << oip->audio_ch
            << " " << oip->audio_n
            << " " << savefile_hex;

    if (!WriteOutputBrokerLine(&run, command.str(), error)) {
        LogWarn(L"failed to send output RUN command for " + plugin->name + L": " + error);
        DestroyOutputBrokerRun(&run, true);
        return false;
    }

    LogInfo(L"legacy output started: " + plugin->name + L" -> " + std::wstring(oip->savefile));

    constexpr DWORD kOutputWaitTimeout = 24u * 60u * 60u * 1000u;
    int unexpected_lines = 0;
    for (;;) {
        std::string line;
        if (!ReadOutputBrokerLine(&run, kOutputWaitTimeout, line, error)) {
            LogWarn(L"legacy output broker failed for " + plugin->name + L": " + error);
            DestroyOutputBrokerRun(&run, true);
            return false;
        }

        if (line.rfind("REQ_", 0) == 0) {
            if (!HandleOutputBrokerRequest(&run, oip, line, error)) {
                LogWarn(L"legacy output request failed for " + plugin->name + L": " + error);
                DestroyOutputBrokerRun(&run, true);
                return false;
            }
            continue;
        }

        std::string stage;
        if (ReadJsonStringUtf8(line, "stage", stage) && stage == "output") {
            bool result = false;
            const bool ok = ResponseOk(line) && ReadJsonBool(line, "result", result) && result;
            if (!ok) {
                LogWarn(L"legacy output returned failure for " + plugin->name + L": " + ResponseMessage(line));
            } else {
                LogInfo(L"legacy output completed: " + plugin->name);
            }
            WaitForSingleObject(run.process.hProcess, 5000);
            DestroyOutputBrokerRun(&run, true);
            return ok;
        }

        if (unexpected_lines < 5) {
            LogWarn(L"unexpected output broker line ignored: " + compat::utf8_to_wide(line.substr(0, 400)));
            ++unexpected_lines;
        }
    }
}

bool OutputBySlot(int slot, OUTPUT_INFO* oip) {
    RegisteredOutputPlugin* plugin = OutputPluginBySlot(slot);
    return RunOutputBySlot(plugin, oip);
}

#define DEFINE_OUTPUT_SLOT(n) bool OutputSlot##n(OUTPUT_INFO* oip) { return OutputBySlot(n, oip); }
DEFINE_OUTPUT_SLOT(0)
DEFINE_OUTPUT_SLOT(1)
DEFINE_OUTPUT_SLOT(2)
DEFINE_OUTPUT_SLOT(3)
DEFINE_OUTPUT_SLOT(4)
DEFINE_OUTPUT_SLOT(5)
DEFINE_OUTPUT_SLOT(6)
DEFINE_OUTPUT_SLOT(7)
DEFINE_OUTPUT_SLOT(8)
DEFINE_OUTPUT_SLOT(9)
DEFINE_OUTPUT_SLOT(10)
DEFINE_OUTPUT_SLOT(11)
DEFINE_OUTPUT_SLOT(12)
DEFINE_OUTPUT_SLOT(13)
DEFINE_OUTPUT_SLOT(14)
DEFINE_OUTPUT_SLOT(15)
#undef DEFINE_OUTPUT_SLOT

bool(*const kOutputSlots[kMaxOutputPluginSlots])(OUTPUT_INFO*) = {
    OutputSlot0, OutputSlot1, OutputSlot2, OutputSlot3,
    OutputSlot4, OutputSlot5, OutputSlot6, OutputSlot7,
    OutputSlot8, OutputSlot9, OutputSlot10, OutputSlot11,
    OutputSlot12, OutputSlot13, OutputSlot14, OutputSlot15
};

bool OutputConfigBySlot(int slot, HWND) {
    RegisteredOutputPlugin* plugin = OutputPluginBySlot(slot);
    if (plugin == nullptr) {
        return false;
    }

    const std::wstring broker_path = compat::join_path(g_plugin_dir, L"CompatBroker32.exe");
    const DWORD attrs = GetFileAttributesW(broker_path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        LogWarn(L"CompatBroker32.exe was not found for output config bridge");
        return false;
    }

    const std::wstring config_path = OutputConfigBlobPath(plugin);
    const std::wstring command_line = QuoteCommandLineArg(broker_path) + L" --config-output " +
        QuoteCommandLineArg(plugin->plugin_path) + L" " + QuoteCommandLineArg(config_path);
    std::string response;
    DWORD exit_code = 1;
    std::wstring error;
    if (!RunProcessCaptureStdout(command_line, compat::directory_name(plugin->plugin_path), 30 * 60 * 1000, response, exit_code, error)) {
        LogWarn(L"legacy output config failed for " + plugin->name + L": " + error);
        return false;
    }

    if (exit_code != 0 || !ResponseOk(response)) {
        const std::wstring message = ResponseMessage(response);
        LogWarn(L"legacy output config returned failure for " + plugin->name + L": " + message);
        return false;
    }

    LogInfo(L"legacy output config completed: " + plugin->name + L", config=" + config_path);
    return true;
}

#define DEFINE_OUTPUT_CONFIG_SLOT(n) bool OutputConfigSlot##n(HWND hwnd, HINSTANCE) { return OutputConfigBySlot(n, hwnd); }
DEFINE_OUTPUT_CONFIG_SLOT(0)
DEFINE_OUTPUT_CONFIG_SLOT(1)
DEFINE_OUTPUT_CONFIG_SLOT(2)
DEFINE_OUTPUT_CONFIG_SLOT(3)
DEFINE_OUTPUT_CONFIG_SLOT(4)
DEFINE_OUTPUT_CONFIG_SLOT(5)
DEFINE_OUTPUT_CONFIG_SLOT(6)
DEFINE_OUTPUT_CONFIG_SLOT(7)
DEFINE_OUTPUT_CONFIG_SLOT(8)
DEFINE_OUTPUT_CONFIG_SLOT(9)
DEFINE_OUTPUT_CONFIG_SLOT(10)
DEFINE_OUTPUT_CONFIG_SLOT(11)
DEFINE_OUTPUT_CONFIG_SLOT(12)
DEFINE_OUTPUT_CONFIG_SLOT(13)
DEFINE_OUTPUT_CONFIG_SLOT(14)
DEFINE_OUTPUT_CONFIG_SLOT(15)
#undef DEFINE_OUTPUT_CONFIG_SLOT

bool(*const kOutputConfigSlots[kMaxOutputPluginSlots])(HWND, HINSTANCE) = {
    OutputConfigSlot0, OutputConfigSlot1, OutputConfigSlot2, OutputConfigSlot3,
    OutputConfigSlot4, OutputConfigSlot5, OutputConfigSlot6, OutputConfigSlot7,
    OutputConfigSlot8, OutputConfigSlot9, OutputConfigSlot10, OutputConfigSlot11,
    OutputConfigSlot12, OutputConfigSlot13, OutputConfigSlot14, OutputConfigSlot15
};

LPCWSTR OutputConfigTextBySlot(int slot) {
    RegisteredOutputPlugin* plugin = OutputPluginBySlot(slot);
    return plugin == nullptr ? L"" : plugin->config_text.c_str();
}

#define DEFINE_OUTPUT_CONFIG_TEXT_SLOT(n) LPCWSTR OutputConfigTextSlot##n() { return OutputConfigTextBySlot(n); }
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(0)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(1)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(2)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(3)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(4)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(5)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(6)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(7)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(8)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(9)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(10)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(11)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(12)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(13)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(14)
DEFINE_OUTPUT_CONFIG_TEXT_SLOT(15)
#undef DEFINE_OUTPUT_CONFIG_TEXT_SLOT

LPCWSTR(*const kOutputConfigTextSlots[kMaxOutputPluginSlots])() = {
    OutputConfigTextSlot0, OutputConfigTextSlot1, OutputConfigTextSlot2, OutputConfigTextSlot3,
    OutputConfigTextSlot4, OutputConfigTextSlot5, OutputConfigTextSlot6, OutputConfigTextSlot7,
    OutputConfigTextSlot8, OutputConfigTextSlot9, OutputConfigTextSlot10, OutputConfigTextSlot11,
    OutputConfigTextSlot12, OutputConfigTextSlot13, OutputConfigTextSlot14, OutputConfigTextSlot15
};

bool InputClose(INPUT_HANDLE ih) {
    DestroyBrokerSession(static_cast<BrokerInputSession*>(ih), true);
    return true;
}

bool InputInfoGet(INPUT_HANDLE ih, INPUT_INFO* iip) {
    auto* session = static_cast<BrokerInputSession*>(ih);
    if (session == nullptr || iip == nullptr) {
        return false;
    }

    return RefreshInputInfo(session, iip);
}

int InputReadVideo(INPUT_HANDLE ih, int frame, void* buf) {
    auto* session = static_cast<BrokerInputSession*>(ih);
    if (session == nullptr || buf == nullptr || !EnsureInputInfo(session)) {
        return 0;
    }

    const int frame_bytes = CalculateVideoFrameBytes(session->video_format);
    if (frame_bytes <= 0) {
        LogWarn(L"unsupported or unknown video frame size");
        return 0;
    }

    MappingTransfer transfer;
    std::wstring error;
    if (!CreateMappingTransfer(frame_bytes, transfer, error)) {
        LogWarn(error);
        return 0;
    }

    const std::string command = "READ_VIDEO " + std::to_string(frame) + " " + compat::wide_to_utf8(transfer.name) + " " + std::to_string(frame_bytes);
    std::string response;
    const bool request_ok = BrokerRequest(session, command, response, error, 60000);
    if (!request_ok || !ResponseOk(response)) {
        if (error.empty()) {
            error = ResponseMessage(response);
        }
        LogWarn(L"legacy input read_video failed: " + error);
        if (!request_ok) {
            MarkBrokerSessionFailed(session, error);
        }
        return 0;
    }

    const int read_bytes = ResponseInt(response, "read_bytes");
    if (read_bytes <= 0 || read_bytes > frame_bytes) {
        LogWarn(L"legacy input read_video returned invalid size");
        return 0;
    }

    CopyMemory(buf, transfer.view, static_cast<SIZE_T>(read_bytes));
    return read_bytes;
}

int InputReadAudio(INPUT_HANDLE ih, int start, int length, void* buf) {
    auto* session = static_cast<BrokerInputSession*>(ih);
    if (session == nullptr || buf == nullptr || length < 0 || !EnsureInputInfo(session)) {
        return 0;
    }

    const int audio_bytes = CalculateAudioBytes(session->audio_format, length);
    if (audio_bytes <= 0 && length > 0) {
        LogWarn(L"unsupported or unknown audio buffer size");
        return 0;
    }

    MappingTransfer transfer;
    std::wstring error;
    if (!CreateMappingTransfer(audio_bytes > 0 ? audio_bytes : 1, transfer, error)) {
        LogWarn(error);
        return 0;
    }

    const std::string command = "READ_AUDIO " + std::to_string(start) + " " + std::to_string(length) + " " + compat::wide_to_utf8(transfer.name) + " " + std::to_string(transfer.size);
    std::string response;
    const bool request_ok = BrokerRequest(session, command, response, error, 60000);
    if (!request_ok || !ResponseOk(response)) {
        if (error.empty()) {
            error = ResponseMessage(response);
        }
        LogWarn(L"legacy input read_audio failed: " + error);
        if (!request_ok) {
            MarkBrokerSessionFailed(session, error);
        }
        return 0;
    }

    const int read_samples = ResponseInt(response, "read_samples");
    const int read_bytes = ResponseInt(response, "read_bytes");
    if (read_samples < 0 || read_samples > length || read_bytes < 0 || read_bytes > transfer.size) {
        LogWarn(L"legacy input read_audio returned invalid size");
        return 0;
    }

    if (read_bytes > 0) {
        CopyMemory(buf, transfer.view, static_cast<SIZE_T>(read_bytes));
    }
    return read_samples;
}

void RegisterInputPluginFromMetadata(const ProbeMetadata& metadata) {
    if (g_host == nullptr || g_host->register_input_plugin == nullptr || !metadata.ok) {
        return;
    }

    auto plugin = std::make_unique<RegisteredInputPlugin>();
    plugin->slot = static_cast<int>(g_registered_inputs.size());
    if (plugin->slot >= kMaxInputPluginSlots) {
        LogWarn(L"too many input plugins; skipping " + metadata.plugin_path);
        return;
    }
    plugin->plugin_path = metadata.plugin_path;
    plugin->legacy_name = metadata.name.empty() ? compat::file_name(metadata.plugin_path) : metadata.name;
    plugin->name = BuildLegacyDisplayName(plugin->legacy_name);
    plugin->information = metadata.information;
    plugin->filefilter = BuildMultiSz(metadata.filefilter_items);
    if (plugin->filefilter.size() <= 1) {
        plugin->filefilter = L"All files (*.*)";
        plugin->filefilter.push_back(L'\0');
        plugin->filefilter += L"*.*";
        plugin->filefilter.push_back(L'\0');
        plugin->filefilter.push_back(L'\0');
    }

    plugin->table.flag = metadata.flag & (INPUT_PLUGIN_TABLE::FLAG_VIDEO | INPUT_PLUGIN_TABLE::FLAG_AUDIO);
    plugin->table.name = plugin->name.c_str();
    plugin->table.filefilter = plugin->filefilter.c_str();
    plugin->table.information = plugin->information.c_str();
    plugin->table.func_open = kInputOpenSlots[plugin->slot];
    plugin->table.func_close = InputClose;
    plugin->table.func_info_get = InputInfoGet;
    plugin->table.func_read_video = InputReadVideo;
    plugin->table.func_read_audio = InputReadAudio;
    plugin->table.func_config = kInputConfigSlots[plugin->slot];
    plugin->table.func_set_track = nullptr;
    plugin->table.func_time_to_frame = nullptr;

    INPUT_PLUGIN_TABLE* table = &plugin->table;
    g_registered_inputs.push_back(std::move(plugin));
    g_host->register_input_plugin(table);

    LogInfo(L"registered input plugin metadata: " + g_registered_inputs.back()->name + L" from " + metadata.plugin_path);
}

void RegisterOutputPluginFromMetadata(const OutputProbeMetadata& metadata) {
    if (g_host == nullptr || g_host->register_output_plugin == nullptr || !metadata.ok) {
        return;
    }

    auto plugin = std::make_unique<RegisteredOutputPlugin>();
    plugin->slot = static_cast<int>(g_registered_outputs.size());
    if (plugin->slot >= kMaxOutputPluginSlots) {
        LogWarn(L"too many output plugins; skipping " + metadata.plugin_path);
        return;
    }
    plugin->plugin_path = metadata.plugin_path;
    plugin->legacy_name = NormalizeLegacyOutputName(
        metadata.plugin_path,
        metadata.name.empty() ? compat::file_name(metadata.plugin_path) : metadata.name);
    plugin->name = BuildLegacyDisplayName(plugin->legacy_name);
    plugin->information = NormalizeLegacyOutputInformation(metadata.plugin_path, metadata.information);
    plugin->config_text = plugin->information.empty() ? plugin->name : plugin->information;
    plugin->filefilter = BuildMultiSz(metadata.filefilter_items);
    if (plugin->filefilter.size() <= 1) {
        plugin->filefilter = L"All files (*.*)";
        plugin->filefilter.push_back(L'\0');
        plugin->filefilter += L"*.*";
        plugin->filefilter.push_back(L'\0');
        plugin->filefilter.push_back(L'\0');
    }

    plugin->table.flag = metadata.flag & (OUTPUT_PLUGIN_TABLE::FLAG_VIDEO | OUTPUT_PLUGIN_TABLE::FLAG_AUDIO | OUTPUT_PLUGIN_TABLE::FLAG_IMAGE);
    if (plugin->table.flag == 0) {
        plugin->table.flag = OUTPUT_PLUGIN_TABLE::FLAG_VIDEO | OUTPUT_PLUGIN_TABLE::FLAG_AUDIO;
    }
    plugin->table.name = plugin->name.c_str();
    plugin->table.filefilter = plugin->filefilter.c_str();
    plugin->table.information = plugin->information.c_str();
    plugin->table.func_output = kOutputSlots[plugin->slot];
    plugin->table.func_config = kOutputConfigSlots[plugin->slot];
    plugin->table.func_get_config_text = kOutputConfigTextSlots[plugin->slot];

    OUTPUT_PLUGIN_TABLE* table = &plugin->table;
    g_registered_outputs.push_back(std::move(plugin));
    g_host->register_output_plugin(table);

    LogInfo(L"registered output plugin metadata: " + g_registered_outputs.back()->name + L" from " + metadata.plugin_path);
}

int RegisterScannedInputPlugins() {
    EnsureLayout();

    int registered = 0;
    WIN32_FIND_DATAW find_data = {};
    const std::wstring pattern = compat::join_path(g_legacy_plugins_dir, L"*.aui");
    HANDLE find = FindFirstFileW(pattern.c_str(), &find_data);
    if (find == INVALID_HANDLE_VALUE) {
        LogInfo(L"no legacy .aui files found in " + g_legacy_plugins_dir);
        return 0;
    }

    do {
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }

        const std::wstring path = compat::join_path(g_legacy_plugins_dir, find_data.cFileName);
        const compat::PeImageInfo pe = compat::read_pe_image_info(path);
        const bool ready = pe.valid_pe && pe.is_i386 && (HasExport(pe, "GetInputPluginTable") || HasExport(pe, "GetInputPluginTable@0"));
        if (!ready) {
            LogWarn(L"skipping unsupported input candidate: " + path);
            continue;
        }

        ProbeMetadata metadata = RunBrokerProbeInput(path);
        if (!metadata.ok) {
            LogWarn(L"broker probe failed for " + path + L": " + compat::utf8_to_wide(metadata.error));
            continue;
        }

        RegisterInputPluginFromMetadata(metadata);
        ++registered;
    } while (FindNextFileW(find, &find_data));

    FindClose(find);
    return registered;
}

int RegisterScannedOutputPlugins() {
    EnsureLayout();

    int registered = 0;
    WIN32_FIND_DATAW find_data = {};
    const std::wstring pattern = compat::join_path(g_legacy_plugins_dir, L"*.auo");
    HANDLE find = FindFirstFileW(pattern.c_str(), &find_data);
    if (find == INVALID_HANDLE_VALUE) {
        LogInfo(L"no legacy .auo files found in " + g_legacy_plugins_dir);
        return 0;
    }

    do {
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }

        const std::wstring path = compat::join_path(g_legacy_plugins_dir, find_data.cFileName);
        const compat::PeImageInfo info = compat::read_pe_image_info(path);
        const bool has_get_output = HasExport(info, "GetOutputPluginTable") || HasExport(info, "GetOutputPluginTable@0");
        if (!info.valid_pe || !info.is_i386 || !has_get_output) {
            LogWarn(L"skipping unsupported output candidate: " + path);
            continue;
        }

        OutputProbeMetadata metadata = RunBrokerProbeOutput(path);
        if (!metadata.ok) {
            LogWarn(L"broker output probe failed for " + path + L": " + compat::utf8_to_wide(metadata.error));
            continue;
        }

        RegisterOutputPluginFromMetadata(metadata);
        ++registered;
    } while (FindNextFileW(find, &find_data));

    FindClose(find);
    return registered;
}

struct LegacyScriptFile {
    std::wstring source_path;
    std::wstring relative_path;
    bool definition_file = false;
    bool sidecar_file = false;
    bool dll_file = false;
};

void CollectLegacyScriptFiles(const std::wstring& root, const std::wstring& directory, std::vector<LegacyScriptFile>& files, int& unsupported_count) {
    WIN32_FIND_DATAW find_data = {};
    const std::wstring pattern = compat::join_path(directory, L"*");
    HANDLE find = FindFirstFileW(pattern.c_str(), &find_data);
    if (find == INVALID_HANDLE_VALUE) {
        return;
    }

    do {
        if (wcscmp(find_data.cFileName, L".") == 0 || wcscmp(find_data.cFileName, L"..") == 0) {
            continue;
        }

        const std::wstring path = compat::join_path(directory, find_data.cFileName);
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (_wcsicmp(find_data.cFileName, L"Microsoft.VC90.OpenMP") == 0) {
                continue;
            }
            CollectLegacyScriptFiles(root, path, files, unsupported_count);
            continue;
        }

        const bool definition = IsLegacyScriptDefinitionExtension(path);
        const bool sidecar = IsLegacyScriptSidecarExtension(path);
        const bool dll = IsLegacyScriptDllExtension(path);
        if (!definition && !sidecar && !dll) {
            ++unsupported_count;
            continue;
        }

        std::wstring relative = path;
        if (relative.rfind(root, 0) == 0) {
            relative.erase(0, root.size());
            while (!relative.empty() && (relative.front() == L'\\' || relative.front() == L'/')) {
                relative.erase(relative.begin());
            }
        }

        LegacyScriptFile file;
        file.source_path = path;
        file.relative_path = relative;
        file.definition_file = definition;
        file.sidecar_file = sidecar;
        file.dll_file = dll;
        files.push_back(std::move(file));
    } while (FindNextFileW(find, &find_data));

    FindClose(find);
}

void DeleteDirectoryContents(const std::wstring& directory) {
    WIN32_FIND_DATAW find_data = {};
    const std::wstring pattern = compat::join_path(directory, L"*");
    HANDLE find = FindFirstFileW(pattern.c_str(), &find_data);
    if (find == INVALID_HANDLE_VALUE) {
        return;
    }

    do {
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (wcscmp(find_data.cFileName, L".") == 0 || wcscmp(find_data.cFileName, L"..") == 0) {
                continue;
            }
        }
        const std::wstring path = compat::join_path(directory, find_data.cFileName);
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            DeleteDirectoryContents(path);
            RemoveDirectoryW(path.c_str());
        } else {
            DeleteFileW(path.c_str());
        }
    } while (FindNextFileW(find, &find_data));

    FindClose(find);
}

void DeleteSyncedScriptFiles() {
    DeleteDirectoryContents(g_script_sync_dir);
}

int SyncLegacyScripts() {
    EnsureLayout();

    std::vector<LegacyScriptFile> files;
    int unsupported_count = 0;
    CollectLegacyScriptFiles(g_legacy_script_dir, g_legacy_script_dir, files, unsupported_count);

    compat::create_directory_tree(g_script_sync_dir);
    DeleteSyncedScriptFiles();

    int synced = 0;
    int failed = 0;
    std::map<std::wstring, int> used_effect_keys;
    std::ostringstream report;
    report << "{\n";
    report << "  \"schema\": \"aviutl1compat.script_sync.v1\",\n";
    report << "  \"source_dir\": " << compat::json_string_wide(g_legacy_script_dir) << ",\n";
    report << "  \"target_root_dir\": " << compat::json_string_wide(g_script_root_dir) << ",\n";
    report << "  \"target_dir\": " << compat::json_string_wide(g_script_sync_dir) << ",\n";
    report << "  \"files\": [\n";

    for (size_t i = 0; i < files.size(); ++i) {
        const LegacyScriptFile& file = files[i];
        std::wstring error;
        std::vector<uint8_t> bytes;
        bool multi_script_file = LegacyScriptFileNameStartsAt(file.relative_path);
        bool ok = true;
        std::wstring target_path;

        if (file.dll_file) {
            const std::wstring module_name = FileStem(compat::file_name(file.relative_path));
            const std::string wrapper = GenerateLuaModuleWrapper(module_name);
            bytes.assign(wrapper.begin(), wrapper.end());
            target_path = compat::join_path(g_script_sync_dir, module_name + L".lua");
        } else {
            ok = ReadBinaryFile(file.source_path, bytes, error);
        }

        if (ok && file.definition_file) {
            std::wstring text;
            bool utf8 = false;
            bool bom = false;
            ok = DecodeScriptText(bytes, text, utf8, bom);
            if (ok) {
                const bool has_script_sections = HasLegacyScriptSections(text);
                multi_script_file = multi_script_file || has_script_sections;
                target_path = BuildLegacyScriptTargetPath(file.relative_path, file.definition_file, multi_script_file);
                PrefixLegacyScriptNames(text);
                NormalizeLegacyScriptPixelDataApi(text);
                if (has_script_sections) {
                    EnsureUniqueLegacyScriptSectionNames(text, used_effect_keys);
                } else {
                    target_path = EnsureUniqueLegacySingleScriptTargetPath(target_path, used_effect_keys);
                }
                ok = EncodeScriptText(text, true, false, bytes);
            }
            if (!ok && error.empty()) {
                error = L"failed to transform legacy script text";
            }
        }

        if (target_path.empty()) {
            target_path = BuildLegacyScriptTargetPath(file.relative_path, file.definition_file, multi_script_file);
        }

        if (ok) {
            compat::create_directory_tree(compat::directory_name(target_path));
            ok = WriteBinaryFile(target_path, bytes, error);
        }

        if (ok) {
            ++synced;
        } else {
            ++failed;
        }

        if (i != 0) {
            report << ",\n";
        }
        report << "    {\n";
        report << "      \"source\": " << compat::json_string_wide(file.source_path) << ",\n";
        report << "      \"target\": " << compat::json_string_wide(target_path) << ",\n";
        report << "      \"type\": " << compat::json_string_utf8(file.definition_file ? "definition" : (file.dll_file ? "lua_module_dll_wrapper" : "sidecar_lua")) << ",\n";
        report << "      \"ok\": " << (ok ? "true" : "false") << ",\n";
        report << "      \"message\": " << compat::json_string_wide(error) << "\n";
        report << "    }";
    }

    report << "\n";
    report << "  ],\n";
    report << "  \"synced\": " << synced << ",\n";
    report << "  \"failed\": " << failed << ",\n";
    report << "  \"unsupported_skipped\": " << unsupported_count << ",\n";
    report << "  \"notes\": [\n";
    report << "    \"Legacy script definition files are converted to UTF-8 AviUtl2 .anm2/.obj2/.cam2/.scn2/.tra2 files with [\\u7121\\u5370] in both filename and @script registration names.\",\n";
    report << "    \"Multi-script definition files are written with @ at the beginning of the filename so AviUtl2 parses @sections as script definitions.\",\n";
    report << "    \"All synced scripts are regenerated under Script\\\\AviUtl1Compat; Legacy\\\\Script subfolders are folded into output filenames with underscores.\",\n";
    report << "    \"Script\\\\AviUtl1Compat is cleared before each sync so removed Legacy\\\\Script files are removed from AviUtl2 as well.\",\n";
    report << "    \"Lua sidecar files are copied without renaming so require/package references keep working.\",\n";
    report << "    \"Known Lua C module DLL sidecars generate Lua wrappers that call the AviUtl1Compat 32bit broker bridge.\"\n";
    report << "  ]\n";
    report << "}\n";

    compat::write_file_utf8(compat::join_path(g_logs_dir, L"script_sync.json"), report.str(), false);

    if (synced > 0 || failed > 0 || unsupported_count > 0) {
        LogInfo(L"legacy script sync completed; synced=" + std::to_wstring(synced) +
            L", failed=" + std::to_wstring(failed) +
            L", unsupported_skipped=" + std::to_wstring(unsupported_count));
    }
    return synced;
}

void EnsureLayout() {
    if (g_plugin_dir.empty()) {
        const std::wstring module_path = compat::module_file_name(g_module);
        g_plugin_dir = module_path.empty() ? L"." : compat::directory_name(module_path);
    }

    g_logs_dir = compat::join_path(g_plugin_dir, L"Logs");
    g_legacy_plugins_dir = compat::join_path(g_plugin_dir, L"Legacy\\Plugins");
    g_legacy_script_dir = compat::join_path(g_plugin_dir, L"Legacy\\Script");
    g_script_root_dir = compat::join_path(AppDataRoot(), L"Script");
    g_script_sync_dir = compat::join_path(g_script_root_dir, L"AviUtl1Compat");

    compat::create_directory_tree(compat::join_path(g_plugin_dir, L"Legacy"));
    compat::create_directory_tree(g_legacy_plugins_dir);
    compat::create_directory_tree(g_legacy_script_dir);
    compat::create_directory_tree(compat::join_path(g_plugin_dir, L"Legacy\\Config"));
    compat::create_directory_tree(compat::join_path(g_plugin_dir, L"Legacy\\Cache"));
    compat::create_directory_tree(compat::join_path(g_plugin_dir, L"Shim"));
    compat::create_directory_tree(compat::join_path(g_plugin_dir, L"Tools"));
    compat::create_directory_tree(g_logs_dir);
    compat::create_directory_tree(g_script_root_dir);
}

void LogInfo(const std::wstring& message) {
    EnsureLayout();

    if (g_logger != nullptr && g_logger->info != nullptr) {
        std::wstring clipped = message.substr(0, 1000);
        g_logger->info(g_logger, clipped.c_str());
    }

    compat::write_file_utf8(
        compat::join_path(g_logs_dir, L"AviUtl1Compat.log"),
        "[info] " + compat::wide_to_utf8(message) + "\n",
        true);
}

void LogWarn(const std::wstring& message) {
    EnsureLayout();

    if (g_logger != nullptr && g_logger->warn != nullptr) {
        std::wstring clipped = message.substr(0, 1000);
        g_logger->warn(g_logger, clipped.c_str());
    }

    compat::write_file_utf8(
        compat::join_path(g_logs_dir, L"AviUtl1Compat.log"),
        "[warn] " + compat::wide_to_utf8(message) + "\n",
        true);
}

std::wstring WriteScanReport() {
    EnsureLayout();

    const std::wstring report_path = compat::join_path(g_logs_dir, L"scan.json");
    const std::wstring broker_path = compat::join_path(g_plugin_dir, L"CompatBroker32.exe");

    std::vector<std::wstring> plugins;
    WIN32_FIND_DATAW find_data = {};
    const std::wstring pattern = compat::join_path(g_legacy_plugins_dir, L"*.aui");
    HANDLE find = FindFirstFileW(pattern.c_str(), &find_data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                plugins.push_back(compat::join_path(g_legacy_plugins_dir, find_data.cFileName));
            }
        } while (FindNextFileW(find, &find_data));
        FindClose(find);
    }

    std::vector<std::wstring> output_plugins;
    const std::wstring output_pattern = compat::join_path(g_legacy_plugins_dir, L"*.auo");
    find = FindFirstFileW(output_pattern.c_str(), &find_data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                output_plugins.push_back(compat::join_path(g_legacy_plugins_dir, find_data.cFileName));
            }
        } while (FindNextFileW(find, &find_data));
        FindClose(find);
    }

    std::vector<LegacyScriptFile> script_files;
    int unsupported_script_count = 0;
    CollectLegacyScriptFiles(g_legacy_script_dir, g_legacy_script_dir, script_files, unsupported_script_count);

    std::ostringstream json;
    json << "{\n";
    json << "  \"schema\": \"" << AVIUTL1COMPAT_SCAN_SCHEMA << "\",\n";
    json << "  \"version\": " << compat::json_string_wide(AVIUTL1COMPAT_VERSION) << ",\n";
    json << "  \"phase\": \"phase8_script_native_sync_initial\",\n";
    json << "  \"plugin_dir\": " << compat::json_string_wide(g_plugin_dir) << ",\n";
    json << "  \"app_data_path\": " << compat::json_string_wide(g_config != nullptr && g_config->app_data_path != nullptr ? g_config->app_data_path : L"") << ",\n";
    json << "  \"legacy_plugins_dir\": " << compat::json_string_wide(g_legacy_plugins_dir) << ",\n";
    json << "  \"legacy_script_dir\": " << compat::json_string_wide(g_legacy_script_dir) << ",\n";
    json << "  \"script_root_dir\": " << compat::json_string_wide(g_script_root_dir) << ",\n";
    json << "  \"script_sync_dir\": " << compat::json_string_wide(g_script_sync_dir) << ",\n";
    json << "  \"broker_path\": " << compat::json_string_wide(broker_path) << ",\n";
    json << "  \"plugins\": [\n";

    for (size_t i = 0; i < plugins.size(); ++i) {
        const compat::PeImageInfo info = compat::read_pe_image_info(plugins[i]);
        const bool has_get_input = HasExport(info, "GetInputPluginTable") || HasExport(info, "GetInputPluginTable@0");
        if (i != 0) {
            json << ",\n";
        }
        json << "    {\n";
        json << "      \"path\": " << compat::json_string_wide(plugins[i]) << ",\n";
        json << "      \"file\": " << compat::json_string_wide(compat::file_name(plugins[i])) << ",\n";
        json << "      \"file_read\": " << (info.file_read ? "true" : "false") << ",\n";
        json << "      \"valid_pe\": " << (info.valid_pe ? "true" : "false") << ",\n";
        json << "      \"machine\": " << compat::json_string_wide(compat::hex_u16(info.machine)) << ",\n";
        json << "      \"arch\": " << compat::json_string_utf8(info.is_i386 ? "x86" : (info.is_pe64 ? "x64" : "unknown")) << ",\n";
        json << "      \"is_pe32\": " << (info.is_pe32 ? "true" : "false") << ",\n";
        json << "      \"has_get_input_plugin_table\": " << (has_get_input ? "true" : "false") << ",\n";
        json << "      \"exports\": " << JsonArray(info.exports) << ",\n";
        json << "      \"import_dlls\": " << JsonArray(info.import_dlls) << ",\n";
        json << "      \"status\": " << compat::json_string_utf8(info.valid_pe && info.is_i386 && has_get_input ? "probe_ready" : "unsupported_or_not_input") << ",\n";
        json << "      \"error\": " << compat::json_string_utf8(info.error) << "\n";
        json << "    }";
    }

    json << "\n";
    json << "  ],\n";
    json << "  \"output_plugins\": [\n";

    for (size_t i = 0; i < output_plugins.size(); ++i) {
        const compat::PeImageInfo info = compat::read_pe_image_info(output_plugins[i]);
        const bool has_get_output = HasExport(info, "GetOutputPluginTable") || HasExport(info, "GetOutputPluginTable@0");
        if (i != 0) {
            json << ",\n";
        }
        json << "    {\n";
        json << "      \"path\": " << compat::json_string_wide(output_plugins[i]) << ",\n";
        json << "      \"file\": " << compat::json_string_wide(compat::file_name(output_plugins[i])) << ",\n";
        json << "      \"file_read\": " << (info.file_read ? "true" : "false") << ",\n";
        json << "      \"valid_pe\": " << (info.valid_pe ? "true" : "false") << ",\n";
        json << "      \"machine\": " << compat::json_string_wide(compat::hex_u16(info.machine)) << ",\n";
        json << "      \"arch\": " << compat::json_string_utf8(info.is_i386 ? "x86" : (info.is_pe64 ? "x64" : "unknown")) << ",\n";
        json << "      \"is_pe32\": " << (info.is_pe32 ? "true" : "false") << ",\n";
        json << "      \"has_get_output_plugin_table\": " << (has_get_output ? "true" : "false") << ",\n";
        json << "      \"exports\": " << JsonArray(info.exports) << ",\n";
        json << "      \"import_dlls\": " << JsonArray(info.import_dlls) << ",\n";
        json << "      \"status\": " << compat::json_string_utf8(info.valid_pe && info.is_i386 && has_get_output ? "probe_ready" : "unsupported_or_not_output") << ",\n";
        json << "      \"error\": " << compat::json_string_utf8(info.error) << "\n";
        json << "    }";
    }

    json << "\n";
    json << "  ],\n";
    json << "  \"script_files\": [\n";

    for (size_t i = 0; i < script_files.size(); ++i) {
        const LegacyScriptFile& file = script_files[i];
        const std::wstring target_path = file.dll_file
            ? compat::join_path(g_script_sync_dir, FileStem(compat::file_name(file.relative_path)) + L".lua")
            : BuildLegacyScriptTargetPath(
                file.relative_path,
                file.definition_file,
                LegacyScriptFileNameStartsAt(file.relative_path));
        if (i != 0) {
            json << ",\n";
        }
        json << "    {\n";
        json << "      \"source\": " << compat::json_string_wide(file.source_path) << ",\n";
        json << "      \"relative\": " << compat::json_string_wide(file.relative_path) << ",\n";
        json << "      \"target\": " << compat::json_string_wide(target_path) << ",\n";
        json << "      \"type\": " << compat::json_string_utf8(file.definition_file ? "definition" : (file.dll_file ? "lua_module_dll_wrapper" : "sidecar_lua")) << "\n";
        json << "    }";
    }

    json << "\n";
    json << "  ],\n";
    json << "  \"script_unsupported_skipped\": " << unsupported_script_count << ",\n";
    json << "  \"notes\": [\n";
    json << "    \"Phase 8: probe-ready .aui and .auo files are registered through 32bit broker metadata probes, and legacy scripts are synced for AviUtl2 native loading.\",\n";
    json << "    \"Input .aui open/info/read/close/config are bridged through 32bit broker processes.\",\n";
    json << "    \"Output .auo config and initial output execution are bridged through a 32bit broker process.\",\n";
    json << "    \"Legacy script definition files are converted from Legacy\\\\Script to UTF-8 AviUtl2 .anm2/.obj2/.cam2/.scn2/.tra2 files with [\\u7121\\u5370] in filenames and @script names.\",\n";
    json << "    \"All legacy scripts are regenerated under Script\\\\AviUtl1Compat; source subfolders are folded into output filenames with underscores.\",\n";
    json << "    \"Known legacy Lua C module DLLs can generate Lua wrappers that call the AviUtl1Compat script module and 32bit broker bridge.\",\n";
    json << "    \"Active broker sessions are tracked and shut down on plugin unload or re-registration.\",\n";
    json << "    \"Input config callbacks are bridged by launching a short-lived 32bit broker process.\"\n";
    json << "  ]\n";
    json << "}\n";

    compat::write_file_utf8(report_path, json.str(), false);
    return report_path;
}

void CALLBACK MenuWriteScanReport(HWND hwnd, HINSTANCE) {
    const std::wstring report_path = WriteScanReport();
    LogInfo(L"scan report written: " + report_path);
    MessageBoxW(hwnd, (L"Scan report written:\n" + report_path).c_str(), L"AviUtl1Compat", MB_OK | MB_ICONINFORMATION);
}

void CALLBACK MenuSyncLegacyScripts(HWND hwnd, HINSTANCE) {
    const int synced = SyncLegacyScripts();
    const std::wstring report_path = compat::join_path(g_logs_dir, L"script_sync.json");
    MessageBoxW(
        hwnd,
        (L"Legacy scripts synced: " + std::to_wstring(synced) + L"\n" + report_path).c_str(),
        L"AviUtl1Compat",
        MB_OK | MB_ICONINFORMATION);
}

void CALLBACK MenuOpenPluginFolder(HWND hwnd, HINSTANCE) {
    EnsureLayout();
    HINSTANCE result = ShellExecuteW(hwnd, L"open", g_plugin_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) {
        LogWarn(L"failed to open plugin folder");
    }
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

EXTERN_C __declspec(dllexport) DWORD RequiredVersion() {
    return 2003300;
}

EXTERN_C __declspec(dllexport) void InitializeLogger(LOG_HANDLE* logger) {
    g_logger = logger;
}

EXTERN_C __declspec(dllexport) void InitializeConfig(CONFIG_HANDLE* config) {
    g_config = config;
}

EXTERN_C __declspec(dllexport) bool InitializePlugin(DWORD version) {
    EnsureLayout();
    std::wstringstream message;
    message << L"InitializePlugin version=" << version << L", plugin_dir=" << g_plugin_dir;
    LogInfo(message.str());
    return true;
}

EXTERN_C __declspec(dllexport) void UninitializePlugin() {
    ShutdownAllBrokerSessions(true);
    ResetTFamiliarState();
    LogInfo(L"UninitializePlugin");
}

EXTERN_C __declspec(dllexport) COMMON_PLUGIN_TABLE* GetCommonPluginTable(void) {
    return &g_common_plugin_table;
}

EXTERN_C __declspec(dllexport) void RegisterPlugin(HOST_APP_TABLE* host) {
    g_host = host;
    EnsureLayout();
    ShutdownAllBrokerSessions(true);
    ResetTFamiliarState();
    g_registered_inputs.clear();
    g_registered_outputs.clear();

    if (g_host != nullptr && g_host->set_plugin_information != nullptr) {
        g_host->set_plugin_information(g_common_plugin_table.information);
    }

    if (g_host != nullptr && g_host->register_script_module != nullptr) {
        g_host->register_script_module(&g_script_module_table);
    }

    if (g_host != nullptr && g_host->register_config_menu != nullptr) {
        g_host->register_config_menu(L"AviUtl1Compat\\Sync legacy scripts", MenuSyncLegacyScripts);
        g_host->register_config_menu(L"AviUtl1Compat\\Write scan report", MenuWriteScanReport);
        g_host->register_config_menu(L"AviUtl1Compat\\Open plugin folder", MenuOpenPluginFolder);
    }

    const int synced_scripts = SyncLegacyScripts();
    const std::wstring report_path = WriteScanReport();
    const int registered_inputs = RegisterScannedInputPlugins();
    const int registered_outputs = RegisterScannedOutputPlugins();
    LogInfo(L"RegisterPlugin completed; registered_inputs=" + std::to_wstring(registered_inputs) +
        L", registered_outputs=" + std::to_wstring(registered_outputs) +
        L", synced_scripts=" + std::to_wstring(synced_scripts) + L", scan report=" + report_path);
}

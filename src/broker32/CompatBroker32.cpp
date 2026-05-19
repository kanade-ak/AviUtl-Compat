#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <ole2.h>

#include "CompatProtocol.h"
#include "LegacyAviUtl1Input.h"
#include "LegacyAviUtl1Output.h"
#include "WinUtil.h"

#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace {

using GetInputPluginTableFn = LegacyInputPluginTable* (__stdcall*)();
using GetOutputPluginTableFn = LegacyOutputPluginTable* (__stdcall*)();

bool SafeReadChar(const char* ptr, char* value) {
    __try {
        *value = *ptr;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCopyInputTable(LegacyInputPluginTable* source, LegacyInputPluginTable* dest) {
    __try {
        *dest = *source;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeCopyOutputTable(LegacyOutputPluginTable* source, LegacyOutputPluginTable* dest) {
    __try {
        *dest = *source;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

LegacyInputPluginTable* SafeCallGetInputPluginTable(GetInputPluginTableFn function) {
    __try {
        return function();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

LegacyOutputPluginTable* SafeCallGetOutputPluginTable(GetOutputPluginTableFn function) {
    __try {
        return function();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

BOOL SafeCallPluginInit(LegacyInputPluginTable& table) {
    if (table.func_init == nullptr) {
        return TRUE;
    }
    __try {
        return table.func_init();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
}

BOOL SafeCallPluginInit(LegacyOutputPluginTable& table) {
    if (table.func_init == nullptr) {
        return TRUE;
    }
    __try {
        return table.func_init();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
}

BOOL SafeCallPluginExit(LegacyInputPluginTable& table) {
    if (table.func_exit == nullptr) {
        return TRUE;
    }
    __try {
        return table.func_exit();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
}

BOOL SafeCallPluginExit(LegacyOutputPluginTable& table) {
    if (table.func_exit == nullptr) {
        return TRUE;
    }
    __try {
        return table.func_exit();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
}

void* SafeCallInputOpen(LegacyInputPluginTable& table, char* file) {
    if (table.func_open == nullptr) {
        return nullptr;
    }
    __try {
        return table.func_open(file);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

BOOL SafeCallInputClose(LegacyInputPluginTable& table, void* handle) {
    if (table.func_close == nullptr || handle == nullptr) {
        return TRUE;
    }
    __try {
        return table.func_close(handle);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
}

BOOL SafeCallInputInfoGet(LegacyInputPluginTable& table, void* handle, LegacyInputInfo* info) {
    if (table.func_info_get == nullptr || handle == nullptr || info == nullptr) {
        return FALSE;
    }
    __try {
        return table.func_info_get(handle, info);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
}

int SafeCallInputReadVideo(LegacyInputPluginTable& table, void* handle, int frame, void* buffer) {
    if (table.func_read_video == nullptr || handle == nullptr || buffer == nullptr) {
        return 0;
    }
    __try {
        return table.func_read_video(handle, frame, buffer);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int SafeCallInputReadAudio(LegacyInputPluginTable& table, void* handle, int start, int length, void* buffer) {
    if (table.func_read_audio == nullptr || handle == nullptr || buffer == nullptr) {
        return 0;
    }
    __try {
        return table.func_read_audio(handle, start, length, buffer);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

BOOL SafeCallInputConfig(LegacyInputPluginTable& table, HMODULE module, HWND owner) {
    if (table.func_config == nullptr) {
        return FALSE;
    }
    __try {
        return table.func_config(owner, reinterpret_cast<HINSTANCE>(module));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
}

BOOL SafeCallOutputConfig(LegacyOutputPluginTable& table, HMODULE module, HWND owner) {
    if (table.func_config == nullptr) {
        return FALSE;
    }
    __try {
        return table.func_config(owner, reinterpret_cast<HINSTANCE>(module));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
}

int SafeCallOutputConfigGet(LegacyOutputPluginTable& table, void* data, int size) {
    if (table.func_config_get == nullptr) {
        return 0;
    }
    __try {
        return table.func_config_get(data, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int SafeCallOutputConfigSet(LegacyOutputPluginTable& table, void* data, int size) {
    if (table.func_config_set == nullptr) {
        return 0;
    }
    __try {
        return table.func_config_set(data, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

BOOL SafeCallOutput(LegacyOutputPluginTable& table, LegacyOutputInfo* info) {
    if (table.func_output == nullptr || info == nullptr) {
        return FALSE;
    }
    __try {
        return table.func_output(info);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
}

int SafeReadWaveBlockAlign(WAVEFORMATEX* format) {
    if (format == nullptr) {
        return 0;
    }
    __try {
        return format->nBlockAlign;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool SafeCopyBytes(const void* source, int size, std::vector<uint8_t>& out) {
    out.clear();
    if (source == nullptr || size <= 0) {
        return true;
    }
    __try {
        const auto* first = static_cast<const uint8_t*>(source);
        out.assign(first, first + size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out.clear();
        return false;
    }
}

std::string SafeAcpString(const char* text, size_t max_len = 8192) {
    if (text == nullptr) {
        return {};
    }

    std::string bytes;
    bytes.reserve(128);
    for (size_t i = 0; i < max_len; ++i) {
        char c = 0;
        if (!SafeReadChar(text + i, &c)) {
            break;
        }
        if (c == '\0') {
            break;
        }
        bytes.push_back(c);
    }

    return compat::acp_bytes_to_utf8(bytes.data(), static_cast<int>(bytes.size()));
}

std::vector<std::string> SafeAcpMultiSz(const char* text, size_t max_len = 32768) {
    std::vector<std::string> result;
    if (text == nullptr) {
        return result;
    }

    std::string current;
    for (size_t i = 0; i < max_len; ++i) {
        char c = 0;
        if (!SafeReadChar(text + i, &c)) {
            break;
        }
        if (c == '\0') {
            if (current.empty()) {
                break;
            }
            result.push_back(compat::acp_bytes_to_utf8(current.data(), static_cast<int>(current.size())));
            current.clear();
            continue;
        }
        current.push_back(c);
    }

    if (!current.empty()) {
        result.push_back(compat::acp_bytes_to_utf8(current.data(), static_cast<int>(current.size())));
    }

    return result;
}

void WriteStdoutUtf8(const std::string& text) {
    DWORD written = 0;
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output != INVALID_HANDLE_VALUE && output != nullptr) {
        WriteFile(output, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    }
}

std::string JsonBool(bool value) {
    return value ? "true" : "false";
}

std::string JsonStringArray(const std::vector<std::string>& values) {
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

std::string FailureJson(const std::wstring& plugin_path, const char* stage, DWORD error, const std::string& detail) {
    std::ostringstream json;
    json << "{\n";
    json << "  \"schema\": \"aviutl1compat.broker.probe_input.v1\",\n";
    json << "  \"protocol_version\": " << AVIUTL1COMPAT_PROTOCOL_VERSION << ",\n";
    json << "  \"ok\": false,\n";
    json << "  \"plugin_path\": " << compat::json_string_wide(plugin_path) << ",\n";
    json << "  \"stage\": " << compat::json_string_utf8(stage) << ",\n";
    json << "  \"win32_error\": " << error << ",\n";
    json << "  \"message\": " << compat::json_string_utf8(detail) << "\n";
    json << "}\n";
    return json.str();
}

struct LoadedInputPlugin {
    HMODULE module = nullptr;
    LegacyInputPluginTable table = {};
    bool initialized = false;
};

struct LoadedOutputPlugin {
    HMODULE module = nullptr;
    LegacyOutputPluginTable table = {};
    bool initialized = false;
};

struct LuaApi {
    HMODULE module = nullptr;
    struct lua_State;
    using LuaState = lua_State;
    LuaState* (__cdecl* luaL_newstate)() = nullptr;
    void (__cdecl* luaL_openlibs)(LuaState*) = nullptr;
    void (__cdecl* lua_close)(LuaState*) = nullptr;
    int (__cdecl* lua_pcall)(LuaState*, int, int, int) = nullptr;
    void (__cdecl* lua_getfield)(LuaState*, int, const char*) = nullptr;
    void (__cdecl* lua_setfield)(LuaState*, int, const char*) = nullptr;
    int (__cdecl* lua_gettop)(LuaState*) = nullptr;
    void (__cdecl* lua_settop)(LuaState*, int) = nullptr;
    int (__cdecl* lua_type)(LuaState*, int) = nullptr;
    void (__cdecl* lua_pushnumber)(LuaState*, double) = nullptr;
    void (__cdecl* lua_pushboolean)(LuaState*, int) = nullptr;
    void (__cdecl* lua_pushnil)(LuaState*) = nullptr;
    void (__cdecl* lua_pushlstring)(LuaState*, const char*, size_t) = nullptr;
    void (__cdecl* lua_pushlightuserdata)(LuaState*, void*) = nullptr;
    int (__cdecl* lua_toboolean)(LuaState*, int) = nullptr;
    double (__cdecl* lua_tonumber)(LuaState*, int) = nullptr;
    void* (__cdecl* lua_touserdata)(LuaState*, int) = nullptr;
    const char* (__cdecl* lua_tolstring)(LuaState*, int, size_t*) = nullptr;
};

constexpr int kLuaGlobalsIndex = -10002;
constexpr int kLuaMultRet = -1;
constexpr int kLuaTypeBoolean = 1;
constexpr int kLuaTypeLightUserData = 2;
constexpr int kLuaTypeNumber = 3;
constexpr int kLuaTypeString = 4;
constexpr int kLuaTypeUserData = 7;
using LuaOpenFn = int (__cdecl*)(LuaApi::LuaState*);

struct LuaMapping {
    HANDLE mapping = nullptr;
    void* view = nullptr;
    int size = 0;

    ~LuaMapping() {
        if (view != nullptr) {
            UnmapViewOfFile(view);
        }
        if (mapping != nullptr) {
            CloseHandle(mapping);
        }
    }
};

void UnloadInputPlugin(LoadedInputPlugin& plugin) {
    if (plugin.initialized) {
        SafeCallPluginExit(plugin.table);
        plugin.initialized = false;
    }
    if (plugin.module != nullptr) {
        FreeLibrary(plugin.module);
        plugin.module = nullptr;
    }
    plugin.table = {};
}

void UnloadOutputPlugin(LoadedOutputPlugin& plugin) {
    if (plugin.initialized) {
        SafeCallPluginExit(plugin.table);
        plugin.initialized = false;
    }
    if (plugin.module != nullptr) {
        FreeLibrary(plugin.module);
        plugin.module = nullptr;
    }
    plugin.table = {};
}

bool LoadInputPlugin(const std::wstring& plugin_path, LoadedInputPlugin& plugin, std::string& export_name, std::string& error) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);

    const std::wstring plugin_directory = compat::directory_name(plugin_path);
    SetCurrentDirectoryW(plugin_directory.c_str());
    SetDllDirectoryW(plugin_directory.c_str());

    plugin.module = LoadLibraryExW(plugin_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (plugin.module == nullptr) {
        const DWORD last_error = GetLastError();
        error = "LoadLibraryExW failed: " + compat::wide_to_utf8(compat::last_error_message(last_error));
        return false;
    }

    auto proc = reinterpret_cast<GetInputPluginTableFn>(GetProcAddress(plugin.module, "GetInputPluginTable"));
    export_name = "GetInputPluginTable";
    if (proc == nullptr) {
        proc = reinterpret_cast<GetInputPluginTableFn>(GetProcAddress(plugin.module, "GetInputPluginTable@0"));
        export_name = "GetInputPluginTable@0";
    }
    if (proc == nullptr) {
        error = "GetInputPluginTable export was not found";
        UnloadInputPlugin(plugin);
        return false;
    }

    LegacyInputPluginTable* table_ptr = SafeCallGetInputPluginTable(proc);
    if (table_ptr == nullptr) {
        error = "GetInputPluginTable returned null or raised an exception";
        UnloadInputPlugin(plugin);
        return false;
    }

    if (!SafeCopyInputTable(table_ptr, &plugin.table)) {
        error = "failed to read INPUT_PLUGIN_TABLE";
        UnloadInputPlugin(plugin);
        return false;
    }

    if (!SafeCallPluginInit(plugin.table)) {
        error = "func_init failed";
        UnloadInputPlugin(plugin);
        return false;
    }
    plugin.initialized = true;
    return true;
}

bool LoadOutputPlugin(const std::wstring& plugin_path, LoadedOutputPlugin& plugin, std::string& export_name, std::string& error) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);

    const std::wstring plugin_directory = compat::directory_name(plugin_path);
    SetCurrentDirectoryW(plugin_directory.c_str());
    SetDllDirectoryW(plugin_directory.c_str());

    plugin.module = LoadLibraryExW(plugin_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (plugin.module == nullptr) {
        const DWORD last_error = GetLastError();
        error = "LoadLibraryExW failed: " + compat::wide_to_utf8(compat::last_error_message(last_error));
        return false;
    }

    auto proc = reinterpret_cast<GetOutputPluginTableFn>(GetProcAddress(plugin.module, "GetOutputPluginTable"));
    export_name = "GetOutputPluginTable";
    if (proc == nullptr) {
        proc = reinterpret_cast<GetOutputPluginTableFn>(GetProcAddress(plugin.module, "GetOutputPluginTable@0"));
        export_name = "GetOutputPluginTable@0";
    }
    if (proc == nullptr) {
        error = "GetOutputPluginTable export was not found";
        UnloadOutputPlugin(plugin);
        return false;
    }

    LegacyOutputPluginTable* table_ptr = SafeCallGetOutputPluginTable(proc);
    if (table_ptr == nullptr) {
        error = "GetOutputPluginTable returned null or raised an exception";
        UnloadOutputPlugin(plugin);
        return false;
    }

    if (!SafeCopyOutputTable(table_ptr, &plugin.table)) {
        error = "failed to read OUTPUT_PLUGIN_TABLE";
        UnloadOutputPlugin(plugin);
        return false;
    }

    if (!SafeCallPluginInit(plugin.table)) {
        error = "func_init failed";
        UnloadOutputPlugin(plugin);
        return false;
    }
    plugin.initialized = true;
    return true;
}

int ProbeInput(const std::wstring& plugin_path) {
    wchar_t previous_directory[MAX_PATH] = {};
    GetCurrentDirectoryW(static_cast<DWORD>(std::size(previous_directory)), previous_directory);
    const std::wstring plugin_directory = compat::directory_name(plugin_path);

    LoadedInputPlugin plugin;
    std::string export_name;
    std::string load_error;
    if (!LoadInputPlugin(plugin_path, plugin, export_name, load_error)) {
        WriteStdoutUtf8(FailureJson(plugin_path, "LoadInputPlugin", GetLastError(), load_error));
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 10;
    }

    std::ostringstream json;
    json << "{\n";
    json << "  \"schema\": \"aviutl1compat.broker.probe_input.v1\",\n";
    json << "  \"protocol_version\": " << AVIUTL1COMPAT_PROTOCOL_VERSION << ",\n";
    json << "  \"ok\": true,\n";
    json << "  \"plugin_path\": " << compat::json_string_wide(plugin_path) << ",\n";
    json << "  \"plugin_directory\": " << compat::json_string_wide(plugin_directory) << ",\n";
    json << "  \"export_name\": " << compat::json_string_utf8(export_name) << ",\n";
    json << "  \"flag\": " << plugin.table.flag << ",\n";
    json << "  \"name\": " << compat::json_string_utf8(SafeAcpString(plugin.table.name)) << ",\n";
    json << "  \"filefilter\": " << JsonStringArray(SafeAcpMultiSz(plugin.table.filefilter)) << ",\n";
    json << "  \"information\": " << compat::json_string_utf8(SafeAcpString(plugin.table.information)) << ",\n";
    json << "  \"callbacks\": {\n";
    json << "    \"func_init\": " << JsonBool(plugin.table.func_init != nullptr) << ",\n";
    json << "    \"func_exit\": " << JsonBool(plugin.table.func_exit != nullptr) << ",\n";
    json << "    \"func_open\": " << JsonBool(plugin.table.func_open != nullptr) << ",\n";
    json << "    \"func_close\": " << JsonBool(plugin.table.func_close != nullptr) << ",\n";
    json << "    \"func_info_get\": " << JsonBool(plugin.table.func_info_get != nullptr) << ",\n";
    json << "    \"func_read_video\": " << JsonBool(plugin.table.func_read_video != nullptr) << ",\n";
    json << "    \"func_read_audio\": " << JsonBool(plugin.table.func_read_audio != nullptr) << ",\n";
    json << "    \"func_is_keyframe\": " << JsonBool(plugin.table.func_is_keyframe != nullptr) << ",\n";
    json << "    \"func_config\": " << JsonBool(plugin.table.func_config != nullptr) << "\n";
    json << "  }\n";
    json << "}\n";

    WriteStdoutUtf8(json.str());

    UnloadInputPlugin(plugin);
    SetDllDirectoryW(nullptr);
    SetCurrentDirectoryW(previous_directory);
    return 0;
}

int ProbeOutput(const std::wstring& plugin_path) {
    wchar_t previous_directory[MAX_PATH] = {};
    GetCurrentDirectoryW(static_cast<DWORD>(std::size(previous_directory)), previous_directory);
    const std::wstring plugin_directory = compat::directory_name(plugin_path);

    LoadedOutputPlugin plugin;
    std::string export_name;
    std::string load_error;
    if (!LoadOutputPlugin(plugin_path, plugin, export_name, load_error)) {
        WriteStdoutUtf8(FailureJson(plugin_path, "LoadOutputPlugin", GetLastError(), load_error));
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 10;
    }

    const int config_size = SafeCallOutputConfigGet(plugin.table, nullptr, 0);

    std::ostringstream json;
    json << "{\n";
    json << "  \"schema\": \"aviutl1compat.broker.probe_output.v1\",\n";
    json << "  \"protocol_version\": " << AVIUTL1COMPAT_PROTOCOL_VERSION << ",\n";
    json << "  \"ok\": true,\n";
    json << "  \"plugin_path\": " << compat::json_string_wide(plugin_path) << ",\n";
    json << "  \"plugin_directory\": " << compat::json_string_wide(plugin_directory) << ",\n";
    json << "  \"export_name\": " << compat::json_string_utf8(export_name) << ",\n";
    json << "  \"flag\": " << plugin.table.flag << ",\n";
    json << "  \"name\": " << compat::json_string_utf8(SafeAcpString(plugin.table.name)) << ",\n";
    json << "  \"filefilter\": " << JsonStringArray(SafeAcpMultiSz(plugin.table.filefilter)) << ",\n";
    json << "  \"information\": " << compat::json_string_utf8(SafeAcpString(plugin.table.information)) << ",\n";
    json << "  \"config_size\": " << config_size << ",\n";
    json << "  \"callbacks\": {\n";
    json << "    \"func_init\": " << JsonBool(plugin.table.func_init != nullptr) << ",\n";
    json << "    \"func_exit\": " << JsonBool(plugin.table.func_exit != nullptr) << ",\n";
    json << "    \"func_output\": " << JsonBool(plugin.table.func_output != nullptr) << ",\n";
    json << "    \"func_config\": " << JsonBool(plugin.table.func_config != nullptr) << ",\n";
    json << "    \"func_config_get\": " << JsonBool(plugin.table.func_config_get != nullptr) << ",\n";
    json << "    \"func_config_set\": " << JsonBool(plugin.table.func_config_set != nullptr) << "\n";
    json << "  }\n";
    json << "}\n";

    WriteStdoutUtf8(json.str());

    UnloadOutputPlugin(plugin);
    SetDllDirectoryW(nullptr);
    SetCurrentDirectoryW(previous_directory);
    return 0;
}

std::string FailureLine(const char* stage, const std::string& message) {
    std::ostringstream json;
    json << "{\"ok\":false,\"stage\":" << compat::json_string_utf8(stage)
         << ",\"message\":" << compat::json_string_utf8(message) << "}\n";
    return json.str();
}

std::string SuccessLine(const char* stage) {
    std::ostringstream json;
    json << "{\"ok\":true,\"stage\":" << compat::json_string_utf8(stage) << "}\n";
    return json.str();
}

struct ScopedOleInitialize {
    HRESULT hr = E_FAIL;
    bool initialized = false;

    ScopedOleInitialize() {
        hr = OleInitialize(nullptr);
        initialized = SUCCEEDED(hr);
    }

    ~ScopedOleInitialize() {
        if (initialized) {
            OleUninitialize();
        }
    }
};

bool ApplyOutputConfigFromFile(LegacyOutputPluginTable& table, const std::wstring& config_path, std::string& error);
bool SaveOutputConfigToFile(LegacyOutputPluginTable& table, const std::wstring& config_path, int& saved_size, std::string& error);

int ConfigInput(const std::wstring& plugin_path) {
    wchar_t previous_directory[MAX_PATH] = {};
    GetCurrentDirectoryW(static_cast<DWORD>(std::size(previous_directory)), previous_directory);
    ScopedOleInitialize ole;

    LoadedInputPlugin plugin;
    std::string export_name;
    std::string load_error;
    if (!LoadInputPlugin(plugin_path, plugin, export_name, load_error)) {
        WriteStdoutUtf8(FailureLine("load", load_error));
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 10;
    }

    if (plugin.table.func_config == nullptr) {
        WriteStdoutUtf8(FailureLine("config", "func_config is null"));
        UnloadInputPlugin(plugin);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 20;
    }

    const BOOL ok = SafeCallInputConfig(plugin.table, plugin.module, nullptr);
    WriteStdoutUtf8(ok ? SuccessLine("config") : FailureLine("config", "func_config returned FALSE"));

    UnloadInputPlugin(plugin);
    SetDllDirectoryW(nullptr);
    SetCurrentDirectoryW(previous_directory);
    return ok ? 0 : 30;
}

int ConfigOutput(const std::wstring& plugin_path, const std::wstring& config_path) {
    wchar_t previous_directory[MAX_PATH] = {};
    GetCurrentDirectoryW(static_cast<DWORD>(std::size(previous_directory)), previous_directory);
    ScopedOleInitialize ole;
    if (!ole.initialized) {
        std::ostringstream message;
        message << "OleInitialize failed: HRESULT=0x" << std::hex << static_cast<unsigned long>(ole.hr);
        WriteStdoutUtf8(FailureLine("ole_initialize", message.str()));
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 9;
    }

    LoadedOutputPlugin plugin;
    std::string export_name;
    std::string load_error;
    if (!LoadOutputPlugin(plugin_path, plugin, export_name, load_error)) {
        WriteStdoutUtf8(FailureLine("load", load_error));
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 10;
    }

    std::string config_error;
    if (!ApplyOutputConfigFromFile(plugin.table, config_path, config_error)) {
        WriteStdoutUtf8(FailureLine("config_set", config_error));
        UnloadOutputPlugin(plugin);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 15;
    }

    if (plugin.table.func_config == nullptr) {
        WriteStdoutUtf8(FailureLine("config", "func_config is null"));
        UnloadOutputPlugin(plugin);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 20;
    }

    const BOOL ok = SafeCallOutputConfig(plugin.table, plugin.module, nullptr);
    int saved_size = 0;
    if (ok && !SaveOutputConfigToFile(plugin.table, config_path, saved_size, config_error)) {
        WriteStdoutUtf8(FailureLine("config_get", config_error));
        UnloadOutputPlugin(plugin);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 31;
    }

    if (ok) {
        std::ostringstream json;
        json << "{\"ok\":true,\"stage\":\"config\",\"config_size\":" << saved_size << "}\n";
        WriteStdoutUtf8(json.str());
    } else {
        WriteStdoutUtf8(FailureLine("config", "func_config returned FALSE"));
    }

    UnloadOutputPlugin(plugin);
    SetDllDirectoryW(nullptr);
    SetCurrentDirectoryW(previous_directory);
    return ok ? 0 : 30;
}

bool ReadStdinLine(std::string& line) {
    line.clear();
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (input == INVALID_HANDLE_VALUE || input == nullptr) {
        return false;
    }

    char c = 0;
    DWORD read = 0;
    while (ReadFile(input, &c, 1, &read, nullptr) && read == 1) {
        if (c == '\n') {
            return true;
        }
        if (c != '\r') {
            line.push_back(c);
        }
    }
    return !line.empty();
}

bool ReadBinaryFile(const std::wstring& path, std::vector<uint8_t>& bytes, std::string& error) {
    bytes.clear();
    if (path.empty()) {
        return true;
    }

    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD last_error = GetLastError();
        if (last_error == ERROR_FILE_NOT_FOUND || last_error == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        error = "CreateFileW(read) failed: " + compat::wide_to_utf8(compat::last_error_message(last_error));
        return false;
    }

    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > INT_MAX) {
        error = "GetFileSizeEx failed or file is too large";
        CloseHandle(file);
        return false;
    }

    bytes.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    const BOOL ok = bytes.empty() ||
        ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr);
    CloseHandle(file);
    if (!ok || read != bytes.size()) {
        error = "ReadFile failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        bytes.clear();
        return false;
    }
    return true;
}

bool WriteBinaryFile(const std::wstring& path, const std::vector<uint8_t>& bytes, std::string& error) {
    if (path.empty()) {
        return true;
    }

    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "CreateFileW(write) failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        return false;
    }

    DWORD written = 0;
    const BOOL ok = bytes.empty() ||
        WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    CloseHandle(file);
    if (!ok || written != bytes.size()) {
        error = "WriteFile failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        return false;
    }
    return true;
}

bool ApplyOutputConfigFromFile(LegacyOutputPluginTable& table, const std::wstring& config_path, std::string& error) {
    if (config_path.empty() || table.func_config_set == nullptr) {
        return true;
    }

    std::vector<uint8_t> config;
    if (!ReadBinaryFile(config_path, config, error)) {
        return false;
    }
    if (config.empty()) {
        return true;
    }

    const int accepted = SafeCallOutputConfigSet(table, config.data(), static_cast<int>(config.size()));
    if (accepted <= 0) {
        error = "func_config_set failed";
        return false;
    }
    return true;
}

bool SaveOutputConfigToFile(LegacyOutputPluginTable& table, const std::wstring& config_path, int& saved_size, std::string& error) {
    saved_size = 0;
    if (config_path.empty() || table.func_config_get == nullptr) {
        return true;
    }

    const int size = SafeCallOutputConfigGet(table, nullptr, 0);
    if (size <= 0 || size > 16 * 1024 * 1024) {
        error = "func_config_get returned invalid size";
        return false;
    }

    std::vector<uint8_t> config(static_cast<size_t>(size));
    const int written = SafeCallOutputConfigGet(table, config.data(), size);
    if (written <= 0 || written > size) {
        error = "func_config_get failed";
        return false;
    }
    config.resize(static_cast<size_t>(written));
    if (!WriteBinaryFile(config_path, config, error)) {
        return false;
    }
    saved_size = written;
    return true;
}

std::string Utf8HexToAcp(const std::string& hex) {
    std::vector<uint8_t> bytes;
    if (!compat::hex_to_bytes(hex, bytes)) {
        return {};
    }
    const std::string utf8(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return compat::wide_to_acp(compat::utf8_to_wide(utf8));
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

bool WithMappedWriteView(const std::string& mapping_name_utf8, int size, void** view, HANDLE* mapping, std::string& error) {
    if (size <= 0) {
        error = "invalid mapping size";
        return false;
    }

    const std::wstring mapping_name = compat::utf8_to_wide(mapping_name_utf8);
    *mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, mapping_name.c_str());
    if (*mapping == nullptr) {
        error = "OpenFileMappingW failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        return false;
    }

    *view = MapViewOfFile(*mapping, FILE_MAP_WRITE, 0, 0, static_cast<SIZE_T>(size));
    if (*view == nullptr) {
        error = "MapViewOfFile failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        CloseHandle(*mapping);
        *mapping = nullptr;
        return false;
    }
    return true;
}

int SessionInput(const std::wstring& plugin_path) {
    wchar_t previous_directory[MAX_PATH] = {};
    GetCurrentDirectoryW(static_cast<DWORD>(std::size(previous_directory)), previous_directory);

    LoadedInputPlugin plugin;
    std::string export_name;
    std::string load_error;
    if (!LoadInputPlugin(plugin_path, plugin, export_name, load_error)) {
        WriteStdoutUtf8(FailureLine("load", load_error));
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 10;
    }

    void* input_handle = nullptr;
    WriteStdoutUtf8(SuccessLine("ready"));

    std::string line;
    while (ReadStdinLine(line)) {
        if (line == "SHUTDOWN") {
            if (input_handle != nullptr) {
                SafeCallInputClose(plugin.table, input_handle);
                input_handle = nullptr;
            }
            WriteStdoutUtf8(SuccessLine("shutdown"));
            break;
        }

        if (line == "CLOSE") {
            const BOOL ok = SafeCallInputClose(plugin.table, input_handle);
            input_handle = nullptr;
            WriteStdoutUtf8(ok ? SuccessLine("close") : FailureLine("close", "func_close failed"));
            continue;
        }

        if (line.rfind("OPEN ", 0) == 0) {
            if (input_handle != nullptr) {
                SafeCallInputClose(plugin.table, input_handle);
                input_handle = nullptr;
            }

            std::string acp_path = Utf8HexToAcp(line.substr(5));
            if (acp_path.empty()) {
                WriteStdoutUtf8(FailureLine("open", "failed to decode path"));
                continue;
            }
            acp_path.push_back('\0');
            input_handle = SafeCallInputOpen(plugin.table, acp_path.data());
            WriteStdoutUtf8(input_handle != nullptr ? SuccessLine("open") : FailureLine("open", "func_open returned null"));
            continue;
        }

        if (line == "INFO") {
            LegacyInputInfo info = {};
            if (!SafeCallInputInfoGet(plugin.table, input_handle, &info)) {
                WriteStdoutUtf8(FailureLine("info", "func_info_get failed"));
                continue;
            }

            std::vector<uint8_t> video_format;
            std::vector<uint8_t> audio_format;
            if (!SafeCopyBytes(info.format, info.format_size, video_format) ||
                !SafeCopyBytes(info.audio_format, info.audio_format_size, audio_format)) {
                WriteStdoutUtf8(FailureLine("info", "failed to copy format blobs"));
                continue;
            }

            std::ostringstream json;
            json << "{\"ok\":true,\"stage\":\"info\""
                 << ",\"flag\":" << info.flag
                 << ",\"rate\":" << info.rate
                 << ",\"scale\":" << info.scale
                 << ",\"n\":" << info.n
                 << ",\"format_size\":" << info.format_size
                 << ",\"format_hex\":" << compat::json_string_utf8(compat::bytes_to_hex(video_format))
                 << ",\"audio_n\":" << info.audio_n
                 << ",\"audio_format_size\":" << info.audio_format_size
                 << ",\"audio_format_hex\":" << compat::json_string_utf8(compat::bytes_to_hex(audio_format))
                 << "}\n";
            WriteStdoutUtf8(json.str());
            continue;
        }

        if (line.rfind("READ_VIDEO ", 0) == 0) {
            const std::vector<std::string> args = SplitCommand(line);
            int frame = 0;
            int size = 0;
            if (args.size() != 4 || !ParseIntArg(args, 1, frame) || !ParseIntArg(args, 3, size)) {
                WriteStdoutUtf8(FailureLine("read_video", "invalid READ_VIDEO command"));
                continue;
            }

            void* view = nullptr;
            HANDLE mapping = nullptr;
            std::string error;
            if (!WithMappedWriteView(args[2], size, &view, &mapping, error)) {
                WriteStdoutUtf8(FailureLine("read_video", error));
                continue;
            }

            const int read_bytes = SafeCallInputReadVideo(plugin.table, input_handle, frame, view);
            UnmapViewOfFile(view);
            CloseHandle(mapping);

            std::ostringstream json;
            json << "{\"ok\":" << (read_bytes > 0 ? "true" : "false")
                 << ",\"stage\":\"read_video\",\"read_bytes\":" << read_bytes;
            if (read_bytes <= 0) {
                json << ",\"message\":\"func_read_video returned 0\"";
            }
            json << "}\n";
            WriteStdoutUtf8(json.str());
            continue;
        }

        if (line.rfind("READ_AUDIO ", 0) == 0) {
            const std::vector<std::string> args = SplitCommand(line);
            int start = 0;
            int length = 0;
            int size = 0;
            if (args.size() != 5 || !ParseIntArg(args, 1, start) || !ParseIntArg(args, 2, length) || !ParseIntArg(args, 4, size)) {
                WriteStdoutUtf8(FailureLine("read_audio", "invalid READ_AUDIO command"));
                continue;
            }

            void* view = nullptr;
            HANDLE mapping = nullptr;
            std::string error;
            if (!WithMappedWriteView(args[3], size, &view, &mapping, error)) {
                WriteStdoutUtf8(FailureLine("read_audio", error));
                continue;
            }

            const int read_samples = SafeCallInputReadAudio(plugin.table, input_handle, start, length, view);
            UnmapViewOfFile(view);
            CloseHandle(mapping);

            int block_align = 0;
            LegacyInputInfo info = {};
            if (SafeCallInputInfoGet(plugin.table, input_handle, &info) && info.audio_format != nullptr && info.audio_format_size >= static_cast<int>(sizeof(WAVEFORMATEX))) {
                block_align = SafeReadWaveBlockAlign(info.audio_format);
            }

            std::ostringstream json;
            json << "{\"ok\":" << (read_samples > 0 || length == 0 ? "true" : "false")
                 << ",\"stage\":\"read_audio\",\"read_samples\":" << read_samples
                 << ",\"read_bytes\":" << (block_align > 0 ? read_samples * block_align : 0);
            if (read_samples <= 0 && length > 0) {
                json << ",\"message\":\"func_read_audio returned 0\"";
            }
            json << "}\n";
            WriteStdoutUtf8(json.str());
            continue;
        }

        WriteStdoutUtf8(FailureLine("command", "unknown command"));
    }

    if (input_handle != nullptr) {
        SafeCallInputClose(plugin.table, input_handle);
    }
    UnloadInputPlugin(plugin);
    SetDllDirectoryW(nullptr);
    SetCurrentDirectoryW(previous_directory);
    return 0;
}

DWORD MakeFourCC(char a, char b, char c, char d) {
    return static_cast<DWORD>(static_cast<unsigned char>(a)) |
        (static_cast<DWORD>(static_cast<unsigned char>(b)) << 8) |
        (static_cast<DWORD>(static_cast<unsigned char>(c)) << 16) |
        (static_cast<DWORD>(static_cast<unsigned char>(d)) << 24);
}

struct OutputMapping {
    HANDLE mapping = nullptr;
    void* view = nullptr;
    std::wstring name;
    std::string name_utf8;
    int size = 0;

    ~OutputMapping() {
        if (view != nullptr) {
            UnmapViewOfFile(view);
        }
        if (mapping != nullptr) {
            CloseHandle(mapping);
        }
    }
};

struct OutputRunContext {
    CRITICAL_SECTION lock = {};
    bool lock_initialized = false;
    volatile LONG next_id = 0;
    LegacyOutputInfo* info = nullptr;
    bool failed = false;
};

OutputRunContext* g_output_context = nullptr;
thread_local std::vector<uint8_t> g_output_video_buffer;
thread_local std::vector<uint8_t> g_output_audio_buffer;

int CalculateOutputVideoFrameBytes(int width, int height, DWORD format) {
    if (width <= 0 || height <= 0) {
        return 0;
    }

    uint64_t size = 0;
    if (format == BI_RGB || format == 0) {
        const uint64_t stride = ((static_cast<uint64_t>(width) * 24 + 31) / 32) * 4;
        size = stride * static_cast<uint64_t>(height);
    } else if (format == MakeFourCC('Y', 'U', 'Y', '2') || format == MakeFourCC('U', 'Y', 'V', 'Y')) {
        size = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 2;
    } else if (format == MakeFourCC('Y', 'C', '4', '8') || format == MakeFourCC('L', 'W', '4', '8')) {
        size = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 6;
    } else if (format == MakeFourCC('P', 'A', '6', '4') || format == MakeFourCC('H', 'F', '6', '4')) {
        size = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 8;
    }

    if (size == 0 || size > static_cast<uint64_t>(INT_MAX)) {
        return 0;
    }
    return static_cast<int>(size);
}

int CalculateOutputAudioBytes(int samples, int channels, int format) {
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

bool CreateOutputMapping(int size, int request_id, OutputMapping& transfer, std::string& error) {
    if (size <= 0) {
        error = "invalid output mapping size";
        return false;
    }

    transfer.name = L"Local\\AviUtl1CompatOut_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(request_id);
    transfer.name_utf8 = compat::wide_to_utf8(transfer.name);
    transfer.size = size;
    transfer.mapping = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        static_cast<DWORD>(size),
        transfer.name.c_str());
    if (transfer.mapping == nullptr) {
        error = "CreateFileMappingW failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        return false;
    }

    transfer.view = MapViewOfFile(transfer.mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, static_cast<SIZE_T>(size));
    if (transfer.view == nullptr) {
        error = "MapViewOfFile failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        return false;
    }
    ZeroMemory(transfer.view, static_cast<SIZE_T>(size));
    return true;
}

int NextOutputRequestId() {
    OutputRunContext* context = g_output_context;
    if (context == nullptr) {
        return 0;
    }
    return static_cast<int>(InterlockedIncrement(&context->next_id));
}

bool OutputRpcRequest(int request_id, const std::string& request, std::vector<std::string>& response_args) {
    OutputRunContext* context = g_output_context;
    if (context == nullptr || !context->lock_initialized) {
        return false;
    }

    EnterCriticalSection(&context->lock);
    bool ok = false;
    if (!context->failed) {
        WriteStdoutUtf8(request + "\n");
        std::string response;
        ok = ReadStdinLine(response);
        if (ok) {
            response_args = SplitCommand(response);
            int response_id = 0;
            ok = response_args.size() >= 2 &&
                response_args[0] == "OK" &&
                ParseIntArg(response_args, 1, response_id) &&
                response_id == request_id;
        }
        if (!ok) {
            context->failed = true;
        }
    }
    LeaveCriticalSection(&context->lock);
    return ok;
}

void* OutputGetVideoEx(int frame, DWORD format) {
    OutputRunContext* context = g_output_context;
    if (context == nullptr || context->info == nullptr) {
        return nullptr;
    }

    const int size = CalculateOutputVideoFrameBytes(context->info->w, context->info->h, format);
    if (size <= 0) {
        return nullptr;
    }

    const int request_id = NextOutputRequestId();
    OutputMapping transfer;
    std::string error;
    if (request_id <= 0 || !CreateOutputMapping(size, request_id, transfer, error)) {
        return nullptr;
    }

    std::ostringstream request;
    request << "REQ_VIDEO " << request_id << " " << frame << " " << static_cast<unsigned long>(format)
            << " " << transfer.name_utf8 << " " << size;

    std::vector<std::string> response_args;
    if (!OutputRpcRequest(request_id, request.str(), response_args)) {
        return nullptr;
    }

    int bytes = 0;
    if (response_args.size() < 3 || !ParseIntArg(response_args, 2, bytes) || bytes <= 0 || bytes > size) {
        return nullptr;
    }

    g_output_video_buffer.resize(static_cast<size_t>(bytes));
    CopyMemory(g_output_video_buffer.data(), transfer.view, static_cast<SIZE_T>(bytes));
    return g_output_video_buffer.data();
}

void* OutputGetVideo(int frame) {
    return OutputGetVideoEx(frame, BI_RGB);
}

void* OutputGetAudio(int start, int length, int* readed) {
    if (readed != nullptr) {
        *readed = 0;
    }

    OutputRunContext* context = g_output_context;
    if (context == nullptr || context->info == nullptr || length < 0) {
        return nullptr;
    }

    constexpr int kPcm16Format = 1;
    const int size = CalculateOutputAudioBytes(length, context->info->audio_ch, kPcm16Format);
    if (size <= 0 && length > 0) {
        return nullptr;
    }

    const int request_id = NextOutputRequestId();
    OutputMapping transfer;
    std::string error;
    if (request_id <= 0 || !CreateOutputMapping(size > 0 ? size : 1, request_id, transfer, error)) {
        return nullptr;
    }

    std::ostringstream request;
    request << "REQ_AUDIO " << request_id << " " << start << " " << length << " " << kPcm16Format
            << " " << transfer.name_utf8 << " " << transfer.size;

    std::vector<std::string> response_args;
    if (!OutputRpcRequest(request_id, request.str(), response_args)) {
        return nullptr;
    }

    int bytes = 0;
    int samples = 0;
    if (response_args.size() < 4 ||
        !ParseIntArg(response_args, 2, bytes) ||
        !ParseIntArg(response_args, 3, samples) ||
        bytes < 0 || bytes > transfer.size ||
        samples < 0 || samples > length) {
        return nullptr;
    }

    if (readed != nullptr) {
        *readed = samples;
    }
    if (bytes <= 0) {
        return nullptr;
    }

    g_output_audio_buffer.resize(static_cast<size_t>(bytes));
    CopyMemory(g_output_audio_buffer.data(), transfer.view, static_cast<SIZE_T>(bytes));
    return g_output_audio_buffer.data();
}

BOOL OutputIsAbort() {
    const int request_id = NextOutputRequestId();
    if (request_id <= 0) {
        return TRUE;
    }

    std::ostringstream request;
    request << "REQ_ABORT " << request_id;
    std::vector<std::string> response_args;
    if (!OutputRpcRequest(request_id, request.str(), response_args)) {
        return TRUE;
    }

    int aborting = 0;
    if (response_args.size() < 3 || !ParseIntArg(response_args, 2, aborting)) {
        return TRUE;
    }
    return aborting != 0 ? TRUE : FALSE;
}

BOOL OutputRestTimeDisp(int now, int total) {
    const int request_id = NextOutputRequestId();
    if (request_id <= 0) {
        return FALSE;
    }

    std::ostringstream request;
    request << "REQ_REST " << request_id << " " << now << " " << total;
    std::vector<std::string> response_args;
    return OutputRpcRequest(request_id, request.str(), response_args) ? TRUE : FALSE;
}

int OutputGetFlag(int frame) {
    const int request_id = NextOutputRequestId();
    if (request_id <= 0) {
        return 0;
    }

    std::ostringstream request;
    request << "REQ_FLAG " << request_id << " " << frame;
    std::vector<std::string> response_args;
    if (!OutputRpcRequest(request_id, request.str(), response_args)) {
        return 0;
    }

    int flags = 0;
    if (response_args.size() >= 3) {
        ParseIntArg(response_args, 2, flags);
    }
    return flags;
}

BOOL OutputUpdatePreview() {
    return TRUE;
}

int RunOutput(const std::wstring& plugin_path, const std::wstring& config_path) {
    SetHandleInformation(GetStdHandle(STD_INPUT_HANDLE), HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(GetStdHandle(STD_OUTPUT_HANDLE), HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(GetStdHandle(STD_ERROR_HANDLE), HANDLE_FLAG_INHERIT, 0);

    wchar_t previous_directory[MAX_PATH] = {};
    GetCurrentDirectoryW(static_cast<DWORD>(std::size(previous_directory)), previous_directory);
    ScopedOleInitialize ole;
    if (!ole.initialized) {
        std::ostringstream message;
        message << "OleInitialize failed: HRESULT=0x" << std::hex << static_cast<unsigned long>(ole.hr);
        WriteStdoutUtf8(FailureLine("ole_initialize", message.str()));
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 9;
    }

    LoadedOutputPlugin plugin;
    std::string export_name;
    std::string load_error;
    if (!LoadOutputPlugin(plugin_path, plugin, export_name, load_error)) {
        WriteStdoutUtf8(FailureLine("load", load_error));
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 10;
    }

    std::string config_error;
    if (!ApplyOutputConfigFromFile(plugin.table, config_path, config_error)) {
        WriteStdoutUtf8(FailureLine("config_set", config_error));
        UnloadOutputPlugin(plugin);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 15;
    }

    if (plugin.table.func_output == nullptr) {
        WriteStdoutUtf8(FailureLine("output", "func_output is null"));
        UnloadOutputPlugin(plugin);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 20;
    }

    WriteStdoutUtf8(SuccessLine("ready"));

    std::string line;
    if (!ReadStdinLine(line)) {
        WriteStdoutUtf8(FailureLine("run", "missing RUN command"));
        UnloadOutputPlugin(plugin);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 21;
    }

    const std::vector<std::string> args = SplitCommand(line);
    int flag = 0;
    int width = 0;
    int height = 0;
    int rate = 0;
    int scale = 0;
    int frame_count = 0;
    int audio_rate = 0;
    int audio_channels = 0;
    int audio_samples = 0;
    if (args.size() != 11 ||
        args[0] != "RUN" ||
        !ParseIntArg(args, 1, flag) ||
        !ParseIntArg(args, 2, width) ||
        !ParseIntArg(args, 3, height) ||
        !ParseIntArg(args, 4, rate) ||
        !ParseIntArg(args, 5, scale) ||
        !ParseIntArg(args, 6, frame_count) ||
        !ParseIntArg(args, 7, audio_rate) ||
        !ParseIntArg(args, 8, audio_channels) ||
        !ParseIntArg(args, 9, audio_samples)) {
        WriteStdoutUtf8(FailureLine("run", "invalid RUN command"));
        UnloadOutputPlugin(plugin);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 22;
    }

    std::string savefile_acp = Utf8HexToAcp(args[10]);
    if (savefile_acp.empty() && !args[10].empty()) {
        WriteStdoutUtf8(FailureLine("run", "failed to decode savefile"));
        UnloadOutputPlugin(plugin);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 23;
    }
    savefile_acp.push_back('\0');

    LegacyOutputInfo info = {};
    info.flag = flag;
    info.w = width;
    info.h = height;
    info.rate = rate;
    info.scale = scale;
    info.n = frame_count;
    info.size = CalculateOutputVideoFrameBytes(width, height, BI_RGB);
    info.audio_rate = audio_rate;
    info.audio_ch = audio_channels;
    info.audio_n = audio_samples;
    info.audio_size = audio_channels > 0 ? audio_channels * 2 : 0;
    info.savefile = savefile_acp.data();
    info.func_get_video = OutputGetVideo;
    info.func_get_audio = OutputGetAudio;
    info.func_is_abort = OutputIsAbort;
    info.func_rest_time_disp = OutputRestTimeDisp;
    info.func_get_flag = OutputGetFlag;
    info.func_update_preview = OutputUpdatePreview;
    info.func_get_video_ex = OutputGetVideoEx;

    OutputRunContext context;
    InitializeCriticalSection(&context.lock);
    context.lock_initialized = true;
    context.info = &info;
    g_output_context = &context;

    const BOOL output_ok = SafeCallOutput(plugin.table, &info);

    g_output_context = nullptr;
    DeleteCriticalSection(&context.lock);
    context.lock_initialized = false;

    int saved_size = 0;
    const bool config_saved = SaveOutputConfigToFile(plugin.table, config_path, saved_size, config_error);

    std::ostringstream json;
    json << "{\"ok\":" << (output_ok && config_saved ? "true" : "false")
         << ",\"stage\":\"output\",\"result\":" << (output_ok ? "true" : "false")
         << ",\"config_size\":" << saved_size;
    if (!output_ok) {
        json << ",\"message\":\"func_output returned FALSE\"";
    } else if (!config_saved) {
        json << ",\"message\":" << compat::json_string_utf8(config_error);
    }
    json << "}\n";
    WriteStdoutUtf8(json.str());

    UnloadOutputPlugin(plugin);
    SetDllDirectoryW(nullptr);
    SetCurrentDirectoryW(previous_directory);
    return output_ok && config_saved ? 0 : 30;
}

bool FileExists(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring CurrentDirectory() {
    DWORD size = GetCurrentDirectoryW(0, nullptr);
    if (size == 0) {
        return {};
    }
    std::wstring path(size, L'\0');
    DWORD written = GetCurrentDirectoryW(size, path.data());
    if (written == 0) {
        return {};
    }
    path.resize(written);
    return path;
}

void AddDllSearchDirectory(const std::wstring& directory) {
    if (directory.empty()) {
        return;
    }
    using AddDllDirectoryFn = PVOID(WINAPI*)(PCWSTR);
    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    auto add_dll_directory = kernel32 != nullptr
        ? reinterpret_cast<AddDllDirectoryFn>(GetProcAddress(kernel32, "AddDllDirectory"))
        : nullptr;
    if (add_dll_directory != nullptr) {
        add_dll_directory(directory.c_str());
    }
}

void AddLuaModuleSearchDirectories(const std::wstring& dll_path, const std::wstring& lua_path) {
    AddDllSearchDirectory(compat::directory_name(dll_path));
    AddDllSearchDirectory(compat::directory_name(lua_path));
    AddDllSearchDirectory(CurrentDirectory());
    AddDllSearchDirectory(compat::directory_name(compat::module_file_name(nullptr)));
}

std::wstring ResolveLua51Path(const std::wstring& dll_path) {
    std::wstring directory = compat::directory_name(dll_path);
    for (int i = 0; i < 6 && !directory.empty(); ++i) {
        const std::wstring candidate = compat::join_path(directory, L"lua51.dll");
        if (FileExists(candidate)) {
            return candidate;
        }
        const std::wstring parent = compat::directory_name(directory);
        if (parent == directory) {
            break;
        }
        directory = parent;
    }

    const std::wstring exe_dir = compat::directory_name(compat::module_file_name(nullptr));
    const std::wstring exe_candidate = compat::join_path(exe_dir, L"lua51.dll");
    if (FileExists(exe_candidate)) {
        return exe_candidate;
    }
    return L"lua51.dll";
}

template <typename T>
bool LoadLuaProc(HMODULE module, const char* name, T& proc, std::string& error) {
    proc = reinterpret_cast<T>(GetProcAddress(module, name));
    if (proc == nullptr) {
        error = std::string("lua51.dll missing export: ") + name;
        return false;
    }
    return true;
}

bool LoadLuaApi(const std::wstring& lua_path, LuaApi& lua, std::string& error) {
    lua.module = LoadLibraryW(lua_path.c_str());
    if (lua.module == nullptr) {
        error = "LoadLibraryW(lua51.dll) failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        return false;
    }

    return LoadLuaProc(lua.module, "luaL_newstate", lua.luaL_newstate, error) &&
        LoadLuaProc(lua.module, "luaL_openlibs", lua.luaL_openlibs, error) &&
        LoadLuaProc(lua.module, "lua_close", lua.lua_close, error) &&
        LoadLuaProc(lua.module, "lua_pcall", lua.lua_pcall, error) &&
        LoadLuaProc(lua.module, "lua_getfield", lua.lua_getfield, error) &&
        LoadLuaProc(lua.module, "lua_setfield", lua.lua_setfield, error) &&
        LoadLuaProc(lua.module, "lua_gettop", lua.lua_gettop, error) &&
        LoadLuaProc(lua.module, "lua_settop", lua.lua_settop, error) &&
        LoadLuaProc(lua.module, "lua_type", lua.lua_type, error) &&
        LoadLuaProc(lua.module, "lua_pushnumber", lua.lua_pushnumber, error) &&
        LoadLuaProc(lua.module, "lua_pushboolean", lua.lua_pushboolean, error) &&
        LoadLuaProc(lua.module, "lua_pushnil", lua.lua_pushnil, error) &&
        LoadLuaProc(lua.module, "lua_pushlstring", lua.lua_pushlstring, error) &&
        LoadLuaProc(lua.module, "lua_pushlightuserdata", lua.lua_pushlightuserdata, error) &&
        LoadLuaProc(lua.module, "lua_toboolean", lua.lua_toboolean, error) &&
        LoadLuaProc(lua.module, "lua_tonumber", lua.lua_tonumber, error) &&
        LoadLuaProc(lua.module, "lua_touserdata", lua.lua_touserdata, error) &&
        LoadLuaProc(lua.module, "lua_tolstring", lua.lua_tolstring, error);
}

bool OpenLuaMapping(const std::wstring& name, int size, LuaMapping& mapping, std::string& error) {
    if (name == L"-" || size <= 0) {
        return true;
    }
    mapping.mapping = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name.c_str());
    if (mapping.mapping == nullptr) {
        error = "OpenFileMappingW failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        return false;
    }
    mapping.view = MapViewOfFile(mapping.mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, static_cast<SIZE_T>(size));
    if (mapping.view == nullptr) {
        error = "MapViewOfFile failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        return false;
    }
    mapping.size = size;
    return true;
}

bool SafeLuaOpen(LuaOpenFn function, LuaApi::LuaState* state, int& returns) {
    __try {
        returns = function(state);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        returns = 0;
        return false;
    }
}

bool SafeLuaPCall(LuaApi& lua, LuaApi::LuaState* state, int nargs, int nresults, int& result) {
    __try {
        result = lua.lua_pcall(state, nargs, nresults, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result = -1;
        return false;
    }
}

std::string LuaStackString(LuaApi& lua, LuaApi::LuaState* state, int index) {
    size_t length = 0;
    const char* text = lua.lua_tolstring(state, index, &length);
    return text == nullptr ? std::string() : std::string(text, text + length);
}

bool PushLuaArgToken(LuaApi& lua, LuaApi::LuaState* state, const std::wstring& token_wide, LuaMapping& mapping, std::string& error) {
    const std::string token = compat::wide_to_utf8(token_wide);
    if (token == "p") {
        if (mapping.view == nullptr) {
            error = "pixel data token was provided without a mapping";
            return false;
        }
        lua.lua_pushlightuserdata(state, mapping.view);
        return true;
    }
    if (token.rfind("p:", 0) == 0) {
        if (mapping.view == nullptr) {
            error = "pixel data token was provided without a mapping";
            return false;
        }
        char* end = nullptr;
        const long offset = strtol(token.c_str() + 2, &end, 10);
        if (end == token.c_str() + 2 || offset < 0 || offset >= mapping.size) {
            error = "pixel data token offset is out of range: " + token;
            return false;
        }
        lua.lua_pushlightuserdata(state, static_cast<unsigned char*>(mapping.view) + offset);
        return true;
    }
    if (token.rfind("b:", 0) == 0) {
        lua.lua_pushboolean(state, token.size() > 2 && token[2] != '0');
        return true;
    }
    if (token.rfind("n:", 0) == 0) {
        lua.lua_pushnumber(state, strtod(token.c_str() + 2, nullptr));
        return true;
    }
    if (token.rfind("s:", 0) == 0) {
        lua.lua_pushlstring(state, token.c_str() + 2, token.size() - 2);
        return true;
    }
    if (token == "z") {
        lua.lua_pushnil(state);
        return true;
    }
    error = "unsupported lua argument token: " + token;
    return false;
}

bool LuaTokenNumber(const std::vector<std::wstring>& tokens, size_t index, double& value) {
    if (index >= tokens.size()) {
        return false;
    }
    const std::string token = compat::wide_to_utf8(tokens[index]);
    if (token.rfind("n:", 0) != 0) {
        return false;
    }
    value = strtod(token.c_str() + 2, nullptr);
    return true;
}

bool LuaTokenBool(const std::vector<std::wstring>& tokens, size_t index, bool& value) {
    if (index >= tokens.size()) {
        return false;
    }
    const std::string token = compat::wide_to_utf8(tokens[index]);
    if (token.rfind("b:", 0) != 0) {
        return false;
    }
    value = token.size() > 2 && token[2] != '0';
    return true;
}

int ClampByte(double value) {
    if (value < 0.0) {
        return 0;
    }
    if (value > 255.0) {
        return 255;
    }
    return static_cast<int>(value + 0.5);
}

bool CallTFamiliarSetColor(
    LuaApi& lua,
    LuaApi::LuaState* state,
    unsigned char* bgra,
    double width,
    double height,
    double x,
    double y,
    double region_width,
    double region_height,
    bool show,
    double color,
    double line_width,
    std::string& error) {
    lua.lua_getfield(state, kLuaGlobalsIndex, "T_Familiar_Module");
    lua.lua_getfield(state, -1, "SetColor");
    lua.lua_pushlightuserdata(state, bgra);
    lua.lua_pushnumber(state, width);
    lua.lua_pushnumber(state, height);
    lua.lua_pushnumber(state, x);
    lua.lua_pushnumber(state, y);
    lua.lua_pushnumber(state, region_width);
    lua.lua_pushnumber(state, region_height);
    lua.lua_pushboolean(state, show ? 1 : 0);
    lua.lua_pushnumber(state, color);
    lua.lua_pushnumber(state, line_width);
    int pcall_result = 0;
    if (!SafeLuaPCall(lua, state, 10, kLuaMultRet, pcall_result) || pcall_result != 0) {
        error = LuaStackString(lua, state, -1);
        if (error.empty()) {
            error = "T_Familiar_Module.SetColor failed";
        }
        return false;
    }
    lua.lua_settop(state, 0);
    return true;
}

bool CallTFamiliarFamiliar(
    LuaApi& lua,
    LuaApi::LuaState* state,
    void* data,
    double width,
    double height,
    double power,
    double luminance,
    double chroma,
    double brightness,
    std::string& error) {
    lua.lua_getfield(state, kLuaGlobalsIndex, "T_Familiar_Module");
    lua.lua_getfield(state, -1, "Familiar");
    lua.lua_pushlightuserdata(state, data);
    lua.lua_pushnumber(state, width);
    lua.lua_pushnumber(state, height);
    lua.lua_pushnumber(state, power);
    lua.lua_pushnumber(state, luminance);
    lua.lua_pushnumber(state, chroma);
    lua.lua_pushnumber(state, brightness);
    int pcall_result = 0;
    if (!SafeLuaPCall(lua, state, 7, kLuaMultRet, pcall_result) || pcall_result != 0) {
        error = LuaStackString(lua, state, -1);
        if (error.empty()) {
            error = "T_Familiar_Module.Familiar failed";
        }
        return false;
    }
    return true;
}

int LuaModuleCall(const std::wstring& dll_path, const std::wstring& module_name, const std::wstring& function_name, const std::wstring& mapping_name, int mapping_size, const std::vector<std::wstring>& arg_tokens) {
    wchar_t previous_directory[MAX_PATH] = {};
    GetCurrentDirectoryW(static_cast<DWORD>(std::size(previous_directory)), previous_directory);
    const std::wstring dll_directory = compat::directory_name(dll_path);
    SetDllDirectoryW(dll_directory.c_str());

    std::string error;
    LuaMapping mapping;
    if (!OpenLuaMapping(mapping_name, mapping_size, mapping, error)) {
        WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 41;
    }

    LuaApi lua;
    const std::wstring lua_path = ResolveLua51Path(dll_path);
    AddLuaModuleSearchDirectories(dll_path, lua_path);
    if (!LoadLuaApi(lua_path, lua, error)) {
        WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 42;
    }

    HMODULE module = LoadLibraryExW(dll_path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_USER_DIRS | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (module == nullptr) {
        module = LoadLibraryExW(dll_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    if (module == nullptr) {
        error = "LoadLibraryExW(legacy Lua module) failed: " + compat::wide_to_utf8(compat::last_error_message(GetLastError()));
        WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
        FreeLibrary(lua.module);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 43;
    }

    const std::string module_utf8 = compat::wide_to_utf8(module_name);
    const std::string function_utf8 = compat::wide_to_utf8(function_name);
    const std::string open_name = "luaopen_" + module_utf8;
    auto open_fn = reinterpret_cast<LuaOpenFn>(GetProcAddress(module, open_name.c_str()));
    if (open_fn == nullptr) {
        error = "luaopen export was not found: " + open_name;
        WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
        FreeLibrary(module);
        FreeLibrary(lua.module);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 44;
    }

    LuaApi::LuaState* state = lua.luaL_newstate();
    if (state == nullptr) {
        WriteStdoutUtf8("{\"ok\":false,\"message\":\"luaL_newstate failed\"}\n");
        FreeLibrary(module);
        FreeLibrary(lua.module);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 45;
    }
    lua.luaL_openlibs(state);

    int open_returns = 0;
    if (!SafeLuaOpen(open_fn, state, open_returns) || open_returns <= 0) {
        WriteStdoutUtf8("{\"ok\":false,\"message\":\"luaopen raised an exception or returned no module table\"}\n");
        lua.lua_close(state);
        FreeLibrary(module);
        FreeLibrary(lua.module);
        SetDllDirectoryW(nullptr);
        SetCurrentDirectoryW(previous_directory);
        return 46;
    }
    lua.lua_setfield(state, kLuaGlobalsIndex, module_utf8.c_str());
    lua.lua_settop(state, 0);

    bool call_completed = false;
    if (module_utf8 == "T_Familiar_Module" && function_utf8 == "FamiliarWithColor") {
        double width = 0.0;
        double height = 0.0;
        double r = 0.0;
        double g = 0.0;
        double b = 0.0;
        double power = 0.0;
        double luminance = 0.0;
        double chroma = 0.0;
        double brightness = 0.0;
        if (mapping.view == nullptr ||
            !LuaTokenNumber(arg_tokens, 0, width) ||
            !LuaTokenNumber(arg_tokens, 1, height) ||
            !LuaTokenNumber(arg_tokens, 2, r) ||
            !LuaTokenNumber(arg_tokens, 3, g) ||
            !LuaTokenNumber(arg_tokens, 4, b) ||
            !LuaTokenNumber(arg_tokens, 5, power) ||
            !LuaTokenNumber(arg_tokens, 6, luminance) ||
            !LuaTokenNumber(arg_tokens, 7, chroma) ||
            !LuaTokenNumber(arg_tokens, 8, brightness)) {
            error = "invalid T_Familiar_Module.FamiliarWithColor arguments";
            WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
            lua.lua_close(state);
            FreeLibrary(module);
            FreeLibrary(lua.module);
            SetDllDirectoryW(nullptr);
            SetCurrentDirectoryW(previous_directory);
            return 47;
        }
        unsigned char color_pixel[4] = {
            static_cast<unsigned char>(ClampByte(b)),
            static_cast<unsigned char>(ClampByte(g)),
            static_cast<unsigned char>(ClampByte(r)),
            255
        };
        if (!CallTFamiliarSetColor(lua, state, color_pixel, 1, 1, 0, 0, 1, 1, false, 0, 0, error) ||
            !CallTFamiliarFamiliar(lua, state, mapping.view, width, height, power, luminance, chroma, brightness, error)) {
            WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
            lua.lua_close(state);
            FreeLibrary(module);
            FreeLibrary(lua.module);
            SetDllDirectoryW(nullptr);
            SetCurrentDirectoryW(previous_directory);
            return 48;
        }
        call_completed = true;
    } else if (module_utf8 == "T_Familiar_Module" && function_utf8 == "FamiliarWithBackground") {
        double target_width = 0.0;
        double target_height = 0.0;
        double target_offset_d = 0.0;
        double background_offset_d = 0.0;
        double background_width = 0.0;
        double background_height = 0.0;
        double x = 0.0;
        double y = 0.0;
        double region_width = 0.0;
        double region_height = 0.0;
        bool show = false;
        double color = 0.0;
        double line_width = 0.0;
        double power = 0.0;
        double luminance = 0.0;
        double chroma = 0.0;
        double brightness = 0.0;
        if (mapping.view == nullptr ||
            !LuaTokenNumber(arg_tokens, 0, target_width) ||
            !LuaTokenNumber(arg_tokens, 1, target_height) ||
            !LuaTokenNumber(arg_tokens, 2, target_offset_d) ||
            !LuaTokenNumber(arg_tokens, 3, background_offset_d) ||
            !LuaTokenNumber(arg_tokens, 4, background_width) ||
            !LuaTokenNumber(arg_tokens, 5, background_height) ||
            !LuaTokenNumber(arg_tokens, 6, x) ||
            !LuaTokenNumber(arg_tokens, 7, y) ||
            !LuaTokenNumber(arg_tokens, 8, region_width) ||
            !LuaTokenNumber(arg_tokens, 9, region_height) ||
            !LuaTokenBool(arg_tokens, 10, show) ||
            !LuaTokenNumber(arg_tokens, 11, color) ||
            !LuaTokenNumber(arg_tokens, 12, line_width) ||
            !LuaTokenNumber(arg_tokens, 13, power) ||
            !LuaTokenNumber(arg_tokens, 14, luminance) ||
            !LuaTokenNumber(arg_tokens, 15, chroma) ||
            !LuaTokenNumber(arg_tokens, 16, brightness)) {
            error = "invalid T_Familiar_Module.FamiliarWithBackground arguments";
            WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
            lua.lua_close(state);
            FreeLibrary(module);
            FreeLibrary(lua.module);
            SetDllDirectoryW(nullptr);
            SetCurrentDirectoryW(previous_directory);
            return 47;
        }
        const int target_offset = static_cast<int>(target_offset_d + 0.5);
        const int background_offset = static_cast<int>(background_offset_d + 0.5);
        const long long target_bytes = static_cast<long long>(target_width) * static_cast<long long>(target_height) * 4;
        const long long background_bytes = static_cast<long long>(background_width) * static_cast<long long>(background_height) * 4;
        if (target_width <= 0 || target_height <= 0 || background_width <= 0 || background_height <= 0 ||
            target_offset < 0 || background_offset < 0 ||
            target_bytes <= 0 || background_bytes <= 0 ||
            static_cast<long long>(target_offset) + target_bytes > mapping.size ||
            static_cast<long long>(background_offset) + background_bytes > mapping.size) {
            error = "invalid T_Familiar_Module.FamiliarWithBackground mapping range";
            WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
            lua.lua_close(state);
            FreeLibrary(module);
            FreeLibrary(lua.module);
            SetDllDirectoryW(nullptr);
            SetCurrentDirectoryW(previous_directory);
            return 47;
        }
        auto* base = static_cast<unsigned char*>(mapping.view);
        unsigned char* background_pixels = base + background_offset;
        unsigned char* target_pixels = base + target_offset;
        if (!CallTFamiliarSetColor(lua, state, background_pixels, background_width, background_height, x, y, region_width, region_height, show, color, line_width, error) ||
            !CallTFamiliarFamiliar(lua, state, target_pixels, target_width, target_height, power, luminance, chroma, brightness, error)) {
            WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
            lua.lua_close(state);
            FreeLibrary(module);
            FreeLibrary(lua.module);
            SetDllDirectoryW(nullptr);
            SetCurrentDirectoryW(previous_directory);
            return 48;
        }
        call_completed = true;
    } else {
        lua.lua_getfield(state, kLuaGlobalsIndex, module_utf8.c_str());
        lua.lua_getfield(state, -1, function_utf8.c_str());
        int nargs = 0;
        if (mapping.view != nullptr) {
            lua.lua_pushlightuserdata(state, mapping.view);
            ++nargs;
        }
        for (const std::wstring& token : arg_tokens) {
            if (!PushLuaArgToken(lua, state, token, mapping, error)) {
                WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
                lua.lua_close(state);
                FreeLibrary(module);
                FreeLibrary(lua.module);
                SetDllDirectoryW(nullptr);
                SetCurrentDirectoryW(previous_directory);
                return 47;
            }
            ++nargs;
        }

        int pcall_result = 0;
        if (!SafeLuaPCall(lua, state, nargs, kLuaMultRet, pcall_result) || pcall_result != 0) {
            error = LuaStackString(lua, state, -1);
            if (error.empty()) {
                error = "lua_pcall failed";
            }
            WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
            lua.lua_close(state);
            FreeLibrary(module);
            FreeLibrary(lua.module);
            SetDllDirectoryW(nullptr);
            SetCurrentDirectoryW(previous_directory);
            return 48;
        }
        call_completed = true;
    }

    if (call_completed && module_utf8 == "T_Familiar_Module" &&
        (function_utf8 == "SetColor" || function_utf8 == "Familiar" || function_utf8 == "FamiliarWithColor" || function_utf8 == "FamiliarWithBackground")) {
        lua.lua_settop(state, 1);
        lua.lua_getfield(state, 1, "GetColor");
        int get_color_result = 0;
        if (!SafeLuaPCall(lua, state, 0, kLuaMultRet, get_color_result) || get_color_result != 0) {
            error = LuaStackString(lua, state, -1);
            if (error.empty()) {
                error = "T_Familiar_Module.GetColor failed after pixel call";
            }
            WriteStdoutUtf8("{\"ok\":false,\"message\":" + compat::json_string_utf8(error) + "}\n");
            lua.lua_close(state);
            FreeLibrary(module);
            FreeLibrary(lua.module);
            SetDllDirectoryW(nullptr);
            SetCurrentDirectoryW(previous_directory);
            return 49;
        }
    }

    const int top = lua.lua_gettop(state);
    const int result_count = top > 1 ? top - 1 : 0;
    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << "{\"ok\":true,\"result_count\":" << result_count;
    for (int i = 0; i < result_count; ++i) {
        const int index = 2 + i;
        const int type = lua.lua_type(state, index);
        if ((type == kLuaTypeLightUserData || type == kLuaTypeUserData) && mapping.view != nullptr) {
            void* ptr = lua.lua_touserdata(state, index);
            const uintptr_t base = reinterpret_cast<uintptr_t>(mapping.view);
            const uintptr_t value = reinterpret_cast<uintptr_t>(ptr);
            if (ptr != nullptr && value >= base && value < base + static_cast<uintptr_t>(mapping.size)) {
                json << ",\"t" << i << "\":\"data\",\"d" << i << "\":" << static_cast<int>(value - base);
                continue;
            }
        }
        if (type == kLuaTypeString) {
            size_t length = 0;
            const char* value = lua.lua_tolstring(state, index, &length);
            json << ",\"t" << i << "\":\"string\",\"s" << i << "\":" <<
                compat::json_string_utf8(value == nullptr ? std::string() : std::string(value, value + length));
        } else if (type == kLuaTypeBoolean) {
            json << ",\"t" << i << "\":\"bool\",\"b" << i << "\":" <<
                (lua.lua_toboolean(state, index) ? "true" : "false");
        } else {
            json << ",\"t" << i << "\":\"number\",\"r" << i << "\":" << lua.lua_tonumber(state, index);
        }
    }
    json << "}\n";
    WriteStdoutUtf8(json.str());

    lua.lua_close(state);
    FreeLibrary(module);
    FreeLibrary(lua.module);
    SetDllDirectoryW(nullptr);
    SetCurrentDirectoryW(previous_directory);
    return 0;
}

void PrintUsage() {
    WriteStdoutUtf8(
        "CompatBroker32 " + compat::wide_to_utf8(AVIUTL1COMPAT_VERSION) + "\n"
        "Usage:\n"
        "  CompatBroker32.exe --probe-input <path-to-aui>\n"
        "  CompatBroker32.exe --config-input <path-to-aui>\n"
        "  CompatBroker32.exe --session-input <path-to-aui>\n"
        "  CompatBroker32.exe --probe-output <path-to-auo>\n"
        "  CompatBroker32.exe --config-output <path-to-auo> [config-blob-path]\n"
        "  CompatBroker32.exe --run-output <path-to-auo> [config-blob-path]\n"
        "  CompatBroker32.exe --lua-module-call <dll> <module> <function> <mapping-name|-> <mapping-size> [arg-token...]\n"
        "  CompatBroker32.exe --version\n");
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && wcscmp(argv[1], L"--version") == 0) {
        WriteStdoutUtf8("CompatBroker32 " + compat::wide_to_utf8(AVIUTL1COMPAT_VERSION) + "\n");
        return 0;
    }

    if (argc == 3 && wcscmp(argv[1], L"--probe-input") == 0) {
        return ProbeInput(argv[2]);
    }

    if (argc == 3 && wcscmp(argv[1], L"--config-input") == 0) {
        return ConfigInput(argv[2]);
    }

    if (argc == 3 && wcscmp(argv[1], L"--session-input") == 0) {
        return SessionInput(argv[2]);
    }

    if (argc == 3 && wcscmp(argv[1], L"--probe-output") == 0) {
        return ProbeOutput(argv[2]);
    }

    if ((argc == 3 || argc == 4) && wcscmp(argv[1], L"--config-output") == 0) {
        return ConfigOutput(argv[2], argc == 4 ? argv[3] : L"");
    }

    if ((argc == 3 || argc == 4) && wcscmp(argv[1], L"--run-output") == 0) {
        return RunOutput(argv[2], argc == 4 ? argv[3] : L"");
    }

    if (argc >= 7 && wcscmp(argv[1], L"--lua-module-call") == 0) {
        wchar_t* end = nullptr;
        const int mapping_size = static_cast<int>(wcstol(argv[6], &end, 10));
        std::vector<std::wstring> tokens;
        for (int i = 7; i < argc; ++i) {
            tokens.push_back(argv[i]);
        }
        return LuaModuleCall(argv[2], argv[3], argv[4], argv[5], mapping_size, tokens);
    }

    PrintUsage();
    return argc == 1 ? 0 : 2;
}

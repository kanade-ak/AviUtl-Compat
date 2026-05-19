#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <mmreg.h>

#pragma pack(push, 4)

struct LegacyInputInfo {
    int flag;
    int rate;
    int scale;
    int n;
    BITMAPINFOHEADER* format;
    int format_size;
    int audio_n;
    WAVEFORMATEX* audio_format;
    int audio_format_size;
    DWORD handler;
    int reserve[7];
};

struct LegacyInputPluginTable {
    int flag;
    LPSTR name;
    LPSTR filefilter;
    LPSTR information;
    BOOL (*func_init)(void);
    BOOL (*func_exit)(void);
    void* (*func_open)(LPSTR file);
    BOOL (*func_close)(void* ih);
    BOOL (*func_info_get)(void* ih, LegacyInputInfo* iip);
    int (*func_read_video)(void* ih, int frame, void* buf);
    int (*func_read_audio)(void* ih, int start, int length, void* buf);
    BOOL (*func_is_keyframe)(void* ih, int frame);
    BOOL (*func_config)(HWND hwnd, HINSTANCE dll_hinst);
    int reserve[16];
};

#pragma pack(pop)

static_assert(sizeof(void*) == 4, "CompatBroker32 must be built as a 32-bit executable.");

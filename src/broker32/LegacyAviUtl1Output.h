#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#pragma pack(push, 4)

struct LegacyOutputInfo {
    int flag;
    int w;
    int h;
    int rate;
    int scale;
    int n;
    int size;
    int audio_rate;
    int audio_ch;
    int audio_n;
    int audio_size;
    LPSTR savefile;
    void* (*func_get_video)(int frame);
    void* (*func_get_audio)(int start, int length, int* readed);
    BOOL (*func_is_abort)(void);
    BOOL (*func_rest_time_disp)(int now, int total);
    int (*func_get_flag)(int frame);
    BOOL (*func_update_preview)(void);
    void* (*func_get_video_ex)(int frame, DWORD format);
};

struct LegacyOutputPluginTable {
    int flag;
    LPSTR name;
    LPSTR filefilter;
    LPSTR information;
    BOOL (*func_init)(void);
    BOOL (*func_exit)(void);
    BOOL (*func_output)(LegacyOutputInfo* oip);
    BOOL (*func_config)(HWND hwnd, HINSTANCE dll_hinst);
    int (*func_config_get)(void* data, int size);
    int (*func_config_set)(void* data, int size);
    int reserve[16];
};

#pragma pack(pop)

static_assert(sizeof(void*) == 4, "CompatBroker32 must be built as a 32-bit executable.");

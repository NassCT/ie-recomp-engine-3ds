// A gamepad, a display and a disk that change while the game runs, for faults.py: loaded before SDL (LD_PRELOAD), it reads
// small files in the folder IE_FAULTS each time the game asks for its events.
//   pad    there: a gamepad is plugged in, with the button numbers it holds ("0 12"); gone: it is unplugged
//   hz     the refresh rate the display says it has; a change is announced as another mode, or, with "144 moved", as the
//          window put on another display
//   disk   "full": nothing written from now on fits; "locked": nothing may be written at all. Only for the files whose
//          path holds the word of IE_FAULTS_ONLY, when it is set
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define REAL(name) ((__typeof__(&name))dlsym(RTLD_NEXT, #name))

static float hz;
static SDL_JoystickID pad;
static SDL_Joystick *stick;

static int text_of(const char *name, char *text, size_t size) {
    char path[512];
    const char *folder = getenv("IE_FAULTS");
    if (!folder) return 0;
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *file = fopen(path, "r");
    if (!file) return 0;
    text[fread(text, 1, size - 1, file)] = 0;
    fclose(file);
    return 1;
}

static void announce(Uint32 type) {
    int count = 0;
    SDL_Window **windows = SDL_GetWindows(&count);
    for (int i = 0; i < count; i++) {
        SDL_Event event;
        memset(&event, 0, sizeof event);
        event.type = type;
        if (type >= SDL_EVENT_WINDOW_FIRST) event.window.windowID = SDL_GetWindowID(windows[i]), event.window.data1 = (Sint32)SDL_GetPrimaryDisplay();
        else event.display.displayID = SDL_GetPrimaryDisplay();
        SDL_PushEvent(&event);
        if (type < SDL_EVENT_WINDOW_FIRST) break;
    }
    SDL_free(windows);
}

static void look(void) {
    static Uint64 next;
    const Uint64 now = SDL_GetTicks();
    char text[128];
    if (now < next || !SDL_WasInit(SDL_INIT_GAMEPAD)) return;
    next = now + 30;
    const int plugged = text_of("pad", text, sizeof text);
    if (plugged && !pad) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Test gamepad";
        pad = SDL_AttachVirtualJoystick(&desc);
        stick = SDL_OpenJoystick(pad);
        SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
        SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
    } else if (!plugged && pad) {
        SDL_CloseJoystick(stick);
        SDL_DetachVirtualJoystick(pad);
        pad = 0;
    }
    if (pad) {
        char held[SDL_GAMEPAD_BUTTON_COUNT] = {0};
        for (char *word = strtok(text, " \n"); word; word = strtok(NULL, " \n"))
            if (atoi(word) >= 0 && atoi(word) < SDL_GAMEPAD_BUTTON_COUNT) held[atoi(word)] = 1;
        for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++) SDL_SetJoystickVirtualButton(stick, i, held[i]);
    }
    const float had_hz = hz;
    int moved = 0;
    if (text_of("hz", text, sizeof text)) hz = (float)atof(text), moved = strstr(text, "moved") != NULL;
    if (hz != had_hz) announce(moved ? SDL_EVENT_WINDOW_DISPLAY_CHANGED : SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED);
}

bool SDL_PollEvent(SDL_Event *event) {
    look();
    return REAL(SDL_PollEvent)(event);
}

bool SDL_WaitEventTimeout(SDL_Event *event, Sint32 ms) {
    look();
    return REAL(SDL_WaitEventTimeout)(event, ms);
}

const SDL_DisplayMode *SDL_GetCurrentDisplayMode(SDL_DisplayID display) {
    static SDL_DisplayMode mode;
    const SDL_DisplayMode *real = REAL(SDL_GetCurrentDisplayMode)(display);
    if (!hz || !real) return real;
    mode = *real;
    mode.refresh_rate = hz;
    mode.refresh_rate_numerator = mode.refresh_rate_denominator = 0;
    return &mode;
}

// What a write to this path opens: another one on a full disk, nothing (and EACCES) on a locked one.
static const char *written(const char *path) {
    char text[32];
    const char *only = getenv("IE_FAULTS_ONLY");
    if ((only && !strstr(path, only)) || !strncmp(path, "/dev/", 5) || !text_of("disk", text, sizeof text)) return path;
    if (!strncmp(text, "full", 4)) return "/dev/full";
    errno = EACCES;
    return NULL;
}

static FILE *opened(const char *path, const char *mode, const char *name) {
    if (strpbrk(mode, "wa+") && !(path = written(path))) return NULL;
    return ((FILE * (*)(const char *, const char *)) dlsym(RTLD_NEXT, name))(path, mode);
}

FILE *fopen(const char *path, const char *mode) { return opened(path, mode, "fopen"); }
FILE *fopen64(const char *path, const char *mode) { return opened(path, mode, "fopen64"); }

static int opened_fd(const char *path, int flags, mode_t mode, const char *name) {
    if ((flags & O_ACCMODE) != O_RDONLY && !(path = written(path))) return -1;
    return ((int (*)(const char *, int, ...))dlsym(RTLD_NEXT, name))(path, flags, mode);
}

int open(const char *path, int flags, ...) {
    va_list more;
    va_start(more, flags);
    const mode_t mode = flags & O_CREAT ? va_arg(more, mode_t) : 0;
    va_end(more);
    return opened_fd(path, flags, mode, "open");
}

int open64(const char *path, int flags, ...) {
    va_list more;
    va_start(more, flags);
    const mode_t mode = flags & O_CREAT ? va_arg(more, mode_t) : 0;
    va_end(more);
    return opened_fd(path, flags, mode, "open64");
}

int mkdir(const char *path, mode_t mode) {
    char text[32];
    const char *only = getenv("IE_FAULTS_ONLY");
    if ((!only || strstr(path, only)) && text_of("disk", text, sizeof text)) return errno = strncmp(text, "full", 4) ? EACCES : ENOSPC, -1;
    return REAL(mkdir)(path, mode);
}

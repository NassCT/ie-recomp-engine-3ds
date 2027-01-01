// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
//
// A gamepad that is not there: SDL's virtual joystick, plugged into the running game from outside, so
// that a script plays with a pad through the same code as a player (SDL's events, the bindings, the
// icons). Linux only, for a game linked to the shared SDL3. No change in the game.
//
//   cc -shared -fPIC -O1 tools/ie3_play/virtual_pad.c -o virtual_pad.so -lSDL3 -lpthread
//   VPAD=<file> VPAD_TYPE=xbox LD_PRELOAD=./virtual_pad.so build/ie3_eur --play ...
//
// VPAD_TYPE: xbox (default), ps5, switch. Lines appended to <file> run in order:
//   press <a+b+x+y+back+guide+start+ls+rs+lb+rb+up+down+left+right+lt+rt> <ms>
//   axis <leftx|lefty|rightx|righty|lt|rt> <-1..1> [<other axis> <value> ...] <ms>
//   wait <ms>
//   unplug, plug
// <file>.done holds the number of lines done.
#include <SDL3/SDL.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kButtons[] = {"a",  "b",  "x",  "y",  "back", "guide", "start", "ls",
                                       "rs", "lb", "rb", "up", "down", "left",  "right"};
static const char *const kAxes[] = {"leftx", "lefty", "rightx", "righty", "lt", "rt"};
static SDL_JoystickID id;
static SDL_Joystick *joy;

static bool SDLCALL rumble(void *data, Uint16 low, Uint16 high) {
    (void)data;
    fprintf(stderr, "virtual pad: motors %d %d at %llu ms\n", low, high, (unsigned long long)SDL_GetTicks());
    return true;
}

static void plug(void) {
    const char *type = getenv("VPAD_TYPE");
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = 6;
    d.nbuttons = 15;
    d.button_mask = 0x7FFF;
    d.axis_mask = 0x3F;
    d.vendor_id = 0x045E, d.product_id = 0x028E, d.name = "Virtual Xbox pad";
    d.Rumble = rumble;
    if (type && !strcmp(type, "ps5")) d.vendor_id = 0x054C, d.product_id = 0x0CE6, d.name = "Virtual PS5 pad";
    if (type && !strcmp(type, "switch")) d.vendor_id = 0x057E, d.product_id = 0x2009, d.name = "Virtual Switch pad";
    SDL_LockJoysticks();
    id = SDL_AttachVirtualJoystick(&d);
    joy = id ? SDL_OpenJoystick(id) : NULL;
    if (joy) { // a trigger at rest is at the end of its axis
        SDL_SetJoystickVirtualAxis(joy, 4, SDL_JOYSTICK_AXIS_MIN);
        SDL_SetJoystickVirtualAxis(joy, 5, SDL_JOYSTICK_AXIS_MIN);
    }
    SDL_UnlockJoysticks();
    fprintf(stderr, "virtual pad: %s\n", joy ? d.name : SDL_GetError());
}

static void unplug(void) {
    if (joy) SDL_CloseJoystick(joy);
    joy = NULL;
    if (id) SDL_DetachVirtualJoystick(id);
    id = 0;
}

static int find(const char *const *names, int n, const char *name) {
    for (int i = 0; i < n; i++)
        if (!strcmp(names[i], name)) return i;
    return -1;
}

static void set_axis(int axis, float v) {
    const float at = axis >= 4 ? v * 2 - 1 : v;
    SDL_SetJoystickVirtualAxis(joy, axis, (Sint16)(at * 32767));
}

static void press(char *names, bool down) {
    char copy[256], *save = NULL;
    snprintf(copy, sizeof copy, "%s", names);
    for (char *n = strtok_r(copy, "+", &save); n; n = strtok_r(NULL, "+", &save)) {
        const int b = find(kButtons, 15, n), a = find(kAxes, 6, n);
        if (b >= 0) SDL_SetJoystickVirtualButton(joy, b, down);
        else if (a >= 4) set_axis(a, down ? 1.0f : 0.0f);
        else fprintf(stderr, "virtual pad: no button %s\n", n);
    }
}

static void run(char *line) {
    char *save = NULL, *w = strtok_r(line, " \r\n", &save), *arg[16];
    int n = 0;
    while (n < 16 && (arg[n] = strtok_r(NULL, " \r\n", &save))) n++;
    if (!w) return;
    if (!strcmp(w, "plug")) return plug();
    if (!strcmp(w, "unplug")) return unplug();
    const Uint32 ms = n ? (Uint32)atoi(arg[n - 1]) : 0;
    if (!strcmp(w, "press") && n == 2) {
        press(arg[0], true);
        SDL_Delay(ms);
        press(arg[0], false);
    } else if (!strcmp(w, "axis") && n >= 3) {
        for (int i = 0; i + 1 < n; i += 2) {
            const int a = find(kAxes, 6, arg[i]);
            if (a >= 0) set_axis(a, (float)atof(arg[i + 1]));
        }
        SDL_Delay(ms);
        for (int i = 0; i + 1 < n; i += 2) {
            const int a = find(kAxes, 6, arg[i]);
            if (a >= 0) set_axis(a, 0);
        }
    } else {
        SDL_Delay(ms);
    }
}

static void *loop(void *path) {
    char line[512], done[1024];
    long at = 0;
    int count = 0;
    snprintf(done, sizeof done, "%s.done", (const char *)path);
    while (!(SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD)) SDL_Delay(100);
    SDL_Delay(500);
    plug();
    for (;;) {
        FILE *f = fopen((const char *)path, "r");
        if (f) {
            fseek(f, at, SEEK_SET);
            while (fgets(line, sizeof line, f) && strchr(line, '\n')) {
                at = ftell(f);
                run(line);
                count++;
                FILE *out = fopen(done, "w");
                if (out) fprintf(out, "%d\n", count), fclose(out);
            }
            fclose(f);
        }
        SDL_Delay(20);
    }
    return NULL;
}

__attribute__((constructor)) static void start(void) {
    const char *path = getenv("VPAD");
    pthread_t t;
    if (path && *path) pthread_create(&t, NULL, loop, (void *)path), pthread_detach(t);
}

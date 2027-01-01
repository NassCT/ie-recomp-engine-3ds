// A graphics card that stops answering: stands between SDL and Vulkan (SDL_VULKAN_LIBRARY=<this>.so), and from the
// moment the file $IE3_LOSE_CARD exists, every call that reaches the card answers VK_ERROR_DEVICE_LOST, as a
// driver does after a reset. Its own process only: the next one starts with a card that works, unless
// $IE3_LOSE_CARD_ALWAYS is set: then the card is lost again 5 s after each start.
//
// And a card that shows nothing: from the moment the file $IE3_EMPTY_CARD exists, no error, but nothing is drawn.
//
//   cc -shared -fPIC -o lost_card.so lost_card.c -ldl
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef REAL_VULKAN // under Wine, the shim has this name and the real library another one
#define REAL_VULKAN "libvulkan.so.1"
#endif
#define LOST (-4) // VK_ERROR_DEVICE_LOST
typedef void (*Any)(void);
typedef Any (*Get)(void *, const char *);
typedef int (*Call)(void *, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

static Get real_instance, real_device;
static int lost, pid;

static int is_lost(void) {
    static time_t start;
    if (pid != getpid() || !start) pid = getpid(), start = time(NULL);
    if (lost) return 1;
    const char *file = getenv("IE3_LOSE_CARD");
    const char *always = getenv("IE3_LOSE_CARD_ALWAYS");
    if (always ? time(NULL) - start >= 5 : file && access(file, F_OK) == 0) {
        if (!always) unlink(file); // once: the next start has a card again
        lost = 1;
        fprintf(stderr, "lost_card: the card stops answering\n");
    }
    return lost;
}

// Each returns a VkResult and takes six arguments at most, all words
#define STOPS(X) X(vkQueueSubmit) X(vkQueueWaitIdle) X(vkDeviceWaitIdle) X(vkWaitForFences) X(vkGetFenceStatus) \
    X(vkAcquireNextImageKHR) X(vkQueuePresentKHR) X(vkCreateGraphicsPipelines) X(vkCreateSwapchainKHR)
#define WRAP(name)                                                                                          \
    static Call real_##name;                                                                                \
    static int my_##name(void *h, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e) {       \
        return is_lost() ? LOST : real_##name(h, a, b, c, d, e);                                            \
    }
STOPS(WRAP)

static int is_empty(void) {
    static int empty;
    const char *file = getenv("IE3_EMPTY_CARD");
    return empty || (file && (empty = access(file, F_OK) == 0));
}
typedef void (*Draw)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
static Draw real_draw, real_draw_indexed;
static void my_draw(void *c, uint32_t n, uint32_t i, uint32_t a, uint32_t b, uint32_t x) {
    if (!is_empty()) real_draw(c, n, i, a, b, x);
}
static void my_draw_indexed(void *c, uint32_t n, uint32_t i, uint32_t a, uint32_t b, uint32_t x) {
    if (!is_empty()) real_draw_indexed(c, n, i, a, b, x);
}

static Any wrapped(const char *name, Any real) {
    if (real && !strcmp(name, "vkCmdDraw")) { real_draw = (Draw)real; return (Any)my_draw; }
    if (real && !strcmp(name, "vkCmdDrawIndexed")) { real_draw_indexed = (Draw)real; return (Any)my_draw_indexed; }
#define PICK(n) if (real && !strcmp(name, #n)) { real_##n = (Call)real; return (Any)my_##n; }
    STOPS(PICK)
    return real;
}
static Any device_proc(void *device, const char *name) { return wrapped(name, real_device(device, name)); }

Any vkGetInstanceProcAddr(void *instance, const char *name) {
    if (!real_instance) {
        void *lib = dlopen(REAL_VULKAN, RTLD_NOW | RTLD_LOCAL);
        real_instance = lib ? (Get)dlsym(lib, "vkGetInstanceProcAddr") : NULL;
        real_device = lib ? (Get)dlsym(lib, "vkGetDeviceProcAddr") : NULL;
        if (!real_instance || !real_device) return NULL;
    }
    Any real = real_instance(instance, name);
    if (real && !strcmp(name, "vkGetDeviceProcAddr")) return (Any)device_proc;
    return wrapped(name, real);
}

// Wine asks the library itself for this one
Any vkGetDeviceProcAddr(void *device, const char *name) {
    if (!real_device) vkGetInstanceProcAddr(NULL, "vkCreateInstance");
    return real_device ? device_proc(device, name) : NULL;
}

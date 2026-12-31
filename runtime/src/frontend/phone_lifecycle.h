// The phone puts the app away and brings it back.
//
// SDL 3 tells it to event watchers alone: SDL_PollEvent never returns these events (SDL_SendAppEvent, "we won't
// actually queue this event"). And by default the event pump then stops the thread that calls it until the app is
// back, so a program that only reads its queue learns of nothing, and what it wanted to keep is lost if Android ends
// it meanwhile. Here a watcher puts them in the queue and the pump goes on: the event loops see them as any other
// event, keep what they have to keep, and wait themselves for the app to be back.
//
// Copyright (c) 2026 NassCT
#pragma once

#include <SDL3/SDL.h>

namespace frontend::phone_lifecycle {

// Before SDL_Init.
inline void before_init() { SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0"); }

inline bool passed_on(Uint32 type) {
    return type == SDL_EVENT_WILL_ENTER_BACKGROUND || type == SDL_EVENT_DID_ENTER_BACKGROUND ||
           type == SDL_EVENT_WILL_ENTER_FOREGROUND || type == SDL_EVENT_DID_ENTER_FOREGROUND;
}

inline bool SDLCALL pass_on(void*, SDL_Event* event) {
    if (passed_on(event->type)) SDL_PeepEvents(event, 1, SDL_ADDEVENT, 0, 0);  // the queue alone: no watcher is called again
    return true;
}

// After SDL_Init. The end of the activity needs nothing: SDL queues SDL_EVENT_QUIT for it.
inline void install() { SDL_AddEventWatch(pass_on, nullptr); }

}  // namespace frontend::phone_lifecycle

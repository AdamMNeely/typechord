#include "audio.h"

#include <SDL3/SDL.h>

static SDL_AudioStream* gStream = nullptr;

static void SDLCALL fillStream(void* user, SDL_AudioStream* stream, int needed, int) {
    float block[2 * 128];
    while (needed > 0) {
        static_cast<Synth*>(user)->render(block, 128);
        SDL_PutAudioStreamData(stream, block, sizeof block);
        needed -= static_cast<int>(sizeof block);
    }
}

std::string startAudio(Synth& synth) {
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "128");
    SDL_SetHint(SDL_HINT_APP_NAME, "typechord");
    if (!SDL_Init(SDL_INIT_AUDIO))
        return SDL_GetError();
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, kSampleRate};
    gStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, fillStream, &synth);
    if (!gStream || !SDL_ResumeAudioStreamDevice(gStream))
        return SDL_GetError();
    return "";
}

void stopAudio() {
    if (gStream)
        SDL_DestroyAudioStream(gStream);
    gStream = nullptr;
    SDL_Quit();
}

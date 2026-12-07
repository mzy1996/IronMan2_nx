/*
 * SDL2 audio compatibility probe.
 *
 * The Iron Man 2 port wants SDL2 *for audio only* (the renderer stays on raw
 * EGL/GLES1, because the game's Irrlicht 1.4.2 backend talks GLES1 directly).
 * This tiny program exists only to prove, at compile/link time, that:
 *
 *   - <SDL2/SDL.h> can be included next to libnx and the GLES/EGL headers,
 *   - SDL_OpenAudioDevice()/SDL_CloseAudioDevice() resolve against libSDL2.a,
 *   - libSDL2.a links cleanly alongside libEGL.a/libGLESv1_CM.a/libglapi.a,
 *   - the SDL2 Switch backend is the audio backend (SDL_AUDIO_DRIVER_SWITCH),
 *   - SDL2 does not hijack main() on Switch (SDL_MAIN_NEEDED is not defined,
 *     so no -lSDL2main is required).
 *
 * It never opens a window and never calls SDL_Init(SDL_INIT_VIDEO): the SDL
 * Switch video driver would create its own NWindow/EGL context and fight with
 * our own EGL setup.
 *
 * Not run in this environment (no Switch hardware); compile/link verified only.
 */

#include <stdio.h>
#include <string.h>

#include <switch.h>

#include <SDL2/SDL.h>

static void audioCallback(void *userdata, Uint8 *stream, int len)
{
    (void)userdata;
    memset(stream, 0, (size_t)len);
}

int main(int argc, char **argv)
{
    SDL_AudioSpec want;
    SDL_AudioSpec have;
    SDL_AudioDeviceID device;

    (void)argc;
    (void)argv;

    if (SDL_Init(SDL_INIT_AUDIO) != 0) {
        printf("SDL_Init(SDL_INIT_AUDIO) failed: %s\n", SDL_GetError());
        return 1;
    }

    printf("SDL version: %d.%d.%d\n",
           SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL);
    printf("SDL audio driver: %s\n", SDL_GetCurrentAudioDriver());

    SDL_zero(want);
    want.freq     = 44100;
    want.format   = AUDIO_S16SYS;
    want.channels = 2;
    want.samples  = 1024;
    want.callback = audioCallback;

    device = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (device == 0) {
        printf("SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    printf("opened audio device %u: %d Hz, %d channels, %d samples\n",
           (unsigned)device, have.freq, have.channels, have.samples);

    SDL_PauseAudioDevice(device, 0);
    svcSleepThread(1000ULL * 1000ULL * 1000ULL); /* 1 s of silence */
    SDL_CloseAudioDevice(device);
    SDL_Quit();

    printf("SDL2 audio probe finished\n");
    return 0;
}

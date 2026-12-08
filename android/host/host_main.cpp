/*
 * host_main.cpp -- the Linux host build's executable (android/host): main() for the SDL_main of
 * android/sys_android.cpp (libdaikatana.so). Started from the game's folder, as the Windows release.
 */
#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

extern "C" int SDL_main(int argc, char *argv[]);

int main(int argc, char *argv[])
{
    SDL_SetMainReady();
    return SDL_main(argc, argv);
}

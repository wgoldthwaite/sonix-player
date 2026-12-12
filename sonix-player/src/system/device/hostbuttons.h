#ifndef HOSTBUTTONS_H
#define HOSTBUTTONS_H

#ifdef HOST_BUILD
#include <SDL2/SDL.h>

// The simulator's buttons, in a window beside `main_window` (hostbuttons.c).
void hostbuttons_open(SDL_Window *main_window);
#endif

#endif // HOSTBUTTONS_H

/* Album covers and the waveform of the current song. */
#include <SDL.h>
#define WAVE_BARS 118

/* cover and a dim backdrop made from it; both NULL if the song has no picture */
void art_get(SDL_Renderer *ren, const char *path, SDL_Texture **cover, SDL_Texture **backdrop,
             int *w, int *h);

void wave_start(void);
void wave_get(const char *path, int seconds, unsigned char bars[WAVE_BARS]);    /* 0..255, fills in over time */
void wave_stop(void);

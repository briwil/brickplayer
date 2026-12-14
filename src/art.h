/* Album covers and the waveform of the current song. */
#include <SDL.h>
#define WAVE_BARS 118
#define LABEL_SIZE 332                /* the cover in the middle of the record */

/* NULL if the song has no picture */
void art_get(SDL_Renderer *ren, const char *path, SDL_Texture **cover, int *w, int *h);

/* the cover of the last art_get, cut square and made small for the record's label */
SDL_Texture *art_label(void);
/* a picture that comes with the app */
SDL_Texture *art_file(SDL_Renderer *ren, const char *file, int *w, int *h);

/* Small covers for the lists, read in the background: one per album, also kept in thumbs/ on the
   card so each is only slow to make once. thumb() is NULL until the picture is in, and stays NULL
   for a song without one. Ask again each time the row is drawn; `ahead` for rows not yet on screen. */
#define THUMB_SIZE 68
void thumb_start(void);
SDL_Texture *thumb(SDL_Renderer *ren, const char *path, const char *album, int size, int ahead, int *w, int *h);
/* make the card's copies for these songs' albums while there is nothing else to do */
void thumb_prepare(const char *const *paths, const char *const *albums, int n);
void thumb_forget(void);                             /* throw the card's copies away */
void thumb_stop(void);

void wave_start(void);
void wave_get(const char *path, int seconds, unsigned char bars[WAVE_BARS]);    /* 0..255, fills in over time */
void wave_stop(void);

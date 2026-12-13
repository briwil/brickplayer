/* Drawing boxes and text. */
#include <SDL.h>
#define W 1024
#define H 768
int gfx_init(SDL_Renderer *r, const char *font_file, const char *bold_file);
void gfx_alpha(int alpha);                             /* 0..255, for what is drawn next */
void box(int x, int y, int w, int h, Uint32 rgb);
void shade(int x, int y, int w, int h, int alpha);     /* see-through black */
void text(int x, int y, int size, int bold, Uint32 rgb, const char *s, int max_width);
int text_width(int size, int bold, const char *s);

#define HAND 2                        /* the handwriting, given where "bold" is asked for */
void gfx_hand(const char *file);
int text_baseline(int size, int face);

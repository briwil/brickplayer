#include "gfx.h"
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include <stb_truetype.h>
#pragma GCC diagnostic pop
#include <stdio.h>
#include <stdlib.h>

#define SLOTS 2048
static SDL_Renderer *ren;
static int opacity = 255;
void gfx_alpha(int alpha) { opacity = alpha; }
static stbtt_fontinfo fonts[3];
static int has_hand;
static struct { Uint32 key; SDL_Texture *tex; int w, h, x, y, advance; } cache[SLOTS];

static int load(stbtt_fontinfo *f, const char *file) {
    FILE *in = fopen(file, "rb");
    if (!in) return 0;
    fseek(in, 0, SEEK_END);
    long n = ftell(in);
    rewind(in);
    unsigned char *data = malloc((size_t)n);            /* kept for as long as the app runs */
    int ok = data && fread(data, 1, (size_t)n, in) == (size_t)n;
    fclose(in);
    return ok && stbtt_InitFont(f, data, 0);
}

int gfx_init(SDL_Renderer *r, const char *font_file, const char *bold_file) {
    ren = r;
    return load(&fonts[0], font_file) && load(&fonts[1], bold_file);
}

void gfx_hand(const char *file) { has_hand = load(&fonts[HAND], file); }

/* from the top that text() is given down to the line the letters sit on */
int text_baseline(int size, int face) {
    int ascent;
    if (face == HAND && !has_hand) face = 0;
    stbtt_GetFontVMetrics(&fonts[face], &ascent, NULL, NULL);
    return (int)(ascent * stbtt_ScaleForPixelHeight(&fonts[face], (float)size) + 0.5f);
}

void box(int x, int y, int w, int h, Uint32 c) {
    SDL_Rect r = {x, y, w, h};
    SDL_SetRenderDrawBlendMode(ren, opacity < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(ren, c >> 16 & 255, c >> 8 & 255, c & 255, (Uint8)opacity);
    SDL_RenderFillRect(ren, &r);
}

void shade(int x, int y, int w, int h, int alpha) {
    SDL_Rect r = {x, y, w, h};
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, (Uint8)(alpha * opacity / 255));
    SDL_RenderFillRect(ren, &r);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
}

static Uint32 next_char(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    int extra = *p >= 0xF0 ? 3 : *p >= 0xE0 ? 2 : *p >= 0xC0 ? 1 : 0;
    Uint32 c = extra == 3 ? *p & 7 : extra == 2 ? *p & 15 : extra ? *p & 31 : *p;
    p++;
    while (extra-- > 0 && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 63);
    *s = (const char *)p;
    return c;
}

static int glyph(Uint32 c, int size, int bold) {
    Uint32 key = c << 12 | (Uint32)size << 2 | (Uint32)bold;
    int slot = (int)(key * 2654435761u % SLOTS);
    if (cache[slot].key == key) return slot;
    if (cache[slot].tex) SDL_DestroyTexture(cache[slot].tex);
    cache[slot].key = key;
    cache[slot].tex = NULL;
    stbtt_fontinfo *f = &fonts[bold];
    int px_size = size;
    /* a letter the handwriting does not have comes from the ordinary font, on the same baseline */
    if (bold == HAND && (!has_hand || !stbtt_FindGlyphIndex(f, (int)c))) { f = &fonts[0]; px_size = size * 2 / 3; }
    float scale = stbtt_ScaleForPixelHeight(f, (float)px_size);
    int advance, bearing, ascent, w, h, xo, yo;
    stbtt_GetCodepointHMetrics(f, (int)c, &advance, &bearing);
    stbtt_GetFontVMetrics(f, &ascent, NULL, NULL);
    unsigned char *a = stbtt_GetCodepointBitmap(f, 0, scale, (int)c, &w, &h, &xo, &yo);
    cache[slot].advance = (int)(advance * scale + 0.5f);
    cache[slot].w = w; cache[slot].h = h; cache[slot].x = xo;
    cache[slot].y = text_baseline(size, bold) + yo;
    if (a && w && h) {
        Uint32 *px = malloc(sizeof *px * (size_t)(w * h));
        for (int i = 0; i < w * h; i++) px[i] = (Uint32)a[i] << 24 | 0xFFFFFF;
        SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
        SDL_UpdateTexture(t, NULL, px, w * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        cache[slot].tex = t;
        free(px);
    }
    stbtt_FreeBitmap(a, NULL);
    return slot;
}

int text_width(int size, int bold, const char *s) {
    int w = 0;
    while (*s) w += cache[glyph(next_char(&s), size, bold)].advance;
    return w;
}

void text(int x, int y, int size, int bold, Uint32 rgb, const char *s, int max_width) {
    int cut = max_width && text_width(size, bold, s) > max_width;
    int limit = x + max_width - (cut ? text_width(size, bold, "...") : 0);
    while (*s) {
        int g = glyph(next_char(&s), size, bold);
        if (cut && x + cache[g].advance > limit) { text(x, y, size, bold, rgb, "...", 0); return; }
        if (cache[g].tex) {
            SDL_Rect r = {x + cache[g].x, y + cache[g].y, cache[g].w, cache[g].h};
            SDL_SetTextureColorMod(cache[g].tex, rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255);
            SDL_SetTextureAlphaMod(cache[g].tex, (Uint8)opacity);
            SDL_RenderCopy(ren, cache[g].tex, NULL, &r);
        }
        x += cache[g].advance;
    }
}

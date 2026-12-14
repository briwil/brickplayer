#include "icons.h"
#include <math.h>

/* shapes are described on a 60 x 60 tile and sampled 4 x 4 per pixel, which smooths the edges */
static int rect(float x, float y, float l, float t, float r, float b) { return x >= l && x < r && y >= t && y < b; }
static int disc(float x, float y, float cx, float cy, float r) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) < r * r; }
static int ring(float x, float y, float cx, float cy, float r, float in) { return disc(x, y, cx, cy, r) && !disc(x, y, cx, cy, in); }
static int rounded(float x, float y, float l, float t, float r, float b, float c) {
    float nx = x < l + c ? l + c : x > r - c ? r - c : x, ny = y < t + c ? t + c : y > b - c ? b - c : y;
    return rect(x, y, l, t, r, b) && disc(x, y, nx, ny, c);
}
static int note(float x, float y) {                       /* one quaver */
    return disc(x, y, 25, 39, 6.5f) || rect(x, y, 28, 17, 32, 39) || rect(x, y, 28, 17, 41, 24);
}
static int person(float x, float y) {
    return disc(x, y, 30, 23, 7) || (disc(x, y, 30, 46, 13) && y < 44);
}

static int inside(int icon, float x, float y) {
    switch (icon) {
    case ICON_SONGS: return note(x, y);
    case ICON_FOLDERS: return rounded(x, y, 15, 21, 45, 43, 3) || rounded(x, y, 15, 17, 29, 26, 3);
    case ICON_ALBUMS: return ring(x, y, 30, 30, 15, 4) && !ring(x, y, 30, 30, 6.5f, 4);
    case ICON_ARTISTS: return person(x, y);
    case ICON_BY_ARTIST: return person(x + 6, y) || note(x - 14, y - 2);
    case ICON_GENRES: return (ring(x, y, 30, 31, 15, 11) && y < 32) || rounded(x, y, 15, 31, 22, 44, 3) ||
                             rounded(x, y, 38, 31, 45, 44, 3);
    case ICON_YEARS:
        if (rect(x, y, 20, 26, 40, 40))                   /* the days */
            return ((int)(x - 20) % 8 >= 4 || (int)(y - 26) % 8 >= 4);
        return rounded(x, y, 16, 18, 44, 45, 3) || rect(x, y, 21, 14, 25, 20) || rect(x, y, 35, 14, 39, 20);
    case ICON_PLAYLISTS: return rect(x, y, 14, 19, 36, 23) || rect(x, y, 14, 27, 36, 31) ||
                                rect(x, y, 14, 35, 26, 39) || note(x - 11, y - 1);
    case ICON_LOW: return rounded(x, y, 21, 17, 39, 33, 3) || rect(x, y, 41, 17, 46, 33) ||
                          (disc(x, y, 27, 42, 4.5f)) || (x >= 23 && x < 31.5f && y >= 32 && y < 42) ||
                          rounded(x, y, 15, 26, 27, 33, 3);
    case ICON_RECENT: return (ring(x, y, 30, 30, 16, 12.5f) && !(x < 28 && y < 24)) || disc(x, y, 20, 17, 2.5f) ||
                             (x >= 26 && x < 38 && fabsf(y - 30) < (38 - x) * 0.6f);
    case ICON_QUEUE: return rect(x, y, 16, 19, 44, 23) || rect(x, y, 16, 28, 44, 32) || rect(x, y, 16, 37, 44, 41);
    case ICON_SEARCH: return ring(x, y, 27, 27, 12, 8) ||
                             (fabsf((x - y)) < 3 && x >= 34 && x < 45);
    case ICON_EQ: return rect(x, y, 17, 28, 23, 43) || rect(x, y, 27, 17, 33, 43) || rect(x, y, 37, 23, 43, 43);
    case ICON_GAIN: return rect(x, y, 15, 25, 22, 35) || (x >= 22 && x < 31 && fabsf(y - 30) < x - 17) ||
                           (ring(x, y, 30, 30, 10, 7) && x > 34) || (ring(x, y, 30, 30, 16, 13) && x > 38);
    case ICON_BUTTONS: return disc(x, y, 30, 18, 5) || disc(x, y, 30, 42, 5) || disc(x, y, 18, 30, 5) || disc(x, y, 42, 30, 5);
    case ICON_THEME:                                       /* a paint palette */
        return disc(x, y, 30, 30, 16) && !disc(x, y, 39, 39, 6) && !disc(x, y, 22, 27, 3) &&
               !disc(x, y, 28, 20, 3) && !disc(x, y, 38, 23, 3) && !disc(x, y, 25, 38, 3);
    case ICON_LIGHTS:                                      /* a bulb */
        return disc(x, y, 30, 26, 11) || rect(x, y, 25, 34, 35, 40) || rounded(x, y, 25, 42, 35, 46, 2);
    case ICON_PHONE:                                       /* a phone */
        return rounded(x, y, 20, 12, 40, 48, 5) && !rect(x, y, 23, 18, 37, 40) && !disc(x, y, 30, 44, 2);
    case ICON_HIGH:                                        /* a heart */
        return disc(x, y, 23, 25, 9) || disc(x, y, 37, 25, 9) || (y >= 27 && y < 46 && fabsf(x - 30) < (46 - y) * 0.82f);
    case ICON_VIEW:                                        /* four tiles */
        return rounded(x, y, 16, 16, 28, 28, 2) || rounded(x, y, 32, 16, 44, 28, 2) ||
               rounded(x, y, 16, 32, 28, 44, 2) || rounded(x, y, 32, 32, 44, 44, 2);
    case ICON_QUIT: return (ring(x, y, 30, 32, 14, 10) && !(x >= 24 && x < 36 && y < 30)) || rect(x, y, 28, 14, 32, 31);
    }
    return 0;
}

static const Uint32 colours[ICONS][2] = {                 /* tile, shape */
    {0x361113, 0xD8404A}, {0x350D18, 0xCF305E}, {0x1B1240, 0x6E40E8}, {0x151A3B, 0x5468E0},
    {0x13283A, 0x4CA2E2}, {0x183236, 0x62D2E2}, {0x19332A, 0x5CCA9A}, {0x243314, 0x92E24C},
    {0x3A1013, 0xE24450}, {0x350D18, 0xD4325C}, {0x243314, 0x92E24C}, {0x2E2A22, 0xF0A948},
    {0x2E2A22, 0xF0A948}, {0x2E2A22, 0xF0A948}, {0x262422, 0x9A948C},
    {0x361113, 0xD8404A}, {0x2E1A35, 0xE07AD8}, {0x2C3310, 0xC8F040}, {0x10303A, 0x40C8E8}, {0x3A1226, 0xF0568C}, {0x1B2440, 0x7C9CFF},
};

static SDL_Texture *make(SDL_Renderer *ren, int icon) {
    static Uint32 px[ICON_SIZE * ICON_SIZE];
    for (int y = 0; y < ICON_SIZE; y++)
        for (int x = 0; x < ICON_SIZE; x++) {
            int tile = 0, shape = 0;
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) {
                    float sx = x + (i + 0.5f) / 4, sy = y + (j + 0.5f) / 4;
                    if (!rounded(sx, sy, 0, 0, ICON_SIZE, ICON_SIZE, 17)) continue;
                    tile++;
                    shape += inside(icon, sx, sy);
                }
            Uint32 c = 0;
            for (int s = 0; s < 24 && tile; s += 8) {
                int bg = colours[icon][0] >> s & 255, fg = colours[icon][1] >> s & 255;
                c |= (Uint32)((fg * shape + bg * (tile - shape)) / tile) << s;
            }
            px[y * ICON_SIZE + x] = c | (Uint32)(tile * 255 / 16) << 24;
        }
    SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, ICON_SIZE, ICON_SIZE);
    SDL_UpdateTexture(t, NULL, px, ICON_SIZE * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return t;
}

void icon_draw(SDL_Renderer *ren, int icon, int x, int y) {
    static SDL_Texture *tex[ICONS];
    if (!tex[icon]) tex[icon] = make(ren, icon);
    SDL_Rect r = {x, y, ICON_SIZE, ICON_SIZE};
    SDL_RenderCopy(ren, tex[icon], NULL, &r);
}

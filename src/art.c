#include "art.h"
#include "decode.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 6000
#include <stb_image.h>
#pragma GCC diagnostic pop
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* average blocks of pixels, so big pictures shrink without sparkle */
static unsigned char *shrink(const unsigned char *src, int w, int h, int nw, int nh) {
    unsigned char *out = malloc((size_t)nw * (size_t)nh * 4);
    if (!out) return NULL;
    for (int y = 0; y < nh; y++)
        for (int x = 0; x < nw; x++) {
            int x0 = x * w / nw, x1 = (x + 1) * w / nw, y0 = y * h / nh, y1 = (y + 1) * h / nh;
            if (x1 == x0) x1++;
            if (y1 == y0) y1++;
            unsigned sum[4] = {0}, n = 0;
            for (int j = y0; j < y1; j++)
                for (int i = x0; i < x1; i++, n++)
                    for (int c = 0; c < 4; c++) sum[c] += src[((size_t)j * (size_t)w + (size_t)i) * 4 + c];
            for (int c = 0; c < 4; c++) out[(y * nw + x) * 4 + c] = (unsigned char)(sum[c] / n);
        }
    return out;
}

static SDL_Texture *texture(SDL_Renderer *ren, const unsigned char *rgba, int w, int h) {
    SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) SDL_UpdateTexture(t, NULL, rgba, w * 4);
    return t;
}

/* cover.jpg, folder.png and so on next to the song */
static unsigned char *folder_picture(const char *path, int *w, int *h) {
    char dir[1024], file[1300];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash) return NULL;
    *slash = 0;
    DIR *d = opendir(dir);
    if (!d) return NULL;
    static const char *names[] = {"cover", "folder", "front", "album", "albumart"};
    unsigned char *img = NULL;
    struct dirent *e;
    while (!img && (e = readdir(d))) {
        const char *dot = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !dot) continue;
        if (strcasecmp(dot, ".jpg") && strcasecmp(dot, ".jpeg") && strcasecmp(dot, ".png")) continue;
        for (int i = 0; i < 5; i++) {
            if ((size_t)(dot - e->d_name) != strlen(names[i]) || strncasecmp(e->d_name, names[i], strlen(names[i])))
                continue;
            snprintf(file, sizeof file, "%s/%s", dir, e->d_name);
            int n;
            img = stbi_load(file, w, h, &n, 4);
        }
    }
    closedir(d);
    return img;
}

void art_get(SDL_Renderer *ren, const char *path, SDL_Texture **cover, SDL_Texture **backdrop,
             int *w, int *h) {
    static char last[1024];
    static SDL_Texture *c, *b;
    static int cw, ch;
    if (strcmp(last, path)) {
        snprintf(last, sizeof last, "%s", path);
        if (c) SDL_DestroyTexture(c);
        if (b) SDL_DestroyTexture(b);
        c = b = NULL;
        int iw = 0, ih = 0, n, size = 0;
        unsigned char *img = NULL;
        Decoder *d = dec_open(path);
        if (d) {
            const unsigned char *data = dec_picture(d, &size);
            if (data) img = stbi_load_from_memory(data, size, &iw, &ih, &n, 4);
            dec_close(d);
        }
        if (!img) img = folder_picture(path, &iw, &ih);
        if (img) {
            int big = iw > ih ? iw : ih;
            cw = big > 512 ? iw * 512 / big : iw;
            ch = big > 512 ? ih * 512 / big : ih;
            if (cw < 1) cw = 1;
            if (ch < 1) ch = 1;
            unsigned char *small = shrink(img, iw, ih, cw, ch), *tiny = shrink(img, iw, ih, 6, 6);
            if (small) c = texture(ren, small, cw, ch);
            if (tiny) {
                for (int i = 0; i < 36 * 4; i++) if (i % 4 != 3) tiny[i] = (unsigned char)(tiny[i] * 28 / 100);
                b = texture(ren, tiny, 6, 6);
            }
            free(small);
            free(tiny);
            stbi_image_free(img);
        }
    }
    *cover = c;
    *backdrop = b;
    *w = cw;
    *h = ch;
}

/* ---------- waveform: worked out in the background from the song itself ---------- */
static SDL_mutex *lock;
static SDL_cond *wake;
static SDL_Thread *worker;
static char wanted[1024];
static int wanted_seconds, generation, quitting;
static unsigned char result[WAVE_BARS];

static int wave_thread(void *unused) {
    (void)unused;
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    int done = 0;
    SDL_LockMutex(lock);
    while (!quitting) {
        if (done == generation) { SDL_CondWait(wake, lock); continue; }
        int mine = done = generation, seconds = wanted_seconds;
        char path[1024];
        snprintf(path, sizeof path, "%s", wanted);
        SDL_UnlockMutex(lock);
        Decoder *d = seconds > 0 ? dec_open(path) : NULL;
        if (d) {
            long long per_bar = (long long)seconds * dec_rate(d) / WAVE_BARS + 1, at = 0;
            double sum = 0;
            int bar = 0, n, stale = 0;
            const Sint32 *s;
            while (!stale && bar < WAVE_BARS && (n = dec_read(d, &s)) > 0) {
                for (int i = 0; i < n && bar < WAVE_BARS; i++) {
                    double v = s[2 * i] / 2147483648.0;
                    sum += v * v;
                    if (++at == per_bar) {
                        double level = sqrt(sum / (double)per_bar) * 2.2;       /* loudness, not peaks */
                        SDL_LockMutex(lock);
                        if (mine == generation) result[bar] = (unsigned char)(level > 1 ? 255 : level * 255);
                        else stale = 1;
                        if (quitting) stale = 1;
                        SDL_UnlockMutex(lock);
                        bar++;
                        at = 0;
                        sum = 0;
                    }
                }
            }
            dec_close(d);
        }
        SDL_LockMutex(lock);
    }
    SDL_UnlockMutex(lock);
    return 0;
}

void wave_start(void) {
    lock = SDL_CreateMutex();
    wake = SDL_CreateCond();
    worker = SDL_CreateThread(wave_thread, "wave", NULL);
}

void wave_get(const char *path, int seconds, unsigned char bars[WAVE_BARS]) {
    SDL_LockMutex(lock);
    if (strcmp(wanted, path)) {
        snprintf(wanted, sizeof wanted, "%s", path);
        wanted_seconds = seconds;
        generation++;
        memset(result, 0, sizeof result);
        SDL_CondSignal(wake);
    }
    memcpy(bars, result, WAVE_BARS);
    SDL_UnlockMutex(lock);
}

void wave_stop(void) {
    SDL_LockMutex(lock);
    quitting = 1;
    generation++;
    SDL_CondSignal(wake);
    SDL_UnlockMutex(lock);
    SDL_WaitThread(worker, NULL);
}

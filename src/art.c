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

static SDL_Texture *label;

SDL_Texture *art_label(void) { return label; }

/* the middle square, shrunk here so that it does not shimmer as it turns */
static void make_label(SDL_Renderer *ren, const unsigned char *img, int w, int h) {
    int side = w < h ? w : h;
    unsigned char *square = malloc((size_t)side * (size_t)side * 4);
    if (!square) return;
    for (int y = 0; y < side; y++)
        memcpy(square + (size_t)y * (size_t)side * 4,
               img + ((size_t)(y + (h - side) / 2) * (size_t)w + (size_t)((w - side) / 2)) * 4, (size_t)side * 4);
    int to = side < LABEL_SIZE ? side : LABEL_SIZE;
    unsigned char *small = shrink(square, side, side, to, to);
    if (small) label = texture(ren, small, to, to);
    free(small);
    free(square);
}

SDL_Texture *art_file(SDL_Renderer *ren, const char *file, int *w, int *h) {
    int n;
    unsigned char *img = stbi_load(file, w, h, &n, 4);
    SDL_Texture *t = img ? texture(ren, img, *w, *h) : NULL;
    if (t) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    stbi_image_free(img);
    return t;
}

/* the picture inside the song, or else one beside it */
static unsigned char *song_picture(const char *path, int *w, int *h) {
    unsigned char *img = NULL;
    Decoder *d = dec_open(path);
    if (d) {
        int size = 0, n;
        const unsigned char *data = dec_picture(d, &size);
        if (data) img = stbi_load_from_memory(data, size, w, h, &n, 4);
        dec_close(d);
    }
    return img ? img : folder_picture(path, w, h);
}

void art_get(SDL_Renderer *ren, const char *path, SDL_Texture **cover, int *w, int *h) {
    static char last[1024];
    static SDL_Texture *c;
    static int cw, ch;
    if (strcmp(last, path)) {
        snprintf(last, sizeof last, "%s", path);
        if (c) SDL_DestroyTexture(c);
        c = NULL;
        if (label) SDL_DestroyTexture(label);
        label = NULL;
        int iw = 0, ih = 0;
        unsigned char *img = song_picture(path, &iw, &ih);
        if (img) {
            int big = iw > ih ? iw : ih;                 /* sharp enough to fill the screen */
            cw = big > 1024 ? iw * 1024 / big : iw;
            ch = big > 1024 ? ih * 1024 / big : ih;
            if (cw < 1) cw = 1;
            if (ch < 1) ch = 1;
            unsigned char *small = shrink(img, iw, ih, cw, ch);
            if (small) c = texture(ren, small, cw, ch);
            free(small);
            make_label(ren, img, iw, ih);
            stbi_image_free(img);
        }
    }
    *cover = c;
    *w = cw;
    *h = ch;
}

/* ---------- small covers for the lists ---------- */
#define THUMBS 160                    /* kept in memory, the longest unseen thrown out first */
enum { FREE, WANTED, LOADING, LOADED, READY };
static struct {
    char *path;
    SDL_Texture *t;
    unsigned char *rgba;
    int size, w, h, state;
    Uint32 seen;                      /* when a row last asked for it */
} slot[THUMBS];
static SDL_mutex *tlock;
static SDL_cond *twake;
static SDL_Thread *tworker;
static int tquit;

static int thumb_thread(void *unused) {
    (void)unused;
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    SDL_LockMutex(tlock);
    while (!tquit) {
        int next = -1;
        Uint32 now = SDL_GetTicks();
        for (int i = 0; i < THUMBS; i++) {
            if (slot[i].state != WANTED) continue;
            if (now - slot[i].seen > 250) slot[i].state = FREE;       /* scrolled past: forget it */
            else if (next < 0 || slot[i].seen > slot[next].seen) next = i;
        }
        if (next < 0) { SDL_CondWait(twake, tlock); continue; }
        slot[next].state = LOADING;
        const char *path = slot[next].path;                           /* not freed while LOADING */
        int size = slot[next].size;
        SDL_UnlockMutex(tlock);
        int w = 0, h = 0, tw = 0, th = 0;
        unsigned char *img = song_picture(path, &w, &h), *small = NULL;
        if (img) {
            int big = w > h ? w : h;                                  /* the whole cover, never cropped */
            tw = w * size / big;
            th = h * size / big;
            if (tw < 1) tw = 1;
            if (th < 1) th = 1;
            small = shrink(img, w, h, tw, th);
            stbi_image_free(img);
        }
        SDL_LockMutex(tlock);
        slot[next].rgba = small;
        slot[next].w = tw;
        slot[next].h = th;
        slot[next].state = LOADED;
    }
    SDL_UnlockMutex(tlock);
    return 0;
}

void thumb_start(void) {
    tlock = SDL_CreateMutex();
    twake = SDL_CreateCond();
    tworker = SDL_CreateThread(thumb_thread, "thumbs", NULL);
}

SDL_Texture *thumb(SDL_Renderer *ren, const char *path, int size, int *w, int *h) {
    SDL_Texture *t = NULL;
    Uint32 now = SDL_GetTicks();
    SDL_LockMutex(tlock);
    int at = -1, spare = -1;
    for (int i = 0; i < THUMBS && at < 0; i++) {
        if (slot[i].state != FREE && slot[i].size == size && !strcmp(slot[i].path, path)) at = i;
        else if (slot[i].state != LOADING && (spare < 0 || slot[i].state == FREE ||
                 (slot[spare].state != FREE && slot[i].seen < slot[spare].seen))) spare = i;
    }
    if (at < 0 && spare >= 0) {
        free(slot[spare].path);
        free(slot[spare].rgba);
        if (slot[spare].t) SDL_DestroyTexture(slot[spare].t);
        slot[spare].path = strdup(path);
        slot[spare].size = size;
        slot[spare].rgba = NULL;
        slot[spare].t = NULL;
        slot[spare].state = WANTED;
        slot[spare].seen = now;
        SDL_CondSignal(twake);
    } else if (at >= 0) {
        slot[at].seen = now;
        if (slot[at].state == LOADED) {                                /* textures are made here, not there */
            if (slot[at].rgba) slot[at].t = texture(ren, slot[at].rgba, slot[at].w, slot[at].h);
            free(slot[at].rgba);
            slot[at].rgba = NULL;
            slot[at].state = READY;
        }
        t = slot[at].t;
        *w = slot[at].w;
        *h = slot[at].h;
    }
    SDL_UnlockMutex(tlock);
    return t;
}

void thumb_stop(void) {
    SDL_LockMutex(tlock);
    tquit = 1;
    SDL_CondSignal(twake);
    SDL_UnlockMutex(tlock);
    SDL_WaitThread(tworker, NULL);
    for (int i = 0; i < THUMBS; i++) {
        free(slot[i].path);
        free(slot[i].rgba);
        if (slot[i].t) SDL_DestroyTexture(slot[i].t);
    }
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

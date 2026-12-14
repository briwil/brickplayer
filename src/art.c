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
#include <sys/stat.h>
#include <unistd.h>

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
#define KEPT 228                      /* the longest side of the copy on the card */
enum { FREE, WANTED, LOADING, LOADED, READY };
static struct {
    Uint64 key;                       /* the album */
    char *path;                       /* a song to take the picture from */
    SDL_Texture *t;
    unsigned char *rgba;
    int size, w, h, state, ahead;
    Uint32 seen;                      /* when a row last asked for it */
} slot[THUMBS];
static SDL_mutex *tlock;
static SDL_cond *twake;
static SDL_Thread *tworker;
static int tquit;
static struct { Uint64 key; char *path; } *todo;                 /* copies still to be made */
static int ntodo, attodo;

/* songs in the same folder from the same album share a cover */
static Uint64 album_key(const char *path, const char *album) {
    const char *slash = strrchr(path, '/');
    Uint64 h = 14695981039346656037ULL;
    for (const char *p = path; slash && p < slash; p++) h = (h ^ (unsigned char)*p) * 1099511628211ULL;
    h = (h ^ '\n') * 1099511628211ULL;
    for (const char *p = album; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ULL;
    return h;
}

static void kept_name(Uint64 key, char *out, size_t n) {
    snprintf(out, n, "thumbs/%016llx", (unsigned long long)key);
}

/* The copy on the card: width, height, then two bytes a pixel. An empty file means the album has
   no picture. Returns 0 if there is no copy yet; else *img is NULL or w * h RGBA. */
static int kept_read(Uint64 key, unsigned char **img, int *w, int *h) {
    char name[64];
    kept_name(key, name, sizeof name);
    FILE *f = fopen(name, "rb");
    if (!f) return 0;
    Uint16 head[2], *raw = NULL;
    int ok = 1;
    *img = NULL;
    if (fread(head, sizeof head, 1, f) == 1) {
        size_t n = (size_t)head[0] * head[1];
        ok = 0;
        if (n && head[0] <= KEPT && head[1] <= KEPT && (raw = malloc(n * 2)) && fread(raw, 2, n, f) == n &&
            (*img = malloc(n * 4))) {
            for (size_t i = 0; i < n; i++) {
                unsigned p = raw[i], r = p >> 11, g = p >> 5 & 63, b = p & 31;
                unsigned char *o = *img + i * 4;
                o[0] = (unsigned char)(r << 3 | r >> 2);
                o[1] = (unsigned char)(g << 2 | g >> 4);
                o[2] = (unsigned char)(b << 3 | b >> 2);
                o[3] = 255;
            }
            *w = head[0];
            *h = head[1];
            ok = 1;
        }
        free(raw);
    }
    fclose(f);
    return ok;
}

static void kept_write(Uint64 key, const unsigned char *img, int w, int h) {
    char name[64], part[72];
    kept_name(key, name, sizeof name);
    snprintf(part, sizeof part, "%s.part", name);
    FILE *f = fopen(part, "wb");
    if (!f) return;
    int ok = 1;
    if (img) {
        Uint16 head[2] = {(Uint16)w, (Uint16)h}, row[KEPT];
        ok = fwrite(head, sizeof head, 1, f) == 1;
        for (int y = 0; ok && y < h; y++) {
            for (int x = 0; x < w; x++) {
                const unsigned char *p = img + ((size_t)y * (size_t)w + (size_t)x) * 4;
                row[x] = (Uint16)((p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3);
            }
            ok = fwrite(row, 2, (size_t)w, f) == (size_t)w;
        }
    }
    if (fclose(f) || !ok || rename(part, name)) remove(part);
}

/* shrink so the longest side is `size`; the whole cover, never cropped */
static unsigned char *fitted(const unsigned char *img, int w, int h, int size, int *tw, int *th) {
    int big = w > h ? w : h;
    *tw = w * size / big;
    *th = h * size / big;
    if (*tw < 1) *tw = 1;
    if (*th < 1) *th = 1;
    return shrink(img, w, h, *tw, *th);
}

/* the album's cover at KEPT, from the card's copy if there is one */
static unsigned char *cover_copy(Uint64 key, const char *path, int *w, int *h) {
    unsigned char *img = NULL;
    if (kept_read(key, &img, w, h)) return img;
    int iw = 0, ih = 0;
    unsigned char *full = song_picture(path, &iw, &ih);
    if (full) {
        img = fitted(full, iw, ih, KEPT, w, h);
        stbi_image_free(full);
    }
    kept_write(key, img, *w, *h);
    return img;
}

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
            else if (next < 0 || slot[i].ahead < slot[next].ahead ||  /* what is on screen first */
                     (slot[i].ahead == slot[next].ahead && slot[i].seen > slot[next].seen)) next = i;
        }
        if (next >= 0) {
            slot[next].state = LOADING;
            const char *path = slot[next].path;                       /* not freed while LOADING */
            Uint64 key = slot[next].key;
            int size = slot[next].size;
            SDL_UnlockMutex(tlock);
            int w = 0, h = 0, tw = 0, th = 0;
            unsigned char *img = cover_copy(key, path, &w, &h), *small = img;
            if (img && size < KEPT) {
                small = fitted(img, w, h, size, &tw, &th);
                free(img);
            } else tw = w, th = h;
            SDL_LockMutex(tlock);
            slot[next].rgba = small;
            slot[next].w = tw;
            slot[next].h = th;
            slot[next].state = LOADED;
        } else if (attodo < ntodo) {                                  /* idle: get the rest ready */
            Uint64 key = todo[attodo].key;
            char *path = todo[attodo].path;
            todo[attodo++].path = NULL;
            SDL_UnlockMutex(tlock);
            char name[64];
            kept_name(key, name, sizeof name);
            int made = 0, w = 0, h = 0;
            if (access(name, F_OK)) {
                free(cover_copy(key, path, &w, &h));
                made = 1;
            }
            free(path);
            if (made) SDL_Delay(20);                                  /* leave the card room to play */
            SDL_LockMutex(tlock);
        } else SDL_CondWait(twake, tlock);
    }
    SDL_UnlockMutex(tlock);
    return 0;
}

void thumb_start(void) {
    mkdir("thumbs", 0755);
    tlock = SDL_CreateMutex();
    twake = SDL_CreateCond();
    tworker = SDL_CreateThread(thumb_thread, "thumbs", NULL);
}

SDL_Texture *thumb(SDL_Renderer *ren, const char *path, const char *album, int size, int ahead, int *w, int *h) {
    SDL_Texture *t = NULL;
    Uint64 key = album_key(path, album);
    Uint32 now = SDL_GetTicks();
    SDL_LockMutex(tlock);
    int at = -1, spare = -1;
    for (int i = 0; i < THUMBS && at < 0; i++) {
        if (slot[i].state != FREE && slot[i].size == size && slot[i].key == key) at = i;
        else if (slot[i].state != LOADING && (spare < 0 || slot[i].state == FREE ||
                 (slot[spare].state != FREE && slot[i].seen < slot[spare].seen))) spare = i;
    }
    if (at < 0 && spare >= 0) {
        free(slot[spare].path);
        free(slot[spare].rgba);
        if (slot[spare].t) SDL_DestroyTexture(slot[spare].t);
        slot[spare].path = strdup(path);
        slot[spare].key = key;
        slot[spare].size = size;
        slot[spare].ahead = ahead;
        slot[spare].rgba = NULL;
        slot[spare].t = NULL;
        slot[spare].state = WANTED;
        slot[spare].seen = now;
        SDL_CondSignal(twake);
    } else if (at >= 0) {
        if (slot[at].seen != now || !ahead) slot[at].ahead = ahead;    /* on screen wins */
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

void thumb_prepare(const char *const *paths, const char *const *albums, int n) {
    SDL_LockMutex(tlock);
    for (int i = attodo; i < ntodo; i++) free(todo[i].path);
    free(todo);
    todo = calloc((size_t)n + 1, sizeof *todo);
    ntodo = attodo = 0;
    for (int i = 0; todo && i < n; i++) {
        todo[ntodo].key = album_key(paths[i], albums[i]);
        todo[ntodo++].path = strdup(paths[i]);
    }
    SDL_CondSignal(twake);
    SDL_UnlockMutex(tlock);
}

void thumb_forget(void) {
    DIR *d = opendir("thumbs");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char name[300];
        if (e->d_name[0] == '.') continue;
        snprintf(name, sizeof name, "thumbs/%s", e->d_name);
        remove(name);
    }
    if (d) closedir(d);
    SDL_LockMutex(tlock);
    for (int i = 0; i < THUMBS; i++)
        if (slot[i].state == READY || slot[i].state == WANTED) {
            if (slot[i].t) SDL_DestroyTexture(slot[i].t);
            slot[i].t = NULL;
            slot[i].state = FREE;
        }
    SDL_UnlockMutex(tlock);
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
    for (int i = attodo; i < ntodo; i++) free(todo[i].path);
    free(todo);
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

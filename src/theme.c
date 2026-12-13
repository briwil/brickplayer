#include "theme.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

const char *const THEME_KEY[THEME_COLORS] = {"background", "panel", "highlight", "accent",
                                             "text", "small_text", "record_background"};
const char *const THEME_LABEL[THEME_COLORS] = {"Background", "Panels", "Highlight", "Accent",
                                               "Text", "Small text", "Record background"};

static Theme list[MAX_THEMES] = {
    {"Classic",  1, {0x131211, 0x1F1D1B, 0x3A3026, 0xF0A948, 0xF4F1EC, 0x9A948C, 0x2D2D2D}},
    {"Midnight", 1, {0x0E1420, 0x182032, 0x25355A, 0x5AA9FF, 0xEEF3FA, 0x8C9AB3, 0x1C2436}},
    {"Black",    1, {0x000000, 0x121212, 0x2A2A2A, 0xD8D8D8, 0xEEEEEE, 0x808080, 0x000000}},
    {"Forest",   1, {0x0F1712, 0x18241C, 0x2A4232, 0x8FD16A, 0xEEF4EC, 0x8FA595, 0x1C2A20}},
    {"Grape",    1, {0x17101F, 0x231930, 0x3D2A55, 0xC08CFF, 0xF3EEF9, 0xA093B3, 0x281D36}},
    {"Light",    1, {0xF4F1EC, 0xE6E1D9, 0xDDD3C4, 0xB5651D, 0x1B1917, 0x6E675E, 0xD8D2C8}},
};
#define BUILT_IN 6
static int count = BUILT_IN, active;
static SDL_mutex *lock;

/* a name that is safe as a file name and inside the web page */
static int good_name(const char *s) {
    size_t n = strlen(s);
    if (!n || n >= THEME_NAME || *s == '.' || *s == ' ' || s[n - 1] == ' ') return 0;
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && !strchr(" -_&'.,!()", *s)) return 0;
    return 1;
}

static int find(const char *name) {
    for (int i = 0; i < count; i++)
        if (!strcasecmp(list[i].name, name)) return i;
    return -1;
}

/* "key = #RRGGBB" lines; anything missing stays as Classic has it */
static void read_file(const char *path, Uint32 *c) {
    memcpy(c, list[0].c, sizeof list[0].c);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[160], k[32];
    unsigned v;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " %31[a-z_] = #%6x", k, &v) != 2) continue;
        for (int i = 0; i < THEME_COLORS; i++)
            if (!strcmp(k, THEME_KEY[i])) c[i] = v;
    }
    fclose(f);
}

static int by_name(const void *a, const void *b) {
    return strcasecmp(((const Theme *)a)->name, ((const Theme *)b)->name);
}

void theme_init(void) {
    lock = SDL_CreateMutex();
    mkdir("themes", 0755);
    DIR *d = opendir("themes");
    struct dirent *e;
    while (d && count < MAX_THEMES && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n < 5 || n - 4 >= THEME_NAME || strcasecmp(e->d_name + n - 4, ".txt")) continue;
        Theme t = {0};
        memcpy(t.name, e->d_name, n - 4);
        if (!good_name(t.name) || find(t.name) >= 0) continue;
        char path[300];
        snprintf(path, sizeof path, "themes/%s", e->d_name);
        read_file(path, t.c);
        list[count++] = t;
    }
    if (d) closedir(d);
    qsort(list + BUILT_IN, (size_t)(count - BUILT_IN), sizeof *list, by_name);
    FILE *f = fopen("theme.cfg", "r");
    if (f) {
        char name[64] = "";
        if (fgets(name, sizeof name, f)) name[strcspn(name, "\r\n")] = 0;
        int i = find(name);
        if (i >= 0) active = i;
        fclose(f);
    }
}

int theme_count(void) {
    SDL_LockMutex(lock);
    int n = count;
    SDL_UnlockMutex(lock);
    return n;
}

Theme theme_get(int i) {
    SDL_LockMutex(lock);
    Theme t = list[i >= 0 && i < count ? i : 0];
    SDL_UnlockMutex(lock);
    return t;
}

int theme_active(void) {
    SDL_LockMutex(lock);
    int i = active;
    SDL_UnlockMutex(lock);
    return i;
}

int theme_find(const char *name) {
    SDL_LockMutex(lock);
    int i = find(name);
    SDL_UnlockMutex(lock);
    return i;
}

void theme_use(int i) {
    SDL_LockMutex(lock);
    if (i >= 0 && i < count) {
        active = i;
        FILE *f = fopen("theme.cfg", "w");
        if (f) { fprintf(f, "%s\n", list[i].name); fclose(f); }
    }
    SDL_UnlockMutex(lock);
}

int theme_save(const char *name, const Uint32 *colours) {
    if (!good_name(name)) return -1;
    SDL_LockMutex(lock);
    int i = find(name), ok = 0;
    if ((i < 0 && count < MAX_THEMES) || (i >= 0 && !list[i].builtin)) {
        Theme t = {0};
        snprintf(t.name, sizeof t.name, "%s", i >= 0 ? list[i].name : name);
        for (int k = 0; k < THEME_COLORS; k++) t.c[k] = colours[k] & 0xFFFFFF;
        char path[64];
        snprintf(path, sizeof path, "themes/%s.txt", t.name);
        FILE *f = fopen("themes/.saving", "w");
        if (f) {
            for (int k = 0; k < THEME_COLORS; k++) fprintf(f, "%s = #%06X\n", THEME_KEY[k], (unsigned)t.c[k]);
            ok = !fclose(f) && !rename("themes/.saving", path);
        }
        if (ok) {
            if (i < 0) i = count++;
            list[i] = t;
        }
    }
    SDL_UnlockMutex(lock);
    return ok ? i : -1;
}

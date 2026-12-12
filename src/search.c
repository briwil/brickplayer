#include "search.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>

/* lower case, and accented Western letters become plain ones: "Björk" matches "bjork" */
static void fold(const char *s, char *out, size_t n) {
    static const char *latin = "aaaaaaaceeeeiiiidnooooo ouuuuyts";
    size_t k = 0;
    while (*s && k + 1 < n) {
        unsigned char c = (unsigned char)*s++;
        if (c == 0xC3 && *s) {
            unsigned char d = (unsigned char)*s++;
            out[k++] = d == 0xBF ? 'y' : latin[(d - 0x80) & 31];
        } else out[k++] = (char)tolower(c);
    }
    out[k] = 0;
}

static int matches(const char *name, const char *q) {
    char f[512];
    fold(name, f, sizeof f);
    return strstr(f, q) != NULL;
}

int search(const Library *lib, const char *query, Found *out) {
    char q[64];
    fold(query, q, sizeof q);
    if (!*q) return 0;
    int n = 0, limit = 50;
    for (int i = 0; i < lib->nartists && n < limit; i++)
        if (matches(lib->artists[i].name, q)) out[n++] = (Found){FOUND_ARTIST, i, lib->artists[i].count};
    limit = n + 80;
    for (int i = 0, j; i < lib->ntracks && n < limit; i = j) {
        const Track *t = &lib->tracks[i];
        for (j = i + 1; j < lib->ntracks && !strcasecmp(t->album, lib->tracks[j].album) &&
                        !strcasecmp(t->artist, lib->tracks[j].artist); j++) {}
        if (matches(t->album, q)) out[n++] = (Found){FOUND_ALBUM, i, j - i};
    }
    for (int i = 0; i < lib->ntracks && n < MAX_FOUND; i++)
        if (matches(lib->tracks[i].title, q)) out[n++] = (Found){FOUND_SONG, i, 1};
    return n;
}

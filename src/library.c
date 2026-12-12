#include "library.h"
#include "decode.h"
#include <FLAC/metadata.h>
#include <dirent.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

SDL_atomic_t lib_progress;

typedef struct { char **v; int n, cap; } Strings;

static void *grow(void *p, int n, int *cap, size_t size) {
    if (n < *cap) return p;
    *cap = *cap ? *cap * 2 : 256;
    p = realloc(p, (size_t)*cap * size);
    if (!p) { puts("out of memory"); exit(1); }
    return p;
}
static void push(Strings *s, const char *str) {
    s->v = grow(s->v, s->n, &s->cap, sizeof *s->v);
    s->v[s->n++] = strdup(str);
}

/* tabs and newlines would break the cache file */
static char *clean(const char *s) {
    char *d = strdup(s);
    for (char *p = d; *p; p++) if ((unsigned char)*p < 32) *p = ' ';
    return d;
}

static void find_files(const char *dir, int depth, Strings *songs, Strings *lists) {
    if (depth > 8) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;                        /* also skips Mac "._" files */
        char path[1024];
        if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path) continue;
        if (strpbrk(path, "\t\r\n")) continue;
        struct stat st;
        if (stat(path, &st)) continue;
        if (S_ISDIR(st.st_mode)) { find_files(path, depth + 1, songs, lists); continue; }
        const char *ext = strrchr(e->d_name, '.');
        if (!ext) continue;
        if (!strcasecmp(ext, ".flac") || !strcasecmp(ext, ".mp3") || !strcasecmp(ext, ".m4a")) { push(songs, path); SDL_AtomicAdd(&lib_progress, 1); }
        else if (!strcasecmp(ext, ".m3u") || !strcasecmp(ext, ".m3u8")) push(lists, path);
    }
    closedir(d);
}

/* On the Brick's card "music" and "Music" are the same folder, so only visit it once. */
static void find_all(Strings *songs, Strings *lists) {
    const char *patterns[] = {"/userdata/music", "/userdata/Music", "/userdata/roms/music",
                              "/media/*/music", "/media/*/Music"};
    const char *override = getenv("BRICKPLAYER_MUSIC");
    if (override) { find_files(override, 0, songs, lists); return; }
    struct stat seen[32];
    char *seen_path[32];
    int nseen = 0;
    for (size_t i = 0; i < sizeof patterns / sizeof patterns[0]; i++) {
        glob_t g;
        if (glob(patterns[i], 0, NULL, &g)) continue;
        for (size_t j = 0; j < g.gl_pathc; j++) {
            struct stat st;
            if (stat(g.gl_pathv[j], &st)) continue;
            int dup = 0;
            for (int k = 0; k < nseen; k++)
                dup |= (st.st_dev == seen[k].st_dev && st.st_ino == seen[k].st_ino) ||
                       (!strcasecmp(g.gl_pathv[j], seen_path[k]) && st.st_mtime == seen[k].st_mtime &&
                        st.st_size == seen[k].st_size);
            if (dup || nseen == 32) continue;
            seen[nseen] = st;
            seen_path[nseen++] = strdup(g.gl_pathv[j]);
            printf("music folder: %s\n", g.gl_pathv[j]);
            find_files(g.gl_pathv[j], 0, songs, lists);
        }
        globfree(&g);
    }
    for (int k = 0; k < nseen; k++) free(seen_path[k]);
}

/* name of the folder "up" levels above the file */
static char *folder_name(const char *path, int up) {
    const char *end = strrchr(path, '/');
    for (int i = 1; end && i < up; i++) {
        do end--; while (end > path && *end != '/');
        if (end <= path) end = NULL;
    }
    if (!end) return strdup("Unknown");
    const char *start = end;
    while (start > path && start[-1] != '/') start--;
    return strndup(start, (size_t)(end - start));
}

static char *tag(const Decoder *d, const char *name) {
    const char *v = dec_tag(d, name);
    return v ? clean(v) : NULL;
}

/* FLAC tags are read with libFLAC, which skips over embedded pictures and so is quick */
static char *read_flac(Track *t) {
    FLAC__StreamMetadata info, *tags = NULL;
    if (FLAC__metadata_get_streaminfo(t->path, &info)) {
        t->rate = (int)info.data.stream_info.sample_rate;
        if (t->rate) t->seconds = (int)(info.data.stream_info.total_samples / (unsigned)t->rate);
    }
    char *album_artist = NULL;
    if (FLAC__metadata_get_tags(t->path, &tags)) {
        for (unsigned i = 0; i < tags->data.vorbis_comment.num_comments; i++) {
            const char *c = (const char *)tags->data.vorbis_comment.comments[i].entry;
            const char *v = c ? strchr(c, '=') : NULL;
            if (!v || !v[1]) continue;
            int k = (int)(v++ - c);
#define IS(name) (k == (int)strlen(name) && !strncasecmp(c, name, (size_t)k))
            if (IS("TITLE") && !t->title) t->title = clean(v);
            else if (IS("ARTIST") && !t->artist) t->artist = clean(v);
            else if ((IS("ALBUMARTIST") || IS("ALBUM ARTIST")) && !album_artist) album_artist = clean(v);
            else if (IS("ALBUM") && !t->album) t->album = clean(v);
            else if (IS("TRACKNUMBER")) t->track = atoi(v);
            else if (IS("DISCNUMBER")) t->disc = atoi(v);
            else if (IS("DATE") || IS("YEAR")) t->year = atoi(v);
#undef IS
        }
        FLAC__metadata_object_delete(tags);
    }
    return album_artist;
}

static char *read_other(Track *t) {
    Decoder *d = dec_open(t->path);
    if (!d) return NULL;
    t->rate = dec_rate(d);
    t->seconds = dec_seconds(d);
    t->title = tag(d, "title");
    t->artist = tag(d, "artist");
    t->album = tag(d, "album");
    const char *v;
    if ((v = dec_tag(d, "track"))) t->track = atoi(v);
    if ((v = dec_tag(d, "disc"))) t->disc = atoi(v);
    if ((v = dec_tag(d, "date"))) t->year = atoi(v);
    char *album_artist = tag(d, "album_artist");
    dec_close(d);
    return album_artist;
}

static void read_tags(Track *t) {
    const char *ext = strrchr(t->path, '.');
    char *album_artist = ext && !strcasecmp(ext, ".flac") ? read_flac(t) : read_other(t);
    if (album_artist) { free(t->artist); t->artist = album_artist; }
    if (!t->artist) t->artist = folder_name(t->path, 2);
    if (!t->album) t->album = folder_name(t->path, 1);
    if (!t->title) {
        const char *n = strrchr(t->path, '/');
        t->title = clean(n ? n + 1 : t->path);
        char *dot = strrchr(t->title, '.');
        if (dot) *dot = 0;
    }
}

/* ---------- cache: one line per song, so only new files get read next time ---------- */
static int by_path(const void *a, const void *b) { return strcmp(((const Track *)a)->path, ((const Track *)b)->path); }

static int load_cache(const char *file, Track **out) {
    FILE *f = fopen(file, "r");
    if (!f) return 0;
    Track *v = NULL;
    int n = 0, cap = 0;
    char *line = NULL;
    size_t len = 0;
    while (getline(&line, &len, f) > 0) {
        char *field[11], *p = line;
        int k = 0;
        line[strcspn(line, "\n")] = 0;
        while (k < 11 && (field[k] = strsep(&p, "\t"))) k++;
        if (k != 11) continue;
        v = grow(v, n, &cap, sizeof *v);
        v[n++] = (Track){strdup(field[0]), strdup(field[1]), strdup(field[2]), strdup(field[3]),
                         atoi(field[4]), atoi(field[5]), atoi(field[6]), atoi(field[7]), atoi(field[8]),
                         atoll(field[9]), atoll(field[10])};
    }
    free(line);
    fclose(f);
    qsort(v, (size_t)n, sizeof *v, by_path);
    *out = v;
    return n;
}

static void save_cache(const char *file, const Library *lib) {
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < lib->ntracks; i++) {
        const Track *t = &lib->tracks[i];
        fprintf(f, "%s\t%s\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%lld\t%lld\n", t->path, t->artist, t->album, t->title,
                t->track, t->disc, t->year, t->rate, t->seconds, t->size, t->mtime);
    }
    if (fclose(f) == 0) rename(tmp, file);
}

/* ---------- sorting ---------- */
static const char *sort_name(const char *s) { return !strncasecmp(s, "the ", 4) ? s + 4 : s; }

static int by_library_order(const void *pa, const void *pb) {
    const Track *a = pa, *b = pb;
    int c = strcasecmp(sort_name(a->artist), sort_name(b->artist));
    if (!c) c = strcasecmp(a->artist, b->artist);
    /* albums are ordered by name here; library_albums() then orders them by year */
    if (!c) c = strcasecmp(a->album, b->album);
    if (!c) c = a->disc - b->disc;
    if (!c) c = a->track - b->track;
    return c ? c : strcasecmp(a->path, b->path);
}

/* ---------- playlists ---------- */
typedef struct { const char *name; int id; } Name;
static int by_name(const void *a, const void *b) { return strcasecmp(((const Name *)a)->name, ((const Name *)b)->name); }

static const char *base_name(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }

/* how many trailing parts of two paths agree: file, then album folder, then artist folder... */
static int tail_match(const char *a, const char *b) {
    int score = 0;
    size_t i = strlen(a), j = strlen(b);
    while (i && j) {
        size_t x = i, y = j;
        while (x && a[x - 1] != '/') x--;
        while (y && b[y - 1] != '/') y--;
        if (i - x != j - y || strncasecmp(a + x, b + y, i - x)) break;
        score++;
        i = x ? x - 1 : 0;
        j = y ? y - 1 : 0;
    }
    return score;
}

static void load_playlists(Library *lib, const Strings *files) {
    Name *names = malloc(sizeof *names * (size_t)(lib->ntracks + 1));
    for (int i = 0; i < lib->ntracks; i++) names[i] = (Name){base_name(lib->tracks[i].path), i};
    qsort(names, (size_t)lib->ntracks, sizeof *names, by_name);
    lib->lists = calloc((size_t)files->n + 1, sizeof *lib->lists);
    for (int f = 0; f < files->n; f++) {
        FILE *in = fopen(files->v[f], "r");
        if (!in) continue;
        Playlist *pl = &lib->lists[lib->nlists++];
        pl->name = strdup(base_name(files->v[f]));
        char *dot = strrchr(pl->name, '.');
        if (dot) *dot = 0;
        int cap = 0;
        char *line = NULL;
        size_t len = 0;
        while (getline(&line, &len, in) > 0) {
            char *s = line;
            if (!strncmp(s, "\xEF\xBB\xBF", 3)) s += 3;
            s[strcspn(s, "\r\n")] = 0;
            if (!*s || *s == '#') continue;
            for (char *p = s; *p; p++) if (*p == '\\') *p = '/';
            pl->total++;
            Name key = {base_name(s), 0};
            Name *hit = bsearch(&key, names, (size_t)lib->ntracks, sizeof *names, by_name);
            if (!hit) continue;
            while (hit > names && !by_name(hit - 1, &key)) hit--;
            int best = -1, best_score = 0;
            for (; hit < names + lib->ntracks && !by_name(hit, &key); hit++) {
                int score = tail_match(s, lib->tracks[hit->id].path);
                if (score > best_score) { best = hit->id; best_score = score; }
            }
            if (best < 0) continue;
            pl->ids = grow(pl->ids, pl->count, &cap, sizeof *pl->ids);
            pl->ids[pl->count++] = best;
        }
        free(line);
        fclose(in);
        printf("playlist %s: found %d of %d songs\n", pl->name, pl->count, pl->total);
    }
    free(names);
}

void library_load(Library *lib, const char *cache_file) {
    Uint32 start = SDL_GetTicks();
    Strings songs = {0}, lists = {0};
    find_all(&songs, &lists);
    Track *old = NULL;
    int nold = load_cache(cache_file, &old), fresh = 0;
    lib->tracks = calloc((size_t)songs.n + 1, sizeof *lib->tracks);
    SDL_AtomicSet(&lib_progress, 0);
    for (int i = 0; i < songs.n; i++) {
        struct stat st;
        if (stat(songs.v[i], &st)) continue;
        Track *t = &lib->tracks[lib->ntracks++];
        Track key = {.path = songs.v[i]};
        Track *c = nold ? bsearch(&key, old, (size_t)nold, sizeof *old, by_path) : NULL;
        if (c && c->size == (long long)st.st_size && c->mtime == (long long)st.st_mtime) {
            *t = *c;
            t->path = songs.v[i];
            t->artist = strdup(c->artist);
            t->album = strdup(c->album);
            t->title = strdup(c->title);
        } else {
            t->path = songs.v[i];
            t->size = st.st_size;
            t->mtime = st.st_mtime;
            read_tags(t);
            fresh++;
        }
        SDL_AtomicAdd(&lib_progress, 1);
    }
    qsort(lib->tracks, (size_t)lib->ntracks, sizeof *lib->tracks, by_library_order);
    int cap = 0;
    for (int i = 0; i < lib->ntracks; i++) {
        if (!lib->nartists || strcasecmp(lib->artists[lib->nartists - 1].name, lib->tracks[i].artist)) {
            lib->artists = grow(lib->artists, lib->nartists, &cap, sizeof *lib->artists);
            lib->artists[lib->nartists++] = (Group){lib->tracks[i].artist, i, 0};
        }
        lib->artists[lib->nartists - 1].count++;
    }
    save_cache(cache_file, lib);
    load_playlists(lib, &lists);
    printf("library: %d songs (%d newly read), %d artists, %d playlists, %.1f s\n", lib->ntracks, fresh,
           lib->nartists, lib->nlists, (SDL_GetTicks() - start) / 1000.0);
}

static const Track *sort_tracks;
static int by_year(const void *a, const void *b) {
    const Group *x = a, *y = b;
    int c = sort_tracks[x->first].year - sort_tracks[y->first].year;
    return c ? c : strcasecmp(x->name, y->name);
}

int library_albums(const Library *lib, int artist, Group *out, int max) {
    const Group *a = &lib->artists[artist];
    int n = 0;
    for (int i = a->first; i < a->first + a->count; i++) {
        if (!n || strcasecmp(out[n - 1].name, lib->tracks[i].album)) {
            if (n == max) break;
            out[n++] = (Group){lib->tracks[i].album, i, 0};
        }
        out[n - 1].count++;
    }
    sort_tracks = lib->tracks;
    qsort(out, (size_t)n, sizeof *out, by_year);
    return n;
}

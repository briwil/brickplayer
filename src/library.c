#include "library.h"
#include "decode.h"
#include <FLAC/metadata.h>
#include <ctype.h>
#include <dirent.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>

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

/* ---------- putting new songs in their artist and album folders ---------- */
static char *read_flac(Track *t);
static char *read_other(Track *t);

/* the artist (the album's, if it names one) and album in a file's tags; "" for a missing one */
static void song_tags(const char *file, const char *name, char *artist, char *album, size_t cap) {
    Track t = {.path = (char *)file};
    const char *ext = strrchr(name, '.');
    char *whole = ext && !strcasecmp(ext, ".flac") ? read_flac(&t) : read_other(&t);
    snprintf(artist, cap, "%s", whole ? whole : t.artist ? t.artist : "");
    snprintf(album, cap, "%s", t.album ? t.album : "");
    free(whole);
    free(t.title);
    free(t.artist);
    free(t.album);
    free(t.genre);
}

/* make a tag safe to use as a folder name */
static void folder_safe(char *s) {
    for (char *p = s; *p; p++)
        if (strchr("/\\:*?\"<>|", *p)) *p = '_';
    size_t n = strlen(s);
    if (n > 100) {
        n = 100;
        while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;    /* not through the middle of a letter */
    }
    while (n && (s[n - 1] == ' ' || s[n - 1] == '.')) n--;
    s[n] = 0;
    n = strspn(s, " .");
    memmove(s, s + n, strlen(s + n) + 1);
}

/* the same name apart from capitals, spaces and punctuation: "AC/DC", "AC-DC" */
static int same_name(const char *a, const char *b) {
    if (!strcasecmp(a, b)) return 1;
    int letters = 0;
    for (;;) {
        while (*a && (unsigned char)*a < 128 && !isalnum((unsigned char)*a)) a++;
        while (*b && (unsigned char)*b < 128 && !isalnum((unsigned char)*b)) b++;
        if (!*a || !*b) return letters && !*a && !*b;
        if (tolower((unsigned char)*a++) != tolower((unsigned char)*b++)) return 0;
        letters++;
    }
}

static int is_dir(const char *path) {
    struct stat st;
    return !stat(path, &st) && S_ISDIR(st.st_mode);
}

/* a folder called `want`, directly in dir or `deeper` levels down */
static int find_folder(const char *dir, const char *want, int deeper, char *out, size_t cap) {
    for (int level = 0; level <= deeper; level++) {
        DIR *d = opendir(dir);
        if (!d) return 0;
        struct dirent *e;
        int found = 0;
        while (!found && (e = readdir(d))) {
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "Uploads")) continue;
            char path[1024];
            if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path || !is_dir(path)) continue;
            if (!level) found = same_name(e->d_name, want);
            else found = find_folder(path, want, level - 1, out, cap);
            if (found && !level) snprintf(out, cap, "%s", path);
        }
        closedir(d);
        if (found) return 1;
    }
    return 0;
}

/* an album folder may be named "1994 - Title": ask a song inside what album it is */
static int holds_album(const char *dir, const char *album) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    int match = 0;
    while ((e = readdir(d))) {
        const char *ext = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !ext ||
            (strcasecmp(ext, ".flac") && strcasecmp(ext, ".mp3") && strcasecmp(ext, ".m4a"))) continue;
        char path[1600], artist[256], found[256];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        song_tags(path, e->d_name, artist, found, sizeof found);
        match = same_name(found, album);
        break;
    }
    closedir(d);
    return match;
}

int library_file(const char *root, const char *file, const char *name) {
    char artist[256], album[256], who[256], what[256];
    song_tags(file, name, artist, album, sizeof artist);
    snprintf(who, sizeof who, "%s", artist);
    snprintf(what, sizeof what, "%s", album);
    folder_safe(who);
    folder_safe(what);
    if (!*who) return 0;

    char dir[1024], in[1280], dest[1600];
    if (!find_folder(root, who, 1, dir, sizeof dir)) {
        snprintf(dir, sizeof dir, "%s/%s", root, who);
        mkdir(dir, 0755);
    }
    if (*what) {
        if (!find_folder(dir, what, 0, in, sizeof in)) {
            in[0] = 0;
            DIR *d = opendir(dir);
            struct dirent *e;
            while (d && !*in && (e = readdir(d))) {
                if (e->d_name[0] == '.') continue;
                char sub[1280];
                snprintf(sub, sizeof sub, "%s/%s", dir, e->d_name);
                if (is_dir(sub) && holds_album(sub, album)) snprintf(in, sizeof in, "%s", sub);
            }
            if (d) closedir(d);
            if (!*in) {
                snprintf(in, sizeof in, "%s/%s", dir, what);
                mkdir(in, 0755);
            }
        }
    } else snprintf(in, sizeof in, "%s", dir);
    snprintf(dest, sizeof dest, "%s/%s", in, name);
    if (!access(dest, F_OK)) return -1;
    return rename(file, dest) ? -2 : 1;
}

/* anything still waiting in Uploads goes to its folder before the music is looked through */
static void file_uploads(const char *root) {
    char from[1100];
    snprintf(from, sizeof from, "%s/Uploads", root);
    DIR *d = opendir(from);
    if (!d) return;
    Strings names = {0};                                          /* listed first: moving while listing skips some */
    struct dirent *e;
    while ((e = readdir(d))) {
        const char *ext = strrchr(e->d_name, '.');
        if (e->d_name[0] != '.' && ext &&
            (!strcasecmp(ext, ".flac") || !strcasecmp(ext, ".mp3") || !strcasecmp(ext, ".m4a"))) push(&names, e->d_name);
    }
    closedir(d);
    for (int i = 0; i < names.n; i++) {
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", from, names.v[i]);
        library_file(root, path, names.v[i]);
        free(names.v[i]);
    }
    free(names.v);
    rmdir(from);                                                  /* only goes if it is empty */
}

/* On the Brick's card "music" and "Music" are the same folder, so only visit it once. */
static void find_all(Library *lib, Strings *songs, Strings *lists) {
    const char *patterns[] = {"/userdata/music", "/userdata/Music", "/userdata/roms/music",
                              "/media/*/music", "/media/*/Music"};
    const char *override = getenv("BRICKPLAYER_MUSIC");
    if (override) { lib->roots[lib->nroots++] = strdup(override); file_uploads(override); find_files(override, 0, songs, lists); return; }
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
            if (lib->nroots < 8) lib->roots[lib->nroots++] = strdup(g.gl_pathv[j]);
            file_uploads(g.gl_pathv[j]);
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
            else if (IS("GENRE") && !t->genre) t->genre = clean(v);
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
    t->genre = tag(d, "genre");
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
    if (!t->genre) t->genre = strdup("");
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
        char *field[12], *p = line;
        int k = 0;
        line[strcspn(line, "\n")] = 0;
        while (k < 12 && (field[k] = strsep(&p, "\t"))) k++;
        if (k != 12) continue;                                   /* older versions: read the song again */
        v = grow(v, n, &cap, sizeof *v);
        v[n++] = (Track){strdup(field[0]), strdup(field[1]), strdup(field[2]), strdup(field[3]),
                         atoi(field[4]), atoi(field[5]), atoi(field[6]), atoi(field[7]), atoi(field[8]),
                         atoll(field[9]), atoll(field[10]), strdup(field[11])};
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
        fprintf(f, "%s\t%s\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%lld\t%lld\t%s\n", t->path, t->artist, t->album, t->title,
                t->track, t->disc, t->year, t->rate, t->seconds, t->size, t->mtime, t->genre);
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

/* one line of a playlist, tidied; NULL for comments and blank lines */
static char *list_line(char *s) {
    if (!strncmp(s, "\xEF\xBB\xBF", 3)) s += 3;
    s[strcspn(s, "\r\n")] = 0;
    if (!*s || *s == '#') return NULL;
    for (char *p = s; *p; p++) if (*p == '\\') *p = '/';
    return s;
}

static void list_push(Playlist *pl, int id, const char *line) {
    if (pl->count == pl->cap) {
        pl->cap = pl->cap ? pl->cap * 2 : 64;
        pl->ids = realloc(pl->ids, sizeof *pl->ids * (size_t)pl->cap);
        pl->lines = realloc(pl->lines, sizeof *pl->lines * (size_t)pl->cap);
        if (!pl->ids || !pl->lines) { puts("out of memory"); exit(1); }
    }
    pl->ids[pl->count] = id;
    pl->lines[pl->count++] = strdup(line);
}

/* the file a playlist line points to, with "." and ".." worked out */
static void resolve(const char *list_file, const char *line, char *out, size_t n) {
    char full[3200];
    const char *slash = strrchr(list_file, '/');
    if (*line == '/' || !slash) snprintf(full, sizeof full, "%s", line);
    else snprintf(full, sizeof full, "%.*s/%s", (int)(slash - list_file), list_file, line);
    size_t k = 0;
    int root = *full == '/';
    char *p = full, *part;
    while ((part = strsep(&p, "/"))) {
        if (!*part || !strcmp(part, ".")) continue;
        if (!strcmp(part, "..")) {
            while (k && out[k - 1] != '/') k--;
            if (k) k--;
            continue;
        }
        k += (size_t)snprintf(out + k, n - k, "%s%s", k || root ? "/" : "", part);
        if (k >= n) { k = n - 1; break; }
    }
    out[k] = 0;
}

static void load_playlists(Library *lib, const Strings *files) {
    Name *names = malloc(sizeof *names * (size_t)(lib->ntracks + 1));
    for (int i = 0; i < lib->ntracks; i++) names[i] = (Name){base_name(lib->tracks[i].path), i};
    qsort(names, (size_t)lib->ntracks, sizeof *names, by_name);
    lib->lists_cap = files->n + 16;
    lib->lists = calloc((size_t)lib->lists_cap, sizeof *lib->lists);
    for (int f = 0; f < files->n; f++) {
        FILE *in = fopen(files->v[f], "r");
        if (!in) continue;
        Playlist *pl = &lib->lists[lib->nlists++];
        pl->file = strdup(files->v[f]);
        pl->name = strdup(base_name(files->v[f]));
        char *dot = strrchr(pl->name, '.');
        if (dot) *dot = 0;
        char *line = NULL;
        size_t len = 0;
        while (getline(&line, &len, in) > 0) {
            char *s = list_line(line);
            if (!s) continue;
            pl->total++;
            Name key = {base_name(s), 0};
            Name *hit = bsearch(&key, names, (size_t)lib->ntracks, sizeof *names, by_name);
            if (!hit) continue;
            while (hit > names && !by_name(hit - 1, &key)) hit--;
            int best = -1, best_score = 0;
            for (; hit < names + lib->ntracks && !by_name(hit, &key); hit++) {
                int score = tail_match(s, lib->tracks[hit->id].path);
                if (!strcasecmp(pl->name, "Low Rated")) {         /* no guessing here: see resolve */
                    char full[2100];
                    resolve(pl->file, s, full, sizeof full);
                    score = !strcasecmp(full, lib->tracks[hit->id].path);
                }
                if (score > best_score) { best = hit->id; best_score = score; }
            }
            if (best < 0) continue;
            list_push(pl, best, s);
        }
        free(line);
        fclose(in);
        printf("playlist %s: found %d of %d songs\n", pl->name, pl->count, pl->total);
    }
    free(names);
}

/* ---------- the other ways of browsing ---------- */
static const Library *sorting;

static int by_title(const void *a, const void *b) {
    const Track *x = &sorting->tracks[*(const int *)a], *y = &sorting->tracks[*(const int *)b];
    int c = strcasecmp(x->title, y->title);
    return c ? c : *(const int *)a - *(const int *)b;
}
static int by_file(const void *a, const void *b) {
    return strcasecmp(sorting->tracks[*(const int *)a].path, sorting->tracks[*(const int *)b].path);
}
static int by_album_name(const void *a, const void *b) {
    const Group *x = a, *y = b;
    int c = strcasecmp(x->name, y->name);
    return c ? c : x->first - y->first;
}
static int by_bucket_name(const void *a, const void *b) {
    return strcasecmp(((const Bucket *)a)->name, ((const Bucket *)b)->name);
}
static int newest_first(const void *a, const void *b) {
    return atoi(((const Bucket *)b)->name) - atoi(((const Bucket *)a)->name);
}

static void bucket_add(Bucket **v, int *n, int *cap, const char *name, int id) {
    int i = 0;
    while (i < *n && strcasecmp((*v)[i].name, name)) i++;
    if (i == *n) {
        *v = grow(*v, *n, cap, sizeof **v);
        (*v)[(*n)++] = (Bucket){strdup(name), NULL, 0};
    }
    Bucket *b = &(*v)[i];
    if (!(b->count & (b->count - 1))) {                           /* room doubles at each power of two */
        b->ids = realloc(b->ids, sizeof *b->ids * (size_t)(b->count ? b->count * 2 : 1));
        if (!b->ids) { puts("out of memory"); exit(1); }
    }
    b->ids[b->count++] = id;
}

static void build_index(Library *lib) {
    int n = lib->ntracks, cap = 0, gcap = 0, ycap = 0;
    lib->by_title = malloc(sizeof(int) * (size_t)(n + 1));
    lib->by_path = malloc(sizeof(int) * (size_t)(n + 1));
    for (int i = 0; i < n; i++) {
        const Track *t = &lib->tracks[i];
        lib->by_title[i] = lib->by_path[i] = i;
        if (!i || strcasecmp(t->album, t[-1].album) || strcasecmp(t->artist, t[-1].artist)) {
            lib->albums = grow(lib->albums, lib->nalbums, &cap, sizeof *lib->albums);
            lib->albums[lib->nalbums++] = (Group){t->album, i, 0};
        }
        lib->albums[lib->nalbums - 1].count++;
        char year[16] = "Unknown year";
        if (t->year > 0) snprintf(year, sizeof year, "%d", t->year);
        bucket_add(&lib->genres, &lib->ngenres, &gcap, *t->genre ? t->genre : "Unknown genre", i);
        bucket_add(&lib->years, &lib->nyears, &ycap, year, i);
    }
    lib->albums_az = malloc(sizeof *lib->albums * (size_t)(lib->nalbums + 1));
    if (lib->nalbums) memcpy(lib->albums_az, lib->albums, sizeof *lib->albums * (size_t)lib->nalbums);
    sorting = lib;
    qsort(lib->albums_az, (size_t)lib->nalbums, sizeof *lib->albums_az, by_album_name);
    qsort(lib->by_title, (size_t)n, sizeof(int), by_title);
    qsort(lib->by_path, (size_t)n, sizeof(int), by_file);
    qsort(lib->genres, (size_t)lib->ngenres, sizeof *lib->genres, by_bucket_name);
    qsort(lib->years, (size_t)lib->nyears, sizeof *lib->years, newest_first);
}

/* ---------- changing playlists ---------- */
int library_find_list(const Library *lib, const char *name) {
    for (int i = 0; i < lib->nlists; i++) if (!strcasecmp(lib->lists[i].name, name)) return i;
    return -1;
}

/* where new playlists go: beside the others if they have a Playlists folder, else make one */
static void list_folder(const Library *lib, char *out, size_t n) {
    for (int i = 0; i < lib->nlists; i++) {
        const char *f = lib->lists[i].file, *slash = strrchr(f, '/');
        if (slash && slash - f >= 10 && !strncasecmp(slash - 10, "/Playlists", 10)) {
            snprintf(out, n, "%.*s", (int)(slash - f), f);
            return;
        }
    }
    snprintf(out, n, "%s/Playlists", lib->nroots ? lib->roots[0] : ".");
    mkdir(out, 0777);
}

int library_new_list(Library *lib, const char *name) {
    int i = library_find_list(lib, name);
    if (i >= 0) return i;
    if (lib->nlists == lib->lists_cap) return -1;
    char dir[1024], file[1200];
    list_folder(lib, dir, sizeof dir);
    snprintf(file, sizeof file, "%s/%s.m3u8", dir, name);
    FILE *f = fopen(file, "a");
    if (!f) { printf("cannot create playlist %s\n", file); return -1; }
    fclose(f);
    Playlist *pl = &lib->lists[lib->nlists];
    *pl = (Playlist){0};
    pl->name = strdup(name);
    pl->file = strdup(file);
    return lib->nlists++;
}

int library_list_has(const Library *lib, int list, int track) {
    if (list < 0) return 0;
    for (int i = 0; i < lib->lists[list].count; i++) if (lib->lists[list].ids[i] == track) return 1;
    return 0;
}

/* the way from a playlist's folder to a song, so the list still works on a computer */
static void relative(const char *list_file, const char *song, char *out, size_t n) {
    const char *slash = strrchr(list_file, '/');
    size_t len = slash ? (size_t)(slash - list_file) : 0, i = 0, common = 0;
    while (i < len && list_file[i] == song[i]) { if (song[i] == '/') common = i; i++; }
    if (i == len && song[i] == '/') common = i;
    if (!common) { snprintf(out, n, "%s", song); return; }
    size_t k = 0;
    for (size_t j = common; j < len; j++)
        if (list_file[j] == '/' && k + 4 < n) { memcpy(out + k, "../", 3); k += 3; }
    snprintf(out + k, n - k, "%s", song + common + 1);
}

int library_delete_list(Library *lib, int list) {
    if (list < 0 || list >= lib->nlists) return 0;
    Playlist *pl = &lib->lists[list];
    char aside[1400];
    snprintf(aside, sizeof aside, "%s.deleted", pl->file);
    if (rename(pl->file, aside)) return 0;
    for (int i = 0; i < pl->total; i++) free(pl->lines[i]);
    free(pl->lines);
    free(pl->ids);
    free(pl->name);
    free(pl->file);
    memmove(pl, pl + 1, sizeof *pl * (size_t)(lib->nlists - list - 1));
    lib->nlists--;
    return 1;
}

int library_list_add(Library *lib, int list, int track) {
    if (list < 0) return 0;
    if (library_list_has(lib, list, track)) return 1;
    Playlist *pl = &lib->lists[list];
    char line[2100];
    relative(pl->file, lib->tracks[track].path, line, sizeof line);
    FILE *f = fopen(pl->file, "a+");
    if (!f) { printf("cannot write %s\n", pl->file); return 0; }
    int open_line = !fseek(f, -1, SEEK_END) && fgetc(f) != '\n';  /* last line has no newline */
    fseek(f, 0, SEEK_END);
    int ok = fprintf(f, "%s%s\n", open_line ? "\n" : "", line) > 0;
    if (fclose(f) || !ok) return 0;
    list_push(pl, track, line);
    pl->total++;
    return 1;
}

/* save the list without the songs marked in "gone" */
static int rewrite_without(Playlist *pl, const char *gone) {
    char tmp[1300];
    snprintf(tmp, sizeof tmp, "%s.tmp", pl->file);
    FILE *in = fopen(pl->file, "r"), *out = in ? fopen(tmp, "w") : NULL;
    if (!out) { if (in) fclose(in); return 0; }
    char *line = NULL;
    size_t len = 0;
    int ok = 1;
    while (getline(&line, &len, in) > 0) {                        /* copy every other line as it was */
        char *copy = strdup(line), *s = list_line(copy);
        int drop = 0;
        for (int i = 0; s && !drop && i < pl->count; i++) drop = gone[pl->ids[i]] && !strcmp(pl->lines[i], s);
        if (!drop && fputs(line, out) < 0) ok = 0;
        free(copy);
    }
    free(line);
    fclose(in);
    if (fclose(out) || !ok || rename(tmp, pl->file)) { remove(tmp); return 0; }
    int n = 0;
    for (int i = 0; i < pl->count; i++) {
        if (gone[pl->ids[i]]) { free(pl->lines[i]); pl->total--; continue; }
        pl->ids[n] = pl->ids[i];
        pl->lines[n++] = pl->lines[i];
    }
    pl->count = n;
    return 1;
}

int library_list_remove(Library *lib, int list, int track) {
    if (!library_list_has(lib, list, track)) return 1;
    char *gone = calloc((size_t)lib->ntracks + 1, 1);
    gone[track] = 1;
    int ok = rewrite_without(&lib->lists[list], gone);
    free(gone);
    return ok;
}

int library_delete_files(Library *lib, int list, int *failed) {
    *failed = 0;
    if (list < 0) return 0;
    Playlist *pl = &lib->lists[list];
    char *gone = calloc((size_t)lib->ntracks + 1, 1);
    int n = 0;
    for (int i = 0; i < pl->count; i++) {
        int id = pl->ids[i];
        if (gone[id]) continue;
        const char *path = lib->tracks[id].path;
        if (!unlink(path) || errno == ENOENT) { gone[id] = 1; n++; printf("deleted: %s\n", path); }
        else { (*failed)++; printf("could not delete %s: %s\n", path, strerror(errno)); }
    }
    rewrite_without(pl, gone);
    free(gone);
    return n;
}

static int by_list_name(const void *a, const void *b) {
    return strcasecmp(((const Playlist *)a)->name, ((const Playlist *)b)->name);
}

void library_load(Library *lib, const char *cache_file) {
    Uint32 start = SDL_GetTicks();
    Strings songs = {0}, lists = {0};
    find_all(lib, &songs, &lists);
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
            t->genre = strdup(c->genre);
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
    qsort(lib->lists, (size_t)lib->nlists, sizeof *lib->lists, by_list_name);
    build_index(lib);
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

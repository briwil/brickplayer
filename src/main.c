/* BrickPlayer - test build 19: more ways to browse, song menu, playlists. */
#include "art.h"
#include "eq.h"
#include "gfx.h"
#include "icons.h"
#include "library.h"
#include "lights.h"
#include "menu.h"
#include "qrcodegen.h"
#include "player.h"
#include "screen.h"
#include "search.h"
#include "theme.h"
#include "volume.h"
#include "web.h"
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>

static Uint32 col[THEME_COLORS];                         /* the theme being drawn */
#define BG col[C_BG]
#define PANEL col[C_PANEL]
#define SELECTED col[C_SELECTED]
#define ACCENT col[C_ACCENT]
#define WHITE col[C_TEXT]
#define GREY col[C_GREY]
#define COVER_WHITE 0xF4F1EC                             /* on top of album art, whatever the theme */
#define COVER_GREY 0x9A948C
#define ROWS (player_index() >= 0 ? 7 : 8)          /* the mini player takes one */
#define ROW_H 78
#define LIST_TOP 88
#define LOW_RATED "Low Rated"
#define HIGH_RATED "Highly Rated"
#define RECENT_MAX 200

#define HOLD_FAST 1500                                   /* ms of holding up or down before it leaps */
/* the first BUTTONS actions are physical buttons that get learned; the rest are the d-pad.
   Those from L2 on are extras, which can be skipped. */
enum { A, B, X, Y, SELECT, START, L1, R1, L2, R2, FN_EQ, FN_PLAYING, FN_HOME, BUTTONS,
       UP = BUTTONS, DOWN, LEFT, RIGHT };
#define NEEDED L2
static const char *NAME[] = {"A", "B", "X", "Y", "SELECT", "START", "L1", "R1", "L2", "R2",
                             "FN_EQ", "FN_PLAYING", "FN_HOME", "UP", "DOWN", "LEFT", "RIGHT"};

enum { HOME, ARTISTS, ALBUMS, SONGS, PLAYLISTS, PLAYLIST, QUEUE, NOW, SEARCH, EQUALIZER,
       ALL_ALBUMS, BY_ARTIST, GENRES, YEARS, FOLDERS, SONG_MENU, PICK, NAMING, LIBRARY_SETTINGS, CONFIRM_DELETE, CONFIRM_DROP, THEMES, THEME_EDIT, PHONE };
typedef struct { int first, count, folder; } Entry;      /* a row in Folders: a run of lib.by_path */
typedef struct {
    int view, sel, top, arg;
    int *ids, n;                                         /* SONGS: the list being shown */
    Entry *entries;                                      /* FOLDERS */
    char *title;
    int letters;                                         /* L1/R1 jump by first letter */
} Page;

static Library lib;
#define MAX_DEPTH 15
static Page stack[MAX_DEPTH + 1];
static int depth;
static Group albums[2048];
static int nalbums;
static int map[BUTTONS], learned, quit, dark, held[BUTTONS];
static int slider;
static char toast[96];
static Uint32 toast_until, last_press;
static int recent[RECENT_MAX], nrecent;

#define PAGE (&stack[depth])

/* the home menu */
static const struct { const char *name; int icon; } MENU[] = {
    {"All Songs", ICON_SONGS}, {"Folders", ICON_FOLDERS}, {"Albums", ICON_ALBUMS}, {"Artists", ICON_ARTISTS},
    {"Albums by Artist", ICON_BY_ARTIST}, {"Genres", ICON_GENRES}, {"Years", ICON_YEARS},
    {"Playlists", ICON_PLAYLISTS}, {HIGH_RATED, ICON_HIGH}, {LOW_RATED, ICON_LOW}, {"Recently Played", ICON_RECENT},
    {"Queue", ICON_QUEUE}, {"Search", ICON_SEARCH}, {"EQ", ICON_EQ}, {"ReplayGain", ICON_GAIN},
    {"Library", ICON_FOLDERS}, {"View", ICON_VIEW}, {"Theme", ICON_THEME}, {"Lights", ICON_LIGHTS}, {"Phone", ICON_PHONE}, {"Set up buttons again", ICON_BUTTONS}, {"Quit", ICON_QUIT}};
enum { M_SONGS, M_FOLDERS, M_ALBUMS, M_ARTISTS, M_BY_ARTIST, M_GENRES, M_YEARS, M_PLAYLISTS, M_HIGH, M_LOW,
       M_RECENT, M_QUEUE, M_SEARCH, M_EQ, M_GAIN, M_LIBRARY, M_VIEW, M_THEME, M_LIGHTS, M_PHONE, M_BUTTONS, M_QUIT, M_COUNT };
static int lights_music = 1;                             /* the lights move with the music */
static int rescan;                                       /* 1: look for changes, 2: read every song again */
static int moving;                                       /* a home menu item is picked up */
enum { VIEW_LIST, VIEW_COVERS, VIEW_BOTH };
static int view_as = VIEW_BOTH;                          /* how songs, albums and artists are shown */

static SDL_Renderer *ren;

/* ---------- search state ---------- */
#define KEY_COUNT 42
static const char KEYS[] = "abcdefghijklmnopqrstuvwxyz0123456789'-&.,!";
enum { KEY_SPACE = KEY_COUNT, KEY_DELETE, KEY_SEARCH };
static char query[25];
static Found found[MAX_FOUND];
static int nfound, key, in_results, result_sel, result_top;
static char newname[25];                                 /* a playlist being named */

/* ---------- what is on each screen ---------- */
static const char *plural(int n) { return n == 1 ? "" : "s"; }

static void say(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(toast, sizeof toast, fmt, ap);
    va_end(ap);
    toast_until = SDL_GetTicks() + 1800;
}

/* rating a song: one word in the middle of the screen */
static const char *word = "";
static Uint32 word_until;
#define WORD_FOR 1400
#define WORD_FADE 300
static void flash(const char *w) {
    word = w;
    word_until = SDL_GetTicks() + WORD_FOR;
    toast_until = 0;
}

static void draw_word(void) {
    Uint32 now = SDL_GetTicks();
    if (now >= word_until) return;
    Uint32 left = word_until - now;
    gfx_alpha(left >= WORD_FADE ? 255 : (int)(left * 255 / WORD_FADE));
    const int size = 38;
    int x = (W - text_width(size, 1, word)) / 2, y = (H - size) / 2;
    text(x, y, size, 1, PAGE->view == NOW ? COVER_WHITE : WHITE, word, 0);
    gfx_alpha(255);
}

static int low_list(void) { return library_find_list(&lib, LOW_RATED); }

static int liked_list(void) { return library_find_list(&lib, HIGH_RATED); }

/* row numbers of "Add to playlist" below "New playlist": every list but Low Rated */
static int pick_list(int row) {
    int low = low_list();
    return low >= 0 && row >= low ? row + 1 : row;
}

static int rows(const Page *p) {
    switch (p->view) {
    case THEMES: return theme_count();
    case HOME: return M_COUNT;
    case ARTISTS: return lib.nartists;
    case ALBUMS: return nalbums + 1;                     /* "All songs" first */
    case SONGS: return p->n ? p->n + p->arg : 0;          /* arg: "Shuffle All" first */
    case FOLDERS: return p->n;
    case ALL_ALBUMS: case BY_ARTIST: return lib.nalbums;
    case GENRES: return lib.ngenres;
    case YEARS: return lib.nyears;
    case PLAYLISTS: return lib.nlists;
    case PLAYLIST: return lib.lists[p->arg].count ? lib.lists[p->arg].count + 1 : 0;   /* "Shuffle All" first */
    case QUEUE: return queue_len;
    case SONG_MENU: return 4;
    case LIBRARY_SETTINGS: return 3;
    case CONFIRM_DELETE: case CONFIRM_DROP: return 2;
    case PICK: return 1 + lib.nlists - (low_list() >= 0);
    }
    return 0;
}

/* how many folders hold songs */
static int folder_count(void) {
    int n = 0;
    size_t last = 0;
    const char *prev = "";
    for (int i = 0; i < lib.ntracks; i++) {
        const char *path = lib.tracks[lib.by_path[i]].path, *slash = strrchr(path, '/');
        size_t len = slash ? (size_t)(slash - path) : 0;
        if (len != last || strncmp(path, prev, len)) n++;
        last = len;
        prev = path;
    }
    return n;
}

/* ---------- folders ---------- */
/* the name of a folder's child that a song belongs to, and whether that child is a folder */
static const char *child(const char *path, size_t skip, int *len, int *folder) {
    const char *s = path + skip, *slash = strchr(s, '/');
    *folder = slash != NULL;
    *len = slash ? (int)(slash - s) : (int)strlen(s);
    return s;
}

static void fill_folder(Page *p) {
    free(p->entries);
    p->entries = calloc((size_t)lib.ntracks + 8, sizeof *p->entries);
    p->n = 0;
    if (!p->title) {                                     /* several music folders: list them */
        for (int r = 0; r < lib.nroots; r++) p->entries[p->n++] = (Entry){r, 0, 2};
        return;
    }
    size_t len = strlen(p->title);
    for (int want = 1; want >= 0; want--) {              /* folders first, then songs */
        int last = -1, last_len = 0;
        for (int i = 0; i < lib.ntracks; i++) {
            const char *path = lib.tracks[lib.by_path[i]].path;
            if (strncasecmp(path, p->title, len) || path[len] != '/') continue;
            int n, folder;
            const char *name = child(path, len + 1, &n, &folder);
            if (folder != want) continue;
            if (folder && last >= 0 && n == last_len &&
                !strncasecmp(name, lib.tracks[lib.by_path[p->entries[last].first]].path + len + 1, (size_t)n)) {
                p->entries[last].count++;
                continue;
            }
            last = p->n;
            last_len = n;
            p->entries[p->n++] = (Entry){i, 1, folder};
        }
    }
}

/* ---------- moving between screens ---------- */
static void drop_page(Page *p) {
    free(p->ids);
    free(p->entries);
    free(p->title);
    *p = (Page){0};
}

static void pop_to(int d) { while (depth > d && depth > 0) drop_page(&stack[depth--]); }

static Page *open_page(int view, int arg) {
    if (view == NOW || view == EQUALIZER)            /* go back to it rather than stacking another */
        for (int i = 1; i <= depth; i++) if (stack[i].view == view) { pop_to(i); return PAGE; }
    if (depth == MAX_DEPTH) drop_page(&stack[depth--]);
    stack[++depth] = (Page){0};
    Page *p = PAGE;
    p->view = view;
    p->arg = arg;
    p->letters = view == ARTISTS || view == ALL_ALBUMS || view == BY_ARTIST || view == GENRES;
    if (view == ALBUMS) nalbums = library_albums(&lib, arg, albums, 2048);
    if (view == QUEUE && player_index() >= 0) p->sel = player_index();
    return p;
}

static void open_songs(const char *title, const int *ids, int first, int n, int letters) {
    Page *p = open_page(SONGS, 0);
    p->title = strdup(title);
    p->ids = malloc(sizeof *p->ids * (size_t)(n + 1));
    for (int i = 0; i < n; i++) p->ids[i] = ids ? ids[i] : first + i;
    p->n = n;
    p->letters = letters;
}

static void open_folder(const char *path) {
    Page *p = open_page(FOLDERS, 0);
    p->title = path ? strdup(path) : NULL;
    fill_folder(p);
}

/* ---------- queueing ---------- */
static void queue_songs(const int *ids, int n) {
    player_add(ids, n);
    say("Added %d %s to the queue", n, n == 1 ? "song" : "songs");
}

static const Group *album_at(const Page *p, int i) {
    return p->view == ALL_ALBUMS ? &lib.albums_az[i] : &lib.albums[i];
}

/* the songs a row stands for; the caller frees the result */
static int *row_songs(const Page *p, int i, int *n) {
    int first = -1;
    const int *ids = NULL;
    *n = 0;
    if (p->view == ARTISTS) { first = lib.artists[i].first; *n = lib.artists[i].count; }
    else if (p->view == ALBUMS && !i) { first = lib.artists[p->arg].first; *n = lib.artists[p->arg].count; }
    else if (p->view == ALBUMS) { first = albums[i - 1].first; *n = albums[i - 1].count; }
    else if (p->view == ALL_ALBUMS || p->view == BY_ARTIST) { first = album_at(p, i)->first; *n = album_at(p, i)->count; }
    else if (p->view == SONGS && i < p->arg) { ids = p->ids; *n = p->n; }
    else if (p->view == SONGS) { ids = p->ids + i - p->arg; *n = 1; }
    else if (p->view == GENRES) { ids = lib.genres[i].ids; *n = lib.genres[i].count; }
    else if (p->view == YEARS) { ids = lib.years[i].ids; *n = lib.years[i].count; }
    else if (p->view == PLAYLISTS) { ids = lib.lists[i].ids; *n = lib.lists[i].count; }
    else if (p->view == PLAYLIST && !i) { ids = lib.lists[p->arg].ids; *n = lib.lists[p->arg].count; }
    else if (p->view == PLAYLIST) { ids = lib.lists[p->arg].ids + i - 1; *n = 1; }
    else if (p->view == FOLDERS && p->entries[i].folder != 2) { ids = lib.by_path + p->entries[i].first; *n = p->entries[i].count; }
    int *out = malloc(sizeof *out * (size_t)(*n + 1));
    for (int k = 0; k < *n; k++) out[k] = ids ? ids[k] : first + k;
    return out;
}

static void row_text(const Page *p, int i, const char **title, char *sub, size_t n) {
    static const char *gain[] = {"Off", "Song by song", "By album"};
    static const char *item[] = {"Like", "Dislike", "Add to playlist", "New playlist"};
    static char buf[300];
    sub[0] = 0;
    *title = "";
    int songs = -1, id = -1;
    if (p->view == HOME) {
        i = menu_at(i);                                  /* the row, in the chosen order */
        *title = MENU[i].name;
        if (i == M_SONGS) snprintf(sub, n, "%d", lib.ntracks);
        if (i == M_ALBUMS) snprintf(sub, n, "%d", lib.nalbums);
        if (i == M_ARTISTS) snprintf(sub, n, "%d", lib.nartists);
        if (i == M_PLAYLISTS) snprintf(sub, n, "%d", lib.nlists);
        if (i == M_HIGH && liked_list() >= 0) snprintf(sub, n, "%d", lib.lists[liked_list()].count);
        if (i == M_LOW && low_list() >= 0) snprintf(sub, n, "%d", lib.lists[low_list()].count);
        if (i == M_QUEUE) snprintf(sub, n, "%d", queue_len);
        if (i == M_EQ) snprintf(sub, n, "%s", eq_on() ? eq_preset_name() : "Off");
        if (i == M_GAIN) snprintf(sub, n, "%s", gain[player_gain]);
        if (i == M_VIEW) snprintf(sub, n, "%s", view_as == VIEW_LIST ? "List" : view_as == VIEW_COVERS ? "Covers" : "Both");
        if (i == M_THEME) snprintf(sub, n, "%s", theme_get(theme_active()).name);
        if (i == M_LIGHTS) snprintf(sub, n, "%s", lights_music ? "With music" : "Steady");
    } else if (p->view == THEMES) {
        snprintf(buf, sizeof buf, "%s", theme_get(i).name);
        *title = buf;
        if (i == theme_active()) snprintf(sub, n, "In use");
    } else if (p->view == ARTISTS) {
        *title = lib.artists[i].name;
        songs = lib.artists[i].count;
    } else if (p->view == ALBUMS) {
        if (!i) { *title = "All songs"; songs = lib.artists[p->arg].count; }
        else {
            const Group *al = &albums[i - 1];
            *title = al->name;
            int year = lib.tracks[al->first].year;
            if (year) snprintf(sub, n, "%d - %d song%s", year, al->count, plural(al->count));
            else songs = al->count;
        }
    } else if (p->view == ALL_ALBUMS || p->view == BY_ARTIST) {
        const Group *al = album_at(p, i);
        const Track *t = &lib.tracks[al->first];
        if (p->view == BY_ARTIST) {
            snprintf(buf, sizeof buf, "%s", al->name);
            *title = buf;
            snprintf(sub, n, "%s - %d song%s", t->artist, al->count, plural(al->count));
        } else {
            *title = al->name;
            snprintf(sub, n, "%s - %d song%s", t->artist, al->count, plural(al->count));
        }
    } else if (p->view == GENRES) { *title = lib.genres[i].name; songs = lib.genres[i].count; }
    else if (p->view == YEARS) { *title = lib.years[i].name; songs = lib.years[i].count; }
    else if (p->view == PLAYLISTS) {
        *title = lib.lists[i].name;
        snprintf(sub, n, "%d of %d songs found", lib.lists[i].count, lib.lists[i].total);
    } else if (p->view == FOLDERS) {
        const Entry *e = &p->entries[i];
        if (e->folder == 2) *title = lib.roots[e->first];
        else if (e->folder) {
            int len, folder;
            const char *name = child(lib.tracks[lib.by_path[e->first]].path, strlen(p->title) + 1, &len, &folder);
            snprintf(buf, sizeof buf, "%.*s", len, name);
            *title = buf;
            songs = e->count;
        } else id = lib.by_path[e->first];
    } else if (p->view == CONFIRM_DROP) {
        if (!i) { *title = "No, keep it"; snprintf(sub, n, "Nothing is changed"); }
        else {
            snprintf(buf, sizeof buf, "Yes, delete %s", lib.lists[p->arg].name);
            *title = buf;
            snprintf(sub, n, "Only the playlist. The songs stay on the SD card.");
        }
    } else if (p->view == CONFIRM_DELETE) {
        const Playlist *pl = &lib.lists[p->arg];
        static char label[64];
        if (!i) { *title = "No, keep them"; snprintf(sub, n, "Nothing is changed"); }
        else {
            long long bytes = 0;
            for (int k = 0; k < pl->count; k++) bytes += lib.tracks[pl->ids[k]].size;
            snprintf(label, sizeof label, "Yes, delete %d %s", pl->count, pl->count == 1 ? "file" : "files");
            *title = label;
            snprintf(sub, n, "%.0f MB, gone from the SD card for good. Playback stops.", bytes / 1e6);
        }
    } else if (p->view == LIBRARY_SETTINGS) {
        if (i == 0) {
            *title = "Rescan";
            snprintf(sub, n, "Folders: %d, Playlists: %d, Songs: %d", folder_count(), lib.nlists, lib.ntracks);
        } else if (i == 1) {
            *title = "Full Rescan";
            snprintf(sub, n, "Read every song's details again (slow)");
        } else {
            *title = "Music folders";
            int k = 0;
            for (int r = 0; r < lib.nroots && k < (int)n; r++)
                k += snprintf(sub + k, n - (size_t)k, "%s%s", r ? ", " : "", lib.roots[r]);
            if (!lib.nroots) snprintf(sub, n, "None found");
        }
    } else if (p->view == SONG_MENU) {
        *title = item[i];
        if (i == 0 && library_list_has(&lib, liked_list(), p->arg)) *title = "Unlike";
        if (i == 1 && library_list_has(&lib, low_list(), p->arg)) *title = "Remove dislike";
    } else if (p->view == PICK) {
        if (!i) *title = "New playlist...";
        else {
            int l = pick_list(i - 1);
            *title = lib.lists[l].name;
            if (library_list_has(&lib, l, p->arg)) snprintf(sub, n, "Already in this one");
            else songs = lib.lists[l].count;
        }
    } else if (p->view == PLAYLIST && !i) {
        *title = "Shuffle All";
        songs = lib.lists[p->arg].count;
    } else if (p->view == SONGS && i < p->arg) {
        *title = "Shuffle All";
        songs = p->n;
    } else id = p->view == SONGS ? p->ids[i - p->arg] : p->view == PLAYLIST ? lib.lists[p->arg].ids[i - 1] : queue[i];
    if (songs >= 0) snprintf(sub, n, "%d song%s", songs, plural(songs));
    if (id >= 0) {
        const Track *t = &lib.tracks[id];
        *title = t->title;
        snprintf(sub, n, "%d:%02d  %s - %s", t->seconds / 60, t->seconds % 60, t->artist, t->album);
    }
}

static void save_settings(void) {
    FILE *f = fopen("settings.cfg", "w");
    if (!f) return;
    fprintf(f, "replaygain %d\nlights %d\nview %d\n", player_gain, lights_music, view_as);
    fclose(f);
}

/* ---------- recently played ---------- */
static void save_recent(void) {
    FILE *f = fopen("recent.txt", "w");
    if (!f) return;
    for (int i = 0; i < nrecent; i++) fprintf(f, "%s\n", lib.tracks[recent[i]].path);
    fclose(f);
}

static void load_recent(void) {
    FILE *f = fopen("recent.txt", "r");
    if (!f) return;
    char line[1200];
    while (nrecent < RECENT_MAX && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        for (int i = 0; i < lib.ntracks; i++)
            if (!strcmp(lib.tracks[i].path, line)) { recent[nrecent++] = i; break; }
    }
    fclose(f);
}

/* a song counts once it has played for a few seconds, so skipping through does not fill the list */
static void note_played(void) {
    static int song = -1, noted;
    int i = player_index(), now = i >= 0 ? queue[i] : -1;
    if (now != song) { song = now; noted = 0; }
    if (noted || now < 0 || player_position() < 5) return;
    noted = 1;
    int k = 0;
    while (k < nrecent && recent[k] != now) k++;
    if (k == RECENT_MAX) k--;
    else if (k == nrecent && nrecent < RECENT_MAX) nrecent++;
    memmove(recent + 1, recent, sizeof *recent * (size_t)k);
    recent[0] = now;
    save_recent();
}

/* ---------- deleting the Low Rated songs ---------- */
static void delete_low_rated(int list) {
    player_set(NULL, 0, 0);
    int failed, n = library_delete_files(&lib, list, &failed);
    if (failed) say("Deleted %d, could not delete %d", n, failed);
    else say("Deleted %d %s", n, n == 1 ? "file" : "files");
    toast_until = SDL_GetTicks() + 6000;                 /* long enough to outlast the reload */
    rescan = 1;
}

/* ---------- the song menu ---------- */
static void start_naming(int track) {
    open_page(NAMING, track);
    newname[0] = 0;
    key = 0;
    in_results = 0;
}

static void like(int id) {
    int l = liked_list();
    if (library_list_has(&lib, l, id)) {
        if (library_list_remove(&lib, l, id)) flash("Removed Like");
        else say("Could not save the playlist");
        return;
    }
    if (l < 0) l = library_new_list(&lib, HIGH_RATED);
    if (library_list_add(&lib, l, id)) {
        library_list_remove(&lib, low_list(), id);
        flash("Liked");
    } else say("Could not save the playlist");
}

static void dislike(int id) {
    int low = low_list();
    if (library_list_has(&lib, low, id)) {
        if (library_list_remove(&lib, low, id)) flash("Removed Dislike");
        else say("Could not save the playlist");
        return;
    }
    if (low < 0) low = library_new_list(&lib, LOW_RATED);
    if (!library_list_add(&lib, low, id)) { say("Could not save the playlist"); return; }
    library_list_remove(&lib, liked_list(), id);
    flash("Disliked");
}

/* Up and Down move one step at a time: low rated, neutral, liked */
static void rate_step(int up) {
    int i = player_index();
    if (i < 0) return;
    int id = queue[i], liked = library_list_has(&lib, liked_list(), id), low = library_list_has(&lib, low_list(), id);
    if (up) {
        if (low) {
            if (library_list_remove(&lib, low_list(), id)) flash("Removed Dislike");
            else say("Could not save the playlist");
        } else if (liked) flash("Liked");
        else like(id);
    } else {
        if (liked) {
            if (library_list_remove(&lib, liked_list(), id)) flash("Removed Like");
            else say("Could not save the playlist");
        } else if (low) flash("Disliked");
        else dislike(id);
    }
}

static void menu_select(Page *p) {
    int id = p->arg, sel = p->sel;
    if (p->view == SONG_MENU) {
        if (sel == 2) open_page(PICK, id);
        else if (sel == 3) start_naming(id);
        else {
            pop_to(depth - 1);
            if (sel == 0) like(id);
            else dislike(id);
        }
        return;
    }
    if (!sel) { start_naming(id); return; }
    int l = pick_list(sel - 1);
    if (library_list_add(&lib, l, id)) say("Added to %s", lib.lists[l].name);
    else say("Could not save the playlist");
    pop_to(depth - 2);                                   /* the list and the menu under it */
}

/* ---------- colour themes ---------- */
static Uint32 draft[THEME_COLORS];                       /* the theme being made */
static int hsv[THEME_COLORS][3];                         /* hue 0..359, strength and brightness 0..100 */
static int edit_color, edit_slider;
static char edit_name[THEME_NAME];                       /* offered when saving; empty for a built-in one */

static void to_hsv(Uint32 c, int *out) {
    float r = (c >> 16 & 255) / 255.f, g = (c >> 8 & 255) / 255.f, b = (c & 255) / 255.f;
    float hi = fmaxf(r, fmaxf(g, b)), d = hi - fminf(r, fminf(g, b)), h = 0;
    if (d > 0) h = hi == r ? fmodf((g - b) / d + 6, 6) : hi == g ? (b - r) / d + 2 : (r - g) / d + 4;
    out[0] = (int)lroundf(h * 60) % 360;
    out[1] = hi > 0 ? (int)lroundf(d / hi * 100) : 0;
    out[2] = (int)lroundf(hi * 100);
}

static Uint32 from_hsv(const int *in) {
    float h = in[0] / 60.f, s = in[1] / 100.f, v = in[2] / 100.f;
    Uint32 out = 0;
    static const int shift[3] = {5, 3, 1};
    for (int k = 0; k < 3; k++) {
        float a = fmodf(shift[k] + h, 6);
        float x = v - v * s * fmaxf(0, fminf(1, fminf(a, 4 - a)));
        out = out << 8 | (Uint32)lroundf(x * 255);
    }
    return out;
}

static void edit_theme(int i) {
    Theme t = theme_get(i);
    memcpy(draft, t.c, sizeof draft);
    for (int k = 0; k < THEME_COLORS; k++) to_hsv(draft[k], hsv[k]);
    snprintf(edit_name, sizeof edit_name, "%s", t.builtin ? "" : t.name);
    edit_color = edit_slider = 0;
    open_page(THEME_EDIT, i);
}

static void editor_act(int a) {
    if (a == L1) edit_color = (edit_color + THEME_COLORS - 1) % THEME_COLORS;
    else if (a == R1) edit_color = (edit_color + 1) % THEME_COLORS;
    else if (a == UP) edit_slider = (edit_slider + 2) % 3;
    else if (a == DOWN) edit_slider = (edit_slider + 1) % 3;
    else if (a == LEFT || a == RIGHT) {
        int *v = &hsv[edit_color][edit_slider], step = a == LEFT ? -1 : 1;
        if (!edit_slider) *v = (*v + step * 5 + 360) % 360;
        else {
            *v += step * 2;
            if (*v < 0) *v = 0;
            if (*v > 100) *v = 100;
        }
        draft[edit_color] = from_hsv(hsv[edit_color]);
    } else if (a == START) {
        start_naming(-2);
        snprintf(newname, sizeof newname, "%s", edit_name);
    }
}

static void save_name(void) {
    char name[25];
    int n = 0, start = 1;
    for (const char *s = newname; *s; s++) {             /* capitals, and nothing a card rejects */
        if (strchr("\\/:*?\"<>|", *s) || (!n && (*s == ' ' || *s == '.'))) continue;
        name[n++] = start ? (char)toupper((unsigned char)*s) : *s;
        start = *s == ' ';
    }
    while (n && (name[n - 1] == ' ' || name[n - 1] == '.')) n--;
    name[n] = 0;
    if (!n) { say("Type a name first"); return; }
    int id = PAGE->arg;
    if (id == -2) {                                      /* a colour theme */
        int t = theme_save(name, draft);
        if (t < 0) { say("Pick a different name"); return; }
        theme_use(t);
        flash("Saved");
        pop_to(depth - 2);
        PAGE->sel = t;
        return;
    }
    if (id < 0) {                                        /* an equalizer setting */
        if (!eq_save_as(name)) { say("Pick a different name"); return; }
        flash("Saved");
        pop_to(depth - 1);
        return;
    }
    int l = strcasecmp(name, LOW_RATED) ? library_new_list(&lib, name) : -1;
    if (l < 0 || !library_list_add(&lib, l, id)) { say("Could not save that playlist"); return; }
    say("Added to %s", lib.lists[l].name);
    while (depth && (PAGE->view == NAMING || PAGE->view == PICK || PAGE->view == SONG_MENU)) pop_to(depth - 1);
}

static void select_row(void) {
    Page *p = PAGE;
    if (!rows(p)) return;
    int i = p->sel;
    if (p->view == HOME) {
        i = menu_at(i);
        if (i == M_SONGS) open_songs("All Songs", lib.by_title, 0, lib.ntracks, 1);
        else if (i == M_FOLDERS) open_folder(lib.nroots == 1 ? lib.roots[0] : NULL);
        else if (i == M_ALBUMS) open_page(ALL_ALBUMS, 0);
        else if (i == M_ARTISTS) open_page(ARTISTS, 0);
        else if (i == M_BY_ARTIST) open_page(BY_ARTIST, 0);
        else if (i == M_GENRES) open_page(GENRES, 0);
        else if (i == M_YEARS) open_page(YEARS, 0);
        else if (i == M_PLAYLISTS) open_page(PLAYLISTS, 0);
        else if (i == M_HIGH) { if (liked_list() >= 0) open_page(PLAYLIST, liked_list()); else say("No highly rated songs yet"); }
        else if (i == M_LOW) { if (low_list() >= 0) open_page(PLAYLIST, low_list()); else say("No low rated songs yet"); }
        else if (i == M_RECENT) open_songs("Recently Played", recent, 0, nrecent, 0);
        else if (i == M_QUEUE) open_page(QUEUE, 0);
        else if (i == M_SEARCH) { in_results = 0; open_page(SEARCH, 0); }
        else if (i == M_EQ) open_page(EQUALIZER, 0);
        else if (i == M_GAIN) { player_set_gain((player_gain + 1) % 3); save_settings(); }
        else if (i == M_LIBRARY) open_page(LIBRARY_SETTINGS, 0);
        else if (i == M_VIEW) { view_as = (view_as + 1) % 3; save_settings(); }
        else if (i == M_LIGHTS) { lights_music = !lights_music; save_settings(); }
        else if (i == M_PHONE) open_page(PHONE, 0);
        else if (i == M_THEME) { open_page(THEMES, 0); PAGE->sel = theme_active(); }
        else if (i == M_QUIT) quit = 1;
        else { learned = 0; memset(held, 0, sizeof held); }
    } else if (p->view == CONFIRM_DROP) {
        int list = p->arg;
        pop_to(depth - 1);
        if (i == 1) {
            if (library_delete_list(&lib, list)) flash("Deleted");
            else say("Could not delete that playlist");
        }
    } else if (p->view == CONFIRM_DELETE) {
        if (i == 1) delete_low_rated(p->arg);
        else pop_to(depth - 1);
    } else if (p->view == THEMES) {
        theme_use(i);
    } else if (p->view == LIBRARY_SETTINGS) {
        if (i < 2) rescan = i + 1;
    } else if (p->view == ARTISTS) open_page(ALBUMS, i);
    else if (p->view == ALBUMS) {
        const Group *g = i ? &albums[i - 1] : &lib.artists[p->arg];
        open_songs(g->name, NULL, g->first, g->count, 0);
        if (!i) PAGE->arg = 1;                           /* all of an artist's songs: offer a shuffle */
    } else if (p->view == ALL_ALBUMS || p->view == BY_ARTIST) {
        const Group *g = album_at(p, i);
        open_songs(g->name, NULL, g->first, g->count, 0);
    } else if (p->view == GENRES) open_songs(lib.genres[i].name, lib.genres[i].ids, 0, lib.genres[i].count, 0);
    else if (p->view == YEARS) open_songs(lib.years[i].name, lib.years[i].ids, 0, lib.years[i].count, 0);
    else if (p->view == PLAYLISTS) open_page(PLAYLIST, i);
    else if (p->view == SONG_MENU || p->view == PICK) menu_select(p);
    else if (p->view == QUEUE) { player_jump(i); open_page(NOW, 0); }
    else if (p->view == FOLDERS) {
        const Entry *e = &p->entries[i];
        if (e->folder == 2) open_folder(lib.roots[e->first]);
        else if (e->folder) {
            const char *path = lib.tracks[lib.by_path[e->first]].path;
            int len, folder;
            const char *name = child(path, strlen(p->title) + 1, &len, &folder);
            char *sub = strndup(path, (size_t)(name - path) + (size_t)len);
            open_folder(sub);
            free(sub);
        } else {                                         /* play the folder's songs from here */
            int *ids = malloc(sizeof *ids * (size_t)p->n), n = 0, start = 0;
            for (int k = 0; k < p->n; k++) {
                if (p->entries[k].folder) continue;
                if (k == i) start = n;
                ids[n++] = lib.by_path[p->entries[k].first];
            }
            player_set(ids, n, start);
            free(ids);
            open_page(NOW, 0);
        }
    } else {                                             /* a song: play its whole list from here */
        const int *ids = p->view == SONGS ? p->ids : lib.lists[p->arg].ids;
        int count = p->view == SONGS ? p->n : lib.lists[p->arg].count;
        int first = p->view == SONGS ? p->arg : 1;       /* how many rows stand before the songs */
        if (i >= first) player_set(ids, count, i - first);
        else {                                           /* Shuffle All: begin anywhere */
            player_shuffle = 1;
            player_set(ids, count, rand() % count);
        }
        open_page(NOW, 0);
    }
}

/* ---------- search ---------- */
static void run_search(void) {
    nfound = search(&lib, query, found);
    result_sel = result_top = 0;
    if (!nfound) in_results = 0;
}

static int artist_of(int track) {
    int i = 0;
    while (i + 1 < lib.nartists && lib.artists[i + 1].first <= track) i++;
    return i;
}

static void open_found(void) {
    const Found *f = &found[result_sel];
    if (f->kind == FOUND_ARTIST) open_page(ALBUMS, f->id);
    else if (f->kind == FOUND_ALBUM) open_songs(lib.tracks[f->id].album, NULL, f->id, f->count, 0);
    else {                                               /* play the matching songs from here */
        int ids[MAX_FOUND], n = 0, start = 0;
        for (int i = 0; i < nfound; i++) {
            if (found[i].kind != FOUND_SONG) continue;
            if (i == result_sel) start = n;
            ids[n++] = found[i].id;
        }
        player_set(ids, n, start);
        open_page(NOW, 0);
    }
}

static void type(char c) {
    size_t n = strlen(query);
    if (n + 1 < sizeof query) { query[n] = c; query[n + 1] = 0; run_search(); }
}

static void search_act(int a) {
    if (a == START) { in_results = nfound > 0; return; }
    if (in_results) {
        if (a == B || a == Y || a == LEFT) in_results = 0;
        else if (a == UP) result_sel = result_sel ? result_sel - 1 : nfound - 1;
        else if (a == DOWN) result_sel = result_sel + 1 < nfound ? result_sel + 1 : 0;
        else if (a == L1) result_sel = result_sel > 5 ? result_sel - 5 : 0;
        else if (a == R1) result_sel = result_sel + 5 < nfound ? result_sel + 5 : nfound - 1;
        else if (a == A) open_found();
        else if (a == X) {
            const Found *f = &found[result_sel];
            int first = f->kind == FOUND_ARTIST ? lib.artists[f->id].first : f->id;
            int *ids = malloc(sizeof *ids * (size_t)f->count);
            for (int i = 0; i < f->count; i++) ids[i] = first + i;
            queue_songs(ids, f->count);
            free(ids);
        }
        return;
    }
    int row = key < KEY_COUNT ? key / 7 : 6;
    int col = key < KEY_COUNT ? key % 7 : key == KEY_SPACE ? 1 : key == KEY_DELETE ? 3 : 5;
    if (a == B) {
        if (!*query) { pop_to(depth - 1); return; }
        query[strlen(query) - 1] = 0;
        run_search();
    } else if (a == X) type(' ');
    else if (a == Y) in_results = nfound > 0;
    else if (a == A) {
        if (key < KEY_COUNT) type(KEYS[key]);
        else if (key == KEY_SPACE) type(' ');
        else if (key == KEY_DELETE) search_act(B);
        else in_results = nfound > 0;
    } else if (a == UP || a == DOWN) {
        row = (row + (a == UP ? 6 : 1)) % 7;
        key = row < 6 ? row * 7 + col : col < 3 ? KEY_SPACE : col < 4 ? KEY_DELETE : KEY_SEARCH;
    } else if (a == LEFT || a == RIGHT) {
        int step = a == LEFT ? -1 : 1;
        if (key >= KEY_COUNT) key = KEY_COUNT + (key - KEY_COUNT + 3 + step) % 3;
        else if (a == RIGHT && col == 6 && nfound) in_results = 1;
        else key = row * 7 + (col + 7 + step) % 7;
    }
}

/* ---------- the keyboard, naming a playlist ---------- */
static void move_key(int a) {
    int row = key < KEY_COUNT ? key / 7 : 6;
    int col = key < KEY_COUNT ? key % 7 : key == KEY_SPACE ? 1 : key == KEY_DELETE ? 3 : 5;
    if (a == UP || a == DOWN) {
        row = (row + (a == UP ? 6 : 1)) % 7;
        key = row < 6 ? row * 7 + col : col < 3 ? KEY_SPACE : col < 4 ? KEY_DELETE : KEY_SEARCH;
    } else if (a == LEFT || a == RIGHT) {
        int step = a == LEFT ? -1 : 1;
        if (key >= KEY_COUNT) key = KEY_COUNT + (key - KEY_COUNT + 3 + step) % 3;
        else key = row * 7 + (col + 7 + step) % 7;
    }
}

static void naming_act(int a) {
    size_t n = strlen(newname);
    char c = 0;
    if (a == START) save_name();
    else if (a == B) { if (n) newname[n - 1] = 0; else pop_to(depth - 1); }
    else if (a == X) c = ' ';
    else if (a == A) {
        if (key < KEY_COUNT) c = KEYS[key];
        else if (key == KEY_SPACE) c = ' ';
        else if (key == KEY_DELETE) naming_act(B);
        else save_name();
    } else move_key(a);
    if (c && n + 1 < sizeof newname) { newname[n] = c; newname[n + 1] = 0; }
}

/* L1 / R1: jump to the previous or next first letter */
static int letter(const char *s) {
    if (!strncasecmp(s, "the ", 4)) s += 4;
    int c = toupper((unsigned char)*s);
    return c >= 'A' && c <= 'Z' ? c : '#';
}
static const char *sort_key(const Page *p, int i) {
    if (p->view == ARTISTS) return lib.artists[i].name;
    if (p->view == ALL_ALBUMS) return lib.albums_az[i].name;
    if (p->view == BY_ARTIST) return lib.tracks[lib.albums[i].first].artist;
    if (p->view == GENRES) return lib.genres[i].name;
    return lib.tracks[p->ids[i]].title;
}
#define COLS 4                                           /* the grid of covers */
#define GRID_ROWS 2
#define TILE_W 248
#define TILE_H 288
#define TILE_ART 228

/* is this screen a grid of covers? */
static int is_grid(const Page *p) {
    int view = p->view;
    return view_as == VIEW_COVERS && (view == ARTISTS || view == ALBUMS || view == ALL_ALBUMS || view == BY_ARTIST ||
           view == PLAYLISTS || view == PLAYLIST || view == SONGS || view == QUEUE || view == FOLDERS);
}

static int jumped;                               /* the letter just landed on, shown big for a moment */
static Uint32 jumped_until;

static void jump_letter(int dir) {
    Page *p = PAGE;
    int n = rows(p);
    if (!p->letters) { p->sel += dir * (is_grid(p) ? COLS * GRID_ROWS : ROWS); return; }
    if (!n) return;
    /* All Songs sorts "The ..." under T, the rest ignore "The" */
    int songs = p->view == SONGS;
#define LETTER(i) (songs ? toupper((unsigned char)*sort_key(p, i)) : letter(sort_key(p, i)))
    int i = p->sel, l = LETTER(i);
    while (i + dir >= 0 && i + dir < n && LETTER(i) == l) i += dir;
    if (dir < 0) while (i > 0 && LETTER(i - 1) == LETTER(i)) i--;
    p->sel = i;
    jumped = LETTER(i);
    jumped_until = SDL_GetTicks() + 700;
#undef LETTER
}

static int deck;                                  /* Now Playing shows: 0 the cover, 1 the record, 2 the white tape, 3 the black */

/* the screens that are a plain list of rows */
static int is_list(int view) {
    return view != NOW && view != SEARCH && view != EQUALIZER && view != SONG_MENU && view != NAMING &&
           view != THEME_EDIT && view != PHONE;
}

static void act(int a) {
    Page *p = PAGE;
    last_press = SDL_GetTicks();
    if (dark) {                                          /* locked, for a pocket: only A and Y */
        if (a == A) player_toggle_pause();
        else if (a == Y) {
            screen_on();
            dark = 0;
            if (player_index() >= 0) {                   /* Y again: the record */
                open_page(NOW, 0);
                deck = 1;
            }
        } else if (held[B]) {                            /* with B held: skip and wind */
            if (a == LEFT) player_skip(-1);
            else if (a == RIGHT) player_skip(1);
            else if (a == L1) player_seek(-10);
            else if (a == R1) player_seek(10);
        }
        return;
    }
    if (moving) {                                        /* a menu item in hand: up and down carry it */
        if (p->view == HOME && !depth) {
            if (a == UP || a == DOWN) { p->sel = menu_move(p->sel, a == UP ? -1 : 1); return; }
            if (a == A || a == B || a == X) { moving = 0; return; }
            if (a == LEFT || a == RIGHT || a == L1 || a == R1) return;
        }
        moving = 0;                                      /* anything else puts it down first */
    }
    if (a == L2) { player_seek(-10); return; }
    if (a == R2) { player_seek(10); return; }
    if (a == FN_HOME) { pop_to(0); return; }
    if (a == FN_PLAYING) {                               /* on Now Playing it opens the song menu */
        int i = player_index();
        if (p->view == NOW && i >= 0) open_page(SONG_MENU, queue[i]);
        else if (p->view == SONG_MENU) pop_to(depth - 1);
        else if (queue_len) open_page(NOW, 0);
        return;
    }
    if (a == FN_EQ) {
        if (p->view == EQUALIZER) pop_to(depth - 1);
        else open_page(EQUALIZER, 0);
        return;
    }
    if (p->view == NAMING) { naming_act(a); return; }
    if (p->view == SEARCH && a != SELECT) { search_act(a); return; }   /* here Y means "to results" */
    if (deck && p->view == NOW && (a == Y || a == B)) {   /* record, then tape, then back */
        deck = a == Y && deck < 3 ? deck + 1 : 0;
        return;
    }
    if (a == Y) { deck = 0; screen_off(); dark = 1; return; }
    if (a == B) { pop_to(depth - 1); return; }
    if (a == X && p->view == HOME) { moving = 1; return; }
    if (p->view == THEME_EDIT) { editor_act(a); return; }
    if (p->view == PHONE) return;
    if (p->view == THEMES && (a == X || a == START)) { edit_theme(p->sel); return; }
    if (p->view == THEMES && a == SELECT) return;
    if (a == START && p->view == EQUALIZER) { start_naming(-1); return; }
    if (a == START) {                                    /* on Now Playing: the song menu */
        if (p->view == NOW && player_index() >= 0) open_page(SONG_MENU, queue[player_index()]);
        else if (p->view == SONG_MENU) pop_to(depth - 1);
        else if (queue_len) open_page(NOW, 0);
        return;
    }
    if (p->view == EQUALIZER) {
        if (a == LEFT) slider = (slider + EQ_SLIDERS) % (EQ_SLIDERS + 1);
        else if (a == RIGHT) slider = (slider + 1) % (EQ_SLIDERS + 1);
        else if (a == UP) eq_adjust(slider, 1);
        else if (a == DOWN) eq_adjust(slider, -1);
        else if (a == A) eq_toggle();
        else if (a == X) eq_next_preset();
        else if (a == SELECT) eq_next_headphones();
        else if (a == L1) player_skip(-1);
        else if (a == R1) player_skip(1);
        return;
    }
    if (p->view == NOW) {
        if (a == A) player_toggle_pause();
        else if (a == LEFT) player_skip(-1);
        else if (a == RIGHT) player_skip(1);
        else if (a == L1) player_seek(-10);
        else if (a == R1) player_seek(10);
        else if (a == X) player_toggle_shuffle();
        else if (a == SELECT) player_next_repeat();
        else if (a == UP || a == DOWN) rate_step(a == UP);
        return;
    }
    if (a == SELECT && p->view == PLAYLIST && p->arg == low_list()) {
        if (lib.lists[p->arg].count) open_page(CONFIRM_DELETE, p->arg);
        return;
    }
    if (a == SELECT && p->view == PLAYLISTS) {
        if (lib.nlists) open_page(CONFIRM_DROP, p->sel);
        return;
    }
    if (a == SELECT) {
        if (p->view != CONFIRM_DROP && p->view != CONFIRM_DELETE && p->view != SEARCH && p->view != SONG_MENU && p->view != PICK) { in_results = 0; open_page(SEARCH, 0); }
        return;
    }
    int n = rows(p);
    if (is_grid(p) && (a == UP || a == DOWN || a == LEFT || a == RIGHT)) {   /* four across */
        if (a == LEFT) p->sel = p->sel ? p->sel - 1 : n - 1;
        else if (a == RIGHT) p->sel = p->sel + 1 < n ? p->sel + 1 : 0;
        else if (a == UP) p->sel = p->sel >= COLS ? p->sel - COLS : p->sel;
        else if (p->sel / COLS < (n - 1) / COLS) p->sel = p->sel + COLS < n ? p->sel + COLS : n - 1;
    }
    else if (a == UP) p->sel = p->sel ? p->sel - 1 : n - 1;
    else if (a == DOWN) p->sel = p->sel + 1 < n ? p->sel + 1 : 0;
    else if (a == LEFT) p->sel -= ROWS;
    else if (a == RIGHT) p->sel += ROWS;
    else if (a == L1) jump_letter(-1);
    else if (a == R1) jump_letter(1);
    else if (a == A) select_row();
    else if (a == X && n && p->view != HOME && p->view != LIBRARY_SETTINGS && p->view != CONFIRM_DELETE && p->view != CONFIRM_DROP && p->view != QUEUE && p->view != SONG_MENU && p->view != PICK) {
        int count, *ids = row_songs(p, p->sel, &count);
        if (count) queue_songs(ids, count);
        free(ids);
    }
    p = PAGE;
    n = rows(p);
    if (p->sel >= n) p->sel = n - 1;
    if (p->sel < 0) p->sel = 0;
}

/* ---------- drawing ---------- */
/* the strip along the bottom of the lists: what is playing now */
static void draw_mini(void) {
    int i = player_index();
    if (i < 0) return;
    const Track *t = &lib.tracks[queue[i]];
    int y = H - 104;
    box(0, y, W, 104, PANEL);
    SDL_Texture *cover;
    int cw, ch;
    art_get(ren, t->path, &cover, &cw, &ch);
    SDL_Rect to = {20, y + 10, 80, 80};
    if (cover) {
        int big = cw > ch ? cw : ch;
        SDL_Rect fit = {to.x + (to.w - cw * to.w / big) / 2, to.y + (to.h - ch * to.h / big) / 2,
                        cw * to.w / big, ch * to.h / big};
        box(to.x, to.y, to.w, to.h, 0x000000);
        SDL_RenderCopy(ren, cover, NULL, &fit);
    } else box(to.x, to.y, to.w, to.h, SELECTED);
    char s[600];
    snprintf(s, sizeof s, "%s - %s", t->artist, t->album);
    text(120, y + 14, 32, 1, WHITE, t->title, W - 220);
    text(120, y + 56, 24, 0, GREY, s, W - 220);
    int x = W - 68, m = y + 48;
    if (player_paused)                                   /* a play triangle, or pause bars */
        for (int k = 0; k < 28; k++) box(x + k, m - (28 - k) * 16 / 28, 1, (28 - k) * 32 / 28, WHITE);
    else {
        box(x + 2, m - 16, 8, 32, WHITE);
        box(x + 18, m - 16, 8, 32, WHITE);
    }
    int len = t->seconds ? t->seconds : 1, pos = player_position();
    if (pos > len) pos = len;
    box(0, y + 100, W, 4, SELECTED);
    box(0, y + 100, (int)((long long)W * pos / len), 4, ACCENT);
}

static Uint32 art_seed;                                  /* which cover stands for an artist today */

/* one of n songs to take a cover from: the same one for as long as the app is open */
static int any_of(const char *name, int n) {
    Uint32 h = art_seed;
    for (const char *p = name; *p; p++) h = h * 31 + (unsigned char)*p;
    return n > 0 ? (int)((h >> 3) % (Uint32)n) : 0;
}

/* a cover in a square of side `size`, or `icon` while there is none */
static void draw_thumb(const Track *tr, int icon, int x, int y, int size) {
    int w, h;
    SDL_Texture *t = tr ? thumb(ren, tr->path, tr->album, size, 0, &w, &h) : NULL;
    if (t) {
        SDL_Rect to = {x + (size - w) / 2, y + (size - h) / 2, w, h};
        SDL_RenderCopy(ren, t, NULL, &to);
    } else {
        if (size > THUMB_SIZE) box(x, y, size, size, PANEL);
        icon_draw(ren, icon, x + (size - ICON_SIZE) / 2, y + (size - ICON_SIZE) / 2);
    }
}

/* the picture for a row of a list: 0 if that kind of list has none */
static int row_cover(const Page *p, int i, const Track **song, int *icon) {
    int id = -1;
    *song = NULL;
    *icon = ICON_SONGS;
    if (p->view == ARTISTS) {
        const Group *g = &lib.artists[i];
        id = g->first + any_of(g->name, g->count);
        *icon = ICON_ARTISTS;
    } else if (p->view == ALBUMS) {
        *icon = ICON_ALBUMS;
        if (!i) id = lib.artists[p->arg].first + any_of(lib.artists[p->arg].name, lib.artists[p->arg].count);
        else id = albums[i - 1].first;
    } else if (p->view == ALL_ALBUMS || p->view == BY_ARTIST) {
        id = album_at(p, i)->first;
        *icon = ICON_ALBUMS;
    } else if (p->view == PLAYLISTS) {
        const Playlist *pl = &lib.lists[i];
        if (pl->count) id = pl->ids[any_of(pl->name, pl->count)];
        *icon = ICON_PLAYLISTS;
    } else if (p->view == PLAYLIST) {
        if (i >= 1) id = lib.lists[p->arg].ids[i - 1];    /* row 0 is Shuffle All */
    } else if (p->view == SONGS) {
        if (i >= p->arg) id = p->ids[i - p->arg];
    } else if (p->view == QUEUE) id = queue[i];
    else if (p->view == FOLDERS) {
        const Entry *e = &p->entries[i];
        if (e->folder == 2) *icon = ICON_FOLDERS;
        else {
            id = lib.by_path[e->first];
            if (e->folder) *icon = ICON_FOLDERS;
        }
    } else return 0;
    if (id >= 0) *song = &lib.tracks[id];
    return 1;
}

static void draw_grid(Page *p, int n) {
    if (p->top % COLS) p->top -= p->top % COLS;
    while (p->sel < p->top) p->top -= COLS;
    while (p->sel >= p->top + COLS * GRID_ROWS) p->top += COLS;
    if (p->top < 0) p->top = 0;
    for (int k = 0; k < COLS * GRID_ROWS && p->top + k < n; k++) {
        int i = p->top + k, x = (W - COLS * TILE_W) / 2 + k % COLS * TILE_W, y = LIST_TOP + k / COLS * TILE_H;
        const char *title;
        const Track *cover;
        char sub[256];
        int icon;
        row_text(p, i, &title, sub, sizeof sub);
        row_cover(p, i, &cover, &icon);
        if (i == p->sel) { box(x + 2, y, TILE_W - 4, TILE_H - 2, SELECTED); box(x + 2, y + TILE_H - 8, TILE_W - 4, 6, ACCENT); }
        draw_thumb(cover, icon, x + (TILE_W - TILE_ART) / 2, y + 4, TILE_ART);
        int now = p->view == QUEUE && i == player_index();
        text(x + 10, y + TILE_ART + 6, 24, 0, now ? ACCENT : WHITE, title, TILE_W - 20);
        if (sub[0]) text(x + 10, y + TILE_ART + 34, 18, 0, GREY, sub, TILE_W - 20);
    }
}

/* the battery, as the system reports it; -1 where there is none to ask */
static int battery = -1, charging;
#define BATTERY_W (battery < 0 ? 0 : 140)                /* room kept for it in the top corner */

static int read_line(const char *dir, const char *name, const char *file, char *out, size_t n) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s/%s", dir, name, file);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int ok = fgets(out, (int)n, f) != NULL;
    fclose(f);
    if (ok) out[strcspn(out, "\n")] = 0;
    return ok;
}

static void battery_check(void) {                        /* every few seconds is plenty */
    static Uint32 checked;
    Uint32 now = SDL_GetTicks();
    if (checked && now - checked < 5000) return;
    checked = now ? now : 1;
    const char *dir = getenv("BRICKPLAYER_POWER");
    if (!dir) dir = "/sys/class/power_supply";
    battery = -1;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && battery < 0 && (e = readdir(d))) {
        char v[32];
        if (e->d_name[0] == '.' || !read_line(dir, e->d_name, "type", v, sizeof v) || strcmp(v, "Battery")) continue;
        if (!read_line(dir, e->d_name, "capacity", v, sizeof v)) continue;
        battery = atoi(v) < 0 ? 0 : atoi(v) > 100 ? 100 : atoi(v);
        charging = read_line(dir, e->d_name, "status", v, sizeof v) && !strcmp(v, "Charging");
    }
    if (d) closedir(d);
}

static void draw_battery(int right) {
    if (battery < 0) return;
    int x = right - 48, y = 36;                          /* the cell: outline, nub, and how full */
    box(x, y, 44, 3, GREY);
    box(x, y + 21, 44, 3, GREY);
    box(x, y, 3, 24, GREY);
    box(x + 41, y, 3, 24, GREY);
    box(x + 44, y + 7, 4, 10, GREY);
    box(x + 5, y + 5, 34 * battery / 100, 14, charging ? 0x5CCA5A : battery <= 15 ? 0xE24450 : WHITE);
    char s[12];
    snprintf(s, sizeof s, "%s%d%%", charging ? "+" : "", battery);
    text(x - 10 - text_width(26, 0, s), 33, 26, 0, GREY, s, 0);
}

/* ask early for the covers a few screens either side, so they are in before they scroll on */
static void look_ahead(const Page *p, int n) {
    int grid = is_grid(p), shown = grid ? COLS * GRID_ROWS : ROWS;
    if (!grid && view_as != VIEW_BOTH) return;
    for (int i = p->top - shown * 2; i < p->top + shown * 4; i++) {
        const Track *t;
        int icon, w, h;
        if (i < 0 || i >= n || (i >= p->top && i < p->top + shown)) continue;
        if (row_cover(p, i, &t, &icon) && t) thumb(ren, t->path, t->album, grid ? TILE_ART : THUMB_SIZE, 1, &w, &h);
    }
}

/* have every album's cover made ready in the background */
static void prepare_covers(void) {
    const char **paths = malloc(sizeof *paths * (size_t)(lib.nalbums + 1) * 2);
    if (!paths) return;
    const char **names = paths + lib.nalbums;
    for (int i = 0; i < lib.nalbums; i++) {
        paths[i] = lib.tracks[lib.albums[i].first].path;
        names[i] = lib.tracks[lib.albums[i].first].album;
    }
    thumb_prepare(paths, names, lib.nalbums);
    free(paths);
}

#define VOLUME_FOR 1500                                  /* ms the level stays up, then fades */
#define VOLUME_FADE 400

/* a thin see-through bar down the left of Now Playing */
static void draw_volume(void) {
    int level;
    unsigned ago;
    if (!volume_recent(&level, &ago) || ago >= VOLUME_FOR + VOLUME_FADE) return;
    int fade = ago <= VOLUME_FOR ? 255 : (int)((VOLUME_FOR + VOLUME_FADE - ago) * 255 / VOLUME_FADE);
    const int x = 22, y = 214, w = 8, h = 340, full = h * level / 100;
    gfx_alpha(70 * fade / 255);
    box(x - 3, y - 3, w + 6, h + 6, 0x000000);           /* so it shows on a pale cover too */
    gfx_alpha(55 * fade / 255);
    box(x, y, w, h - full, 0xFFFFFF);
    gfx_alpha(150 * fade / 255);
    box(x, y + h - full, w, full, 0xFFFFFF);
    gfx_alpha(255);
}

static void draw_list(void) {
    Page *p = PAGE;
    const char *head = p->title ? p->title : "";
    if (p->view == HOME) head = "Library";
    if (p->view == ARTISTS) head = "Artists";
    if (p->view == ALL_ALBUMS) head = "Albums";
    if (p->view == BY_ARTIST) head = "Albums by Artist";
    if (p->view == GENRES) head = "Genres";
    if (p->view == YEARS) head = "Years";
    if (p->view == PLAYLISTS) head = "Playlists";
    if (p->view == QUEUE) head = "Queue";
    if (p->view == THEMES) head = "Theme";
    if (p->view == PICK) head = "Add to playlist";
    if (p->view == LIBRARY_SETTINGS) head = "Library settings";
    if (p->view == CONFIRM_DELETE) head = "Delete Low Rated songs?";
    if (p->view == CONFIRM_DROP) head = "Delete playlist?";
    if (p->view == ALBUMS) head = lib.artists[p->arg].name;
    if (p->view == PLAYLIST) head = lib.lists[p->arg].name;
    if (p->view == FOLDERS) {
        const char *slash = p->title ? strrchr(p->title, '/') : NULL;
        head = slash ? slash + 1 : p->title ? p->title : "Folders";
    }
    text(28, 20, 44, 1, ACCENT, head, W - 250 - BATTERY_W);
    char num[32];
    int n = rows(p);
    if (p->view == THEMES) {                             /* where the web page is */
        const char *at = web_address();
        text(W - 28 - BATTERY_W - text_width(28, 0, at), 32, 28, 0, GREY, at, 0);
    }
    if (n && p->view != HOME && p->view != THEMES) {
        if (p->sel >= n) p->sel = n - 1;                 /* a playlist can shrink underneath */
        int extra = p->view == PLAYLIST ? 1 : p->view == SONGS ? p->arg : 0;   /* "Shuffle All" is not a song */
        snprintf(num, sizeof num, "%d / %d", p->sel + 1 - extra, n - extra);
        if (p->sel < extra) num[0] = 0;
        text(W - 28 - BATTERY_W - text_width(28, 0, num), 32, 28, 0, GREY, num, 0);
    }
    int grid = is_grid(p);
    if (grid) draw_grid(p, n);
    else {
        if (p->sel < p->top) p->top = p->sel;
        if (p->sel >= p->top + ROWS) p->top = p->sel - ROWS + 1;
    }
    for (int k = 0; !grid && k < ROWS && p->top + k < n; k++) {
        int i = p->top + k, y = LIST_TOP + k * ROW_H;
        const char *title;
        char sub[256];
        row_text(p, i, &title, sub, sizeof sub);
        if (i == p->sel) { box(12, y, W - 24, ROW_H - 4, SELECTED); box(12, y, 6, ROW_H - 4, ACCENT); }
        if (p->view == HOME) {                           /* icon, name, and a number at the far end */
            icon_draw(ren, MENU[menu_at(i)].icon, 34, y + 7);
            text(120, y + 17, 38, 0, WHITE, title, W - 340);
            if (moving && i == p->sel) {                 /* picked up: outlined, with arrows */
                box(12, y, W - 24, 4, ACCENT);
                box(12, y + ROW_H - 8, W - 24, 4, ACCENT);
                box(W - 16, y, 4, ROW_H - 4, ACCENT);
                for (int r = 0; r < 14; r++) {
                    box(W - 58 - r, y + 14 + r, 2 * r + 2, 1, ACCENT);
                    box(W - 58 - r, y + ROW_H - 19 - r, 2 * r + 2, 1, ACCENT);
                }
            } else if (sub[0]) text(W - 34 - text_width(26, 0, sub), y + 24, 26, 0, GREY, sub, 0);
            continue;
        }
        if (p->view == THEMES) {                         /* a taste of each theme's colours */
            Theme t = theme_get(i);
            static const int show[] = {C_BG, C_PANEL, C_SELECTED, C_ACCENT, C_TEXT};
            box(W - 282, y + 15, 248, 44, GREY);
            for (int s = 0; s < 5; s++) box(W - 278 + s * 48, y + 19, 48, 36, t.c[show[s]]);
        }
        int now = p->view == QUEUE && i == player_index(), x = 34, icon;
        const Track *cover;
        if (view_as == VIEW_BOTH && row_cover(p, i, &cover, &icon)) {
            draw_thumb(cover, icon, 26, y + 3, THUMB_SIZE);
            x = 26 + THUMB_SIZE + 18;
        }
        text(x, y + (sub[0] ? 3 : 17), 38, 0, now ? ACCENT : WHITE, title, W - 36 - x);
        if (sub[0]) text(x, y + 45, 24, 0, GREY, sub, W - 36 - x);
    }
    look_ahead(p, n);
    if (!n) {
        const char *why = p->view == PLAYLISTS ? "No .m3u8 files in your music folder yet" : "Nothing here yet";
        text(34, 120, 34, 0, GREY, why, W - 60);
    }
    draw_mini();
}

static void centred(int y, int size, int bold, Uint32 rgb, const char *str) {
    int w = text_width(size, bold, str);
    text(w < W - 80 ? (W - w) / 2 : 40, y, size, bold, rgb, str, W - 80);
}

#define SHOW_FOR 5000                                    /* ms the bar stays after a button press */
#define FADE_FOR 800

static void draw_now(void) {
    int i = player_index();
    if (i < 0) {
        text(40, 300, 40, 0, GREY, "Nothing playing", 0);
        return;
    }
    const Track *t = &lib.tracks[queue[i]];
    SDL_Texture *cover;
    int cw, ch;
    art_get(ren, t->path, &cover, &cw, &ch);
    box(0, 0, W, H, 0x000000);
    if (cover) {                                         /* the whole cover, black around it */
        int w = W, h = ch * W / cw;
        if (h > H) { h = H; w = cw * H / ch; }
        SDL_Rect r = {(W - w) / 2, (H - h) / 2, w, h};
        SDL_RenderCopy(ren, cover, NULL, &r);
    } else {
        centred(300, 40, 0, COVER_GREY, "No cover");
    }

    Uint32 idle = SDL_GetTicks() - last_press;
    if (idle >= SHOW_FOR + FADE_FOR) return;             /* just the cover */
    gfx_alpha(idle <= SHOW_FOR ? 255 : (int)(255 - (idle - SHOW_FOR) * 255 / FADE_FOR));

    /* a soft fade over the bottom of the cover, so the words stay readable without a hard box */
    const int fade = 300;
    for (int k = 0; k < fade; k++) {
        int alpha = k * 400 / fade;
        shade(0, H - fade + k, W, 1, alpha > 225 ? 225 : alpha);
    }
    char s[600];
    centred(574, 38, 1, COVER_WHITE, t->title);
    snprintf(s, sizeof s, "%s - %s", t->artist, t->album);
    centred(622, 26, 0, COVER_WHITE, s);

    int pos = player_position(), len = t->seconds ? t->seconds : 1;
    if (pos > len) pos = len;
    unsigned char bars[WAVE_BARS];
    wave_get(t->path, t->seconds, bars);
    int at = (int)((long long)pos * WAVE_BARS / len), loudest = 40;
    for (int k = 0; k < WAVE_BARS; k++) if (bars[k] > loudest) loudest = bars[k];
    for (int k = 0; k < WAVE_BARS; k++) {
        int hgt = 4 + bars[k] * 36 / loudest, x = 158 + k * 6;
        box(x, 704 - hgt, 4, hgt, k < at ? COVER_WHITE : 0x77736E);
        box(x, 707, 4, hgt / 2, k < at ? 0x8A8680 : 0x3E3C39);       /* reflection */
    }
    snprintf(s, sizeof s, "%d:%02d", pos / 60, pos % 60);
    shade(24, 682, 104, 38, 170);
    text(76 - text_width(26, 0, s) / 2, 685, 26, 0, COVER_WHITE, s, 0);
    snprintf(s, sizeof s, "%d:%02d", t->seconds / 60, t->seconds % 60);
    shade(W - 128, 682, 104, 38, 170);
    text(W - 76 - text_width(26, 0, s) / 2, 685, 26, 0, COVER_WHITE, s, 0);

    static const char *rep[] = {"", "   Repeat all", "   Repeat one"};
    const char *mark = library_list_has(&lib, liked_list(), queue[i]) ? "   Liked" :
                       library_list_has(&lib, low_list(), queue[i]) ? "   Disliked" : "";
    snprintf(s, sizeof s, "%s%d / %d%s%s%s", player_paused ? "PAUSED   " : "", i + 1, queue_len,
             player_shuffle ? "   Shuffle" : "", rep[player_repeat], mark);
    centred(734, 22, 0, player_paused ? ACCENT : 0xC9C3BA, s);
    gfx_alpha(255);
}

/* the record: the cover turns behind the hole in the middle of it */
static void draw_vinyl(void) {
    static SDL_Texture *record[3], *marks;
    static int rw, rh, mw, mh, missing;
    static double angle;
    static Uint32 last;
    Uint32 now = SDL_GetTicks(), passed = now - last;
    last = now;
    int i = player_index();
    if (i >= 0 && !player_paused && passed < 200) angle = fmod(angle + passed * 0.2, 360);   /* 33 1/3 a minute */
    if (!record[0] && !missing) {
        record[0] = art_file(ren, "record.png", &rw, &rh);
        record[1] = art_file(ren, "record2.png", &rw, &rh);
        record[2] = art_file(ren, "record3.png", &rw, &rh);
        marks = art_file(ren, "record_marks.png", &mw, &mh);
        missing = !record[0];
    }
    box(0, 0, W, H, col[C_RECORD]);
    /* pressed a hair off centre, like a real one: the whole thing wanders once a turn */
    float turn = (float)(angle * 3.14159265 / 180), wx = 2.2f * cosf(turn), wy = 1.6f * sinf(turn);
    SDL_Rect mid = {(W - LABEL_SIZE) / 2, (H - LABEL_SIZE) / 2, LABEL_SIZE, LABEL_SIZE};
    SDL_FRect label = {mid.x + wx, mid.y + wy, mid.w, mid.h};
    SDL_Texture *cover = NULL;
    int cw, ch;
    if (i >= 0) art_get(ren, lib.tracks[queue[i]].path, &cover, &cw, &ch);
    if (cover && art_label()) SDL_RenderCopyExF(ren, art_label(), NULL, &label, angle, NULL, SDL_FLIP_NONE);
    else box(mid.x - 3, mid.y - 3, mid.w + 6, mid.h + 6, 0xFFFFFF);
    if (record[0]) {
        SDL_FRect to = {(W - rw) / 2 + wx, (H - rh) / 2 + wy, rw, rh};
        /* three pictures whose shine breaks differently across the grooves, each fading into the
           next, and a very small sway of the whole shine once a turn */
        double sway = 1.0 * sin(turn), at = angle / 40;
        int one = (int)at % 3, two = (one + 1) % 3;
        SDL_RenderCopyExF(ren, record[one], NULL, &to, sway, NULL, SDL_FLIP_NONE);
        if (record[two]) {
            SDL_SetTextureAlphaMod(record[two], (Uint8)((at - (int)at) * 255));
            SDL_RenderCopyExF(ren, record[two], NULL, &to, sway, NULL, SDL_FLIP_NONE);
            SDL_SetTextureAlphaMod(record[two], 255);
        }
    }
    if (marks) {                                         /* dust and grooves go right round */
        SDL_FRect to = {(W - mw) / 2 + wx, (H - mh) / 2 + wy, mw, mh};
        SDL_RenderCopyExF(ren, marks, NULL, &to, angle, NULL, SDL_FLIP_NONE);
    }
}

/* writing on the cassette: big, and smaller only if that is what it takes to fit */
static void label_line(int baseline, int bold, Uint32 ink, const char *s) {
    int size = 60;
    while (size > 40 && text_width(size, bold, s) > 850) size -= 2;
    text(122, baseline - size * 4 / 5, size, bold, ink, s, 850);
}

/* the cassette: who and what is written on its label, and the reels turn */
static void draw_tape(int black) {
    static SDL_Texture *tape[2], *hub[2];
    static int tw, th, hw, hh, missing;
    static double angle;
    static Uint32 last;
    Uint32 now = SDL_GetTicks(), passed = now - last;
    last = now;
    int i = player_index();
    if (i >= 0 && !player_paused && passed < 200) angle = fmod(angle + 360 - passed * 0.15, 360);
    if (!hub[0] && !missing) {
        tape[0] = art_file(ren, "tape.png", &tw, &th);
        tape[1] = art_file(ren, "tape_black.png", &tw, &th);
        hub[0] = art_file(ren, "hub_l.png", &hw, &hh);
        hub[1] = art_file(ren, "hub_r.png", &hw, &hh);
        missing = !tape[0] || !tape[1] || !hub[0] || !hub[1];
    }
    box(0, 0, W, H, col[C_RECORD]);
    if (tape[black]) SDL_RenderCopy(ren, tape[black], NULL, NULL);
    for (int k = 0; k < 2; k++) {                        /* only the teeth turn */
        SDL_Rect to = {(k ? 755 : 275) - hw / 2, (k ? 359 : 358) - hh / 2, hw, hh};
        if (hub[k]) SDL_RenderCopyEx(ren, hub[k], NULL, &to, angle, NULL, SDL_FLIP_NONE);
    }
    if (i < 0) return;
    const Track *t = &lib.tracks[queue[i]];
    label_line(152, 1, black ? 0xE4E2DE : 0x1C1C1C, t->artist);   /* sitting on the label's two lines */
    label_line(220, 0, black ? 0xE4E2DE : 0x1C1C1C, t->title);
}

static void draw_key(int id, int x, int y, int w, const char *label) {
    int on = !in_results && key == id;
    box(x, y, w, 60, on ? ACCENT : PANEL);
    text(x + (w - text_width(32, 0, label)) / 2, y + 11, 32, 0, on ? BG : WHITE, label, 0);
}

static void draw_song_menu(void) {
    Page *p = PAGE;
    last_press = SDL_GetTicks();
    draw_now();
    shade(0, 0, W, H, 150);
    const int w = 620, x = (W - w) / 2, top = 190;
    box(x, top - 100, w, 100 + 4 * ROW_H + 12, PANEL);
    const Track *t = &lib.tracks[p->arg];
    text(x + 30, top - 86, 34, 1, ACCENT, t->title, w - 60);
    text(x + 30, top - 42, 24, 0, GREY, t->artist, w - 60);
    for (int i = 0; i < 4; i++) {
        const char *title;
        char sub[64];
        int y = top + i * ROW_H;
        row_text(p, i, &title, sub, sizeof sub);
        if (i == p->sel) { box(x + 10, y, w - 20, ROW_H - 4, SELECTED); box(x + 10, y, 6, ROW_H - 4, ACCENT); }
        text(x + 40, y + 17, 36, 0, WHITE, title, w - 80);
    }
}

static void draw_key(int id, int x, int y, int w, const char *label);
static void draw_keys(const char *typed, const char *last) {
    box(28, 92, 464, 66, ACCENT);
    box(31, 95, 458, 60, BG);
    char s[64];
    snprintf(s, sizeof s, "%s_", typed);
    text(48, 104, 38, 0, WHITE, s, 430);
    for (int k = 0; k < KEY_COUNT; k++) {
        char label[2] = {KEYS[k], 0};
        draw_key(k, 28 + k % 7 * 67, 174 + k / 7 * 68, 62, label);
    }
    draw_key(KEY_SPACE, 28, 582, 196, "space");
    draw_key(KEY_DELETE, 229, 582, 129, "delete");
    draw_key(KEY_SEARCH, 363, 582, 129, last);
}

static void draw_naming(void) {
    text(28, 20, 44, 1, ACCENT, PAGE->arg == -2 ? "Save theme" : PAGE->arg < 0 ? "Save EQ" : "New playlist", 0);
    draw_keys(newname, "Save");
    if (PAGE->arg < 0) return;
    const Track *t = &lib.tracks[PAGE->arg];
    text(524, 104, 26, 0, GREY, "THE FIRST SONG IN IT", 0);
    text(526, 148, 36, 0, WHITE, t->title, 476);
    text(526, 192, 24, 0, GREY, t->artist, 476);
}

static void draw_search(void) {
    text(28, 20, 44, 1, ACCENT, "Search", 0);
    draw_keys(query, "Search");
    char s[600];

    text(524, 104, 26, 0, GREY, nfound ? "TOP RESULTS" : *query ? "Nothing found" : "Type to search", 0);
    if (result_sel < result_top) result_top = result_sel;
    if (result_sel >= result_top + 6) result_top = result_sel - 5;
    for (int k = 0; k < 6 && result_top + k < nfound; k++) {
        const Found *f = &found[result_top + k];
        int y = 148 + k * 90;
        if (in_results && result_top + k == result_sel) { box(510, y, 504, 86, SELECTED); box(510, y, 6, 86, ACCENT); }
        const char *title;
        if (f->kind == FOUND_ARTIST) {
            title = lib.artists[f->id].name;
            snprintf(s, sizeof s, "Artist - %d song%s", f->count, plural(f->count));
        } else if (f->kind == FOUND_ALBUM) {
            title = lib.tracks[f->id].album;
            snprintf(s, sizeof s, "Album - %s", lib.artists[artist_of(f->id)].name);
        } else {
            title = lib.tracks[f->id].title;
            snprintf(s, sizeof s, "Song - %s", lib.tracks[f->id].artist);
        }
        int song = f->kind == FOUND_ARTIST
                 ? lib.artists[f->id].first + any_of(lib.artists[f->id].name, lib.artists[f->id].count) : f->id;
        int x = 526;
        if (view_as != VIEW_LIST) {
            draw_thumb(&lib.tracks[song], f->kind == FOUND_ARTIST ? ICON_ARTISTS
                       : f->kind == FOUND_ALBUM ? ICON_ALBUMS : ICON_SONGS, 522, y + 9, THUMB_SIZE);
            x = 606;
        }
        text(x, y + 6, 36, 0, WHITE, title, 1002 - x);
        text(x, y + 50, 24, 0, GREY, s, 1002 - x);
    }
}

static Uint32 mix(Uint32 a, Uint32 b, int percent) {
    Uint32 out = 0;
    for (int s = 0; s < 24; s += 8)
        out |= (Uint32)(((int)(a >> s & 255) * (100 - percent) + (int)(b >> s & 255) * percent) / 100) << s;
    return out;
}

/* the colours along the top, a sample of the app in them, and three sliders for the chosen one */
/* a code for the phone's camera, the same address in words, and what is arriving */
static void draw_phone(void) {
    text(28, 20, 44, 1, ACCENT, "Phone", 0);
    const char *at = web_address();
    if (!*at) {
        text(W / 2 - text_width(40, 0, "No Wi-Fi") / 2, 340, 40, 0, GREY, "No Wi-Fi", 0);
        return;
    }
    static uint8_t code[qrcodegen_BUFFER_LEN_FOR_VERSION(5)];
    static char made[80];
    char url[80];
    snprintf(url, sizeof url, "http://%s/", at);
    if (strcmp(url, made)) {
        uint8_t scratch[qrcodegen_BUFFER_LEN_FOR_VERSION(5)];
        if (!qrcodegen_encodeText(url, scratch, code, qrcodegen_Ecc_MEDIUM, 1, 5, qrcodegen_Mask_AUTO, true)) return;
        snprintf(made, sizeof made, "%s", url);
    }
    int n = qrcodegen_getSize(code), dot = 500 / (n + 8), side = dot * (n + 8), x0 = (W - side) / 2, y0 = 90;
    box(x0, y0, side, side, 0xFFFFFF);                   /* black on white, whatever the theme */
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            if (qrcodegen_getModule(code, x, y)) box(x0 + (x + 4) * dot, y0 + (y + 4) * dot, dot, dot, 0x000000);
    text(W / 2 - text_width(34, 0, at) / 2, y0 + side + 16, 34, 0, WHITE, at, 0);

    WebStatus s;
    web_status(&s);
    if (s.receiving) {
        text(62, 672, 28, 0, WHITE, s.name, W - 124);
        box(62, 718, W - 124, 10, PANEL);
        box(62, 718, (int)((W - 124) * (s.total ? (double)s.done / s.total : 0)), 10, ACCENT);
    } else if (s.added) {
        char line[40];
        snprintf(line, sizeof line, "%d %s added", s.added, s.added == 1 ? "song" : "songs");
        text(W / 2 - text_width(32, 0, line) / 2, 684, 32, 0, ACCENT, line, 0);
    }
}

static void draw_editor(void) {
    text(28, 20, 44, 1, ACCENT, "Edit theme", 0);
    const char *what = THEME_LABEL[edit_color];
    text(W - 28 - BATTERY_W - text_width(34, 0, what), 28, 34, 0, WHITE, what, 0);
    for (int k = 0; k < THEME_COLORS; k++) {
        int x = 28 + k * 140;
        if (k == edit_color) box(x - 6, 84, 140, 80, ACCENT);
        box(x - 2, 88, 132, 72, GREY);
        box(x, 90, 128, 68, draft[k]);
    }
    box(28, 188, 640, 78, BG);
    text(52, 193, 32, 0, WHITE, "Song title", 0);
    text(52, 234, 22, 0, GREY, "Artist - Album", 0);
    box(28, 266, 640, 78, SELECTED);
    box(28, 266, 6, 78, ACCENT);
    text(52, 271, 32, 0, WHITE, "Selected song", 0);
    text(52, 312, 22, 0, GREY, "Artist - Album", 0);
    box(28, 352, 640, 78, PANEL);
    text(52, 357, 32, 0, WHITE, "Playing now", 0);
    text(52, 398, 22, 0, GREY, "Artist - Album", 0);
    box(28, 426, 640, 4, SELECTED);
    box(28, 426, 260, 4, ACCENT);
    box(692, 188, 304, 242, GREY);
    box(694, 190, 300, 238, col[C_RECORD]);
    static const int radius[] = {100, 36, 6};            /* a little record on its background */
    const Uint32 ink[] = {0x101010, COVER_GREY, col[C_RECORD]};
    for (int d = 0; d < 3; d++)
        for (int r = radius[d], dy = -r; dy <= r; dy++) {
            int half = (int)sqrt((double)(r * r - dy * dy));
            box(844 - half, 309 + dy, half * 2, 1, ink[d]);
        }

    static const char *name[] = {"Color", "Strength", "Brightness"};
    for (int s = 0; s < 3; s++) {
        int y = 462 + s * 84, v = hsv[edit_color][s], max = s ? 100 : 359;
        if (s == edit_slider) { box(12, y, W - 24, 76, SELECTED); box(12, y, 6, 76, ACCENT); }
        text(40, y + 22, 28, 0, WHITE, name[s], 0);
        const int left = 250, wide = 700;
        for (int x = 0; x < wide; x += 4) {              /* what each position would give */
            int t[3] = {hsv[edit_color][0], hsv[edit_color][1], hsv[edit_color][2]};
            t[s] = x * max / (wide - 4);
            if (!s) t[1] = t[2] = 90;
            box(left + x, y + 24, 4, 28, from_hsv(t));
        }
        int x = left + v * (wide - 4) / max;
        box(x - 6, y + 12, 16, 52, BG);
        box(x - 3, y + 15, 10, 46, WHITE);
    }
}

static void draw_equalizer(void) {
    char s[160];
    text(28, 20, 44, 1, ACCENT, "EQ", 0);
    box(W - 130, 24, 102, 42, eq_on() ? ACCENT : PANEL);
    text(W - 79 - text_width(28, 1, eq_on() ? "ON" : "OFF") / 2, 29, 28, 1, eq_on() ? BG : GREY,
         eq_on() ? "ON" : "OFF", 0);

    snprintf(s, sizeof s, "Preset: %s", eq_preset_name());
    text(28, 84, 30, 0, WHITE, s, 380);
    snprintf(s, sizeof s, "Headphones: %s", eq_headphones_name());
    text(420, 84, 30, 0, WHITE, s, W - 448);

    /* what it all adds up to, from 20 Hz to 20 kHz */
    box(28, 130, W - 56, 170, PANEL);
    box(28, 215, W - 56, 1, SELECTED);
    for (int x = 0; x < W - 60; x++) {
        double db = eq_response(20 * pow(1000, x / (double)(W - 61)));
        int y = 215 - (int)(db * 5);
        if (y < 132) y = 132;
        if (y > 296) y = 296;
        box(30 + x, y - 2, 2, 4, eq_on() ? ACCENT : GREY);
    }

    const int top = 350, span = 240, mid = top + span / 2;
    for (int i = 0; i <= EQ_SLIDERS; i++) {          /* the preamp stands first, on the left */
        int x = i == EQ_PREAMP ? 46 : 136 + i * 72 + (i >= EQ_BANDS ? 24 : 0), v = eq_value(i), sel = i == slider;
        int y = mid - v * (span / 2) / EQ_MAX;
        if (sel) box(x - 34, top - 40, 68, span + 108, SELECTED);
        snprintf(s, sizeof s, "%+d", v);
        if (!v) snprintf(s, sizeof s, "0");
        text(x - text_width(24, 0, s) / 2, top - 32, 24, 0, sel ? ACCENT : GREY, s, 0);
        box(x - 3, top, 6, span, mix(PANEL, GREY, 35));
        box(x - 3, v > 0 ? y : mid, 6, abs(y - mid), eq_on() ? ACCENT : GREY);
        box(x - 20, y - 7, 40, 14, sel ? ACCENT : WHITE);
        text(x - text_width(24, 0, eq_label(i)) / 2, top + span + 28, 24, 0, sel ? WHITE : GREY, eq_label(i), 0);
    }
}

/* ---------- learning the buttons, so nothing depends on the firmware's numbering ---------- */
static void save_buttons(void) {
    FILE *f = fopen("buttons.cfg", "w");
    if (!f) return;
    for (int i = 0; i < BUTTONS; i++) fprintf(f, "%d\n", map[i]);
    fclose(f);
}
static void load_buttons(void) {
    FILE *f = fopen("buttons.cfg", "r");
    if (!f) return;
    while (learned < BUTTONS && fscanf(f, "%d", &map[learned]) == 1) learned++;
    fclose(f);
    if (learned < NEEDED) learned = 0;   /* a file from an older build only asks for the extras */
}

/* code is a button number, or 100 and up for a trigger that reports as an axis */
static void press(int code, int down) {
    if (learned < BUTTONS) {
        static Uint32 last;              /* one trigger may report twice */
        if (!down || (last && SDL_GetTicks() - last < 300)) return;
        int value = code;
        for (int i = 0; i < learned; i++) {
            if (map[i] != code) continue;
            if (learned < NEEDED || i != B) return;
            value = -1;                  /* B skips an extra button */
        }
        printf("%s = %d\n", NAME[learned], value);
        map[learned++] = value;
        last = SDL_GetTicks();
        if (learned == BUTTONS) save_buttons();
        return;
    }
    for (int a = 0; a < BUTTONS; a++) {
        if (map[a] != code) continue;
        held[a] = down;
        if (held[SELECT] && held[START] && !dark) quit = 1;
        else if (down) act(a);
    }
}

#ifdef BRICK_TEST
/* desktop testing only: replay a list of button presses and save screenshots */
static void run_script(void) {
    static FILE *f;
    static Uint32 resume;
    if (!f && !(f = fopen(getenv("BRICKPLAYER_SCRIPT"), "r"))) exit(2);
    if (SDL_GetTicks() < resume) return;
    char cmd[16], arg[256];
    if (fscanf(f, "%15s %255s", cmd, arg) != 2) { quit = 1; return; }
    resume = SDL_GetTicks() + 60;
    if (!strcmp(cmd, "wait")) resume = SDL_GetTicks() + (Uint32)atoi(arg);
    if (!strcmp(cmd, "volkey")) volume_poke();
    if (!strcmp(cmd, "press"))
        for (int a = 0; a <= RIGHT; a++) if (!strcmp(arg, NAME[a])) act(a);
    if (!strcmp(cmd, "hat")) {                           /* up, down or off */
        SDL_Event h = {0};
        h.type = SDL_JOYHATMOTION;
        h.jhat.value = !strcmp(arg, "up") ? SDL_HAT_UP : !strcmp(arg, "down") ? SDL_HAT_DOWN : SDL_HAT_CENTERED;
        SDL_PushEvent(&h);
    }
    if (!strcmp(cmd, "stick")) {                         /* left, right, up, down or off */
        SDL_Event s = {0};
        s.type = SDL_JOYAXISMOTION;
        s.jaxis.axis = !strcmp(arg, "up") || !strcmp(arg, "down") ? 1 : 0;
        s.jaxis.value = !strcmp(arg, "up") || !strcmp(arg, "left") ? -30000 : !strcmp(arg, "off") ? 0 : 30000;
        SDL_PushEvent(&s);
        if (!strcmp(arg, "off")) { s.jaxis.axis = 1; SDL_PushEvent(&s); }
    }
    if (!strcmp(cmd, "down")) press(atoi(arg), 1);       /* a button held, by number */
    if (!strcmp(cmd, "up")) press(atoi(arg), 0);
    if (!strcmp(cmd, "raw")) { press(atoi(arg), 1); press(atoi(arg), 0); }
    if (!strcmp(cmd, "shot")) {
        SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ARGB8888);
        SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
        SDL_SaveBMP(s, arg);
        SDL_FreeSurface(s);
    }
    if (!strcmp(cmd, "state"))
        printf("state %s: index %d pos %d queue %d shuffle %d\n", arg, player_index(), player_position(),
               queue_len, player_shuffle);
}
#endif

static SDL_atomic_t loaded;
static int load_thread(void *unused) {
    (void)unused;
    library_load(&lib, "library.cache");
    SDL_AtomicSet(&loaded, 1);
    return 0;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    struct utsname u;
    if (!uname(&u)) printf("BrickPlayer test 49 on %s %s %s\n", u.sysname, u.release, u.machine);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK)) {
        printf("SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("BrickPlayer", 0, 0, W, H, SDL_WINDOW_FULLSCREEN_DESKTOP);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    ren = win ? SDL_CreateRenderer(win, -1, 0) : NULL;
    if (!ren) { printf("video: %s\n", SDL_GetError()); SDL_Quit(); return 1; }
    SDL_RenderSetLogicalSize(ren, W, H);
    SDL_ShowCursor(SDL_DISABLE);
    if (!gfx_init(ren, "DejaVuSans.ttf", "DejaVuSans-Bold.ttf")) { puts("font files missing"); return 1; }
    for (int i = 0; i < SDL_NumJoysticks(); i++) SDL_JoystickOpen(i);
    load_buttons();
    eq_init("headphones", "eq.cfg");
    theme_init();
    static const char *menu_names[M_COUNT];
    for (int i = 0; i < M_COUNT; i++) menu_names[i] = MENU[i].name;
    menu_init(menu_names, M_COUNT, "menu.cfg");
    web_start();
    player_init(&lib);
    FILE *cfg = fopen("settings.cfg", "r");
    if (cfg) {
        int g;
        if (fscanf(cfg, "replaygain %d", &g) == 1 && g >= 0 && g <= 2) player_gain = g;
        if (fscanf(cfg, " lights %d", &g) == 1) lights_music = g != 0;
        if (fscanf(cfg, " view %d", &g) == 1 && g >= VIEW_LIST && g <= VIEW_BOTH) view_as = g;
        fclose(cfg);
    }
    wave_start();
    thumb_start();
    volume_start();
    art_seed = (Uint32)SDL_GetPerformanceCounter();
    SDL_Thread *loader = SDL_CreateThread(load_thread, "library", NULL);

    int recent_loaded = 0;
    int hat = 0, stick = 0, stick_x = 0, stick_y = 0, down_count = 0, axis_down[16] = {0};
    Uint32 repeat_at = 0, two_since = 0, seek_at = 0, hat_since = 0, jump_at = 0;
    while (!quit) {
        /* music is taken while the Phone screen is open, or behind whatever is on top of it */
        int phone = 0, listed = SDL_AtomicGet(&loaded);
        for (int i = 1; i <= depth; i++) phone |= stack[i].view == PHONE;
        web_allow(phone && listed ? lib.nroots ? lib.roots[0] : "/userdata/music" : NULL);
        if (!phone && listed) {                          /* left it: read in what arrived */
            WebStatus s;
            web_status(&s);
            if (s.added && !s.receiving) { web_added_seen(); rescan = 1; }
        }
        if (rescan) {                                    /* start over with a fresh library */
            player_set(NULL, 0, 0);                      /* song numbers are about to change */
            SDL_WaitThread(loader, NULL);
            pop_to(0);
            stack[0].sel = stack[0].top = 0;
            if (rescan == 2) { remove("library.cache"); thumb_forget(); }
            memset(&lib, 0, sizeof lib);
            SDL_AtomicSet(&loaded, 0);
            SDL_AtomicSet(&lib_progress, 0);
            rescan = nrecent = recent_loaded = nfound = 0;
            query[0] = 0;
            loader = SDL_CreateThread(load_thread, "library", NULL);
        }
        int ready = SDL_AtomicGet(&loaded);
        volume_watch(!dark && ready && PAGE->view == NOW);
        static int prepared;                             /* once for each time the library is read */
        if (!ready) prepared = 0;
        else if (!prepared) { prepare_covers(); prepared = 1; }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) quit = 1;
            else if (e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP) {
                int down = e.type == SDL_JOYBUTTONDOWN;
                down_count += down ? 1 : down_count ? -1 : 0;
                if (ready) press(e.jbutton.button, down);
            } else if (e.type == SDL_JOYAXISMOTION && e.jaxis.axis < 2) {
                /* the left stick works like the d-pad (the Brick's d-pad does too in its analog mode) */
                if (e.jaxis.axis == 0) stick_x = e.jaxis.value; else stick_y = e.jaxis.value;
                int ax = abs(stick_x), ay = abs(stick_y), on = stick ? 9000 : 18000;   /* easier to hold than to start */
                int now = ax < on && ay < on ? 0
                        : ax >= ay ? (stick_x < 0 ? LEFT : RIGHT) : (stick_y < 0 ? UP : DOWN);
                if (now && ax >= on && ay >= on && PAGE->view == NOW) now = stick;   /* a rolled thumb must not rate a song */
                if (now != stick) {
                    stick = now;
                    if (ready && learned == BUTTONS && stick && !hat) {
                        act(stick);
                        hat_since = SDL_GetTicks();
                        repeat_at = hat_since + 400;
                    }
                }
            } else if (e.type == SDL_JOYAXISMOTION && e.jaxis.axis < 16) {
                /* L2 and R2 may be triggers: pressed means well away from where they rest */
                int n = e.jaxis.axis;
                Sint16 rest = 0;
                SDL_JoystickGetAxisInitialState(SDL_JoystickFromInstanceID(e.jaxis.which), n, &rest);
                int away = abs(e.jaxis.value - rest);
                int down = axis_down[n] ? away > 8000 : away > 20000;
                if (down != axis_down[n]) {
                    axis_down[n] = down;
                    if (ready) press(100 + n, down);
                }
            } else if (e.type == SDL_JOYHATMOTION) {
                int diagonal = e.jhat.value & (e.jhat.value - 1);
                hat = diagonal && PAGE->view == NOW ? 0 :      /* a rolled thumb must not rate a song */
                      e.jhat.value & SDL_HAT_UP ? UP : e.jhat.value & SDL_HAT_DOWN ? DOWN :
                      e.jhat.value & SDL_HAT_LEFT ? LEFT : e.jhat.value & SDL_HAT_RIGHT ? RIGHT : 0;
                if (ready && learned == BUTTONS && hat) { act(hat); hat_since = SDL_GetTicks(); repeat_at = hat_since + 400; }
            }
        }
        int dir = hat ? hat : stick;
        if (ready && learned == BUTTONS && dir && !dark && SDL_GetTicks() > repeat_at &&
            PAGE->view != NOW) {                       /* holding must not rate or skip song after song */
            /* holding the d-pad keeps scrolling; held longer in a long list, it goes a letter
               (or a screenful) at a time */
            int fast = (dir == UP || dir == DOWN) && is_list(PAGE->view) && rows(PAGE) > 30 &&
                       SDL_GetTicks() - hat_since > HOLD_FAST;
            act(fast ? dir == UP ? L1 : R1 : dir);
            repeat_at = SDL_GetTicks() + (fast ? 200 : 60);
        }
        int jump = ready && !dark && is_list(PAGE->view) ? held[L1] ? L1 : held[R1] ? R1 : 0 : 0;
        if (!jump) jump_at = 0;                          /* holding L1 or R1 keeps jumping */
        else if (!jump_at) jump_at = SDL_GetTicks() + 400;
        else if (SDL_GetTicks() > jump_at) { act(jump); jump_at = SDL_GetTicks() + 200; }
        int seek = ready && (dark ? held[B] : PAGE->view == NOW) ? held[L1] ? L1 : held[R1] ? R1 : 0 : 0;
        if (!seek) seek_at = 0;                          /* holding L1 or R1 keeps winding */
        else if (!seek_at) seek_at = SDL_GetTicks() + 400;
        else if (SDL_GetTicks() > seek_at) { act(seek); seek_at = SDL_GetTicks() + 150; }
        if (down_count < 2 || dark) two_since = 0;
        else if (!two_since) two_since = SDL_GetTicks();
        else if (SDL_GetTicks() - two_since > 3000) quit = 1;

        lights_update(dark, lights_music && !player_paused && player_index() >= 0 ? player_level() : -1);

        if (ready) {
            if (!recent_loaded) { load_recent(); recent_loaded = 1; }
            player_feed();
            note_played();
        }

        if (!dark) {
            if (PAGE->view == THEME_EDIT || (PAGE->view == NAMING && PAGE->arg == -2))
                memcpy(col, draft, sizeof col);          /* the one being made, as a preview */
            else {
                Theme t = theme_get(theme_active());
                memcpy(col, t.c, sizeof col);
            }
            box(0, 0, W, H, BG);
            char line[64];
            if (!ready) {
                text(40, 300, 48, 1, ACCENT, "Reading your music", 0);
                snprintf(line, sizeof line, "%d songs", SDL_AtomicGet(&lib_progress));
                text(40, 380, 34, 0, WHITE, line, 0);
                text(40, 440, 28, 0, GREY, "The first time takes longest.", 0);
            } else if (learned < BUTTONS) {
                text(40, 260, 34, 0, GREY, "Setting up buttons", 0);
                snprintf(line, sizeof line, "Press %s", NAME[learned]);
                text(40, 320, 96, 1, WHITE, line, 0);
                if (learned >= NEEDED) {
                    static const char *ask[] = {"Press L2", "Press R2", "Press the front button for EQ",
                                                "Press the front button for Now Playing",
                                                "Press the front button for the Home menu"};
                    box(0, 300, W, 140, BG);
                    text(40, 330, 44, 1, WHITE, ask[learned - NEEDED], W - 80);
                    text(40, 420, 28, 0, GREY, "If it does nothing, press B to skip it.", 0);
                }
            } else if (PAGE->view == NOW) { if (deck == 1) draw_vinyl(); else if (deck) draw_tape(deck == 3); else draw_now(); }
            else if (PAGE->view == SEARCH) draw_search();
            else if (PAGE->view == EQUALIZER) draw_equalizer();
            else if (PAGE->view == SONG_MENU) draw_song_menu();
            else if (PAGE->view == NAMING) draw_naming();
            else if (PAGE->view == THEME_EDIT) draw_editor();
            else if (PAGE->view == PHONE) draw_phone();
            else {
                draw_list();
                if (PAGE->letters && SDL_GetTicks() < jumped_until) {
                    char one[2] = {(char)jumped, 0};
                    box(W / 2 - 80, H / 2 - 80, 160, 160, ACCENT);
                    text(W / 2 - text_width(90, 1, one) / 2, H / 2 - 56, 90, 1, BG, one, 0);
                }
            }
            if (ready && PAGE->view != NOW) {                /* beside the EQ's ON button, else in the corner */
                battery_check();
                draw_battery(PAGE->view == EQUALIZER ? W - 150 : W - 24);
            }
            if (ready && PAGE->view == NOW) draw_volume();
            if (ready) draw_word();
            if (ready && SDL_GetTicks() < toast_until) {
                box(0, H - 58, W, 58, ACCENT);
                text(28, H - 46, 30, 1, BG, toast, 0);
            }
#ifdef BRICK_TEST
            if (ready) run_script();
#endif
            SDL_RenderPresent(ren);
        }
#ifdef BRICK_TEST
        else if (ready) run_script();
#endif
        SDL_Delay(dark ? 80 : deck && PAGE->view == NOW ? 16 : 30);   /* smoother while things turn */
    }

    if (dark) screen_on();
    lights_update(0, -1);                                /* leave the lights as they were */
    if (!SDL_AtomicGet(&loaded)) { puts("quit while loading"); exit(0); }
    SDL_WaitThread(loader, NULL);
    player_close();
    wave_stop();
    thumb_stop();
    volume_stop();
    web_stop();
    SDL_Quit();
    puts("bye");
    return 0;
}

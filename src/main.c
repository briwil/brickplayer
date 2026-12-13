/* BrickPlayer - test build 4: equalizer, headphone correction, more buttons. */
#include "art.h"
#include "eq.h"
#include "gfx.h"
#include "library.h"
#include "player.h"
#include "screen.h"
#include "search.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>

#define BG 0x131211
#define PANEL 0x1F1D1B
#define SELECTED 0x3A3026
#define ACCENT 0xF0A948
#define WHITE 0xF4F1EC
#define GREY 0x9A948C
#define ROWS 7
#define ROW_H 78
#define LIST_TOP 88

/* the first BUTTONS actions are physical buttons that get learned; the rest are the d-pad.
   Those from L2 on are extras, which can be skipped. */
enum { A, B, X, Y, SELECT, START, L1, R1, L2, R2, FN_EQ, FN_PLAYING, FN_HOME, BUTTONS,
       UP = BUTTONS, DOWN, LEFT, RIGHT };
#define NEEDED L2
static const char *NAME[] = {"A", "B", "X", "Y", "SELECT", "START", "L1", "R1", "L2", "R2",
                             "FN_EQ", "FN_PLAYING", "FN_HOME", "UP", "DOWN", "LEFT", "RIGHT"};

enum { HOME, ARTISTS, ALBUMS, SONGS, PLAYLISTS, PLAYLIST, QUEUE, NOW, SEARCH, EQUALIZER };
typedef struct { int view, sel, top, arg, arg2; } Page;

static Library lib;
static Page stack[8] = {{HOME, 0, 0, 0, 0}};
static int depth;
static Group albums[2048];
static int nalbums;
static int map[BUTTONS], learned, quit, dark, held[BUTTONS];
static int slider;
static char toast[96];
static Uint32 toast_until, last_press;

#define PAGE (&stack[depth])

static SDL_Renderer *ren;

/* ---------- search state ---------- */
#define KEY_COUNT 42
static const char KEYS[] = "abcdefghijklmnopqrstuvwxyz0123456789'-&.,!";
enum { KEY_SPACE = KEY_COUNT, KEY_DELETE, KEY_SEARCH };
static char query[25];
static Found found[MAX_FOUND];
static int nfound, key, in_results, result_sel, result_top;

/* ---------- what is on each screen ---------- */
static const char *plural(int n) { return n == 1 ? "" : "s"; }

static int rows(const Page *p) {
    switch (p->view) {
    case HOME: return 8;
    case ARTISTS: return lib.nartists;
    case ALBUMS: return nalbums + 1;                     /* "All songs" first */
    case SONGS: return p->arg2;
    case PLAYLISTS: return lib.nlists;
    case PLAYLIST: return lib.lists[p->arg].count;
    case QUEUE: return queue_len;
    }
    return 0;
}

static void open_page(int view, int arg, int arg2) {
    if (view == NOW || view == EQUALIZER)            /* go back to it rather than stacking another */
        for (int i = 1; i <= depth; i++) if (stack[i].view == view) { depth = i; return; }
    if (depth == 7) return;
    stack[++depth] = (Page){view, 0, 0, arg, arg2};
    if (view == ALBUMS) nalbums = library_albums(&lib, arg, albums, 2048);
    if (view == QUEUE && player_index() >= 0) PAGE->sel = player_index();
}

static void row_text(const Page *p, int i, const char **title, char *sub, size_t n) {
    static const char *menu[] = {"Now Playing", "Artists", "Playlists", "Queue", "Search", "Equalizer",
                                 "ReplayGain", "Set up buttons again"};
    static const char *gain[] = {"Off", "Song by song", "By album"};
    sub[0] = 0;
    *title = "";
    if (p->view == HOME) {
        *title = menu[i];
        if (i == 1) snprintf(sub, n, "%d artist%s, %d song%s", lib.nartists, plural(lib.nartists), lib.ntracks, plural(lib.ntracks));
        if (i == 2) snprintf(sub, n, "%d playlist%s", lib.nlists, plural(lib.nlists));
        if (i == 3) snprintf(sub, n, "%d song%s", queue_len, plural(queue_len));
        if (i == 5) snprintf(sub, n, "%s", eq_on() ? eq_preset_name() : "Off");
        if (i == 6) snprintf(sub, n, "%s", gain[player_gain]);
    } else if (p->view == ARTISTS) {
        *title = lib.artists[i].name;
        snprintf(sub, n, "%d song%s", lib.artists[i].count, plural(lib.artists[i].count));
    } else if (p->view == ALBUMS) {
        if (!i) { *title = "All songs"; snprintf(sub, n, "%d song%s", lib.artists[p->arg].count, plural(lib.artists[p->arg].count)); return; }
        const Group *al = &albums[i - 1];
        *title = al->name;
        int year = lib.tracks[al->first].year;
        if (year) snprintf(sub, n, "%d - %d song%s", year, al->count, plural(al->count));
        else snprintf(sub, n, "%d song%s", al->count, plural(al->count));
    } else if (p->view == PLAYLISTS) {
        *title = lib.lists[i].name;
        snprintf(sub, n, "%d of %d songs found", lib.lists[i].count, lib.lists[i].total);
    } else {
        int id = p->view == SONGS ? p->arg + i : p->view == PLAYLIST ? lib.lists[p->arg].ids[i] : queue[i];
        const Track *t = &lib.tracks[id];
        *title = t->title;
        snprintf(sub, n, "%d:%02d  %s - %s", t->seconds / 60, t->seconds % 60, t->artist, t->album);
    }
}

/* the songs a row stands for; the caller frees the result */
static int *row_songs(const Page *p, int i, int *n) {
    int first = -1;
    const int *ids = NULL;
    *n = 0;
    if (p->view == ARTISTS) { first = lib.artists[i].first; *n = lib.artists[i].count; }
    else if (p->view == ALBUMS && !i) { first = lib.artists[p->arg].first; *n = lib.artists[p->arg].count; }
    else if (p->view == ALBUMS) { first = albums[i - 1].first; *n = albums[i - 1].count; }
    else if (p->view == SONGS) { first = p->arg + i; *n = 1; }
    else if (p->view == PLAYLISTS) { ids = lib.lists[i].ids; *n = lib.lists[i].count; }
    else if (p->view == PLAYLIST) { ids = lib.lists[p->arg].ids + i; *n = 1; }
    int *out = malloc(sizeof *out * (size_t)(*n + 1));
    for (int k = 0; k < *n; k++) out[k] = ids ? ids[k] : first + k;
    return out;
}

static void save_settings(void) {
    FILE *f = fopen("settings.cfg", "w");
    if (!f) return;
    fprintf(f, "replaygain %d\n", player_gain);
    fclose(f);
}

static void select_row(void) {
    Page *p = PAGE;
    if (!rows(p)) return;
    if (p->view == HOME) {
        if (p->sel == 0 && queue_len) open_page(NOW, 0, 0);
        if (p->sel == 1) open_page(ARTISTS, 0, 0);
        if (p->sel == 2) open_page(PLAYLISTS, 0, 0);
        if (p->sel == 3) open_page(QUEUE, 0, 0);
        if (p->sel == 4) open_page(SEARCH, 0, 0);
        if (p->sel == 5) open_page(EQUALIZER, 0, 0);
        if (p->sel == 6) { player_set_gain((player_gain + 1) % 3); save_settings(); }
        if (p->sel == 7) { learned = 0; memset(held, 0, sizeof held); }
    } else if (p->view == ARTISTS) open_page(ALBUMS, p->sel, 0);
    else if (p->view == ALBUMS) {
        const Group *g = p->sel ? &albums[p->sel - 1] : &lib.artists[p->arg];
        open_page(SONGS, g->first, g->count);
    } else if (p->view == PLAYLISTS) open_page(PLAYLIST, p->sel, 0);
    else if (p->view == QUEUE) { player_jump(p->sel); open_page(NOW, 0, 0); }
    else {                                               /* a song: play its whole list from here */
        int n = p->view == SONGS ? p->arg2 : lib.lists[p->arg].count;
        int *ids = malloc(sizeof *ids * (size_t)n);
        for (int i = 0; i < n; i++) ids[i] = p->view == SONGS ? p->arg + i : lib.lists[p->arg].ids[i];
        player_set(ids, n, p->sel);
        free(ids);
        open_page(NOW, 0, 0);
    }
}

static void show_toast(int count) {
    snprintf(toast, sizeof toast, "Added %d %s to the queue", count, count == 1 ? "song" : "songs");
    toast_until = SDL_GetTicks() + 1800;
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
    if (f->kind == FOUND_ARTIST) open_page(ALBUMS, f->id, 0);
    else if (f->kind == FOUND_ALBUM) open_page(SONGS, f->id, f->count);
    else {                                               /* play the matching songs from here */
        int ids[MAX_FOUND], n = 0, start = 0;
        for (int i = 0; i < nfound; i++) {
            if (found[i].kind != FOUND_SONG) continue;
            if (i == result_sel) start = n;
            ids[n++] = found[i].id;
        }
        player_set(ids, n, start);
        open_page(NOW, 0, 0);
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
            player_add(ids, f->count);
            free(ids);
            show_toast(f->count);
        }
        return;
    }
    int row = key < KEY_COUNT ? key / 7 : 6;
    int col = key < KEY_COUNT ? key % 7 : key == KEY_SPACE ? 1 : key == KEY_DELETE ? 3 : 5;
    if (a == B) {
        if (!*query) { depth--; return; }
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

/* L1 / R1: jump to the previous or next first letter */
static int letter(const char *s) {
    if (!strncasecmp(s, "the ", 4)) s += 4;
    int c = toupper((unsigned char)*s);
    return c >= 'A' && c <= 'Z' ? c : '#';
}
static void jump_letter(int dir) {
    Page *p = PAGE;
    int n = rows(p);
    if (p->view != ARTISTS) { p->sel += dir * ROWS; }
    else if (n) {
        int i = p->sel, l = letter(lib.artists[i].name);
        while (i + dir >= 0 && i + dir < n && letter(lib.artists[i].name) == l) i += dir;
        if (dir < 0) while (i > 0 && letter(lib.artists[i - 1].name) == letter(lib.artists[i].name)) i--;
        p->sel = i;
    }
}

static void act(int a) {
    Page *p = PAGE;
    last_press = SDL_GetTicks();
    if (dark) {                                          /* L1/R1 skip songs without waking */
        if (a == L1) player_skip(-1);
        else if (a == R1) player_skip(1);
        else if (a == L2) player_seek(-10);
        else if (a == R2) player_seek(10);
        else { screen_on(); dark = 0; }
        return;
    }
    if (a == L2) { player_seek(-10); return; }
    if (a == R2) { player_seek(10); return; }
    if (a == FN_HOME) { depth = 0; return; }
    if (a == FN_PLAYING) { if (queue_len) open_page(NOW, 0, 0); return; }
    if (a == FN_EQ) {
        if (p->view == EQUALIZER) depth--;
        else open_page(EQUALIZER, 0, 0);
        return;
    }
    if (p->view == SEARCH && a != SELECT) { search_act(a); return; }   /* here Y means "to results" */
    if (a == Y) { screen_off(); dark = 1; return; }
    if (a == B) { if (depth) depth--; return; }
    if (a == START) { if (queue_len) open_page(NOW, 0, 0); return; }
    if (p->view == EQUALIZER) {
        if (a == LEFT) slider = (slider + EQ_SLIDERS - 1) % EQ_SLIDERS;
        else if (a == RIGHT) slider = (slider + 1) % EQ_SLIDERS;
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
        else if (a == LEFT) player_seek(-10);
        else if (a == RIGHT) player_seek(10);
        else if (a == L1) player_skip(-1);
        else if (a == R1) player_skip(1);
        else if (a == X) player_toggle_shuffle();
        else if (a == SELECT) player_next_repeat();
        else if (a == UP || a == DOWN) open_page(QUEUE, 0, 0);
        return;
    }
    if (a == SELECT) {
        if (p->view != SEARCH) { in_results = 0; open_page(SEARCH, 0, 0); }
        return;
    }
    int n = rows(p);
    if (a == UP) p->sel = p->sel ? p->sel - 1 : n - 1;
    else if (a == DOWN) p->sel = p->sel + 1 < n ? p->sel + 1 : 0;
    else if (a == LEFT) p->sel -= ROWS;
    else if (a == RIGHT) p->sel += ROWS;
    else if (a == L1) jump_letter(-1);
    else if (a == R1) jump_letter(1);
    else if (a == A) select_row();
    else if (a == X && n && p->view != HOME && p->view != QUEUE) {
        int count, *ids = row_songs(p, p->sel, &count);
        player_add(ids, count);
        free(ids);
        show_toast(count);
    }
    p = PAGE;
    n = rows(p);
    if (p->sel >= n) p->sel = n - 1;
    if (p->sel < 0) p->sel = 0;
}

/* ---------- drawing ---------- */
static void hints(const char *const *h, int n) {
    box(0, H - 62, W, 62, PANEL);
    int x = 20;
    for (int i = 0; i < n; i += 2) {
        int w = text_width(24, 1, h[i]) + 22;
        if (w < 38) w = 38;
        box(x, H - 50, w, 38, SELECTED);
        text(x + (w - text_width(24, 1, h[i])) / 2, H - 45, 24, 1, ACCENT, h[i], 0);
        x += w + 8;
        text(x, H - 46, 28, 0, WHITE, h[i + 1], 0);
        x += text_width(28, 0, h[i + 1]) + 26;
    }
}

static void draw_list(void) {
    Page *p = PAGE;
    static const char *heading[] = {"BrickPlayer", "Artists", "", "Songs", "Playlists", "", "Queue"};
    const char *head = heading[p->view];
    if (p->view == ALBUMS) head = lib.artists[p->arg].name;
    if (p->view == PLAYLIST) head = lib.lists[p->arg].name;
    text(28, 20, 44, 1, ACCENT, head, W - 250);
    char num[32];
    int n = rows(p);
    if (n && p->view != HOME) {
        snprintf(num, sizeof num, "%d / %d", p->sel + 1, n);
        text(W - 28 - text_width(28, 0, num), 32, 28, 0, GREY, num, 0);
    }
    if (p->sel < p->top) p->top = p->sel;
    if (p->sel >= p->top + ROWS) p->top = p->sel - ROWS + 1;
    for (int k = 0; k < ROWS && p->top + k < n; k++) {
        int i = p->top + k, y = LIST_TOP + k * ROW_H;
        const char *title;
        char sub[256];
        row_text(p, i, &title, sub, sizeof sub);
        if (i == p->sel) { box(12, y, W - 24, ROW_H - 4, SELECTED); box(12, y, 6, ROW_H - 4, ACCENT); }
        int now = p->view == QUEUE && i == player_index();
        text(34, y + (sub[0] ? 3 : 17), 38, 0, now ? ACCENT : WHITE, title, W - 70);
        if (sub[0]) text(34, y + 45, 24, 0, GREY, sub, W - 70);
    }
    if (!n) {
        const char *why = p->view == PLAYLISTS ? "No .m3u8 files in your music folder yet" : "Nothing here yet";
        text(34, 120, 34, 0, GREY, why, W - 60);
    }
    int i = player_index();
    if (i >= 0) {
        const Track *t = &lib.tracks[queue[i]];
        char line[600];
        snprintf(line, sizeof line, "%s %s - %s", player_paused ? "Paused:" : "Playing:", t->title, t->artist);
        text(28, H - 62 - 46, 28, 0, ACCENT, line, W - 56);
    }
    const char *h[] = {"A", "Open", "B", "Back", "X", "Queue", "Y", "Dark", "START", "Playing",
                       "SELECT", "Search"};
    hints(h, p->view == HOME ? 2 : 12);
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
        const char *h[] = {"A", "Play", "B", "Back"};
        hints(h, 4);
        return;
    }
    const Track *t = &lib.tracks[queue[i]];
    SDL_Texture *cover;
    int cw, ch;
    art_get(ren, t->path, &cover, &cw, &ch);
    if (cover) {                                         /* edge to edge, trimming what overhangs */
        int w = W, h = ch * W / cw;
        if (h < H) { h = H; w = cw * H / ch; }
        SDL_Rect r = {(W - w) / 2, (H - h) / 2, w, h};
        SDL_RenderCopy(ren, cover, NULL, &r);
    } else {
        centred(300, 40, 0, GREY, "No cover");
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
    centred(574, 38, 1, WHITE, t->title);
    snprintf(s, sizeof s, "%s - %s", t->artist, t->album);
    centred(622, 26, 0, WHITE, s);

    int pos = player_position(), len = t->seconds ? t->seconds : 1;
    if (pos > len) pos = len;
    unsigned char bars[WAVE_BARS];
    wave_get(t->path, t->seconds, bars);
    int at = (int)((long long)pos * WAVE_BARS / len), loudest = 40;
    for (int k = 0; k < WAVE_BARS; k++) if (bars[k] > loudest) loudest = bars[k];
    for (int k = 0; k < WAVE_BARS; k++) {
        int hgt = 4 + bars[k] * 36 / loudest, x = 158 + k * 6;
        box(x, 704 - hgt, 4, hgt, k < at ? WHITE : 0x77736E);
        box(x, 707, 4, hgt / 2, k < at ? 0x8A8680 : 0x3E3C39);       /* reflection */
    }
    snprintf(s, sizeof s, "%d:%02d", pos / 60, pos % 60);
    shade(24, 682, 104, 38, 170);
    text(76 - text_width(26, 0, s) / 2, 685, 26, 0, WHITE, s, 0);
    snprintf(s, sizeof s, "%d:%02d", t->seconds / 60, t->seconds % 60);
    shade(W - 128, 682, 104, 38, 170);
    text(W - 76 - text_width(26, 0, s) / 2, 685, 26, 0, WHITE, s, 0);

    static const char *rep[] = {"", "   Repeat all", "   Repeat one"};
    snprintf(s, sizeof s, "%s%d / %d%s%s", player_paused ? "PAUSED   " : "", i + 1, queue_len,
             player_shuffle ? "   Shuffle" : "", rep[player_repeat]);
    centred(734, 22, 0, player_paused ? ACCENT : 0xC9C3BA, s);
    gfx_alpha(255);
}

static void draw_key(int id, int x, int y, int w, const char *label) {
    int on = !in_results && key == id;
    box(x, y, w, 60, on ? ACCENT : PANEL);
    text(x + (w - text_width(32, 0, label)) / 2, y + 11, 32, 0, on ? BG : WHITE, label, 0);
}

static void draw_search(void) {
    text(28, 20, 44, 1, ACCENT, "Search", 0);
    box(28, 92, 464, 66, ACCENT);
    box(31, 95, 458, 60, BG);
    char s[600];
    snprintf(s, sizeof s, "%s_", query);
    text(48, 104, 38, 0, WHITE, s, 430);
    for (int k = 0; k < KEY_COUNT; k++) {
        char label[2] = {KEYS[k], 0};
        draw_key(k, 28 + k % 7 * 67, 174 + k / 7 * 68, 62, label);
    }
    draw_key(KEY_SPACE, 28, 582, 196, "space");
    draw_key(KEY_DELETE, 229, 582, 129, "delete");
    draw_key(KEY_SEARCH, 363, 582, 129, "Search");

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
        text(526, y + 6, 36, 0, WHITE, title, 476);
        text(526, y + 50, 24, 0, GREY, s, 476);
    }
    const char *keys[] = {"A", "Type", "B", "Delete", "X", "Space", "Y", "To results", "START", "Search"};
    const char *list[] = {"A", "Open", "B", "Keyboard", "X", "Queue it"};
    if (in_results) hints(list, 6);
    else hints(keys, 10);
}

static void draw_equalizer(void) {
    char s[160];
    text(28, 20, 44, 1, ACCENT, "Equalizer", 0);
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
    for (int i = 0; i < EQ_SLIDERS; i++) {
        int x = 50 + i * 77 + (i >= EQ_BANDS ? 24 : 0), v = eq_value(i), sel = i == slider;
        int y = mid - v * (span / 2) / EQ_MAX;
        if (sel) box(x - 34, top - 40, 68, span + 108, SELECTED);
        snprintf(s, sizeof s, "%+d", v);
        if (!v) snprintf(s, sizeof s, "0");
        text(x - text_width(24, 0, s) / 2, top - 32, 24, 0, sel ? ACCENT : GREY, s, 0);
        box(x - 3, top, 6, span, 0x4A4640);
        box(x - 3, v > 0 ? y : mid, 6, abs(y - mid), eq_on() ? ACCENT : GREY);
        box(x - 20, y - 7, 40, 14, sel ? ACCENT : WHITE);
        text(x - text_width(24, 0, eq_label(i)) / 2, top + span + 28, 24, 0, sel ? WHITE : GREY, eq_label(i), 0);
    }
    if (eq_preamp() < -0.05) {
        snprintf(s, sizeof s, "Volume lowered %.1f dB to prevent distortion", -eq_preamp());
        text(28, 660, 24, 0, GREY, s, 0);
    }
    const char *h[] = {"A", "On/off", "B", "Back", "X", "Preset", "SELECT", "Headphones"};
    hints(h, 8);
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
        if (held[SELECT] && held[START]) quit = 1;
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
    if (!strcmp(cmd, "press"))
        for (int a = 0; a <= RIGHT; a++) if (!strcmp(arg, NAME[a])) act(a);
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
    if (!uname(&u)) printf("BrickPlayer test 4 on %s %s %s\n", u.sysname, u.release, u.machine);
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
    player_init(&lib);
    FILE *cfg = fopen("settings.cfg", "r");
    if (cfg) {
        int g;
        if (fscanf(cfg, "replaygain %d", &g) == 1 && g >= 0 && g <= 2) player_gain = g;
        fclose(cfg);
    }
    wave_start();
    SDL_Thread *loader = SDL_CreateThread(load_thread, "library", NULL);

    int hat = 0, down_count = 0, axis_down[16] = {0};
    Uint32 repeat_at = 0, two_since = 0;
    while (!quit) {
        int ready = SDL_AtomicGet(&loaded);
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) quit = 1;
            else if (e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP) {
                int down = e.type == SDL_JOYBUTTONDOWN;
                down_count += down ? 1 : down_count ? -1 : 0;
                if (ready) press(e.jbutton.button, down);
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
                hat = e.jhat.value & SDL_HAT_UP ? UP : e.jhat.value & SDL_HAT_DOWN ? DOWN :
                      e.jhat.value & SDL_HAT_LEFT ? LEFT : e.jhat.value & SDL_HAT_RIGHT ? RIGHT : 0;
                if (ready && learned == BUTTONS && hat) { act(hat); repeat_at = SDL_GetTicks() + 400; }
            }
        }
        if (ready && learned == BUTTONS && hat && !dark && SDL_GetTicks() > repeat_at) {
            act(hat);                                    /* holding the d-pad keeps scrolling */
            repeat_at = SDL_GetTicks() + 60;
        }
        if (down_count < 2) two_since = 0;
        else if (!two_since) two_since = SDL_GetTicks();
        else if (SDL_GetTicks() - two_since > 3000) quit = 1;

        if (ready) player_feed();

        if (!dark) {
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
                    static const char *ask[] = {"Press L2", "Press R2", "Press the front button for Equalizer",
                                                "Press the front button for Now Playing",
                                                "Press the front button for the Home menu"};
                    box(0, 300, W, 140, BG);
                    text(40, 330, 44, 1, WHITE, ask[learned - NEEDED], W - 80);
                    text(40, 420, 28, 0, GREY, "If it does nothing, press B to skip it.", 0);
                }
            } else if (PAGE->view == NOW) draw_now();
            else if (PAGE->view == SEARCH) draw_search();
            else if (PAGE->view == EQUALIZER) draw_equalizer();
            else draw_list();
            if (ready && SDL_GetTicks() < toast_until) {
                box(0, H - 120, W, 58, ACCENT);
                text(28, H - 108, 30, 1, BG, toast, 0);
            }
#ifdef BRICK_TEST
            if (ready) run_script();
#endif
            SDL_RenderPresent(ren);
        }
#ifdef BRICK_TEST
        else if (ready) run_script();
#endif
        SDL_Delay(dark ? 80 : 30);
    }

    if (dark) screen_on();
    if (!SDL_AtomicGet(&loaded)) { puts("quit while loading"); exit(0); }
    SDL_WaitThread(loader, NULL);
    player_close();
    wave_stop();
    SDL_Quit();
    puts("bye");
    return 0;
}

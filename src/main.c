/* BrickPlayer - test build 2: the library, queue and playlists. */
#include "gfx.h"
#include "library.h"
#include "player.h"
#include "screen.h"
#include <ctype.h>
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

/* the first BUTTONS actions are physical buttons that get learned; the rest are the d-pad */
enum { A, B, X, Y, SELECT, START, L1, R1, BUTTONS, UP = BUTTONS, DOWN, LEFT, RIGHT };
static const char *NAME[] = {"A", "B", "X", "Y", "SELECT", "START", "L1", "R1", "UP", "DOWN", "LEFT", "RIGHT"};

enum { HOME, ARTISTS, ALBUMS, SONGS, PLAYLISTS, PLAYLIST, QUEUE, NOW };
typedef struct { int view, sel, top, arg, arg2; } Page;

static Library lib;
static Page stack[8] = {{HOME, 0, 0, 0, 0}};
static int depth;
static Group albums[2048];
static int nalbums;
static int map[BUTTONS], learned, quit, dark, held[BUTTONS];
static char toast[96];
static Uint32 toast_until;

#define PAGE (&stack[depth])

/* ---------- what is on each screen ---------- */
static const char *plural(int n) { return n == 1 ? "" : "s"; }

static int rows(const Page *p) {
    switch (p->view) {
    case HOME: return 5;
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
    if (depth == 7) return;
    if (view == NOW && PAGE->view == NOW) return;
    stack[++depth] = (Page){view, 0, 0, arg, arg2};
    if (view == ALBUMS) nalbums = library_albums(&lib, arg, albums, 2048);
    if (view == QUEUE && player_index() >= 0) PAGE->sel = player_index();
}

static void row_text(const Page *p, int i, const char **title, char *sub, size_t n) {
    static const char *menu[] = {"Now Playing", "Artists", "Playlists", "Queue", "Set up buttons again"};
    sub[0] = 0;
    *title = "";
    if (p->view == HOME) {
        *title = menu[i];
        if (i == 1) snprintf(sub, n, "%d artist%s, %d song%s", lib.nartists, plural(lib.nartists), lib.ntracks, plural(lib.ntracks));
        if (i == 2) snprintf(sub, n, "%d playlist%s", lib.nlists, plural(lib.nlists));
        if (i == 3) snprintf(sub, n, "%d song%s", queue_len, plural(queue_len));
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

static void select_row(void) {
    Page *p = PAGE;
    if (!rows(p)) return;
    if (p->view == HOME) {
        if (p->sel == 0 && queue_len) open_page(NOW, 0, 0);
        if (p->sel == 1) open_page(ARTISTS, 0, 0);
        if (p->sel == 2) open_page(PLAYLISTS, 0, 0);
        if (p->sel == 3) open_page(QUEUE, 0, 0);
        if (p->sel == 4) { learned = 0; memset(held, 0, sizeof held); }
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
    if (dark) {                                          /* L1/R1 skip songs without waking */
        if (a == L1) player_skip(-1);
        else if (a == R1) player_skip(1);
        else { screen_on(); dark = 0; }
        return;
    }
    if (a == Y) { screen_off(); dark = 1; return; }
    if (a == B) { if (depth) depth--; return; }
    if (a == START) { if (queue_len) open_page(NOW, 0, 0); return; }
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
        snprintf(toast, sizeof toast, "Added %d %s to the queue", count, count == 1 ? "song" : "songs");
        toast_until = SDL_GetTicks() + 1800;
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
    const char *h[] = {"A", "Open", "B", "Back", "X", "Queue it", "Y", "Screen off", "START", "Playing"};
    hints(h, p->view == HOME ? 2 : 10);
}

static void draw_now(void) {
    int i = player_index();
    if (i < 0) {
        text(40, 300, 40, 0, GREY, "Nothing playing", 0);
        const char *h[] = {"A", "Play", "B", "Back"};
        hints(h, 4);
        return;
    }
    const Track *t = &lib.tracks[queue[i]];
    char s[64];
    snprintf(s, sizeof s, "%d / %d", i + 1, queue_len);
    text(40, 30, 28, 0, GREY, s, 0);
    text(40, 190, 56, 1, WHITE, t->title, W - 80);
    text(40, 280, 40, 0, ACCENT, t->artist, W - 80);
    text(40, 340, 32, 0, GREY, t->album, W - 80);
    int pos = player_position(), len = t->seconds ? t->seconds : 1;
    if (pos > len) pos = len;
    box(40, 500, W - 80, 14, SELECTED);
    box(40, 500, (int)((long long)(W - 80) * pos / len), 14, ACCENT);
    snprintf(s, sizeof s, "%d:%02d", pos / 60, pos % 60);
    text(40, 530, 30, 0, WHITE, s, 0);
    snprintf(s, sizeof s, "%d:%02d", len / 60, len % 60);
    text(W - 40 - text_width(30, 0, s), 530, 30, 0, WHITE, s, 0);
    text(40, 600, 30, 0, player_shuffle ? ACCENT : GREY, player_shuffle ? "Shuffle on" : "Shuffle off", 0);
    static const char *rep[] = {"Repeat off", "Repeat all", "Repeat one"};
    text(260, 600, 30, 0, player_repeat ? ACCENT : GREY, rep[player_repeat], 0);
    if (player_paused) text(W - 40 - text_width(30, 1, "PAUSED"), 600, 30, 1, ACCENT, "PAUSED", 0);
    text(40, 650, 24, 0, GREY, "Left / right: back or ahead 10 seconds.  Up: queue.", 0);
    const char *h[] = {"A", "Pause", "L1", "Prev", "R1", "Next", "X", "Shuffle", "SELECT", "Repeat", "Y", "Dark"};
    hints(h, 12);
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
    if (learned < BUTTONS) learned = 0;
}

static void press(int code, int down) {
    if (learned < BUTTONS) {
        if (!down) return;
        for (int i = 0; i < learned; i++) if (map[i] == code) return;
        printf("%s = %d\n", NAME[learned], code);
        map[learned++] = code;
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
static void run_script(SDL_Renderer *ren) {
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
    if (!uname(&u)) printf("BrickPlayer test 2 on %s %s %s\n", u.sysname, u.release, u.machine);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK)) {
        printf("SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("BrickPlayer", 0, 0, W, H, SDL_WINDOW_FULLSCREEN_DESKTOP);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, 0) : NULL;
    if (!ren) { printf("video: %s\n", SDL_GetError()); SDL_Quit(); return 1; }
    SDL_RenderSetLogicalSize(ren, W, H);
    SDL_ShowCursor(SDL_DISABLE);
    if (!gfx_init(ren, "DejaVuSans.ttf", "DejaVuSans-Bold.ttf")) { puts("font files missing"); return 1; }
    for (int i = 0; i < SDL_NumJoysticks(); i++) SDL_JoystickOpen(i);
    load_buttons();
    player_init(&lib);
    SDL_Thread *loader = SDL_CreateThread(load_thread, "library", NULL);

    int hat = 0, down_count = 0;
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
            } else if (PAGE->view == NOW) draw_now();
            else draw_list();
            if (ready && SDL_GetTicks() < toast_until) {
                box(0, H - 120, W, 58, ACCENT);
                text(28, H - 108, 30, 1, BG, toast, 0);
            }
#ifdef BRICK_TEST
            if (ready) run_script(ren);
#endif
            SDL_RenderPresent(ren);
        }
#ifdef BRICK_TEST
        else if (ready) run_script(ren);
#endif
        SDL_Delay(dark ? 80 : 30);
    }

    if (dark) screen_on();
    if (!SDL_AtomicGet(&loaded)) { puts("quit while loading"); exit(0); }
    SDL_WaitThread(loader, NULL);
    player_close();
    SDL_Quit();
    puts("bye");
    return 0;
}

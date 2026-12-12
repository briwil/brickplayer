/* BrickPlayer - test build 1.
   Checks screen, buttons, headphone sound, FLAC playback and screen-off
   on a TrimUI Brick Hammer running Knulli. Everything it learns goes to log.txt. */
#include <SDL.h>
#include <FLAC/stream_decoder.h>
#include <ctype.h>
#include <dirent.h>
#include <glob.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include "font.h"

#define W 1024
#define H 768

static SDL_Renderer *ren;

/* ---------- drawing ---------- */
static void color(int r, int g, int b) { SDL_SetRenderDrawColor(ren, r, g, b, 255); }
static void box(int x, int y, int w, int h) { SDL_Rect r = {x, y, w, h}; SDL_RenderFillRect(ren, &r); }

static void text(int x, int y, int scale, const char *s) {
    for (; *s && x < W - 5 * scale; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c & 0xC0) == 0x80) continue;               /* rest of a UTF-8 character */
        if (c == ' ') { x += 6 * scale; continue; }
        c = c < 128 ? (unsigned char)toupper(c) : '?';
        const Glyph *g = NULL, *unknown = NULL;
        for (size_t i = 0; i < sizeof FONT / sizeof FONT[0]; i++) {
            if (FONT[i].c == (char)c) g = &FONT[i];
            if (FONT[i].c == '?') unknown = &FONT[i];
        }
        if (!g) g = unknown;
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < 5; col++)
                if (g->row[row] & (16 >> col)) box(x + col * scale, y + row * scale, scale, scale);
        x += 6 * scale;
    }
}

/* ---------- music scan (background thread) ---------- */
static SDL_atomic_t flac_count, scan_done, scan_stop, have_first;
static char first_flac[1024];
static long long flac_bytes;

static void scan(const char *dir, int depth) {
    if (depth > 8 || SDL_AtomicGet(&scan_stop)) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && !SDL_AtomicGet(&scan_stop)) {
        if (e->d_name[0] == '.') continue;              /* skips Mac "._" files too */
        char path[1024];
        if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path) continue;
        struct stat st;
        if (stat(path, &st)) continue;
        if (S_ISDIR(st.st_mode)) { scan(path, depth + 1); continue; }
        const char *ext = strrchr(e->d_name, '.');
        if (ext && !strcasecmp(ext, ".flac")) {
            if (!SDL_AtomicGet(&have_first)) {
                snprintf(first_flac, sizeof first_flac, "%s", path);
                SDL_AtomicSet(&have_first, 1);
            }
            flac_bytes += st.st_size;
            SDL_AtomicAdd(&flac_count, 1);
        }
    }
    closedir(d);
}

static int scan_thread(void *unused) {
    (void)unused;
    const char *patterns[] = {"/userdata/music", "/userdata/Music", "/userdata/roms/music",
                              "/media/*/music", "/media/*/Music"};
    const char *override = getenv("BRICKPLAYER_MUSIC");
    Uint32 start = SDL_GetTicks();
    if (override) scan(override, 0);
    else for (size_t i = 0; i < sizeof patterns / sizeof patterns[0]; i++) {
        glob_t g;
        if (!glob(patterns[i], 0, NULL, &g)) {
            for (size_t j = 0; j < g.gl_pathc; j++) {
                printf("music folder: %s\n", g.gl_pathv[j]);
                scan(g.gl_pathv[j], 0);
            }
            globfree(&g);
        }
    }
    printf("scan: %d flac files, %.1f GB, %.1f s\n", SDL_AtomicGet(&flac_count),
           flac_bytes / 1e9, (SDL_GetTicks() - start) / 1000.0);
    SDL_AtomicSet(&scan_done, 1);
    return 0;
}

/* ---------- audio ---------- */
static SDL_AudioDeviceID dev;
static int dev_rate;
static FLAC__StreamDecoder *dec;
static char status[256] = "READY";

static int open_audio(int rate) {
    if (dev && rate == dev_rate) { SDL_ClearQueuedAudio(dev); return 1; }
    if (dev) SDL_CloseAudioDevice(dev);
    SDL_AudioSpec want = {0}, got;
    want.freq = rate; want.format = AUDIO_S32SYS; want.channels = 2; want.samples = 2048;
    dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
    if (!dev) { printf("audio open failed: %s\n", SDL_GetError()); return 0; }
    dev_rate = rate;
    printf("audio open: %d Hz, driver %s\n", rate, SDL_GetCurrentAudioDriver());
    SDL_PauseAudioDevice(dev, 0);
    return 1;
}

static FLAC__StreamDecoderWriteStatus on_audio(const FLAC__StreamDecoder *d, const FLAC__Frame *f,
                                               const FLAC__int32 *const buf[], void *u) {
    (void)d; (void)u;
    static Sint32 out[65535 * 2];
    unsigned n = f->header.blocksize, shift = 32 - f->header.bits_per_sample;
    const FLAC__int32 *l = buf[0], *r = f->header.channels > 1 ? buf[1] : buf[0];
    if ((int)f->header.sample_rate != dev_rate && !open_audio(f->header.sample_rate))
        return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    for (unsigned i = 0; i < n; i++) {
        out[2 * i] = (Sint32)((Uint32)l[i] << shift);
        out[2 * i + 1] = (Sint32)((Uint32)r[i] << shift);
    }
    SDL_QueueAudio(dev, out, n * 2 * sizeof(Sint32));
    return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
}

static void on_error(const FLAC__StreamDecoder *d, FLAC__StreamDecoderErrorStatus s, void *u) {
    (void)d; (void)u;
    printf("flac error: %s\n", FLAC__StreamDecoderErrorStatusString[s]);
}

static void stop_audio(void) {
    if (dec) { FLAC__stream_decoder_delete(dec); dec = NULL; }
    if (dev) SDL_ClearQueuedAudio(dev);
}

static void play_flac(const char *path) {
    stop_audio();
    dec = FLAC__stream_decoder_new();
    if (!dec || FLAC__stream_decoder_init_file(dec, path, on_audio, NULL, on_error, NULL)
                != FLAC__STREAM_DECODER_INIT_STATUS_OK) {
        snprintf(status, sizeof status, "COULD NOT OPEN THE FILE");
        stop_audio();
        return;
    }
    const char *name = strrchr(path, '/');
    snprintf(status, sizeof status, "PLAYING: %s", name ? name + 1 : path);
    printf("playing: %s\n", path);
}

/* keep about two seconds of music decoded ahead */
static void feed_audio(void) {
    for (int i = 0; dec && i < 16; i++) {
        if (dev && SDL_GetQueuedAudioSize(dev) > (Uint32)dev_rate * 8 * 2) return;
        FLAC__bool ok = FLAC__stream_decoder_process_single(dec);
        if (!ok || FLAC__stream_decoder_get_state(dec) >= FLAC__STREAM_DECODER_END_OF_STREAM) {
            FLAC__stream_decoder_delete(dec);
            dec = NULL;
            snprintf(status, sizeof status, ok ? "FINISHED" : "PLAYBACK ERROR - SEE LOG");
        }
    }
}

/* one second in the left ear, then one second in the right */
static void channel_test(void) {
    stop_audio();
    if (!open_audio(48000)) { snprintf(status, sizeof status, "NO AUDIO DEVICE - SEE LOG"); return; }
    static Sint32 tone[96000 * 2];
    for (int i = 0; i < 96000; i++) {
        double fade = fmin(1.0, fmin(i % 48000, 48000 - i % 48000) / 2000.0);
        Sint32 s = (Sint32)(sin(i * 2 * M_PI * 440 / 48000) * fade * 0.15 * 2147483647.0);
        tone[2 * i] = i < 48000 ? s : 0;
        tone[2 * i + 1] = i < 48000 ? 0 : s;
    }
    SDL_QueueAudio(dev, tone, sizeof tone);
    snprintf(status, sizeof status, "TONE: LEFT THEN RIGHT");
}

/* ---------- screen off ---------- */
static int screen_off;
static char saved_brightness[16];

static void set_screen(int off) {
    screen_off = off;
    glob_t g;
    int done = 0;
    if (!glob("/sys/class/backlight/*/bl_power", 0, NULL, &g)) {
        for (size_t i = 0; i < g.gl_pathc; i++) {
            FILE *f = fopen(g.gl_pathv[i], "w");
            if (!f) continue;
            int ok = fprintf(f, "%d", off ? 4 : 0) > 0;
            if (fclose(f) == 0 && ok) { done = 1; printf("screen %s via %s\n", off ? "off" : "on", g.gl_pathv[i]); }
        }
        globfree(&g);
    }
    if (done) return;
    if (off) {
        saved_brightness[0] = 0;
        FILE *p = popen("batocera-brightness 2>/dev/null", "r");
        if (p) {
            if (fgets(saved_brightness, sizeof saved_brightness, p))
                saved_brightness[strspn(saved_brightness, "0123456789")] = 0;
            pclose(p);
        }
        if (saved_brightness[0])
            printf("screen off via batocera-brightness (was %s), rc=%d\n", saved_brightness,
                   system("batocera-brightness 0"));
        else printf("no way found to switch the backlight off\n");
    } else if (saved_brightness[0]) {
        char cmd[64];
        snprintf(cmd, sizeof cmd, "batocera-brightness %s", saved_brightness);
        printf("screen on, rc=%d\n", system(cmd));
    }
}

/* ---------- buttons ---------- */
enum { BTN_A, BTN_B, BTN_X, BTN_Y, BTN_SELECT, BTN_START, BTN_COUNT };
static const char *BTN_NAME[BTN_COUNT] = {"A", "B", "X", "Y", "SELECT", "START"};

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    struct utsname u;
    if (!uname(&u)) printf("BrickPlayer test 1 on %s %s %s\n", u.sysname, u.release, u.machine);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK)) {
        printf("SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("BrickPlayer", 0, 0, W, H, SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (win) ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) { printf("video: %s\n", SDL_GetError()); SDL_Quit(); return 1; }
    int ow = 0, oh = 0;
    SDL_GetRendererOutputSize(ren, &ow, &oh);
    printf("screen %dx%d, video driver %s\n", ow, oh, SDL_GetCurrentVideoDriver());
    SDL_RenderSetLogicalSize(ren, W, H);
    SDL_ShowCursor(SDL_DISABLE);
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_Joystick *j = SDL_JoystickOpen(i);
        if (j) printf("joystick %d: %s, %d buttons, %d hats, %d axes\n", i, SDL_JoystickName(j),
                      SDL_JoystickNumButtons(j), SDL_JoystickNumHats(j), SDL_JoystickNumAxes(j));
    }
    for (int i = 0; i < SDL_GetNumAudioDevices(0); i++)
        printf("audio output %d: %s\n", i, SDL_GetAudioDeviceName(i, 0));
    open_audio(44100);

    SDL_Thread *scanner = SDL_CreateThread(scan_thread, "scan", NULL);

    int map[BTN_COUNT], step = 0, held = 0, quit = 0;
    Uint32 two_since = 0;
    char last[64] = "NONE";

    while (!quit) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            int code = -1;
            if (e.type == SDL_QUIT) quit = 1;
            else if (e.type == SDL_JOYBUTTONDOWN) { code = e.jbutton.button; held++; snprintf(last, sizeof last, "BUTTON %d", code); }
            else if (e.type == SDL_JOYBUTTONUP) { if (held) held--; }
            else if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                code = 1000 + e.key.keysym.scancode;
                snprintf(last, sizeof last, "KEY %s", SDL_GetScancodeName(e.key.keysym.scancode));
                if (e.key.keysym.sym == SDLK_ESCAPE) quit = 1;
            }
            else if (e.type == SDL_JOYHATMOTION && e.jhat.value) snprintf(last, sizeof last, "D-PAD %d", e.jhat.value);
            else if (e.type == SDL_JOYAXISMOTION && abs(e.jaxis.value) > 20000) snprintf(last, sizeof last, "AXIS %d", e.jaxis.axis);
            else continue;
            if (e.type != SDL_JOYBUTTONUP) printf("input: %s\n", last);
            if (code < 0) continue;

            if (step < BTN_COUNT) {                     /* learning the buttons */
                int used = 0;
                for (int i = 0; i < step; i++) used |= map[i] == code;
                if (!used) { map[step] = code; printf("%s = %d\n", BTN_NAME[step], code); step++; }
                continue;
            }
            if (screen_off) { set_screen(0); continue; }  /* any button wakes it */
            if (code == map[BTN_A]) {
                if (SDL_AtomicGet(&have_first)) play_flac(first_flac);
                else snprintf(status, sizeof status, "NO FLAC FOUND YET");
            } else if (code == map[BTN_B]) { stop_audio(); snprintf(status, sizeof status, "STOPPED"); }
            else if (code == map[BTN_X]) channel_test();
            else if (code == map[BTN_Y]) set_screen(1);
        }

        /* quit: SELECT+START, or hold any two buttons for 3 seconds */
        if (step == BTN_COUNT) {
            SDL_Joystick *j = SDL_JoystickFromInstanceID(0);
            if (j && map[BTN_SELECT] < 1000 && map[BTN_START] < 1000 &&
                SDL_JoystickGetButton(j, map[BTN_SELECT]) && SDL_JoystickGetButton(j, map[BTN_START])) quit = 1;
        }
        if (held < 2) two_since = 0;
        else if (!two_since) two_since = SDL_GetTicks();
        else if (SDL_GetTicks() - two_since > 3000) quit = 1;

        feed_audio();

        color(0, 0, 0);
        SDL_RenderClear(ren);
        if (!screen_off) {
            char line[320];
            color(255, 160, 0);
            text(40, 40, 8, "BRICKPLAYER");
            color(140, 140, 140);
            text(40, 120, 3, "TEST BUILD 1");

            const int bars[6][3] = {{255,0,0},{0,255,0},{0,0,255},{255,255,0},{0,255,255},{255,0,255}};
            for (int i = 0; i < 6; i++) { color(bars[i][0], bars[i][1], bars[i][2]); box(40 + i * 157, 170, 157, 30); }

            color(255, 255, 255);
            if (step < BTN_COUNT) {
                snprintf(line, sizeof line, "PRESS %s", BTN_NAME[step]);
                text(40, 300, 10, line);
            } else {
                text(40, 240, 4, "A: PLAY A FLAC");
                text(40, 290, 4, "B: STOP");
                text(40, 340, 4, "X: LEFT / RIGHT TONE");
                text(40, 390, 4, "Y: SCREEN OFF (ANY BUTTON WAKES)");
                text(40, 440, 4, "SELECT + START: QUIT");
            }
            color(255, 160, 0);
            text(40, 540, 3, status);
            color(255, 255, 255);
            snprintf(line, sizeof line, "FLAC FILES FOUND: %d %s", SDL_AtomicGet(&flac_count),
                     SDL_AtomicGet(&scan_done) ? "" : "(SCANNING)");
            text(40, 600, 3, line);
            snprintf(line, sizeof line, "LAST INPUT: %s", last);
            text(40, 650, 3, line);
            color(140, 140, 140);
            text(40, 710, 3, "STUCK? HOLD ANY TWO BUTTONS 3 SECONDS");
        }
        SDL_RenderPresent(ren);
        SDL_Delay(30);
    }

    if (screen_off) set_screen(0);
    SDL_AtomicSet(&scan_stop, 1);
    SDL_WaitThread(scanner, NULL);
    stop_audio();
    if (dev) SDL_CloseAudioDevice(dev);
    SDL_Quit();
    printf("bye\n");
    return 0;
}

/* Through /sys/class/led_anim, where Knulli's own scripts set them (knulli-rgb-led). Brightness lives in
   max_scale files; frame_hex sets every light at once, which is what following the music needs. */
#include "lights.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define SCALES 3
static const char *const SCALE[SCALES] = {"max_scale", "max_scale_lr", "max_scale_f1f2"};
#define LAMPS 23                                         /* the most the driver takes */

enum { STEADY, OFF, FOLLOWING };
static int state = STEADY, saved[SCALES];

/* what Knulli's settings ask for; the colour is in the lights' own 0..60 */
static struct { int mode, percent, colour[3]; } conf;
static void read_settings(void) {
    int mode = 1, percent = 70, r = 148, g = 255, b = 0;
    FILE *f = fopen("/userdata/system/batocera.conf", "r");
    char line[256];
    while (f && fgets(line, sizeof line, f)) {
        sscanf(line, "led.mode=%d", &mode);
        sscanf(line, "led.brightness=%d", &percent);
        sscanf(line, "led.colour=%d %d %d", &r, &g, &b);
    }
    if (f) fclose(f);
    conf.mode = mode;
    conf.percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    int c[3] = {r, g, b};
    for (int i = 0; i < 3; i++) conf.colour[i] = ((c[i] < 0 ? 0 : c[i] > 255 ? 255 : c[i]) * 60 + 127) / 255;
}

static const char *folder(void) {
#ifdef BRICK_TEST
    if (getenv("BRICKPLAYER_LEDS")) return getenv("BRICKPLAYER_LEDS");
#endif
    return "/sys/class/led_anim";
}

static void put(const char *name, const char *value) {
    char path[300];
    snprintf(path, sizeof path, "%s/%s", folder(), name);
    if (access(path, W_OK)) return;                      /* not every device has every file */
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "%s\n", value);
    fclose(f);
}

static int get(const char *name) {
    char path[300];
    snprintf(path, sizeof path, "%s/%s", folder(), name);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int v;
    if (fscanf(f, "%d", &v) != 1 || v < 0 || v > 255) v = -1;
    fclose(f);
    return v;
}

static void put_number(const char *name, int v) {
    char s[16];
    snprintf(s, sizeof s, "%d", v);
    put(name, s);
}

/* also repeated while dark: Knulli relights them when charging starts */
static void go_dark(void) {
    for (int i = 0; i < SCALES; i++) {
        int now = get(SCALE[i]);
        if (state != OFF) saved[i] = now;
        else if (now > 0) saved[i] = now;
        if (state != OFF || now != 0) put_number(SCALE[i], 0);
    }
    state = OFF;
}

static void relight(void) {
    read_settings();
    for (int i = 0; i < SCALES; i++) {
        int v = saved[i];
        if (v < 0) v = conf.mode ? conf.percent * 60 / 100 : 0;      /* could not be read back */
        put_number(SCALE[i], v);
    }
    state = STEADY;
}

/* Knulli's effect has to be blank, or sending a frame flashes its full colour first */
static void start_following(void) {
    static const char *const ZONE[] = {"lr", "m", "f1", "f2"};
    char name[40];
    for (int i = 0; i < 4; i++) {
        snprintf(name, sizeof name, "effect_rgb_hex_%s", ZONE[i]);
        put(name, "000000 ");
        snprintf(name, sizeof name, "effect_%s", ZONE[i]);
        put_number(name, 0);
    }
    put("effect_enable", "0");
    state = FOLLOWING;
}

/* put Knulli's own effect back, the way its script does */
static void stop_following(void) {
    static const char *const ZONE[] = {"lr", "m", "f1", "f2"};
    int effect = conf.mode == 1 ? 4 : conf.mode >= 2 && conf.mode <= 4 ? 2 : 1;
    char hex[16], name[40];
    snprintf(hex, sizeof hex, "%02x%02x%02x ", conf.colour[0], conf.colour[1], conf.colour[2]);
    put("effect_enable", "0");
    for (int i = 0; i < 4; i++) {
        snprintf(name, sizeof name, "effect_rgb_hex_%s", ZONE[i]);
        put(name, hex);
        snprintf(name, sizeof name, "effect_cycles_%s", ZONE[i]);
        put_number(name, -1);
        snprintf(name, sizeof name, "effect_%s", ZONE[i]);
        put_number(name, effect);
    }
    put("effect_enable", "1");
    state = STEADY;
}

static void frame(float level) {
    int c[3];
    for (int i = 0; i < 3; i++) c[i] = (int)(conf.colour[i] * level + 0.5f);
    char s[LAMPS * 7 + 1];
    for (int i = 0; i < LAMPS; i++) snprintf(s + i * 7, 8, "%02x%02x%02x ", c[0], c[1], c[2]);
    put("frame_hex", s);
    put("effect_enable", "1");                           /* the pair sends the frame to the lights */
    put("effect_enable", "0");
}

void lights_update(int dark, float level) {
    static Uint32 next;
    Uint32 now = SDL_GetTicks();
    if (dark) {
        if (state == FOLLOWING) stop_following();
        if (state != OFF || now >= next) { go_dark(); next = now + 1000; }
        return;
    }
    if (state == OFF) relight();
    if (level < 0) {
        if (state == FOLLOWING) stop_following();
        return;
    }
    if (now < next && state == FOLLOWING) return;
    if (state != FOLLOWING) {
        read_settings();
        if (!conf.mode) return;                          /* lights switched off in Knulli stay off */
        start_following();
    }
    frame(level);
    next = now + 33;
}

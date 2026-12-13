/* The Brick's Allwinner chip controls the backlight through /dev/disp, and its coloured lights
   through /sys/class/led_anim, where Knulli's own scripts set them. */
#include "screen.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define SET_BRIGHTNESS 0x102
#define GET_BRIGHTNESS 0x103
#define BACKLIGHT_ENABLE 0x104
#define BACKLIGHT_DISABLE 0x105

static int saved = -1;

static int disp(int fd, int cmd, unsigned long value) {
    unsigned long arg[4] = {0, value, 0, 0};          /* screen 0 */
    return ioctl(fd, cmd, arg);
}

/* ---------- the lights ---------- */
static int light = -1;                                   /* how bright they were; -1: not known */
static int dimmed;

static const char *light_file(void) {
#ifdef BRICK_TEST
    if (getenv("BRICKPLAYER_LEDS")) return getenv("BRICKPLAYER_LEDS");
#endif
    return "/sys/class/led_anim/max_scale";
}

static int read_light(void) {
    FILE *f = fopen(light_file(), "r");
    if (!f) return -1;
    int v;
    if (fscanf(f, "%d", &v) != 1 || v < 0 || v > 255) v = -1;
    fclose(f);
    return v;
}

static void write_light(int v) {
    FILE *f = fopen(light_file(), "r+");                 /* only if it is there */
    if (!f) return;
    fprintf(f, "%d\n", v);
    fclose(f);
}

/* if the light file cannot be read back, what Knulli's settings ask for (brightness is 0..60) */
static int light_from_settings(void) {
    int mode = 1, percent = 70;
    FILE *f = fopen("/userdata/system/batocera.conf", "r");
    char line[256];
    while (f && fgets(line, sizeof line, f)) {
        sscanf(line, "led.mode=%d", &mode);
        sscanf(line, "led.brightness=%d", &percent);
    }
    if (f) fclose(f);
    return mode && percent > 0 && percent <= 100 ? percent * 60 / 100 : 0;
}

/* called again now and then while the screen is off: Knulli relights them when charging starts */
void lights_off(void) {
    int now = read_light();
    if (!dimmed) light = now;
    else if (now > 0) light = now;
    if (!dimmed || now != 0) write_light(0);
    dimmed = 1;
}

static void lights_on(void) {
    if (!dimmed) return;
    write_light(light >= 0 ? light : light_from_settings());
    dimmed = 0;
}

void screen_off(void) {
    lights_off();
    int fd = open("/dev/disp", O_RDWR);
    if (fd < 0) { puts("screen: cannot open /dev/disp"); return; }
    int now = disp(fd, GET_BRIGHTNESS, 0);
    if (now > 0) saved = now;
    int a = disp(fd, SET_BRIGHTNESS, 0), b = disp(fd, BACKLIGHT_DISABLE, 0);
    printf("screen off: brightness was %d, set=%d disable=%d\n", now, a, b);
    close(fd);
}

void screen_on(void) {
    lights_on();
    int fd = open("/dev/disp", O_RDWR);
    if (fd < 0) return;
    int a = disp(fd, BACKLIGHT_ENABLE, 0), b = disp(fd, SET_BRIGHTNESS, saved > 0 ? (unsigned long)saved : 100);
    printf("screen on: enable=%d set=%d\n", a, b);
    close(fd);
}

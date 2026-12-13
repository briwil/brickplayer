/* The Brick's Allwinner chip controls the backlight through /dev/disp. */
#include "screen.h"
#include <fcntl.h>
#include <stdio.h>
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

void screen_off(void) {
    int fd = open("/dev/disp", O_RDWR);
    if (fd < 0) { puts("screen: cannot open /dev/disp"); return; }
    int now = disp(fd, GET_BRIGHTNESS, 0);
    if (now > 0) saved = now;
    int a = disp(fd, SET_BRIGHTNESS, 0), b = disp(fd, BACKLIGHT_DISABLE, 0);
    printf("screen off: brightness was %d, set=%d disable=%d\n", now, a, b);
    close(fd);
}

void screen_on(void) {
    int fd = open("/dev/disp", O_RDWR);
    if (fd < 0) return;
    int a = disp(fd, BACKLIGHT_ENABLE, 0), b = disp(fd, SET_BRIGHTNESS, saved > 0 ? (unsigned long)saved : 100);
    printf("screen on: enable=%d set=%d\n", a, b);
    close(fd);
}

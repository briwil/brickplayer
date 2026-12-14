#include "volume.h"
#include <SDL.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define INPUTS 16

static SDL_Thread *thread;
static SDL_atomic_t quitting, watching, poked, level = {-1}, touched;

static int ask(void) {                               /* the system's own answer, in percent */
    const char *cmd = getenv("BRICKPLAYER_VOLCMD");
    FILE *p = popen(cmd ? cmd : "knulli-audio getSystemVolume 2>/dev/null || batocera-audio getSystemVolume 2>/dev/null", "r");
    if (!p) return -1;
    int v = -1;
    if (fscanf(p, "%d", &v) != 1) v = -1;
    pclose(p);
    return v > 100 ? 100 : v;
}

static void show(void) {
    Uint32 now = SDL_GetTicks();
    SDL_AtomicSet(&touched, (int)(now ? now : 1));
}

static int run(void *unused) {
    (void)unused;
    struct pollfd in[INPUTS];
    int n = 0;
    for (int i = 0; i < 32 && n < INPUTS; i++) {     /* read alongside Knulli, taking nothing from it */
        char path[32];
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) in[n++] = (struct pollfd){fd, POLLIN, 0};
    }
    int held = 0, mode = 0, seen_key = 0;
    Uint32 until = 0, asked = 0;                     /* keep asking until then */
    while (!SDL_AtomicGet(&quitting)) {
        if (n) poll(in, (nfds_t)n, 100);
        else SDL_Delay(100);
        for (int i = 0; i < n; i++) {
            struct input_event e;
            if (in[i].revents & (POLLERR | POLLHUP)) { close(in[i].fd); in[i].fd = -1; continue; }
            while (read(in[i].fd, &e, sizeof e) == (ssize_t)sizeof e) {
                if (e.type != EV_KEY) continue;
                if (e.code == BTN_MODE) mode = e.value != 0;
                if (e.code != KEY_VOLUMEUP && e.code != KEY_VOLUMEDOWN) continue;
                held = e.value != 0;
                if (mode) continue;                  /* with that held they change brightness */
                seen_key = 1;
                SDL_AtomicSet(&poked, 1);
            }
        }
        Uint32 now = SDL_GetTicks();
        if (!SDL_AtomicGet(&watching)) { SDL_AtomicSet(&poked, 0); until = 0; continue; }
        if (SDL_AtomicSet(&poked, 0)) { until = now + 700; show(); }
        if (held && !mode && until) { until = now + 700; show(); }
        int busy = until && now < until;
        /* until a button has been heard, look now and then in case they cannot be heard */
        if (now - asked < (busy ? 150u : 1000u) || (!busy && seen_key)) continue;
        asked = now;
        int v = ask(), was = SDL_AtomicGet(&level);
        if (v < 0) continue;
        SDL_AtomicSet(&level, v);
        if (!seen_key && was >= 0 && v != was) { show(); until = now + 700; }
    }
    for (int i = 0; i < n; i++)
        if (in[i].fd >= 0) close(in[i].fd);
    return 0;
}

void volume_start(void) { thread = SDL_CreateThread(run, "volume", NULL); }
void volume_watch(int on) { SDL_AtomicSet(&watching, on); }
void volume_poke(void) { SDL_AtomicSet(&poked, 1); }

int volume_recent(int *out, unsigned *ago) {
    Uint32 at = (Uint32)SDL_AtomicGet(&touched);
    int v = SDL_AtomicGet(&level);
    if (!at || v < 0) return 0;
    *out = v;
    *ago = SDL_GetTicks() - at;
    return 1;
}

void volume_stop(void) {
    SDL_AtomicSet(&quitting, 1);
    SDL_WaitThread(thread, NULL);
}

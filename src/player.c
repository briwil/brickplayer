#include "player.h"
#include "decode.h"
#include "eq.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MARKS 64
int *queue, queue_len;
int player_shuffle, player_repeat, player_paused, player_gain;
static int *unshuffled, capacity;
static const Library *lib;

static SDL_AudioDeviceID dev;
static int dev_rate;
static Decoder *dec;
static int started;                        /* dec has been given its place in the stream */
static int start_seconds;
static float volume = 1;
static int decoding = -1;                  /* queue index being (or last) decoded */
static int active;                         /* something is playing or paused */
static int failures;
static Uint64 pushed;                      /* sample frames queued since the last restart */
/* Decoded audio waiting to be played. The equalizer works on it as it leaves, so a change is heard
   at once instead of after everything already decoded. */
static Sint32 *ring;
static int ring_size, ring_head;           /* in frames */
static volatile int ring_count;
/* where each song starts in the stream of queued audio, so songs can run together with no gap */
static struct { int index; Uint64 start, offset; char info[24]; } marks[MARKS];
static int nmarks;

static void SDLCALL output(void *unused, Uint8 *out, int bytes) {
    (void)unused;
    Sint32 *o = (Sint32 *)out;
    int want = bytes / 8, have = ring_count < want ? ring_count : want;
    for (int done = 0; done < have; ) {
        int part = ring_size - ring_head;
        if (part > have - done) part = have - done;
        memcpy(o + done * 2, ring + (size_t)ring_head * 2, (size_t)part * 8);
        ring_head = (ring_head + part) % ring_size;
        done += part;
    }
    ring_count -= have;
    eq_process(o, have);
    memset(o + have * 2, 0, (size_t)(want - have) * 8);
}

static int waiting(void) { return dev ? ring_count : 0; }

static void ring_add(const Sint32 *s, int n) {     /* there is always room: see player_feed */
    SDL_LockAudioDevice(dev);
    if (n > ring_size - ring_count) n = ring_size - ring_count;
    int tail = (ring_head + ring_count) % ring_size;
    for (int done = 0; done < n; ) {
        int part = ring_size - tail;
        if (part > n - done) part = n - done;
        memcpy(ring + (size_t)tail * 2, s + done * 2, (size_t)part * 8);
        tail = (tail + part) % ring_size;
        done += part;
    }
    ring_count += n;
    SDL_UnlockAudioDevice(dev);
}

static void ring_clear(void) {
    if (dev) SDL_LockAudioDevice(dev);
    ring_head = ring_count = 0;
    if (dev) SDL_UnlockAudioDevice(dev);
}

static Uint64 played(void) {
    Uint64 left = (Uint64)waiting();
    return pushed > left ? pushed - left : 0;
}

static int current_mark(void) {
    Uint64 p = played();
    int m = 0;
    while (m + 1 < nmarks && marks[m + 1].start <= p) m++;
    return nmarks ? m : -1;
}

static int open_audio(int rate) {
    if (dev && rate == dev_rate) return 1;
    if (dev) SDL_CloseAudioDevice(dev);
    dev = 0;
    eq_set_device(0);
    SDL_AudioSpec want = {0}, got;
    want.freq = rate; want.format = AUDIO_S32SYS; want.channels = 2; want.samples = 2048; want.callback = output;
    dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
    if (!dev) { printf("audio open failed: %s\n", SDL_GetError()); return 0; }
    dev_rate = rate;
    ring_size = rate * 4;                                  /* room beyond the 2 s kept ahead */
    ring = realloc(ring, (size_t)ring_size * 8);
    if (!ring) { puts("out of memory"); exit(1); }
    ring_head = ring_count = 0;
    eq_set_rate(rate);
    eq_set_device(dev);
    printf("audio open: %d Hz\n", rate);
    SDL_PauseAudioDevice(dev, player_paused);
    return 1;
}

static void close_decoder(void) {
    dec_close(dec);
    dec = NULL;
    started = 0;
}

static void stop(void) {
    close_decoder();
    ring_clear();
    pushed = 0;
    nmarks = 0;
    active = 0;
    decoding = -1;
}

static int open_song(int index, int at_seconds) {
    const Track *t = &lib->tracks[queue[index]];
    decoding = index;
    start_seconds = at_seconds;
    dec = dec_open(t->path);
    if (!dec) { printf("cannot open: %s\n", t->path); return 0; }
    printf("playing: %s\n", t->path);
    if (at_seconds > 0) dec_seek(dec, at_seconds);
    return 1;
}

/* Put the opened song at the end of the stream. A different sample rate means reopening the output,
   so the song before has to finish first. Returns 0 while still waiting. */
static int begin_song(void) {
    int rate = dec_rate(dec);
    if (rate != dev_rate) {
        if (waiting()) return 0;
        pushed = 0;
        nmarks = 0;
    }
    if (!open_audio(rate)) { stop(); return 0; }
    volume = player_gain ? dec_gain(dec, player_gain == GAIN_ALBUM) : 1;
    if (nmarks == MARKS) { memmove(marks, marks + 1, sizeof marks[0] * (MARKS - 1)); nmarks--; }
    marks[nmarks].index = decoding;
    marks[nmarks].start = pushed;
    marks[nmarks].offset = (Uint64)start_seconds * (unsigned)rate;
    snprintf(marks[nmarks].info, sizeof marks[0].info, "%s %g kHz", dec_codec(dec), rate / 1000.0);
    nmarks++;
    started = 1;
    return 1;
}

static void queue_block(const Sint32 *s, int n) {
    static Sint32 scaled[8192 * 2];
    while (n > 0) {
        int part = n > 8192 ? 8192 : n;
        const Sint32 *out = s;
        if (volume != 1) {
            for (int i = 0; i < part * 2; i++) {
                double v = s[i] * (double)volume;
                scaled[i] = v > 2147483647.0 ? 2147483647 : v < -2147483648.0 ? (Sint32)-2147483647 - 1 : (Sint32)v;
            }
            out = scaled;
        }
        ring_add(out, part);
        pushed += (unsigned)part;
        s += part * 2;
        n -= part;
    }
}

static void start_at(int index, int at_seconds) {
    stop();
    if (index < 0 || index >= queue_len) return;
    active = 1;
    failures = 0;
    open_song(index, at_seconds);
    player_feed();
}

static int following(int index) {
    if (player_repeat == REPEAT_ONE) return index;
    if (index + 1 < queue_len) return index + 1;
    return player_repeat == REPEAT_ALL ? 0 : -1;
}

void player_feed(void) {
    if (!active) return;
    for (int i = 0; i < 48; i++) {
        if (waiting() > dev_rate * 2) return;  /* ~2 s ahead */
        if (!dec) {
            int next = following(decoding);
            if (next < 0 || failures > 5) {
                if (!waiting()) stop();
                return;
            }
            if (!open_song(next, 0)) { failures++; continue; }
        }
        if (!started && !begin_song()) return;
        const Sint32 *samples;
        int n = dec_read(dec, &samples);
        if (n <= 0) close_decoder();
        else { queue_block(samples, n); failures = 0; }
    }
}

const char *player_info(void) {
    int m = current_mark();
    return active && m >= 0 ? marks[m].info : "";
}

int player_index(void) {
    int m = current_mark();
    return active && m >= 0 ? marks[m].index : -1;
}

int player_position(void) {
    int m = current_mark();
    if (!active || m < 0 || !dev_rate) return 0;
    Uint64 p = played();
    return (int)((marks[m].offset + (p > marks[m].start ? p - marks[m].start : 0)) / (unsigned)dev_rate);
}

void player_set_gain(int mode) {
    int i = player_index(), pos = player_position();
    player_gain = mode;
    if (i >= 0) start_at(i, pos);
}

static void reserve(int n) {
    if (n <= capacity) return;
    capacity = n * 2;
    queue = realloc(queue, sizeof *queue * (size_t)capacity);
    unshuffled = realloc(unshuffled, sizeof *unshuffled * (size_t)capacity);
    if (!queue || !unshuffled) { puts("out of memory"); exit(1); }
}

/* shuffle everything after "keep", which moves to the front */
static void shuffle_from(int keep) {
    if (queue_len < 2) return;
    if (keep >= 0) { int t = queue[0]; queue[0] = queue[keep]; queue[keep] = t; }
    for (int i = queue_len - 1; i > (keep >= 0 ? 1 : 0); i--) {
        int lo = keep >= 0 ? 1 : 0;
        int j = lo + rand() % (i - lo + 1), t = queue[i];
        queue[i] = queue[j];
        queue[j] = t;
    }
}

void player_set(const int *ids, int n, int start) {
    stop();
    if (n <= 0) { queue_len = 0; return; }
    reserve(n);
    memcpy(queue, ids, sizeof *ids * (size_t)n);
    memcpy(unshuffled, ids, sizeof *ids * (size_t)n);
    queue_len = n;
    if (player_shuffle) { shuffle_from(start); start = 0; }
    player_paused = 0;
    if (dev) SDL_PauseAudioDevice(dev, 0);
    start_at(start, 0);
}

void player_add(const int *ids, int n) {
    if (n <= 0) return;
    if (!queue_len) { player_set(ids, n, 0); return; }
    reserve(queue_len + n);
    memcpy(queue + queue_len, ids, sizeof *ids * (size_t)n);
    memcpy(unshuffled + queue_len, ids, sizeof *ids * (size_t)n);
    queue_len += n;
}

void player_jump(int index) {
    player_paused = 0;
    if (dev) SDL_PauseAudioDevice(dev, 0);
    start_at(index, 0);
}

/* the queue as it was before the last drop, so a slip can be undone */
static int *kept, *kept_unshuffled, kept_len, kept_index, kept_pos;

void player_undrop(void) {
    if (!kept_len) return;
    reserve(kept_len);
    memcpy(queue, kept, sizeof *queue * (size_t)kept_len);
    memcpy(unshuffled, kept_unshuffled, sizeof *queue * (size_t)kept_len);
    queue_len = kept_len;
    kept_len = 0;
    if (kept_index < 0) return;
    player_paused = 0;
    if (dev) SDL_PauseAudioDevice(dev, 0);
    start_at(kept_index, kept_pos);
}

void player_drop(int id) {
    int i = player_index(), pos = player_position();
    kept = realloc(kept, sizeof *kept * (size_t)(queue_len + 1));
    kept_unshuffled = realloc(kept_unshuffled, sizeof *kept * (size_t)(queue_len + 1));
    if (!kept || !kept_unshuffled) { puts("out of memory"); exit(1); }
    if (queue_len) {
        memcpy(kept, queue, sizeof *kept * (size_t)queue_len);
        memcpy(kept_unshuffled, unshuffled, sizeof *kept * (size_t)queue_len);
    }
    kept_len = queue_len;
    kept_index = i;
    kept_pos = pos;
    int current = i >= 0 && queue[i] == id, at = 0, n = 0, m = 0;
    for (int k = 0; k < queue_len; k++) {
        if (k == i) at = n;
        if (queue[k] != id) queue[n++] = queue[k];
        if (unshuffled[k] != id) unshuffled[m++] = unshuffled[k];
    }
    if (n == queue_len) return;
    queue_len = n;
    if (i < 0) return;
    if (!current) { start_at(at, pos); return; }
    if (at >= n) at = player_repeat == REPEAT_ALL && n ? 0 : -1;
    if (at < 0) stop();
    else player_jump(at);
}

void player_toggle_pause(void) {
    if (!active) { player_jump(0); return; }
    player_paused = !player_paused;
    if (dev) SDL_PauseAudioDevice(dev, player_paused);
}

void player_skip(int step) {
    int i = player_index();
    if (i < 0) return;
    if (step < 0 && player_position() > 3) step = 0;           /* back restarts the song first */
    i += step;
    if (i < 0) i = player_repeat == REPEAT_ALL ? queue_len - 1 : 0;
    if (i >= queue_len) { if (player_repeat != REPEAT_ALL) return; i = 0; }
    start_at(i, 0);
}

void player_seek(int seconds) {
    int i = player_index();
    if (i < 0) return;
    int to = player_position() + seconds, len = lib->tracks[queue[i]].seconds;
    if (to < 0) to = 0;
    if (len && to > len - 1) to = len - 1;
    start_at(i, to);
}

/* if the next song was already decoded ahead, redo it after a change of order */
static void refresh(int index, int pos) {
    if (index >= 0 && (decoding != index || !dec)) start_at(index, pos);
    else if (index >= 0) { decoding = index; if (nmarks) marks[nmarks - 1].index = index; }
}

void player_toggle_shuffle(void) {
    player_shuffle = !player_shuffle;
    int i = player_index(), pos = player_position();
    int song = i >= 0 ? queue[i] : -1;
    if (player_shuffle) {
        memcpy(unshuffled, queue, sizeof *queue * (size_t)queue_len);
        shuffle_from(i);
        i = song >= 0 ? 0 : -1;
    } else if (queue_len) {
        memcpy(queue, unshuffled, sizeof *queue * (size_t)queue_len);
        for (i = 0; i < queue_len && queue[i] != song; i++) {}
        if (i == queue_len) i = -1;
    }
    refresh(i, pos);
}

void player_next_repeat(void) {
    int i = player_index(), pos = player_position();
    player_repeat = (player_repeat + 1) % 3;
    if (i >= 0 && decoding != i) start_at(i, pos);
}

void player_init(const Library *library) { lib = library; srand(SDL_GetTicks() ^ (unsigned)SDL_GetPerformanceCounter()); }

void player_close(void) {
    stop();
    if (dev) SDL_CloseAudioDevice(dev);
    dev = 0;
    eq_set_device(0);
}

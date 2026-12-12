#include "player.h"
#include <FLAC/stream_decoder.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MARKS 64
int *queue, queue_len;
int player_shuffle, player_repeat, player_paused;
static int *unshuffled, capacity;
static const Library *lib;

static SDL_AudioDeviceID dev;
static int dev_rate;
static FLAC__StreamDecoder *dec;
static int decoding = -1;                  /* queue index being (or last) decoded */
static int active;                         /* something is playing or paused */
static int failures;
static Uint64 pushed;                      /* sample frames queued since the last restart */
/* where each song starts in the stream of queued audio, so songs can run together with no gap */
static struct { int index; Uint64 start, offset; } marks[MARKS];
static int nmarks;

static Uint64 played(void) {
    Uint64 waiting = dev ? SDL_GetQueuedAudioSize(dev) / 8 : 0;
    return pushed > waiting ? pushed - waiting : 0;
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
    SDL_AudioSpec want = {0}, got;
    want.freq = rate; want.format = AUDIO_S32SYS; want.channels = 2; want.samples = 2048;
    dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
    if (!dev) { printf("audio open failed: %s\n", SDL_GetError()); return 0; }
    dev_rate = rate;
    printf("audio open: %d Hz\n", rate);
    SDL_PauseAudioDevice(dev, player_paused);
    return 1;
}

static FLAC__StreamDecoderWriteStatus on_audio(const FLAC__StreamDecoder *d, const FLAC__Frame *f,
                                               const FLAC__int32 *const buf[], void *u) {
    (void)d; (void)u;
    static Sint32 out[65535 * 2];
    unsigned n = f->header.blocksize, shift = 32 - f->header.bits_per_sample;
    const FLAC__int32 *l = buf[0], *r = f->header.channels > 1 ? buf[1] : buf[0];
    for (unsigned i = 0; i < n; i++) {
        out[2 * i] = (Sint32)((Uint32)l[i] << shift);
        out[2 * i + 1] = (Sint32)((Uint32)r[i] << shift);
    }
    if (dev) SDL_QueueAudio(dev, out, n * 8);
    pushed += n;
    return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
}

static void on_error(const FLAC__StreamDecoder *d, FLAC__StreamDecoderErrorStatus s, void *u) {
    (void)d; (void)u;
    printf("flac error: %s\n", FLAC__StreamDecoderErrorStatusString[s]);
}

static void close_decoder(void) {
    if (dec) { FLAC__stream_decoder_delete(dec); dec = NULL; }
}

static void stop(void) {
    close_decoder();
    if (dev) SDL_ClearQueuedAudio(dev);
    pushed = 0;
    nmarks = 0;
    active = 0;
    decoding = -1;
}

/* open queue[index] and add it to the stream, optionally part way in */
static int open_song(int index, int at_seconds) {
    const Track *t = &lib->tracks[queue[index]];
    int rate = t->rate ? t->rate : 44100;
    decoding = index;
    if (!open_audio(rate)) return 0;
    dec = FLAC__stream_decoder_new();
    if (!dec || FLAC__stream_decoder_init_file(dec, t->path, on_audio, NULL, on_error, NULL)
                != FLAC__STREAM_DECODER_INIT_STATUS_OK ||
        !FLAC__stream_decoder_process_until_end_of_metadata(dec)) {
        printf("cannot open: %s\n", t->path);
        close_decoder();
        return 0;
    }
    if (nmarks == MARKS) { memmove(marks, marks + 1, sizeof marks[0] * (MARKS - 1)); nmarks--; }
    marks[nmarks].index = index;
    marks[nmarks].start = pushed;
    marks[nmarks].offset = (Uint64)at_seconds * (unsigned)rate;
    nmarks++;
    printf("playing: %s\n", t->path);
    if (at_seconds > 0 && !FLAC__stream_decoder_seek_absolute(dec, marks[nmarks - 1].offset)) {
        FLAC__stream_decoder_flush(dec);
        marks[nmarks - 1].offset = 0;
        FLAC__stream_decoder_reset(dec);
    }
    return 1;
}

static void start_at(int index, int at_seconds) {
    stop();
    if (index < 0 || index >= queue_len) return;
    active = 1;
    failures = 0;
    open_song(index, at_seconds);
}

static int following(int index) {
    if (player_repeat == REPEAT_ONE) return index;
    if (index + 1 < queue_len) return index + 1;
    return player_repeat == REPEAT_ALL ? 0 : -1;
}

void player_feed(void) {
    if (!active) return;
    for (int i = 0; i < 24; i++) {
        if (dev && SDL_GetQueuedAudioSize(dev) > (Uint32)dev_rate * 8 * 2) return;  /* ~2 s ahead */
        if (!dec) {
            int next = following(decoding);
            if (next < 0 || failures > 5) {
                if (!dev || !SDL_GetQueuedAudioSize(dev)) stop();
                return;
            }
            int rate = lib->tracks[queue[next]].rate;
            /* a different sample rate needs the output reopened: let the last song finish first */
            if (rate && rate != dev_rate && dev && SDL_GetQueuedAudioSize(dev)) return;
            if (rate && rate != dev_rate) { pushed = 0; nmarks = 0; }
            if (!open_song(next, 0)) { failures++; continue; }
        }
        FLAC__bool ok = FLAC__stream_decoder_process_single(dec);
        if (!ok || FLAC__stream_decoder_get_state(dec) >= FLAC__STREAM_DECODER_END_OF_STREAM) {
            failures = ok ? 0 : failures + 1;
            close_decoder();
        }
    }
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
}

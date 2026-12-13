#include "eq.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <strings.h>

#define PI 3.14159265358979323846
#define MAX_PHONES 64
#define MAX_PARTS 32                       /* filters in one headphone profile */
#define MAX_FILTERS (MAX_PARTS + EQ_SLIDERS)

enum { PEAK, LOW_SHELF, HIGH_SHELF };
typedef struct { int type; double fc, gain, q; } Part;
typedef struct { double b0, b1, b2, a1, a2, z[2][2]; } Filter;

static const double CENTRE[EQ_BANDS] = {31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
static const char *LABEL[EQ_SLIDERS] = {"31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k",
                                        "Bass", "Treble"};
static const struct { const char *name; signed char v[EQ_SLIDERS]; } PRESET[] = {
    {"Flat",          { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0, 0}},
    {"Bass boost",    { 4, 4, 3, 1, 0, 0, 0, 0, 0, 0,  3, 0}},
    {"Treble boost",  { 0, 0, 0, 0, 0, 1, 2, 3, 3, 3,  0, 3}},
    {"Vocal",         {-2,-2,-1, 0, 2, 3, 3, 2, 0,-1,  0, 0}},
    {"Rock",          { 4, 3, 2, 0,-1,-1, 1, 2, 3, 3,  0, 0}},
    {"Acoustic",      { 2, 2, 1, 0, 1, 1, 2, 2, 1, 1,  0, 0}},
    {"Electronic",    { 5, 4, 1, 0,-2, 0, 0, 1, 3, 4,  0, 0}},
    {"Loudness",      { 5, 3, 0, 0,-1, 0, 0, 1, 3, 2,  2, 1}},
};
#define PRESETS ((int)(sizeof PRESET / sizeof PRESET[0]))

/* your saved ones, which follow the built-in ones */
#define MAX_SAVED 64
static struct { char name[32]; signed char v[EQ_SLIDERS]; } saved[MAX_SAVED];
static int nsaved;
static char saved_path[300];

static struct { char name[64]; Part part[MAX_PARTS]; int n; } phones[MAX_PHONES];
static int nphones, chosen = -1;           /* -1: no correction */
static int on, value[EQ_SLIDERS], preset;  /* preset -1: not saved yet; from PRESETS on: saved[] */
static char settings_path[256];

static Filter filter[MAX_FILTERS];
static int nfilters, rate = 44100;
#define PREAMP_DEFAULT -6              /* headroom for boosts, so they do not hit the limiter */
static int preamp_db = PREAMP_DEFAULT;
static double preamp = 1, limit = 1, release;
static SDL_AudioDeviceID device;

/* the standard "audio EQ cookbook" biquads */
static void design(Filter *f, const Part *p, double fs) {
    double a = pow(10, p->gain / 40), w = 2 * PI * p->fc / fs, c = cos(w), al = sin(w) / (2 * p->q);
    double b0, b1, b2, a0, a1, a2;
    if (p->type == PEAK) {
        b0 = 1 + al * a; b1 = -2 * c; b2 = 1 - al * a;
        a0 = 1 + al / a; a1 = -2 * c; a2 = 1 - al / a;
    } else {
        double s = p->type == LOW_SHELF ? 1 : -1, r = 2 * sqrt(a) * al;
        b0 = a * ((a + 1) - s * (a - 1) * c + r);
        b1 = s * 2 * a * ((a - 1) - s * (a + 1) * c);
        b2 = a * ((a + 1) - s * (a - 1) * c - r);
        a0 = (a + 1) + s * (a - 1) * c + r;
        a1 = -s * 2 * ((a - 1) + s * (a + 1) * c);
        a2 = (a + 1) + s * (a - 1) * c - r;
    }
    f->b0 = b0 / a0; f->b1 = b1 / a0; f->b2 = b2 / a0; f->a1 = a1 / a0; f->a2 = a2 / a0;
}

static double magnitude(const Filter *f, double w) {
    double c1 = cos(w), s1 = sin(w), c2 = cos(2 * w), s2 = sin(2 * w);
    double nr = f->b0 + f->b1 * c1 + f->b2 * c2, ni = f->b1 * s1 + f->b2 * s2;
    double dr = 1 + f->a1 * c1 + f->a2 * c2, di = f->a1 * s1 + f->a2 * s2;
    return 10 * log10((nr * nr + ni * ni) / (dr * dr + di * di));
}

double eq_response(double hz) {
    double db = 0;
    if (on) for (int i = 0; i < nfilters; i++) db += magnitude(&filter[i], 2 * PI * hz / rate);
    return db;
}

static void add(Part p) {
    if (p.gain == 0 || p.fc <= 0 || p.fc > rate * 0.47 || p.q <= 0 || nfilters == MAX_FILTERS) return;
    design(&filter[nfilters++], &p, rate);
}

/* work the filters out again after any change */
static void rebuild(void) {
    Filter old[MAX_FILTERS];
    if (device) SDL_LockAudioDevice(device);
    int had = nfilters;
    memcpy(old, filter, sizeof filter);
    nfilters = 0;
    if (chosen >= 0) for (int i = 0; i < phones[chosen].n; i++) add(phones[chosen].part[i]);
    for (int i = 0; i < EQ_BANDS; i++) add((Part){PEAK, CENTRE[i], value[i], 1.41});
    add((Part){LOW_SHELF, 105, value[EQ_BANDS], 0.7});
    add((Part){HIGH_SHELF, 8000, value[EQ_BANDS + 1], 0.7});
    for (int i = 0; i < nfilters; i++) {             /* carry the history over, to avoid clicks */
        if (i < had) memcpy(filter[i].z, old[i].z, sizeof old[i].z);
        else memset(filter[i].z, 0, sizeof filter[i].z);
    }
    preamp = pow(10, preamp_db / 20.0);
    release = 1 - exp(-1 / (0.2 * rate));
    if (device) SDL_UnlockAudioDevice(device);
}

/* The preamp only moves when you move it. Should a peak still go past full scale, it alone is turned
   down, and the level comes back within a fraction of a second. */
void eq_process(Sint32 *s, int count) {
    if (!on) return;
    for (int n = 0; n < count; n++) {
        double out[2], peak = 0;
        for (int ch = 0; ch < 2; ch++) {
            double x = s[n * 2 + ch] * preamp;
            for (int i = 0; i < nfilters; i++) {
                Filter *f = &filter[i];
                double y = f->b0 * x + f->z[ch][0];
                f->z[ch][0] = f->b1 * x - f->a1 * y + f->z[ch][1];
                f->z[ch][1] = f->b2 * x - f->a2 * y;
                x = y;
            }
            out[ch] = x;
            if (fabs(x) > peak) peak = fabs(x);
        }
        double need = peak > 2147483647.0 ? 2147483647.0 / peak : 1;
        limit = need < limit ? need : limit + (need - limit) * release;
        for (int ch = 0; ch < 2; ch++) s[n * 2 + ch] = (Sint32)(out[ch] * limit);
    }
}

void eq_set_device(SDL_AudioDeviceID d) { device = d; }

void eq_set_rate(int r) {
    rate = r;
    nfilters = 0;                                    /* start the new stream clean */
    limit = 1;
    rebuild();
}

/* AutoEq's "ParametricEQ.txt": Filter 1: ON PK Fc 823 Hz Gain 4.5 dB Q 0.26 */
static int read_profile(const char *path, Part *part) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[256];
    int n = 0;
    while (n < MAX_PARTS && fgets(line, sizeof line, f)) {
        const char *at = strstr(line, ": ON ");
        if (strncmp(line, "Filter", 6) || !at) continue;
        char type[8];
        Part p = {PEAK, 0, 0, 0.7};
        if (sscanf(at + 5, "%7s Fc %lf Hz Gain %lf dB Q %lf", type, &p.fc, &p.gain, &p.q) < 3) continue;
        if (!strncmp(type, "LS", 2)) p.type = LOW_SHELF;
        else if (!strncmp(type, "HS", 2)) p.type = HIGH_SHELF;
        else if (strcmp(type, "PK")) continue;
        if (p.gain > 30 || p.gain < -30) continue;
        part[n++] = p;
    }
    fclose(f);
    return n;
}

static int by_name(const void *a, const void *b) { return strcasecmp(a, b); }

static void load_profiles(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while (nphones < MAX_PHONES && (e = readdir(d))) {
        size_t len = strlen(e->d_name);
        if (e->d_name[0] == '.' || len < 5 || strcasecmp(e->d_name + len - 4, ".txt")) continue;
        char path[800];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        phones[nphones].n = read_profile(path, phones[nphones].part);
        if (!phones[nphones].n) { printf("headphone file not understood: %s\n", e->d_name); continue; }
        snprintf(phones[nphones].name, sizeof phones[0].name, "%.*s", (int)len - 4, e->d_name);
        char *tail = strstr(phones[nphones].name, " ParametricEQ");
        if (tail) *tail = 0;
        nphones++;
    }
    closedir(d);
    qsort(phones, (size_t)nphones, sizeof phones[0], by_name);
}

static void load_saved(void) {
    FILE *f = fopen(saved_path, "r");
    if (!f) return;
    char line[256];
    while (nsaved < MAX_SAVED && fgets(line, sizeof line, f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        snprintf(saved[nsaved].name, sizeof saved[0].name, "%.31s", line);
        char *p = tab + 1;
        for (int i = 0; i < EQ_SLIDERS; i++) {
            long v = strtol(p, &p, 10);
            saved[nsaved].v[i] = (signed char)(v > EQ_MAX ? EQ_MAX : v < -EQ_MAX ? -EQ_MAX : v);
        }
        nsaved++;
    }
    fclose(f);
}

int eq_save_as(const char *name) {
    for (int i = 0; i < PRESETS; i++) if (!strcasecmp(PRESET[i].name, name)) return 0;
    int k = 0;
    while (k < nsaved && strcasecmp(saved[k].name, name)) k++;    /* the same name replaces */
    if (k == MAX_SAVED) return 0;
    snprintf(saved[k].name, sizeof saved[0].name, "%.31s", name);
    for (int i = 0; i < EQ_SLIDERS; i++) saved[k].v[i] = (signed char)value[i];
    if (k == nsaved) nsaved++;
    char tmp[320];
    snprintf(tmp, sizeof tmp, "%s.tmp", saved_path);
    FILE *f = fopen(tmp, "w");
    if (!f) return 0;
    for (int i = 0; i < nsaved; i++) {
        fprintf(f, "%s\t", saved[i].name);
        for (int j = 0; j < EQ_SLIDERS; j++) fprintf(f, " %d", saved[i].v[j]);
        fputc('\n', f);
    }
    if (fclose(f) || rename(tmp, saved_path)) return 0;
    preset = PRESETS + k;
    eq_save();
    return 1;
}

void eq_init(const char *headphone_dir, const char *settings) {
    snprintf(settings_path, sizeof settings_path, "%s", settings);
    load_profiles(headphone_dir);
    snprintf(saved_path, sizeof saved_path, "%s.saved", settings);
    load_saved();
    FILE *f = fopen(settings_path, "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "on ", 3)) on = atoi(line + 3) != 0;
            else if (!strncmp(line, "preset ", 7)) preset = atoi(line + 7);
            else if (!strncmp(line, "sliders ", 8)) {
                char *p = line + 8;
                for (int i = 0; i < EQ_SLIDERS; i++) {
                    long v = strtol(p, &p, 10);
                    value[i] = v > EQ_MAX ? EQ_MAX : v < -EQ_MAX ? -EQ_MAX : (int)v;
                }
            } else if (!strncmp(line, "preamp ", 7)) {
                int v = atoi(line + 7);
                preamp_db = v > EQ_MAX ? EQ_MAX : v < -EQ_MAX ? -EQ_MAX : v;
            } else if (!strncmp(line, "headphones ", 11)) {
                for (int i = 0; i < nphones; i++) if (!strcmp(phones[i].name, line + 11)) chosen = i;
            }
        }
        fclose(f);
    }
    if (preset < -1 || preset >= PRESETS + nsaved) preset = -1;
    rebuild();
}

void eq_save(void) {
    FILE *f = fopen(settings_path, "w");
    if (!f) return;
    fprintf(f, "on %d\npreset %d\nsliders", on, preset);
    for (int i = 0; i < EQ_SLIDERS; i++) fprintf(f, " %d", value[i]);
    fprintf(f, "\npreamp %d\nheadphones %s\n", preamp_db, chosen >= 0 ? phones[chosen].name : "");
    fclose(f);
}

int eq_on(void) { return on; }
int eq_value(int i) { return i == EQ_PREAMP ? preamp_db : value[i]; }
const char *eq_label(int i) { return i == EQ_PREAMP ? "Pre" : LABEL[i]; }
const char *eq_preset_name(void) {
    return preset < 0 ? "Your own" : preset < PRESETS ? PRESET[preset].name : saved[preset - PRESETS].name;
}
const char *eq_headphones_name(void) { return chosen >= 0 ? phones[chosen].name : "None"; }

/* any change switches the equalizer on, so that it can be heard */
static void changed(void) { rebuild(); eq_save(); }

void eq_toggle(void) { on = !on; changed(); }

void eq_adjust(int i, int step) {
    int v = eq_value(i) + step;
    if (v > EQ_MAX || v < -EQ_MAX) return;
    if (i == EQ_PREAMP) preamp_db = v;               /* not part of a preset */
    else { value[i] = v; preset = -1; }
    on = 1;
    changed();
}

void eq_next_preset(void) {
    preset = (preset + 1) % (PRESETS + nsaved);
    const signed char *v = preset < PRESETS ? PRESET[preset].v : saved[preset - PRESETS].v;
    for (int i = 0; i < EQ_SLIDERS; i++) value[i] = v[i];
    on = 1;
    changed();
}

void eq_next_headphones(void) {
    chosen = chosen + 1 < nphones ? chosen + 1 : -1;
    on = 1;
    changed();
}

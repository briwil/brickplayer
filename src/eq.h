/* The equalizer: ten bands, bass and treble, presets and headphone correction. */
#ifndef EQ_H
#define EQ_H
#include <SDL.h>

#define EQ_BANDS 10
#define EQ_SLIDERS (EQ_BANDS + 2)     /* the bands, then bass and treble */
#define EQ_MAX 12                     /* dB each way */
#define EQ_PREAMP EQ_SLIDERS          /* the preamp is adjusted like one more slider */

void eq_init(const char *headphone_dir, const char *settings);   /* reads both */
void eq_save(void);

int eq_on(void);
void eq_toggle(void);
int eq_value(int slider);
const char *eq_label(int slider);
void eq_adjust(int slider, int step);
const char *eq_preset_name(void);
void eq_next_preset(void);
int eq_save_as(const char *name);     /* keep the sliders as a preset; 0 if it cannot be saved */
const char *eq_headphones_name(void);
void eq_next_headphones(void);
double eq_response(double hz);        /* dB of everything that is switched on */

/* called by the audio output */
void eq_set_rate(int rate);
void eq_process(Sint32 *frames, int count);
/* the audio device to hold while settings change */
void eq_set_device(SDL_AudioDeviceID dev);
#endif

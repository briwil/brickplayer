/* One way to read FLAC, MP3 and M4A: always 32-bit stereo at the file's own sample rate. */
#ifndef DECODE_H
#define DECODE_H
#include <SDL.h>

typedef struct Decoder Decoder;

Decoder *dec_open(const char *path);                 /* NULL if it cannot be played */
int dec_read(Decoder *d, const Sint32 **samples);    /* frames read; 0 at the end */
void dec_seek(Decoder *d, double seconds);
void dec_close(Decoder *d);
int dec_rate(const Decoder *d);
int dec_seconds(const Decoder *d);
const char *dec_codec(const Decoder *d);
const char *dec_tag(const Decoder *d, const char *name);              /* NULL if missing */
const unsigned char *dec_picture(const Decoder *d, int *size);        /* embedded cover */
float dec_gain(const Decoder *d, int album);         /* ReplayGain as a volume factor */
#endif

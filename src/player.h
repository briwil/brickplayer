/* The queue and gapless FLAC playback. */
#ifndef PLAYER_H
#define PLAYER_H
#include "library.h"

enum { REPEAT_OFF, REPEAT_ALL, REPEAT_ONE };
enum { GAIN_OFF, GAIN_TRACK, GAIN_ALBUM };

extern int *queue, queue_len;
extern int player_shuffle, player_repeat, player_paused, player_gain;

void player_init(const Library *lib);
void player_set(const int *ids, int n, int start);   /* replace the queue and play */
void player_add(const int *ids, int n);              /* add to the end */
void player_jump(int index);
void player_undrop(void);                           /* put back what the last drop took out */
void player_drop(int id);                            /* take a song out; move on if it was playing */
void player_feed(void);                              /* call often */
void player_toggle_pause(void);
void player_skip(int step);
void player_seek(int seconds);                       /* relative */
void player_toggle_shuffle(void);
void player_next_repeat(void);
int player_index(void);                              /* queue position being heard, -1 if stopped */
int player_position(void);                           /* seconds into that song */
void player_set_gain(int mode);
const char *player_info(void);                       /* e.g. "FLAC 44.1 kHz" */
void player_close(void);
#endif

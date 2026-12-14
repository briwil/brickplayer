/* Notices the volume buttons, so Now Playing can show the level. Knulli itself changes it. */
#ifndef VOLUME_H
#define VOLUME_H
void volume_start(void);
void volume_watch(int on);        /* is the screen that shows it up? */
void volume_poke(void);           /* as if a volume button were pressed (for tests) */
/* the level 0..100 and how long ago it was touched; 0 if there is nothing to show */
int volume_recent(int *level, unsigned *ago);
void volume_stop(void);
#endif

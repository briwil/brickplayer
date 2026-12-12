/* The music library: scanning, tags, cache and playlists. */
#ifndef LIBRARY_H
#define LIBRARY_H
#include <SDL.h>

typedef struct {
    char *path, *artist, *album, *title;
    int track, disc, year, rate, seconds;
    long long size, mtime;
} Track;

typedef struct { char *name; int first, count; } Group;          /* a run of tracks */
typedef struct { char *name; int *ids; int count, total; } Playlist;

typedef struct {
    Track *tracks; int ntracks;                                   /* sorted artist, year, album, disc, track */
    Group *artists; int nartists;
    Playlist *lists; int nlists;
} Library;

extern SDL_atomic_t lib_progress;                                 /* songs found so far */

void library_load(Library *lib, const char *cache_file);          /* slow: run in a thread */
int library_albums(const Library *lib, int artist, Group *out, int max);
#endif

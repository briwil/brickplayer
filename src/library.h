/* The music library: scanning, tags, cache and playlists. */
#ifndef LIBRARY_H
#define LIBRARY_H
#include <SDL.h>

typedef struct {
    char *path, *artist, *album, *title;
    int track, disc, year, rate, seconds;
    long long size, mtime;
    char *genre;
} Track;

typedef struct { char *name; int first, count; } Group;          /* a run of tracks */
typedef struct { char *name, *file; int *ids; char **lines; int count, total, cap; } Playlist;
typedef struct { char *name; int *ids; int count; } Bucket;       /* the songs of a genre or year */

typedef struct {
    Track *tracks; int ntracks;                                   /* sorted artist, year, album, disc, track */
    Group *artists; int nartists;
    Playlist *lists; int nlists, lists_cap;
    Group *albums; int nalbums;                                   /* in library order: by artist */
    Group *albums_az;                                             /* the same albums by name */
    int *by_title, *by_path;                                      /* every song, sorted */
    Bucket *genres; int ngenres;
    Bucket *years; int nyears;                                    /* newest first */
    char *roots[8]; int nroots;                                   /* the music folders */
} Library;

/* Move a new song to root/Artist/Album/name, using folders already there. 1 moved, 0 it names no
   artist (left alone), -1 that song is already there, -2 it could not be moved. */
int library_file(const char *root, const char *file, const char *name);

extern SDL_atomic_t lib_progress;                                 /* songs found so far */

void library_load(Library *lib, const char *cache_file);          /* slow: run in a thread */
int library_albums(const Library *lib, int artist, Group *out, int max);

/* playlists: each change is written straight to its .m3u8 file */
int library_find_list(const Library *lib, const char *name);      /* -1 if there is none */
int library_new_list(Library *lib, const char *name);             /* or the one with that name; -1 on failure */
int library_list_has(const Library *lib, int list, int track);
int library_list_add(Library *lib, int list, int track);          /* 0 if it could not be saved */
int library_list_remove(Library *lib, int list, int track);
/* drop a playlist, not its songs: the file is renamed with ".deleted" on the end; 0 if it cannot be */
int library_delete_list(Library *lib, int list);
/* delete the files of every song on a list, for good; returns how many went */
int library_delete_files(Library *lib, int list, int *failed);
#endif

/* Find artists, albums and songs by part of their name. */
#include "library.h"
enum { FOUND_ARTIST, FOUND_ALBUM, FOUND_SONG };
typedef struct { int kind, id, count; } Found;       /* id: artist number, or first track */
#define MAX_FOUND 300
int search(const Library *lib, const char *query, Found *out);

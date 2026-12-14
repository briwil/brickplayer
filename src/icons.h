/* The coloured menu icons, drawn by the app itself. */
#include <SDL.h>
enum { ICON_SONGS, ICON_FOLDERS, ICON_ALBUMS, ICON_ARTISTS, ICON_BY_ARTIST, ICON_GENRES, ICON_YEARS,
       ICON_PLAYLISTS, ICON_LOW, ICON_RECENT, ICON_QUEUE, ICON_SEARCH, ICON_EQ, ICON_GAIN, ICON_BUTTONS,
       ICON_QUIT, ICON_THEME, ICON_LIGHTS, ICON_PHONE, ICON_HIGH, ICON_VIEW, ICONS };
#define ICON_SIZE 60
void icon_draw(SDL_Renderer *ren, int icon, int x, int y);

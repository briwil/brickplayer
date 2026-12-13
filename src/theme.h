/* Colour themes: a few built in, and your own as text files in themes/. Safe to call from any thread. */
#ifndef THEME_H
#define THEME_H
#include <SDL.h>

enum { C_BG, C_PANEL, C_SELECTED, C_ACCENT, C_TEXT, C_GREY, C_RECORD, THEME_COLORS };
#define THEME_NAME 25
#define MAX_THEMES 64
typedef struct { char name[THEME_NAME]; int builtin; Uint32 c[THEME_COLORS]; } Theme;

extern const char *const THEME_KEY[THEME_COLORS];        /* as written in the files */
extern const char *const THEME_LABEL[THEME_COLORS];      /* as shown on screen */

void theme_init(void);
int theme_count(void);
Theme theme_get(int i);
int theme_active(void);
void theme_use(int i);
int theme_find(const char *name);                        /* -1 if there is none */
/* writes themes/<name>.txt; returns its number, or -1 (a bad or built-in name, or the file would not write) */
int theme_save(const char *name, const Uint32 *colours);
#endif

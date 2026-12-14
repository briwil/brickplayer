#include "menu.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SDL_mutex *lock;                                  /* the web server changes the order too */
static const char *name[MENU_MAX];
static int order[MENU_MAX], count;
static char path[1024];

int menu_count(void) { return count; }
const char *menu_name(int item) { return name[item]; }

int menu_at(int row) {
    SDL_LockMutex(lock);
    int item = row >= 0 && row < count ? order[row] : 0;
    SDL_UnlockMutex(lock);
    return item;
}

static void save(void) {                                 /* by name, so new items do not upset it */
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < count; i++) fprintf(f, "%s\n", name[order[i]]);
    fclose(f);
}

static void arrange(const char *list, char split) {
    int used[MENU_MAX] = {0}, n = 0;
    while (*list) {
        size_t len = strcspn(list, (char[]){split, 0});
        for (int i = 0; i < count; i++)
            if (!used[i] && strlen(name[i]) == len && !memcmp(name[i], list, len)) { order[n++] = i; used[i] = 1; break; }
        list += len;
        if (*list) list++;
    }
    for (int i = 0; i < count; i++)                      /* not mentioned: after the rest */
        if (!used[i]) order[n++] = i;
}

void menu_set(const char *list) {
    SDL_LockMutex(lock);
    arrange(list, '|');
    save();
    SDL_UnlockMutex(lock);
}

int menu_move(int row, int by) {
    SDL_LockMutex(lock);
    int to = row + by;
    if (row >= 0 && row < count && to >= 0 && to < count) {
        int item = order[row];
        order[row] = order[to];
        order[to] = item;
        save();
    } else to = row;
    SDL_UnlockMutex(lock);
    return to;
}

void menu_init(const char *const *names, int n, const char *file) {
    lock = SDL_CreateMutex();
    count = n < MENU_MAX ? n : MENU_MAX;
    for (int i = 0; i < count; i++) { name[i] = names[i]; order[i] = i; }
    snprintf(path, sizeof path, "%s", file);
    char list[2048];
    FILE *f = fopen(path, "r");
    if (!f) return;
    list[fread(list, 1, sizeof list - 1, f)] = 0;
    fclose(f);
    arrange(list, '\n');
}

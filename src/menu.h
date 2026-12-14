/* The order of the home menu, changed on the Brick or from the web page. */
#ifndef MENU_H
#define MENU_H
#define MENU_MAX 32

/* names: each item's name, in the built-in order; file: where a changed order is kept */
void menu_init(const char *const *names, int count, const char *file);
int menu_at(int row);                                    /* which item is on that row */
int menu_move(int row, int by);                          /* the row it ends up on */
void menu_set(const char *list);                         /* names split by '|'; any left out go last */
int menu_count(void);
const char *menu_name(int item);
#endif

/* A small page on the home network: send music to the Brick, and choose and make colour themes. */
#ifndef WEB_H
#define WEB_H
void web_start(void);
void web_stop(void);
const char *web_address(void);                           /* "192.168.1.5:8080", or "" without a network */

/* Music is only taken while the Brick says so. music: the folder to put it under, or NULL to refuse. */
void web_allow(const char *music);
typedef struct {
    char name[128];                                      /* the file arriving, or the last one */
    long long done, total;
    int receiving, added;                                /* added: files since web_added_seen() */
} WebStatus;
void web_status(WebStatus *out);
void web_added_seen(void);
#endif

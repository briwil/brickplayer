/* A small page on the home network for choosing and making colour themes. */
#ifndef WEB_H
#define WEB_H
void web_start(void);
void web_stop(void);
const char *web_address(void);                           /* "192.168.1.5:8080", or "" without a network */
#endif

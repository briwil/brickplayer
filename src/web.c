#define _GNU_SOURCE
#include "web.h"
#include "theme.h"
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

static const char HEAD[] =
"<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
"<title>BrickPlayer themes</title><style>"
"body{font:16px system-ui,sans-serif;background:#1a1a1a;color:#eee;max-width:420px;margin:24px auto;padding:0 16px}"
"h1{font-size:22px}label{display:flex;justify-content:space-between;align-items:center;margin:8px 0}"
"select,input[type=text],button{font:inherit;padding:8px;border-radius:6px;border:1px solid #555;background:#2a2a2a;color:#eee}"
"input[type=color]{width:64px;height:36px;border:0;background:none}button{margin:8px 8px 0 0;cursor:pointer}"
"#p{border-radius:8px;padding:12px;margin:16px 0}#p div{padding:6px 10px;border-left:6px solid transparent}"
"</style></head><body><h1>BrickPlayer themes</h1>"
"<label>Theme<select id=t></select></label><button id=use>Use this theme</button>"
"<div id=p><div id=h><b>Library</b></div><div id=s>Selected song<br><small>Artist</small></div>"
"<div id=o>Another song<br><small>Artist</small></div><div id=m>Mini player</div>"
"<div id=r>Record background</div></div><div id=c></div>"
"<label>Name<input type=text id=n maxlength=24></label><button id=save>Save and use</button><p id=msg></p>"
"<script>var D=";

static const char TAIL[] =
";var $=function(i){return document.getElementById(i)};"
"D.keys.forEach(function(k,i){var l=document.createElement('label');l.textContent=D.labels[i];"
"var x=document.createElement('input');x.type='color';x.id=k;x.oninput=show;l.appendChild(x);$('c').appendChild(l)});"
"D.themes.forEach(function(t,i){$('t').add(new Option(t.name,i))});$('t').value=D.active;"
"function v(i){return $(D.keys[i]).value}"
"function show(){$('p').style.background=v(0);$('p').style.color=v(4);$('h').style.color=v(3);"
"$('s').style.background=v(2);$('s').style.borderLeftColor=v(3);$('m').style.background=v(1);"
"$('r').style.background=v(6);document.querySelectorAll('small').forEach(function(e){e.style.color=v(5)})}"
"function pick(){var t=D.themes[$('t').value];t.c.forEach(function(c,i){$(D.keys[i]).value=c});"
"$('n').value=t.builtin?'':t.name;show()}"
"$('t').onchange=pick;pick();"
"function send(path,o){return fetch(path,{method:'POST',headers:{'X-BrickPlayer':'1'},body:new URLSearchParams(o)})"
".then(function(r){return r.text().then(function(s){$('msg').textContent=s;return r.ok})})"
".catch(function(){$('msg').textContent='Could not reach the Brick';return false})}"
"$('use').onclick=function(){send('/use',{name:D.themes[$('t').value].name})};"
"$('save').onclick=function(){var o={name:$('n').value.trim()};D.keys.forEach(function(k){o[k]=$(k).value});"
"send('/save',o).then(function(ok){if(ok)setTimeout(function(){location.reload()},700)})};"
"</script></body></html>";

static SDL_Thread *thread;
static SDL_atomic_t stop;
static int sock = -1, port;

const char *web_address(void) {
    static char out[64];
    static Uint32 checked;
    Uint32 now = SDL_GetTicks();
    if (checked && now - checked < 3000) return out;
    checked = now ? now : 1;
    out[0] = 0;
    struct ifaddrs *all;
    if (sock < 0 || getifaddrs(&all)) return out;
    for (struct ifaddrs *a = all; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || (a->ifa_flags & IFF_LOOPBACK) ||
            !(a->ifa_flags & IFF_UP)) continue;
        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr, ip, sizeof ip);
        snprintf(out, sizeof out, "%s:%d", ip, port);
        break;
    }
    freeifaddrs(all);
    return out;
}

static void put(int fd, const char *s, size_t n) {
    while (n) {
        ssize_t done = send(fd, s, n, MSG_NOSIGNAL);
        if (done <= 0) return;
        s += done;
        n -= (size_t)done;
    }
}

static void reply(int fd, const char *status, const char *type, const char *body, size_t n) {
    char h[256];
    int len = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %zu\r\n"
                       "Cache-Control: no-store\r\nConnection: close\r\n\r\n", status, type, n);
    put(fd, h, (size_t)len);
    put(fd, body, n);
}
static void say(int fd, const char *status, const char *what) { reply(fd, status, "text/plain", what, strlen(what)); }

/* the page, with the themes written into it */
static void page(int fd) {
    size_t cap = sizeof HEAD + sizeof TAIL + 1024 + MAX_THEMES * 160, n = 0;
    char *b = malloc(cap);
    if (!b) return;
#define ADD(...) n += (size_t)snprintf(b + n, cap - n, __VA_ARGS__)
    ADD("%s{\"active\":%d,\"keys\":[", HEAD, theme_active());
    for (int k = 0; k < THEME_COLORS; k++) ADD("%s\"%s\"", k ? "," : "", THEME_KEY[k]);
    ADD("],\"labels\":[");
    for (int k = 0; k < THEME_COLORS; k++) ADD("%s\"%s\"", k ? "," : "", THEME_LABEL[k]);
    ADD("],\"themes\":[");
    for (int i = 0, all = theme_count(); i < all; i++) {
        Theme t = theme_get(i);
        ADD("%s{\"name\":\"%s\",\"builtin\":%d,\"c\":[", i ? "," : "", t.name, t.builtin);
        for (int k = 0; k < THEME_COLORS; k++) ADD("%s\"#%06x\"", k ? "," : "", (unsigned)t.c[k]);
        ADD("]}");
    }
    ADD("]}%s", TAIL);
#undef ADD
    reply(fd, "200 OK", "text/html", b, n);
    free(b);
}

static int hex(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* one value out of "a=1&b=2", decoded; 0 if it is missing or too long */
static int field(const char *body, const char *key, char *out, size_t cap) {
    size_t kl = strlen(key);
    for (const char *p = body; p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL) {
        if (strncmp(p, key, kl) || p[kl] != '=') continue;
        size_t n = 0;
        for (p += kl + 1; *p && *p != '&'; p++) {
            char c = *p == '+' ? ' ' : *p;
            if (c == '%' && hex(p[1]) >= 0 && hex(p[2]) >= 0) {
                c = (char)(hex(p[1]) * 16 + hex(p[2]));
                p += 2;
            }
            if (n + 1 >= cap || !c) return 0;
            out[n++] = c;
        }
        out[n] = 0;
        return 1;
    }
    return 0;
}

static void serve(int fd) {
    struct timeval wait = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
    char req[4096];
    size_t n = 0, need = 0;
    char *body = NULL;
    Uint32 began = SDL_GetTicks();
    while (n + 1 < sizeof req && SDL_GetTicks() - began < 4000) {
        ssize_t got = recv(fd, req + n, sizeof req - 1 - n, 0);
        if (got <= 0) return;
        n += (size_t)got;
        req[n] = 0;
        if (!body && (body = strstr(req, "\r\n\r\n"))) {
            body += 4;
            const char *cl = strcasestr(req, "\r\nContent-Length:");
            long len = cl && cl < body ? strtol(cl + 17, NULL, 10) : 0;
            if (len < 0 || len > 2048) { say(fd, "413 Too Large", "Too much"); return; }
            need = (size_t)(body - req) + (size_t)len;
        }
        if (body && n >= need) break;
    }
    if (!body || n < need) return;
    if (!strncmp(req, "GET / ", 6)) { page(fd); return; }
    if (strncmp(req, "POST ", 5)) { say(fd, "404 Not Found", "Nothing here"); return; }
    /* only our own page sends this: another web site cannot post to the Brick from your browser */
    const char *mark = strcasestr(req, "\r\nX-BrickPlayer:");
    if (!mark || mark > body) { say(fd, "403 Forbidden", "Not allowed"); return; }
    char name[64];
    if (!field(body, "name", name, sizeof name)) { say(fd, "400 Bad Request", "Give it a name"); return; }
    if (!strncmp(req, "POST /use ", 10)) {
        int i = theme_find(name);
        if (i < 0) { say(fd, "404 Not Found", "No theme by that name"); return; }
        theme_use(i);
        say(fd, "200 OK", "Done");
    } else if (!strncmp(req, "POST /save ", 11)) {
        Uint32 c[THEME_COLORS];
        for (int k = 0; k < THEME_COLORS; k++) {
            char v[16];
            char *end;
            if (!field(body, THEME_KEY[k], v, sizeof v) || v[0] != '#' || strlen(v) != 7) {
                say(fd, "400 Bad Request", "A color is missing");
                return;
            }
            c[k] = (Uint32)strtoul(v + 1, &end, 16);
            if (*end) { say(fd, "400 Bad Request", "That is not a color"); return; }
        }
        int i = theme_save(name, c);
        if (i < 0) { say(fd, "400 Bad Request", "Pick a different name (letters and numbers)"); return; }
        theme_use(i);
        say(fd, "200 OK", "Saved");
    } else say(fd, "404 Not Found", "Nothing here");
}

static int run(void *unused) {
    (void)unused;
    while (!SDL_AtomicGet(&stop)) {
        struct pollfd p = {sock, POLLIN, 0};
        if (poll(&p, 1, 200) <= 0) continue;
        int fd = accept4(sock, NULL, NULL, SOCK_CLOEXEC);
        if (fd < 0) continue;
        serve(fd);
        close(fd);
    }
    return 0;
}

void web_start(void) {
    sock = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (sock < 0) return;
    int yes = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    for (port = 8080; port < 8084; port++) {
        a.sin_port = htons((uint16_t)port);
        if (!bind(sock, (struct sockaddr *)&a, sizeof a)) break;
    }
    if (port == 8084 || listen(sock, 4)) { close(sock); sock = -1; puts("web: no free port"); return; }
    printf("web: port %d\n", port);
    thread = SDL_CreateThread(run, "web", NULL);
}

void web_stop(void) {
    if (sock < 0) return;
    SDL_AtomicSet(&stop, 1);
    SDL_WaitThread(thread, NULL);
    close(sock);
    sock = -1;
}

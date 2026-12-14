#define _GNU_SOURCE
#include "library.h"
#include "menu.h"
#include "web.h"
#include "theme.h"
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

static const char HEAD[] =
"<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
"<title>BrickPlayer</title><style>"
"body{font:16px system-ui,sans-serif;background:#1a1a1a;color:#eee;max-width:420px;margin:24px auto;padding:0 16px}"
"h1{font-size:22px}label{display:flex;justify-content:space-between;align-items:center;margin:8px 0}"
"select,input[type=text],button{font:inherit;padding:8px;border-radius:6px;border:1px solid #555;background:#2a2a2a;color:#eee}"
"input[type=color]{width:64px;height:36px;border:0;background:none}button{margin:8px 8px 0 0;cursor:pointer}"
"#p{border-radius:8px;padding:12px;margin:16px 0}#p div{padding:6px 10px;border-left:6px solid transparent}"
"h2{font-size:18px;margin-top:28px;border-top:1px solid #444;padding-top:16px}progress{width:100%;display:none}"
".mr{display:flex;align-items:center;gap:6px;margin:4px 0}.mr span{flex:1}"
"input[type=file]{max-width:100%;margin:4px 0}"
"</style></head><body><h1>BrickPlayer</h1>"
"<h2>Add music</h2><input type=file id=f multiple accept='.flac,.mp3,.m4a,audio/*'>"
"<button id=up>Send to Brick</button><progress id=bar max=1 value=0></progress><p id=um></p>"
"<h2>Menu order</h2><div id=mo></div>"
"<h2>Theme</h2>"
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
"function one(file,label){return fetch('/can',{method:'POST',headers:{'X-BrickPlayer':'1'},"
"body:new URLSearchParams({name:file.name,size:file.size})}).then(function(r){"
"return r.text().then(function(s){if(!r.ok)return s;return new Promise(function(done){"
"var x=new XMLHttpRequest();x.open('POST','/upload?name='+encodeURIComponent(file.name));"
"x.setRequestHeader('X-BrickPlayer','1');"
"x.upload.onprogress=function(e){$('bar').value=e.loaded/e.total;$('um').textContent=label};"
"x.onload=function(){done(x.status==200?'':x.responseText)};"
"x.onerror=function(){done('Lost the connection')};x.send(file)})})})"
".catch(function(){return 'Could not reach the Brick'})}"
"function order(){$('mo').textContent='';D.menu.forEach(function(name,i){"
"var row=document.createElement('div');row.className='mr';var s=document.createElement('span');"
"s.textContent=(i+1)+'. '+name;row.appendChild(s);[['Top',0],['\\u2191',i-1],['\\u2193',i+1]].forEach(function(t){"
"var b=document.createElement('button');b.textContent=t[0];"
"b.disabled=t[1]<0||t[1]>=D.menu.length||t[1]==i;b.onclick=function(){var was=D.menu.slice();"
"D.menu.splice(i,1);D.menu.splice(t[1],0,name);order();"
"send('/order',{order:D.menu.join('|')}).then(function(ok){if(!ok){D.menu=was;order()}})};"
"row.appendChild(b)});$('mo').appendChild(row)})}order();"
"$('up').onclick=function(){var list=Array.from($('f').files),sent=0,bad=[],i=0;"
"if(!list.length){$('um').textContent='Choose some files first';return}"
"$('up').disabled=true;$('bar').style.display='block';"
"(function next(){if(i==list.length){$('up').disabled=false;$('bar').style.display='none';$('f').value='';"
"$('um').textContent=sent+' of '+list.length+' sent'+(bad.length?'. '+bad.join('. '):'');return}"
"var file=list[i++];$('bar').value=0;var label='Sending '+i+' of '+list.length+': '+file.name;"
"$('um').textContent=label;one(file,label).then(function(why){if(why)bad.push(file.name+': '+why);else sent++;next()})})()};"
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
    size_t cap = sizeof HEAD + sizeof TAIL + 1024 + MAX_THEMES * 160 + MENU_MAX * 48, n = 0;
    char *b = malloc(cap);
    if (!b) return;
#define ADD(...) n += (size_t)snprintf(b + n, cap - n, __VA_ARGS__)
    ADD("%s{\"active\":%d,\"keys\":[", HEAD, theme_active());
    for (int k = 0; k < THEME_COLORS; k++) ADD("%s\"%s\"", k ? "," : "", THEME_KEY[k]);
    ADD("],\"labels\":[");
    for (int k = 0; k < THEME_COLORS; k++) ADD("%s\"%s\"", k ? "," : "", THEME_LABEL[k]);
    ADD("],\"menu\":[");
    for (int i = 0; i < menu_count(); i++) ADD("%s\"%s\"", i ? "," : "", menu_name(menu_at(i)));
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

/* ---------- music sent from a phone or computer ---------- */
static SDL_mutex *lock;                                  /* guards the three below */
static char music[1024];                                 /* "" while nothing is being taken */
static WebStatus status;

void web_allow(const char *dir) {
    SDL_LockMutex(lock);
    snprintf(music, sizeof music, "%s", dir ? dir : "");
    SDL_UnlockMutex(lock);
}
void web_status(WebStatus *out) {
    SDL_LockMutex(lock);
    *out = status;
    SDL_UnlockMutex(lock);
}
void web_added_seen(void) {
    SDL_LockMutex(lock);
    status.added = 0;
    SDL_UnlockMutex(lock);
}

/* a bare file name the card will accept, ending in a kind the player reads */
static int good_file(char *s) {
    char *slash = strrchr(s, '/');
    if (slash) memmove(s, slash + 1, strlen(slash));
    size_t n = strlen(s);
    if (!n || n > 200 || *s == '.') return 0;
    for (char *p = s; *p; p++)
        if ((unsigned char)*p < 32 || strchr("\\:*?\"<>|", *p)) *p = '_';
    const char *ext = strrchr(s, '.');
    return ext && (!strcasecmp(ext, ".flac") || !strcasecmp(ext, ".mp3") || !strcasecmp(ext, ".m4a"));
}

/* NULL if this file can be taken (path gets where it would go), else why not */
static const char *refusal(char *name, long long size, char *path, size_t cap) {
    char root[1024];
    SDL_LockMutex(lock);
    snprintf(root, sizeof root, "%s", music);
    SDL_UnlockMutex(lock);
    if (!*root) return "Open Phone on the Brick first";
    if (!good_file(name)) return "Only FLAC, MP3 and M4A files";
    if (size <= 0 || size > 2000000000LL) return "Too big";
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/Uploads", root);
    mkdir(dir, 0755);
    if (snprintf(path, cap, "%s/%s", dir, name) >= (int)cap) return "Name too long";
    if (!access(path, F_OK)) return "Already on the Brick";
    struct statvfs v;
    if (!statvfs(dir, &v) && (long long)v.f_bavail * (long long)v.f_frsize < size + 100000000LL)
        return "The card is full";
    return NULL;
}

/* the next piece of a request body; waits through short pauses, gives up after 20 s or at quit */
static ssize_t more(int fd, char *buf, size_t n) {
    for (int quiet = 0; quiet < 10 && !SDL_AtomicGet(&stop); quiet++) {
        ssize_t got = recv(fd, buf, n, 0);
        if (got >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) return got;
    }
    return -1;
}

/* "POST /upload?name=..." with the file as the body; `early` is what came in with the headers */
static void upload(int fd, const char *req, const char *early, size_t nearly, long long size) {
    static char buf[65536];
    char query[1024], name[256] = "", path[1400], part[1500];
    const char *q = req + strlen("POST /upload?");
    snprintf(query, sizeof query, "%.*s", (int)strcspn(q, " \r\n"), q);
    const char *why = field(query, "name", name, sizeof name) ? refusal(name, size, path, sizeof path) : "No name";
    FILE *f = NULL;
    if (!why) {
        snprintf(part, sizeof part, "%s.part", path);    /* the library skips this ending */
        if (!(f = fopen(part, "wb"))) why = "Could not write to the card";
    }
    if (f) {
        SDL_LockMutex(lock);
        snprintf(status.name, sizeof status.name, "%.127s", name);
        status.done = 0;
        status.total = size;
        status.receiving = 1;
        SDL_UnlockMutex(lock);
    }
    /* a refused file is still read to the end, or the browser never sees the reason */
    long long done = 0;
    while (done < size) {
        const char *piece = early;
        ssize_t got = (ssize_t)nearly;
        if (nearly) nearly = 0;
        else {
            got = more(fd, buf, sizeof buf);
            piece = buf;
        }
        if (got <= 0) break;
        if (got > size - done) got = (ssize_t)(size - done);
        if (f && fwrite(piece, 1, (size_t)got, f) != (size_t)got) {
            fclose(f);
            f = NULL;
            remove(part);
            why = "Could not write to the card";
        }
        done += got;
        SDL_LockMutex(lock);
        if (f) status.done = done;
        SDL_UnlockMutex(lock);
    }
    if (f) {
        if (fclose(f) || done < size) why = "It did not all arrive";
        else {                                           /* to its artist and album folders */
            char root[1400];
            snprintf(root, sizeof root, "%s", path);
            *strrchr(root, '/') = 0;                     /* off with the name */
            *strrchr(root, '/') = 0;                     /* and "Uploads" */
            int put = library_file(root, part, name);
            if (put == -1) why = "Already on the Brick";
            else if (put == -2 || (!put && rename(part, path))) why = "Could not write to the card";
            char dir[1420];
            snprintf(dir, sizeof dir, "%s/Uploads", root);
            if (why) remove(part);
            if (put) rmdir(dir);
        }
        if (why) remove(part);
    }
    SDL_LockMutex(lock);
    if (!why) status.added++;
    status.receiving = 0;
    SDL_UnlockMutex(lock);
    if (why) say(fd, "400 Bad Request", why);
    else say(fd, "200 OK", "Added");
}

static void serve(int fd) {
    struct timeval wait = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
    char req[8192];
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
            long long len = cl && cl < body ? strtoll(cl + 17, NULL, 10) : 0;
            if (!strncmp(req, "POST /upload?", 13)) {
                const char *mine = strcasestr(req, "\r\nX-BrickPlayer:");
                if (!mine || mine > body || len < 0 || len > 2000000000LL) say(fd, "403 Forbidden", "Not allowed");
                else upload(fd, req, body, n - (size_t)(body - req), len);
                return;
            }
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
    if (!strncmp(req, "POST /can ", 10)) {               /* asked before sending a whole file */
        char file[256], size[24], path[1400];
        if (!field(body, "name", file, sizeof file) || !field(body, "size", size, sizeof size)) {
            say(fd, "400 Bad Request", "Name too long");
            return;
        }
        const char *why = refusal(file, strtoll(size, NULL, 10), path, sizeof path);
        say(fd, why ? "409 Conflict" : "200 OK", why ? why : "Send it");
        return;
    }
    if (!strncmp(req, "POST /order ", 12)) {
        char list[1024];
        if (!field(body, "order", list, sizeof list)) { say(fd, "400 Bad Request", "No order given"); return; }
        menu_set(list);
        say(fd, "200 OK", "");
        return;
    }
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
    lock = SDL_CreateMutex();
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

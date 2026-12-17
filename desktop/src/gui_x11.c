/*
 * Homebrew Sender for Linux: a plain Xlib window with the same controls as the
 * Windows and macOS apps. libX11 is loaded at run time, so it builds without any
 * X headers or libraries and runs on X11 and under Wayland through XWayland. The
 * Xlib types used here are declared by hand; they follow the Xlib ABI (long-sized
 * fields). Files come from the Choose button (zenity or kdialog), from a drop
 * (XDND) or from the command line; hbs_core.c does the networking.
 */
#define _GNU_SOURCE
#include "consoles.h"
#include "hbs_core.h"
#include "http.h"
#include "updater.h"

#include <dlfcn.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define APP_NAME "HomebrewSender"
#define MAX_FILE (256u * 1024u * 1024u)

/* ---- minimal Xlib ---- */

typedef struct _XDisplay Display;
typedef unsigned long XID, Window, Atom, Pixmap, Font, Time;
typedef struct _XGC *GC;

typedef struct {
    int type;
    unsigned long serial;
    int send_event;
    Display *display;
    Window window;
} XAnyEvent;
typedef struct {
    int type;
    unsigned long serial;
    int send_event;
    Display *display;
    Window window, root, subwindow;
    unsigned long time;
    int x, y, x_root, y_root;
    unsigned int state, keycode;
    int same_screen;
} XKeyEvent;
typedef XKeyEvent XButtonEvent; /* keycode is the button number there */
typedef struct {
    int type;
    unsigned long serial;
    int send_event;
    Display *display;
    Window event, window;
    int x, y, width, height, border_width;
    Window above;
    int override_redirect;
} XConfigureEvent;
typedef struct {
    int type;
    unsigned long serial;
    int send_event;
    Display *display;
    Window window;
    Atom message_type;
    int format;
    union
    {
        char b[20];
        short s[10];
        long l[5];
    } data;
} XClientMessageEvent;
typedef struct {
    int type;
    unsigned long serial;
    int send_event;
    Display *display;
    Window requestor;
    Atom selection, target, property;
    Time time;
} XSelectionEvent;
typedef union
{
    int type;
    XAnyEvent xany;
    XKeyEvent xkey;
    XButtonEvent xbutton;
    XConfigureEvent xconfigure;
    XClientMessageEvent xclient;
    XSelectionEvent xselection;
    long pad[24];
} XEvent;
typedef struct {
    long flags;
    int x, y, width, height, min_width, min_height, max_width, max_height, width_inc, height_inc;
    struct {
        int x, y;
    } min_aspect, max_aspect;
    int base_width, base_height, win_gravity;
} XSizeHints;

enum { KeyPress = 2, ButtonPress = 4, Expose = 12, ConfigureNotify = 22, SelectionNotify = 31, ClientMessage = 33 };
enum { KeyPressMask = 1, ButtonPressMask = 4, ExposureMask = 1 << 15, StructureNotifyMask = 1 << 17 };
enum { ShiftMask = 1, ControlMask = 4 };
enum { PMinSize = 16, PMaxSize = 32 };
enum {
    XK_BackSpace = 0xff08,
    XK_Tab = 0xff09,
    XK_Return = 0xff0d,
    XK_Escape = 0xff1b,
    XK_Delete = 0xffff,
    XK_Home = 0xff50,
    XK_Left = 0xff51,
    XK_Right = 0xff53,
    XK_End = 0xff57,
    XK_Insert = 0xff63,
    XK_KP_Enter = 0xff8d,
    XK_ISO_Left_Tab = 0xfe20
};

#define X_FUNCS(X)                                                                                                     \
    X(Display *, XOpenDisplay, (const char *))                                                                         \
    X(int, XCloseDisplay, (Display *))                                                                                 \
    X(int, XDefaultScreen, (Display *))                                                                                \
    X(Window, XRootWindow, (Display *, int))                                                                           \
    X(int, XDefaultDepth, (Display *, int))                                                                            \
    X(void *, XDefaultVisual, (Display *, int))                                                                        \
    X(unsigned long, XDefaultColormap, (Display *, int))                                                               \
    X(Window, XCreateSimpleWindow,                                                                                     \
      (Display *, Window, int, int, unsigned, unsigned, unsigned, unsigned long, unsigned long))                       \
    X(int, XMapWindow, (Display *, Window))                                                                            \
    X(int, XSelectInput, (Display *, Window, long))                                                                    \
    X(int, XStoreName, (Display *, Window, const char *))                                                              \
    X(Atom, XInternAtom, (Display *, const char *, int))                                                               \
    X(int, XSetWMProtocols, (Display *, Window, Atom *, int))                                                          \
    X(void, XSetWMNormalHints, (Display *, Window, XSizeHints *))                                                      \
    X(int, XPending, (Display *))                                                                                      \
    X(int, XNextEvent, (Display *, XEvent *))                                                                          \
    X(GC, XCreateGC, (Display *, XID, unsigned long, void *))                                                          \
    X(int, XSetForeground, (Display *, GC, unsigned long))                                                             \
    X(int, XSetFont, (Display *, GC, Font))                                                                            \
    X(Font, XLoadFont, (Display *, const char *))                                                                      \
    X(int, XFillRectangle, (Display *, XID, GC, int, int, unsigned, unsigned))                                         \
    X(int, XDrawRectangle, (Display *, XID, GC, int, int, unsigned, unsigned))                                         \
    X(int, XDrawString, (Display *, XID, GC, int, int, const char *, int))                                             \
    X(Pixmap, XCreatePixmap, (Display *, XID, unsigned, unsigned, unsigned))                                           \
    X(int, XFreePixmap, (Display *, Pixmap))                                                                           \
    X(int, XCopyArea, (Display *, XID, XID, GC, int, int, unsigned, unsigned, int, int))                               \
    X(int, XFree, (void *))                                                                                            \
    X(int, XFlush, (Display *))                                                                                        \
    X(int, XConnectionNumber, (Display *))                                                                             \
    X(int, XLookupString, (XKeyEvent *, char *, int, unsigned long *, void *))                                         \
    X(int, XSendEvent, (Display *, Window, int, long, XEvent *))                                                       \
    X(int, XChangeProperty, (Display *, Window, Atom, Atom, int, int, const unsigned char *, int))                     \
    X(int, XConvertSelection, (Display *, Atom, Atom, Atom, Window, Time))                                             \
    X(int, XGetWindowProperty,                                                                                         \
      (Display *, Window, Atom, long, long, int, Atom, Atom *, int *, unsigned long *, unsigned long *,                \
       unsigned char **))

#define DECL(ret, name, args) static ret(*p_##name) args;
X_FUNCS(DECL)
#undef DECL

static int load_x11(void)
{
    void *h = dlopen("libX11.so.6", RTLD_NOW);
    if (!h) h = dlopen("libX11.so", RTLD_NOW);
    if (!h) return -1;
#define LOADF(ret, name, args)                                                                                         \
    if (!(*(void **)&p_##name = dlsym(h, #name))) return -1;
    X_FUNCS(LOADF)
#undef LOADF
    return 0;
}

/* ---- Xft: the same anti-aliased system sans font as other desktop programs, loaded at
   run time; without it the server's core "fixed" font is used ---- */

typedef struct {
    unsigned short red, green, blue, alpha;
} XRenderColor;
typedef struct {
    unsigned long pixel;
    XRenderColor color;
} XftColor;
typedef struct {
    unsigned short width, height;
    short x, y, xOff, yOff;
} XGlyphInfo;
typedef struct {
    int ascent, descent, height, max_advance_width;
} XftFont; /* leading fields only */
typedef struct _XftDraw XftDraw;

static XftFont *(*p_XftFontOpenName)(Display *, int, const char *);
static XftDraw *(*p_XftDrawCreate)(Display *, XID, void *, unsigned long);
static void (*p_XftDrawStringUtf8)(XftDraw *, const XftColor *, XftFont *, int, int, const unsigned char *, int);
static void (*p_XftTextExtentsUtf8)(Display *, XftFont *, const unsigned char *, int, XGlyphInfo *);

static int load_xft(void)
{
    void *h = dlopen("libXft.so.2", RTLD_NOW);
    if (!h) return -1;
    if (!(*(void **)&p_XftFontOpenName = dlsym(h, "XftFontOpenName")) ||
        !(*(void **)&p_XftDrawCreate = dlsym(h, "XftDrawCreate")) ||
        !(*(void **)&p_XftDrawStringUtf8 = dlsym(h, "XftDrawStringUtf8")) ||
        !(*(void **)&p_XftTextExtentsUtf8 = dlsym(h, "XftTextExtentsUtf8")))
        return -1;
    return 0;
}

/* ---- state ---- */

#define W  480
#define H  420
#define CW 6 /* the "fixed" font's cell */
enum { F_IP, F_PORT, F_ARGS, F_URL, F_COUNT };
enum { B_C0, B_C1, B_C2, B_C3, B_SCAN, B_CHOOSE, B_DOWNLOAD, B_SEND, B_COUNT };
typedef struct {
    int x, y, w, h;
} rect_t;

static struct {
    Display *dpy;
    XftFont *xf;
    XftDraw *xd;
    int asc, desc;
    int scr;
    Window wnd, root;
    GC gc;
    Pixmap buf;
    int console, focus, dirty;
    struct {
        char text[512];
        int len, cur, off;
        rect_t r;
    } fld[F_COUNT];
    rect_t btn[B_COUNT];
    unsigned char *data;
    size_t len;
    char name[300];
    char status[700];
    volatile double progress;
    volatile int busy;
    pthread_mutex_t mu;
    /* what a worker thread hands back, under mu */
    int done, done_ok, done_kind;
    char done_text[HBS_ERRLEN + 64], done_name[300];
    unsigned char *done_data;
    size_t done_len;
    volatile int quit;
    Atom wm_protocols, wm_delete, clipboard, utf8, prop_paste, prop_drop, xdnd_aware, xdnd_enter, xdnd_pos, xdnd_status,
        xdnd_leave, xdnd_drop, xdnd_finished, xdnd_selection, xdnd_copy, uri_list;
    Window drag_src;
} G = {.mu = PTHREAD_MUTEX_INITIALIZER};

enum { K_SEND, K_SCAN, K_DOWNLOAD };

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static void set_status(const char *s)
{
    pthread_mutex_lock(&G.mu);
    snprintf(G.status, sizeof G.status, "%s", s ? s : "");
    pthread_mutex_unlock(&G.mu);
    G.dirty = 1;
}

/* ---- settings: ~/.config/homebrewsender/settings ---- */

static void settings_path(char *out, size_t n)
{
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && *x)
        snprintf(out, n, "%s/homebrewsender", x);
    else
        snprintf(out, n, "%s/.config/homebrewsender", h ? h : ".");
}

static void load_settings(void)
{
    char dir[600], path[700], line[600];
    FILE *f;
    settings_path(dir, sizeof dir);
    snprintf(path, sizeof path, "%s/settings", dir);
    f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        line[strcspn(line, "\r\n")] = 0;
        if (!eq) continue;
        *eq++ = 0;
        if (!strcmp(line, "console") && atoi(eq) >= 0 && atoi(eq) < HBS_NCONSOLES)
            G.console = atoi(eq);
        else if (!strcmp(line, "ip"))
            snprintf(G.fld[F_IP].text, sizeof G.fld[F_IP].text, "%s", eq);
        else if (!strcmp(line, "port"))
            snprintf(G.fld[F_PORT].text, sizeof G.fld[F_PORT].text, "%s", eq);
        else if (!strcmp(line, "args"))
            snprintf(G.fld[F_ARGS].text, sizeof G.fld[F_ARGS].text, "%s", eq);
    }
    fclose(f);
}

static void save_settings(void)
{
    char dir[600], path[700], tmp[720];
    FILE *f;
    settings_path(dir, sizeof dir);
    mkdir(dir, 0755);
    snprintf(path, sizeof path, "%s/settings", dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "console=%d\nip=%s\nport=%s\nargs=%s\n", G.console, G.fld[F_IP].text, G.fld[F_PORT].text,
            G.fld[F_ARGS].text);
    if (fclose(f) == 0) rename(tmp, path);
}

/* ---- the controls ---- */

static void field_set(int i, const char *s)
{
    snprintf(G.fld[i].text, sizeof G.fld[i].text, "%s", s);
    G.fld[i].len = (int)strlen(G.fld[i].text);
    G.fld[i].cur = G.fld[i].len;
    G.fld[i].off = 0;
    G.dirty = 1;
}

static void field_insert(int i, const char *s, int n)
{
    int k;
    for (k = 0; k < n; k++) {
        unsigned char c = (unsigned char)s[k];
        if (c < 32 || c == 127 || G.fld[i].len >= (int)sizeof G.fld[i].text - 1) continue;
        memmove(G.fld[i].text + G.fld[i].cur + 1, G.fld[i].text + G.fld[i].cur,
                (size_t)(G.fld[i].len - G.fld[i].cur) + 1);
        G.fld[i].text[G.fld[i].cur++] = (char)c;
        G.fld[i].len++;
    }
    G.dirty = 1;
}

static void console_pick(int i)
{
    char t[16];
    G.console = i;
    snprintf(t, sizeof t, "%d", HBS_CONSOLES[i].port);
    field_set(F_PORT, t);
    save_settings();
    G.dirty = 1;
}

static void set_file(const char *name, unsigned char *data, size_t len)
{
    free(G.data);
    G.data = data;
    G.len = len;
    if (data) {
        int g = hbs_guess_console(name, G.console);
        snprintf(G.name, sizeof G.name, "%s", name);
        if (g != G.console) console_pick(g);
    } else {
        G.name[0] = 0;
    }
    G.dirty = 1;
}

static void take_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    unsigned char *d;
    if (!f) {
        set_status("Couldn't read that file.");
        return;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || (unsigned long)n > MAX_FILE) {
        fclose(f);
        set_status("That file is too large.");
        return;
    }
    d = (unsigned char *)malloc(n ? (size_t)n : 1);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) {
        free(d);
        fclose(f);
        set_status("Couldn't read that file.");
        return;
    }
    fclose(f);
    set_file(base_name(path), d, (size_t)n);
    set_status("");
}

static void choose_file(void)
{
    const char *cmds[] = {
        "zenity --file-selection --title='Choose a file' --file-filter='Homebrew | *.dol *.elf *.rpx *.wuhb *.3dsx *.nro' "
        "--file-filter='All files | *' 2>/dev/null",
        "kdialog --getopenfilename . '*.dol *.elf *.rpx *.wuhb *.3dsx *.nro|Homebrew' 2>/dev/null",
    };
    char out[1100];
    int i;
    for (i = 0; i < 2; i++) {
        FILE *p = popen(cmds[i], "r");
        int st;
        out[0] = 0;
        if (!p) continue;
        if (fgets(out, sizeof out, p)) out[strcspn(out, "\r\n")] = 0;
        st = pclose(p);
        if (out[0]) {
            take_file(out);
            return;
        }
        if (st != -1 && WIFEXITED(st) && WEXITSTATUS(st) != 127) return; /* the user cancelled */
    }
    set_status("Install zenity or kdialog to choose a file, or drop one on the window or give it on the command line.");
}

/* ---- workers ---- */

typedef struct {
    int kind, port, proto;
    char host[256], name[300], args[512], url[512];
    unsigned char *data;
    size_t len;
} job_t;

static void finish(int kind, int ok, const char *text, const char *name, unsigned char *data, size_t len)
{
    pthread_mutex_lock(&G.mu);
    G.done = 1;
    G.done_kind = kind;
    G.done_ok = ok;
    snprintf(G.done_text, sizeof G.done_text, "%s", text ? text : "");
    snprintf(G.done_name, sizeof G.done_name, "%s", name ? name : "");
    G.done_data = data;
    G.done_len = len;
    pthread_mutex_unlock(&G.mu);
}

static void progress_cb(double f, void *ctx)
{
    (void)ctx;
    G.progress = f;
}

static void *worker(void *arg)
{
    job_t *j = (job_t *)arg;
    char err[HBS_ERRLEN + 64] = "", found[32] = "";
    if (j->kind == K_SEND) {
        int rc =
            hbs_send(j->host, j->port, j->proto, j->data, j->len, j->name, j->args, progress_cb, NULL, err, sizeof err);
        finish(K_SEND, rc == 0, err, NULL, NULL, 0);
    } else if (j->kind == K_SCAN) {
        finish(K_SCAN, hbs_scan(j->port, found, sizeof found) == 0, found, NULL, NULL, 0);
    } else {
        unsigned char *d = NULL;
        size_t n = 0;
        char e[200] = "", name[300], *path = strstr(j->url, "://"), *q, *slash;
        if (hbs_http_get(j->url, &d, &n, MAX_FILE, e, sizeof e) == 0) {
            path = path ? strchr(path + 3, '/') : NULL;
            if ((q = path ? strpbrk(path, "?#") : NULL) != NULL) *q = 0;
            slash = path ? strrchr(path, '/') : NULL;
            snprintf(name, sizeof name, "%s", slash && slash[1] ? slash + 1 : "download");
            finish(K_DOWNLOAD, 1, "", name, d, n);
        } else {
            snprintf(err, sizeof err, "Download failed: %s", e);
            finish(K_DOWNLOAD, 0, err, NULL, NULL, 0);
        }
    }
    free(j->data);
    free(j);
    return NULL;
}

static void start(job_t *j)
{
    pthread_t t;
    G.busy = 1;
    if (pthread_create(&t, NULL, worker, j) == 0) {
        pthread_detach(t);
    } else {
        free(j->data);
        free(j);
        G.busy = 0;
        set_status("Could not start a worker thread.");
    }
}

static void do_send(void)
{
    job_t *j;
    int p = atoi(G.fld[F_PORT].text);
    char t[800];
    if (G.busy || !G.data) return;
    if (!G.fld[F_IP].text[0]) {
        set_status("Enter the console's IP address, or press Scan.");
        G.focus = F_IP;
        return;
    }
    if (p < 1 || p > 65535) {
        set_status("Enter a port from 1 to 65535.");
        return;
    }
    j = (job_t *)calloc(1, sizeof *j);
    if (!j) return;
    j->kind = K_SEND;
    j->port = p;
    j->proto = HBS_CONSOLES[G.console].proto;
    snprintf(j->host, sizeof j->host, "%s", G.fld[F_IP].text);
    snprintf(j->name, sizeof j->name, "%s", G.name);
    snprintf(j->args, sizeof j->args, "%s", G.fld[F_ARGS].text);
    j->data = (unsigned char *)malloc(G.len ? G.len : 1);
    if (!j->data) {
        free(j);
        set_status("Out of memory.");
        return;
    }
    memcpy(j->data, G.data, G.len);
    j->len = G.len;
    save_settings();
    G.progress = 0;
    snprintf(t, sizeof t, "Sending %s to the %s at %s...", G.name, HBS_CONSOLES[G.console].label, j->host);
    set_status(t);
    start(j);
}

static void do_scan(void)
{
    job_t *j;
    char t[200];
    int p = atoi(G.fld[F_PORT].text);
    if (G.busy) return;
    j = (job_t *)calloc(1, sizeof *j);
    if (!j) return;
    j->kind = K_SCAN;
    j->port = p >= 1 && p <= 65535 ? p : HBS_CONSOLES[G.console].port;
    snprintf(t, sizeof t, "Looking for a %s on your network...", HBS_CONSOLES[G.console].label);
    set_status(t);
    start(j);
}

static void do_download(void)
{
    job_t *j;
    if (G.busy || !G.fld[F_URL].text[0]) return;
    j = (job_t *)calloc(1, sizeof *j);
    if (!j) return;
    j->kind = K_DOWNLOAD;
    snprintf(j->url, sizeof j->url, "%s", G.fld[F_URL].text);
    set_status("Downloading...");
    start(j);
}

/* results, on the main thread */
static void collect(void)
{
    int kind, ok;
    char text[HBS_ERRLEN + 64], name[300], t[800];
    unsigned char *data;
    size_t len;
    pthread_mutex_lock(&G.mu);
    if (!G.done) {
        pthread_mutex_unlock(&G.mu);
        return;
    }
    G.done = 0;
    kind = G.done_kind;
    ok = G.done_ok;
    snprintf(text, sizeof text, "%s", G.done_text);
    snprintf(name, sizeof name, "%s", G.done_name);
    data = G.done_data;
    len = G.done_len;
    G.done_data = NULL;
    pthread_mutex_unlock(&G.mu);
    G.busy = 0;
    G.progress = 0;
    if (kind == K_SEND) {
        if (ok) {
            snprintf(t, sizeof t, "Sent %s. It should be starting on the %s.", G.name, HBS_CONSOLES[G.console].label);
            set_file(NULL, NULL, 0);
            set_status(t);
        } else {
            set_status(text);
        }
    } else if (kind == K_SCAN) {
        if (ok) {
            field_set(F_IP, text);
            save_settings();
            snprintf(t, sizeof t, "Found one at %s.", text);
        } else {
            snprintf(t, sizeof t, "Nothing answered on port %s. %s", G.fld[F_PORT].text, HBS_CONSOLES[G.console].hint);
        }
        set_status(t);
    } else if (ok) {
        set_file(name, data, len);
        field_set(F_URL, "");
        set_status("");
    } else {
        set_status(text);
    }
    G.dirty = 1;
}

/* ---- drawing ---- */

static unsigned long rgb(int r, int g, int b)
{
    return ((unsigned long)r << 16) | ((unsigned long)g << 8) | (unsigned long)b;
}

/* width in pixels of the first n bytes of s (the whole string for n < 0) */
static int tw(const char *s, int n)
{
    XGlyphInfo gi;
    if (n < 0) n = (int)strlen(s);
    if (!G.xf) return n * CW;
    if (n == 0) return 0;
    p_XftTextExtentsUtf8(G.dpy, G.xf, (const unsigned char *)s, n, &gi);
    return gi.xOff;
}

/* the most bytes of s (at most n) that fit in maxw pixels */
static int fit(const char *s, int n, int maxw)
{
    int k = 0;
    while (k < n && tw(s, k + 1) <= maxw)
        k++;
    return k;
}

static void text(int x, int y, const char *s, int n, unsigned long col)
{
    if (n < 0) n = (int)strlen(s);
    if (G.xf) {
        XftColor c;
        c.pixel = col;
        c.color.red = (unsigned short)(((col >> 16) & 255) * 257);
        c.color.green = (unsigned short)(((col >> 8) & 255) * 257);
        c.color.blue = (unsigned short)((col & 255) * 257);
        c.color.alpha = 0xffff;
        p_XftDrawStringUtf8(G.xd, &c, G.xf, x, y, (const unsigned char *)s, n);
        return;
    }
    p_XSetForeground(G.dpy, G.gc, col);
    p_XDrawString(G.dpy, G.buf, G.gc, x, y, s, n);
}

static void box(rect_t r, unsigned long fill, unsigned long edge)
{
    p_XSetForeground(G.dpy, G.gc, fill);
    p_XFillRectangle(G.dpy, G.buf, G.gc, r.x, r.y, (unsigned)r.w, (unsigned)r.h);
    p_XSetForeground(G.dpy, G.gc, edge);
    p_XDrawRectangle(G.dpy, G.buf, G.gc, r.x, r.y, (unsigned)r.w - 1, (unsigned)r.h - 1);
}

static void button(int i, const char *label, int on, int enabled)
{
    int w = tw(label, -1);
    box(G.btn[i], on ? rgb(70, 110, 170) : rgb(70, 70, 76), rgb(110, 110, 118));
    text(G.btn[i].x + (G.btn[i].w - w) / 2, G.btn[i].y + G.btn[i].h / 2 + (G.asc - G.desc) / 2, label, -1,
         enabled ? rgb(235, 235, 235) : rgb(130, 130, 130));
}

/* wraps s into lines at most maxw pixels wide, drawn from (x, y) */
static void paragraph(int x, int y, const char *s, int maxw, int max_lines, unsigned long col)
{
    int line = 0;
    while (*s && line < max_lines) {
        int n = (int)strlen(s), k;
        if (tw(s, n) > maxw) {
            n = fit(s, n, maxw);
            for (k = n; k > 0 && s[k] != ' '; k--)
                ;
            if (k > 0)
                n = k;
            else if (n == 0)
                n = 1;
        }
        text(x, y + line * (G.asc + G.desc + 2), s, n, col);
        s += n;
        while (*s == ' ')
            s++;
        line++;
    }
}

static void draw(void)
{
    int i, idle = !G.busy;
    char t[700];
    rect_t r;
    unsigned long fg = rgb(225, 225, 228), dim = rgb(150, 150, 158);

    r.x = 0;
    r.y = 0;
    r.w = W;
    r.h = H;
    box(r, rgb(40, 40, 44), rgb(40, 40, 44));

    text(16, 33, "Console", -1, dim);
    for (i = 0; i < HBS_NCONSOLES; i++)
        button(B_C0 + i, HBS_CONSOLES[i].label, G.console == i, 1);
    paragraph(16, 66, HBS_CONSOLES[G.console].hint, 448, 2, dim);

    text(16, 108, "IP address", -1, dim);
    text(16, 142, "Port", -1, dim);
    text(16, 176, "Arguments", -1, dim);
    text(16, 216, "File", -1, dim);
    text(16, 256, "Link", -1, dim);
    for (i = 0; i < F_COUNT; i++) {
        int fw = G.fld[i].r.w - 8, cx, n;
        if (G.fld[i].cur < G.fld[i].off) G.fld[i].off = G.fld[i].cur;
        while (G.fld[i].off < G.fld[i].cur && tw(G.fld[i].text + G.fld[i].off, G.fld[i].cur - G.fld[i].off) > fw)
            G.fld[i].off++;
        n = fit(G.fld[i].text + G.fld[i].off, G.fld[i].len - G.fld[i].off, fw);
        box(G.fld[i].r, rgb(24, 24, 28), G.focus == i ? rgb(90, 140, 210) : rgb(100, 100, 108));
        text(G.fld[i].r.x + 4, G.fld[i].r.y + G.fld[i].r.h / 2 + (G.asc - G.desc) / 2, G.fld[i].text + G.fld[i].off, n,
             fg);
        if (G.focus == i) {
            cx = G.fld[i].r.x + 4 + tw(G.fld[i].text + G.fld[i].off, G.fld[i].cur - G.fld[i].off);
            p_XSetForeground(G.dpy, G.gc, rgb(240, 240, 240));
            p_XFillRectangle(G.dpy, G.buf, G.gc, cx, G.fld[i].r.y + 5, 1, 14);
        }
    }
    button(B_SCAN, "Scan", 0, idle);
    button(B_CHOOSE, "Choose...", 0, idle);
    button(B_DOWNLOAD, "Download", 0, idle);

    if (G.data) {
        char sz[32];
        double n = (double)G.len;
        if (n < 1024)
            snprintf(sz, sizeof sz, "%u B", (unsigned)G.len);
        else if (n < 1048576)
            snprintf(sz, sizeof sz, "%.1f KB", n / 1024.0);
        else
            snprintf(sz, sizeof sz, "%.1f MB", n / 1048576.0);
        snprintf(t, sizeof t, "%s  (%s)", G.name, sz);
        text(100, 216, t, fit(t, (int)strlen(t), 252), fg);
    } else {
        text(100, 216, "Drop a file here, or choose one", -1, dim);
    }

    r.x = 16;
    r.y = 284;
    r.w = 448;
    r.h = 14;
    box(r, rgb(24, 24, 28), rgb(100, 100, 108));
    if (G.progress > 0) {
        p_XSetForeground(G.dpy, G.gc, rgb(70, 140, 220));
        p_XFillRectangle(G.dpy, G.buf, G.gc, 17, 285, (unsigned)(446 * (G.progress > 1 ? 1 : G.progress)), 12);
    }
    pthread_mutex_lock(&G.mu);
    snprintf(t, sizeof t, "%s", G.status);
    pthread_mutex_unlock(&G.mu);
    paragraph(16, 320, t, 448, 4, fg);
    button(B_SEND, "Send", 1, idle && G.data != NULL);

    p_XCopyArea(G.dpy, G.buf, G.wnd, G.gc, 0, 0, W, H, 0, 0);
    G.dirty = 0;
}

static void layout(void)
{
    int i;
    for (i = 0; i < HBS_NCONSOLES; i++) {
        G.btn[B_C0 + i].x = 100 + i * 90;
        G.btn[B_C0 + i].y = 14;
        G.btn[B_C0 + i].w = 88;
        G.btn[B_C0 + i].h = 26;
    }
    G.fld[F_IP].r = (rect_t){100, 90, 250, 24};
    G.fld[F_PORT].r = (rect_t){100, 124, 80, 24};
    G.fld[F_ARGS].r = (rect_t){100, 158, 364, 24};
    G.fld[F_URL].r = (rect_t){100, 240, 250, 24};
    G.btn[B_SCAN] = (rect_t){360, 89, 104, 26};
    G.btn[B_CHOOSE] = (rect_t){360, 198, 104, 26};
    G.btn[B_DOWNLOAD] = (rect_t){360, 239, 104, 26};
    G.btn[B_SEND] = (rect_t){360, 378, 104, 32};
}

/* ---- input ---- */

static void request_paste(Atom selection)
{
    p_XConvertSelection(G.dpy, selection, G.utf8, G.prop_paste, G.wnd, 0);
}

static void press(int b)
{
    if (b >= B_C0 && b <= B_C3)
        console_pick(b - B_C0);
    else if (b == B_SCAN)
        do_scan();
    else if (b == B_CHOOSE) {
        if (!G.busy) choose_file();
    } else if (b == B_DOWNLOAD)
        do_download();
    else if (b == B_SEND)
        do_send();
}

static void key(XKeyEvent *e)
{
    char buf[32];
    unsigned long ks = 0;
    int n = p_XLookupString(e, buf, sizeof buf, &ks, NULL), f = G.focus;
    if (e->state & ControlMask) {
        if (ks == 'v' || ks == 'V')
            request_paste(G.clipboard);
        else if (ks == 'a' || ks == 'A')
            G.fld[f].cur = 0;
        else if (ks == 'e' || ks == 'E')
            G.fld[f].cur = G.fld[f].len;
        else if (ks == 'u' || ks == 'U') {
            G.fld[f].text[0] = 0;
            G.fld[f].len = G.fld[f].cur = G.fld[f].off = 0;
        }
        G.dirty = 1;
        return;
    }
    switch (ks) {
    case XK_Tab:
        G.focus = (f + 1) % F_COUNT;
        break;
    case XK_ISO_Left_Tab:
        G.focus = (f + F_COUNT - 1) % F_COUNT;
        break;
    case XK_Return:
    case XK_KP_Enter:
        if (f == F_URL)
            do_download();
        else
            do_send();
        break;
    case XK_BackSpace:
        if (G.fld[f].cur > 0) {
            memmove(G.fld[f].text + G.fld[f].cur - 1, G.fld[f].text + G.fld[f].cur,
                    (size_t)(G.fld[f].len - G.fld[f].cur) + 1);
            G.fld[f].cur--;
            G.fld[f].len--;
        }
        break;
    case XK_Delete:
        if (G.fld[f].cur < G.fld[f].len) {
            memmove(G.fld[f].text + G.fld[f].cur, G.fld[f].text + G.fld[f].cur + 1,
                    (size_t)(G.fld[f].len - G.fld[f].cur));
            G.fld[f].len--;
        }
        break;
    case XK_Left:
        if (G.fld[f].cur > 0) G.fld[f].cur--;
        break;
    case XK_Right:
        if (G.fld[f].cur < G.fld[f].len) G.fld[f].cur++;
        break;
    case XK_Home:
        G.fld[f].cur = 0;
        break;
    case XK_End:
        G.fld[f].cur = G.fld[f].len;
        break;
    case XK_Insert:
        if (e->state & ShiftMask) request_paste(G.clipboard);
        break;
    default:
        if (n > 0 && ks < 0xff00) {
            if (f == F_PORT) {
                int k;
                for (k = 0; k < n; k++)
                    if (buf[k] < '0' || buf[k] > '9') return;
            }
            field_insert(f, buf, n);
        }
    }
    if (f == F_PORT || f == F_IP || f == F_ARGS) save_settings();
    G.dirty = 1;
}

static int inside(rect_t r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void click(XButtonEvent *e)
{
    int i;
    if (e->keycode == 2) { /* middle click pastes the selection into the field */
        for (i = 0; i < F_COUNT; i++)
            if (inside(G.fld[i].r, e->x, e->y)) {
                G.focus = i;
                request_paste(1 /* XA_PRIMARY */);
            }
        return;
    }
    if (e->keycode != 1) return;
    for (i = 0; i < F_COUNT; i++)
        if (inside(G.fld[i].r, e->x, e->y)) {
            int c = G.fld[i].off, px = e->x - G.fld[i].r.x - 4;
            while (c < G.fld[i].len && (tw(G.fld[i].text + G.fld[i].off, c + 1 - G.fld[i].off) +
                                        tw(G.fld[i].text + G.fld[i].off, c - G.fld[i].off)) /
                                               2 <
                                           px)
                c++;
            G.focus = i;
            G.fld[i].cur = c < 0 ? 0 : c > G.fld[i].len ? G.fld[i].len : c;
            G.dirty = 1;
            return;
        }
    for (i = 0; i < B_COUNT; i++)
        if (inside(G.btn[i], e->x, e->y)) {
            press(i);
            return;
        }
}

/* hex digit value, or -1 */
static int hexv(int c)
{
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}

/* the first file:// URI of a text/uri-list, percent-decoded, into path */
static int first_uri_path(const char *list, char *path, size_t n)
{
    size_t o = 0;
    if (strncmp(list, "file://", 7) != 0) return 0;
    list += 7;
    if (*list != '/') /* file://host/path */
        list = strchr(list, '/') ? strchr(list, '/') : list;
    while (*list && *list != '\r' && *list != '\n' && o + 1 < n) {
        if (*list == '%' && hexv(list[1]) >= 0 && hexv(list[2]) >= 0) {
            path[o++] = (char)(hexv(list[1]) * 16 + hexv(list[2]));
            list += 3;
        } else {
            path[o++] = *list++;
        }
    }
    path[o] = 0;
    return o > 0;
}

static void send_client(Window to, Atom type, long d0, long d1, long d2, long d3, long d4)
{
    XEvent e;
    memset(&e, 0, sizeof e);
    e.xclient.type = ClientMessage;
    e.xclient.display = G.dpy;
    e.xclient.window = to;
    e.xclient.message_type = type;
    e.xclient.format = 32;
    e.xclient.data.l[0] = d0;
    e.xclient.data.l[1] = d1;
    e.xclient.data.l[2] = d2;
    e.xclient.data.l[3] = d3;
    e.xclient.data.l[4] = d4;
    p_XSendEvent(G.dpy, to, 0, 0, &e);
}

static void selection_arrived(XSelectionEvent *s)
{
    Atom type;
    int fmt;
    unsigned long nitems, left;
    unsigned char *data = NULL;
    int dnd = s->selection == G.xdnd_selection;
    if (s->property) {
        p_XGetWindowProperty(G.dpy, G.wnd, s->property, 0, 1 << 16, 1, 0, &type, &fmt, &nitems, &left, &data);
    }
    if (dnd) {
        char path[1100];
        int ok = data && nitems && first_uri_path((const char *)data, path, sizeof path);
        if (ok && !G.busy) take_file(path);
        send_client(G.drag_src, G.xdnd_finished, (long)G.wnd, ok, (long)G.xdnd_copy, 0, 0);
        G.drag_src = 0;
    } else if (data && nitems) {
        field_insert(G.focus, (const char *)data, (int)nitems);
    }
    if (data) p_XFree(data);
    G.dirty = 1;
}

static void handle(XEvent *e)
{
    switch (e->type) {
    case Expose:
        G.dirty = 1;
        break;
    case KeyPress:
        key(&e->xkey);
        break;
    case ButtonPress:
        click(&e->xbutton);
        break;
    case SelectionNotify:
        selection_arrived(&e->xselection);
        break;
    case ClientMessage: {
        Atom m = e->xclient.message_type;
        if (m == G.wm_protocols && (Atom)e->xclient.data.l[0] == G.wm_delete)
            G.quit = 1;
        else if (m == G.xdnd_enter)
            G.drag_src = (Window)e->xclient.data.l[0];
        else if (m == G.xdnd_pos)
            send_client((Window)e->xclient.data.l[0], G.xdnd_status, (long)G.wnd, 1, 0, 0, (long)G.xdnd_copy);
        else if (m == G.xdnd_drop) {
            G.drag_src = (Window)e->xclient.data.l[0];
            p_XConvertSelection(G.dpy, G.xdnd_selection, G.uri_list, G.prop_drop, G.wnd, (Time)e->xclient.data.l[2]);
        } else if (m == G.xdnd_leave)
            G.drag_src = 0;
        break;
    }
    }
}

/* ---- self-update (updater.c): asks with zenity or kdialog, else just says so in the status line ---- */

/* 1 = yes, 0 = no, -1 = no dialog tool */
static int ask_update(const char *msg)
{
    char cmd[700];
    int r;
    snprintf(
        cmd, sizeof cmd,
        "zenity --question --title='Update available' --text='%s' --ok-label='Update Now' --cancel-label='Not Now' 2>/dev/null",
        msg);
    r = upd_run(cmd);
    if (r != -1 && WIFEXITED(r) && WEXITSTATUS(r) != 127) return WEXITSTATUS(r) == 0;
    snprintf(cmd, sizeof cmd, "kdialog --title 'Update available' --yesno '%s' 2>/dev/null", msg);
    r = upd_run(cmd);
    if (r != -1 && WIFEXITED(r) && WEXITSTATUS(r) != 127) return WEXITSTATUS(r) == 0;
    return -1;
}

static void *update_thread(void *unused)
{
    upd_t u;
    char msg[400], err[300], page[200];
    int yes;
    (void)unused;
    if (!upd_check(APP_NAME, &u)) return NULL;
    upd_page(&u, page, sizeof page);
    snprintf(msg, sizeof msg,
             "%s %s is out (you have v%s). Update now? It downloads in the background and %s restarts when it is done.",
             u.app, u.tag, upd_version(), u.app);
    yes = ask_update(msg);
    if (yes < 0) {
        snprintf(msg, sizeof msg, "%s %s is out: %s", u.app, u.tag, page);
        set_status(msg);
    } else if (yes) {
        set_status("Downloading the update...");
        if (upd_install(&u, err, sizeof err) == 0)
            G.quit = 1; /* the swap waits for the exit */
        else
            set_status(err);
    }
    return NULL;
}

#include "crashreport.h"

int main(int argc, char **argv)
{
    crash_report_init();
    long aware = 5;
    XSizeHints sh;
    int fd, i;
    pthread_t upd;
    unsigned long last = 0;
    char port[16];

    signal(SIGPIPE, SIG_IGN);
    if (load_x11() || !(G.dpy = p_XOpenDisplay(NULL))) {
        fprintf(stderr, "%s: cannot open an X display (libX11 and a running X11 or XWayland session are needed)\n",
                APP_NAME);
        return 1;
    }
    layout();
    snprintf(port, sizeof port, "%d", HBS_CONSOLES[0].port);
    snprintf(G.fld[F_PORT].text, sizeof G.fld[F_PORT].text, "%s", port);
    load_settings();
    for (i = 0; i < F_COUNT; i++) {
        G.fld[i].len = (int)strlen(G.fld[i].text);
        G.fld[i].cur = G.fld[i].len;
    }
    if (!G.fld[F_PORT].text[0]) field_set(F_PORT, port);

    G.scr = p_XDefaultScreen(G.dpy);
    G.root = p_XRootWindow(G.dpy, G.scr);
    G.wnd = p_XCreateSimpleWindow(G.dpy, G.root, 0, 0, W, H, 0, 0, 0);
    G.buf = p_XCreatePixmap(G.dpy, G.wnd, W, H, (unsigned)p_XDefaultDepth(G.dpy, G.scr));
    G.gc = p_XCreateGC(G.dpy, G.wnd, 0, NULL);
    p_XSetFont(G.dpy, G.gc, p_XLoadFont(G.dpy, "fixed"));
    G.asc = 10;
    G.desc = 3;
    if (!getenv("HOMEBREWSENDER_CORE_FONT") && load_xft() == 0) {
        /* the system's default sans, at the size other toolkits use for controls */
        G.xf = p_XftFontOpenName(G.dpy, G.scr, "sans-serif:size=10");
        if (G.xf) {
            G.xd = p_XftDrawCreate(G.dpy, G.buf, p_XDefaultVisual(G.dpy, G.scr), p_XDefaultColormap(G.dpy, G.scr));
            G.asc = G.xf->ascent;
            G.desc = G.xf->descent;
        }
        if (!G.xd) G.xf = NULL;
    }
    G.wm_protocols = p_XInternAtom(G.dpy, "WM_PROTOCOLS", 0);
    G.wm_delete = p_XInternAtom(G.dpy, "WM_DELETE_WINDOW", 0);
    G.clipboard = p_XInternAtom(G.dpy, "CLIPBOARD", 0);
    G.utf8 = p_XInternAtom(G.dpy, "UTF8_STRING", 0);
    G.prop_paste = p_XInternAtom(G.dpy, "HBS_PASTE", 0);
    G.prop_drop = p_XInternAtom(G.dpy, "HBS_DROP", 0);
    G.xdnd_aware = p_XInternAtom(G.dpy, "XdndAware", 0);
    G.xdnd_enter = p_XInternAtom(G.dpy, "XdndEnter", 0);
    G.xdnd_pos = p_XInternAtom(G.dpy, "XdndPosition", 0);
    G.xdnd_status = p_XInternAtom(G.dpy, "XdndStatus", 0);
    G.xdnd_leave = p_XInternAtom(G.dpy, "XdndLeave", 0);
    G.xdnd_drop = p_XInternAtom(G.dpy, "XdndDrop", 0);
    G.xdnd_finished = p_XInternAtom(G.dpy, "XdndFinished", 0);
    G.xdnd_selection = p_XInternAtom(G.dpy, "XdndSelection", 0);
    G.xdnd_copy = p_XInternAtom(G.dpy, "XdndActionCopy", 0);
    G.uri_list = p_XInternAtom(G.dpy, "text/uri-list", 0);
    p_XSetWMProtocols(G.dpy, G.wnd, &G.wm_delete, 1);
    p_XChangeProperty(G.dpy, G.wnd, G.xdnd_aware, 4 /* XA_ATOM */, 32, 0, (const unsigned char *)&aware, 1);
    memset(&sh, 0, sizeof sh);
    sh.flags = PMinSize | PMaxSize;
    sh.min_width = sh.max_width = W;
    sh.min_height = sh.max_height = H;
    p_XSetWMNormalHints(G.dpy, G.wnd, &sh);
    p_XStoreName(G.dpy, G.wnd, "Homebrew Sender");
    p_XSelectInput(G.dpy, G.wnd, KeyPressMask | ButtonPressMask | ExposureMask | StructureNotifyMask);
    p_XMapWindow(G.dpy, G.wnd);
    p_XFlush(G.dpy);

    set_file(NULL, NULL, 0);
    for (i = 1; i < argc; i++) { /* a file on the command line */
        if (argv[i][0] != '-') {
            take_file(argv[i]);
            break;
        }
    }
    if (pthread_create(&upd, NULL, update_thread, NULL) == 0) pthread_detach(upd);

    fd = p_XConnectionNumber(G.dpy);
    while (!G.quit) {
        struct pollfd pf = {fd, POLLIN, 0};
        struct timespec ts;
        unsigned long now;
        poll(&pf, 1, 30);
        while (p_XPending(G.dpy)) {
            XEvent e;
            p_XNextEvent(G.dpy, &e);
            handle(&e);
        }
        collect();
        clock_gettime(CLOCK_MONOTONIC, &ts);
        now = (unsigned long)(ts.tv_sec * 1000UL + ts.tv_nsec / 1000000UL);
        if (G.busy && now - last >= 50) {
            last = now;
            G.dirty = 1;
        }
        if (G.dirty) {
            draw();
            p_XFlush(G.dpy);
        }
    }
    save_settings();
    p_XCloseDisplay(G.dpy);
    return 0;
}

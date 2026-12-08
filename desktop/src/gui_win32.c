/*
 * Homebrew Sender for Windows: a plain Win32 window (Windows XP and later, only
 * APIs XP has). The same controls as the macOS and Linux apps; hbs_core.c does
 * the networking.
 */
#define UNICODE
#define _UNICODE
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#include <winsock2.h>
#include <stddef.h>
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "consoles.h"
#include "hbs_core.h"
#include "http.h"
#include "updater.h"

#define APP_NAME "HomebrewSender"
#define MAX_FILE (256u * 1024u * 1024u)

enum {
    ID_CONSOLE = 100, ID_HINT, ID_IP, ID_SCAN, ID_PORT, ID_ARGS, ID_FILE, ID_CHOOSE, ID_URL, ID_DOWNLOAD, ID_BAR,
    ID_STATUS, ID_SEND
};
/* worker results, posted to the window */
enum { WM_PROGRESS = WM_APP + 1, WM_SENT, WM_SCANNED, WM_DOWNLOADED };

static HWND g_wnd, g_console, g_hint, g_ip, g_scan, g_port, g_args, g_file, g_choose, g_url, g_download, g_bar, g_status, g_send;
static HFONT g_font;

/* the system's message font (Segoe UI on Vista and later, Tahoma on XP), like other desktop programs */
static HFONT message_font(void)
{
    NONCLIENTMETRICSW m;
    HFONT f = NULL;
    memset(&m, 0, sizeof m);
    m.cbSize = sizeof m;
    if (!SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0)) {
        /* Windows XP's structure is shorter, without the padded border */
        m.cbSize = (UINT)offsetof(NONCLIENTMETRICSW, iPaddedBorderWidth);
        if (!SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, m.cbSize, &m, 0))
            m.cbSize = 0;
    }
    if (m.cbSize)
        f = CreateFontIndirectW(&m.lfMessageFont);
    return f ? f : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
}
static unsigned char *g_data;
static size_t g_len;
static char g_name[260 * 3]; /* UTF-8 */
static volatile LONG g_busy;

/* ---- text ---- */

static void to_wide(const char *s, wchar_t *w, int n)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n))
        w[0] = 0;
}

static void to_utf8(const wchar_t *w, char *s, int n)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL))
        s[0] = 0;
}

static void get_text(HWND h, char *out, int n)
{
    wchar_t w[1024];
    w[0] = 0;
    GetWindowTextW(h, w, 1024);
    to_utf8(w, out, n);
}

static void set_text(HWND h, const char *s)
{
    wchar_t w[1400];
    to_wide(s, w, 1400);
    SetWindowTextW(h, w);
}

static void set_status(const char *s)
{
    set_text(g_status, s);
}

/* ---- settings (HKCU\Software\quatric\HomebrewSender) ---- */

static void reg_get(const char *name, char *out, DWORD n, const char *def)
{
    HKEY k;
    DWORD type, sz = n;
    snprintf(out, n, "%s", def);
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\quatric\\HomebrewSender", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        char buf[1024];
        sz = sizeof buf - 1;
        if (RegQueryValueExA(k, name, NULL, &type, (BYTE *)buf, &sz) == ERROR_SUCCESS && type == REG_SZ) {
            buf[sz < sizeof buf ? sz : sizeof buf - 1] = 0;
            snprintf(out, n, "%s", buf);
        }
        RegCloseKey(k);
    }
}

static void reg_set(const char *name, const char *v)
{
    HKEY k;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\quatric\\HomebrewSender", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) ==
        ERROR_SUCCESS) {
        RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)v, (DWORD)strlen(v) + 1);
        RegCloseKey(k);
    }
}

static void save_settings(void)
{
    char t[1024];
    snprintf(t, sizeof t, "%d", (int)SendMessageW(g_console, CB_GETCURSEL, 0, 0));
    reg_set("console", t);
    get_text(g_ip, t, sizeof t);
    reg_set("ip", t);
    get_text(g_port, t, sizeof t);
    reg_set("port", t);
    get_text(g_args, t, sizeof t);
    reg_set("args", t);
}

/* ---- state ---- */

static int selected(void)
{
    int i = (int)SendMessageW(g_console, CB_GETCURSEL, 0, 0);
    return i < 0 || i >= HBS_NCONSOLES ? 0 : i;
}

static void update_buttons(void)
{
    BOOL idle = !g_busy;
    EnableWindow(g_send, idle && g_data != NULL);
    EnableWindow(g_scan, idle);
    EnableWindow(g_choose, idle);
    EnableWindow(g_download, idle);
}

static void set_busy(int busy)
{
    g_busy = busy;
    update_buttons();
}

static void console_changed(void)
{
    int i = selected();
    char t[16];
    snprintf(t, sizeof t, "%d", HBS_CONSOLES[i].port);
    set_text(g_port, t);
    set_text(g_hint, HBS_CONSOLES[i].hint);
    save_settings();
}

static void size_text(size_t n, char *out, size_t on)
{
    if (n < 1024)
        snprintf(out, on, "%u B", (unsigned)n);
    else if (n < 1048576)
        snprintf(out, on, "%.1f KB", n / 1024.0);
    else
        snprintf(out, on, "%.1f MB", n / 1048576.0);
}

/* takes ownership of data */
static void set_file(const char *name, unsigned char *data, size_t len)
{
    free(g_data);
    g_data = data;
    g_len = len;
    if (data) {
        char t[600], sz[32];
        int guess;
        snprintf(g_name, sizeof g_name, "%s", name);
        size_text(len, sz, sizeof sz);
        snprintf(t, sizeof t, "%s  (%s)", name, sz);
        set_text(g_file, t);
        set_status("");
        guess = hbs_guess_console(name, selected());
        if (guess != selected()) {
            SendMessageW(g_console, CB_SETCURSEL, (WPARAM)guess, 0);
            console_changed();
        }
    } else {
        g_name[0] = 0;
        set_text(g_file, "Drop a file here, or choose one");
    }
    update_buttons();
}

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '\\');
    const char *t = strrchr(p, '/');
    if (t && (!s || t > s))
        s = t;
    return s ? s + 1 : p;
}

static void take_file(const wchar_t *path)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD size, got = 0;
    unsigned char *d;
    char u8[260 * 3];
    if (h == INVALID_HANDLE_VALUE) {
        set_status("Couldn't read that file.");
        return;
    }
    size = GetFileSize(h, NULL);
    if (size == INVALID_FILE_SIZE || size > MAX_FILE) {
        CloseHandle(h);
        set_status("That file is too large.");
        return;
    }
    d = (unsigned char *)malloc(size ? size : 1);
    if (!d || !ReadFile(h, d, size, &got, NULL) || got != size) {
        free(d);
        CloseHandle(h);
        set_status("Couldn't read that file.");
        return;
    }
    CloseHandle(h);
    to_utf8(path, u8, sizeof u8);
    set_file(base_name(u8), d, size);
}

static void choose(void)
{
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW o;
    memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = g_wnd;
    o.lpstrFilter = L"Homebrew (*.dol;*.elf;*.rpx;*.wuhb;*.3dsx;*.nro)\0*.dol;*.elf;*.rpx;*.wuhb;*.3dsx;*.nro\0All files\0*.*\0";
    o.lpstrFile = path;
    o.nMaxFile = MAX_PATH;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    if (GetOpenFileNameW(&o))
        take_file(path);
}

/* ---- workers ---- */

typedef struct {
    char host[256], name[300], args[1024], url[1024];
    int port, proto;
    unsigned char *data;
    size_t len;
} job_t;

typedef struct {
    int ok;
    char text[HBS_ERRLEN + 64];
    char name[300];
    unsigned char *data;
    size_t len;
} result_t;

static void post_result(UINT msg, int ok, const char *text)
{
    result_t *r = (result_t *)calloc(1, sizeof *r);
    if (!r)
        return;
    r->ok = ok;
    snprintf(r->text, sizeof r->text, "%s", text ? text : "");
    PostMessageW(g_wnd, msg, 0, (LPARAM)r);
}

static void progress_cb(double f, void *ctx)
{
    static DWORD last;
    DWORD now = GetTickCount();
    (void)ctx;
    if (f < 1.0 && now - last < 50)
        return;
    last = now;
    PostMessageW(g_wnd, WM_PROGRESS, (WPARAM)(int)(f * 1000.0), 0);
}

static DWORD WINAPI send_thread(LPVOID arg)
{
    job_t *j = (job_t *)arg;
    char err[HBS_ERRLEN] = "";
    int rc = hbs_send(j->host, j->port, j->proto, j->data, j->len, j->name, j->args, progress_cb, NULL, err, sizeof err);
    post_result(WM_SENT, rc == 0, err);
    free(j->data);
    free(j);
    return 0;
}

static DWORD WINAPI scan_thread(LPVOID arg)
{
    char found[32] = "";
    int port = (int)(INT_PTR)arg;
    post_result(WM_SCANNED, hbs_scan(port, found, sizeof found) == 0, found);
    return 0;
}

static DWORD WINAPI download_thread(LPVOID arg)
{
    job_t *j = (job_t *)arg;
    result_t *r = (result_t *)calloc(1, sizeof *r);
    char err[200] = "", *q;
    if (r) {
        if (hbs_http_get(j->url, &r->data, &r->len, MAX_FILE, err, sizeof err) == 0) {
            /* the file name is the last piece of the path, without any query */
            char *path = strstr(j->url, "://"), *slash;
            r->ok = 1;
            path = path ? strchr(path + 3, '/') : NULL;
            if ((q = path ? strpbrk(path, "?#") : NULL) != NULL)
                *q = 0;
            slash = path ? strrchr(path, '/') : NULL;
            snprintf(r->name, sizeof r->name, "%s", slash && slash[1] ? slash + 1 : "download");
        } else {
            snprintf(r->text, sizeof r->text, "Download failed: %s", err);
        }
        PostMessageW(g_wnd, WM_DOWNLOADED, 0, (LPARAM)r);
    }
    free(j);
    return 0;
}

static void start(LPTHREAD_START_ROUTINE fn, void *arg)
{
    HANDLE h = CreateThread(NULL, 0, fn, arg, 0, NULL);
    if (h)
        CloseHandle(h);
}

static void do_send(void)
{
    job_t *j;
    char host[256], port[16];
    int p, i = selected();
    if (g_busy || !g_data)
        return;
    get_text(g_ip, host, sizeof host);
    get_text(g_port, port, sizeof port);
    p = atoi(port);
    if (!host[0]) {
        set_status("Enter the console's IP address, or press Scan.");
        SetFocus(g_ip);
        return;
    }
    if (p < 1 || p > 65535) {
        set_status("Enter a port from 1 to 65535.");
        return;
    }
    j = (job_t *)calloc(1, sizeof *j);
    if (!j)
        return;
    snprintf(j->host, sizeof j->host, "%s", host);
    snprintf(j->name, sizeof j->name, "%s", g_name);
    get_text(g_args, j->args, sizeof j->args);
    j->port = p;
    j->proto = HBS_CONSOLES[i].proto;
    j->data = (unsigned char *)malloc(g_len ? g_len : 1);
    if (!j->data) {
        free(j);
        set_status("Out of memory.");
        return;
    }
    memcpy(j->data, g_data, g_len);
    j->len = g_len;
    save_settings();
    SendMessageW(g_bar, PBM_SETPOS, 0, 0);
    set_busy(1);
    {
        char t[700];
        snprintf(t, sizeof t, "Sending %s to the %s at %s...", g_name, HBS_CONSOLES[i].label, host);
        set_status(t);
    }
    start(send_thread, j);
}

static void do_scan(void)
{
    char port[16];
    int p;
    if (g_busy)
        return;
    get_text(g_port, port, sizeof port);
    p = atoi(port);
    if (p < 1 || p > 65535)
        p = HBS_CONSOLES[selected()].port;
    set_busy(1);
    {
        char t[200];
        snprintf(t, sizeof t, "Looking for a %s on your network...", HBS_CONSOLES[selected()].label);
        set_status(t);
    }
    start(scan_thread, (void *)(INT_PTR)p);
}

static void do_download(void)
{
    job_t *j;
    if (g_busy)
        return;
    j = (job_t *)calloc(1, sizeof *j);
    if (!j)
        return;
    get_text(g_url, j->url, sizeof j->url);
    if (!j->url[0]) {
        free(j);
        return;
    }
    set_busy(1);
    set_status("Downloading...");
    start(download_thread, j);
}

/* ---- the window ---- */

static HWND make(const wchar_t *cls, const wchar_t *text, DWORD style, DWORD ex, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_wnd, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static void label(const wchar_t *text, int x, int y, int w)
{
    make(L"STATIC", text, SS_LEFT, 0, x, y + 3, w, 16, -1);
}

static void build(void)
{
    int i;
    char t[1024];
    wchar_t w[64];
    const int L = 12, F = 92, R = 468; /* left edge, field x, right edge */

    label(L"Console", L, 12, 76);
    g_console = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, F, 12, 200, 200, ID_CONSOLE);
    for (i = 0; i < HBS_NCONSOLES; i++) {
        to_wide(HBS_CONSOLES[i].label, w, 64);
        SendMessageW(g_console, CB_ADDSTRING, 0, (LPARAM)w);
    }
    g_hint = make(L"STATIC", L"", SS_LEFT, 0, L, 42, R - L, 32, ID_HINT);

    label(L"IP address", L, 84, 76);
    g_ip = make(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, F, 82, 262, 22, ID_IP);
    g_scan = make(L"BUTTON", L"Scan", BS_PUSHBUTTON | WS_TABSTOP, 0, 366, 81, 102, 24, ID_SCAN);

    label(L"Port", L, 116, 76);
    g_port = make(L"EDIT", L"", ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, F, 114, 80, 22, ID_PORT);

    label(L"Arguments", L, 148, 76);
    g_args = make(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, F, 146, R - F, 22, ID_ARGS);

    label(L"File", L, 188, 76);
    g_file = make(L"STATIC", L"Drop a file here, or choose one", SS_LEFT | SS_PATHELLIPSIS, 0, F, 191, 262, 18, ID_FILE);
    g_choose = make(L"BUTTON", L"Choose...", BS_PUSHBUTTON | WS_TABSTOP, 0, 366, 186, 102, 24, ID_CHOOSE);

    label(L"Link", L, 228, 76);
    g_url = make(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, F, 226, 262, 22, ID_URL);
    g_download = make(L"BUTTON", L"Download", BS_PUSHBUTTON | WS_TABSTOP, 0, 366, 225, 102, 24, ID_DOWNLOAD);

    g_bar = make(PROGRESS_CLASSW, L"", 0, 0, L, 270, R - L, 16, ID_BAR);
    SendMessageW(g_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 1000));
    g_status = make(L"STATIC", L"", SS_LEFT, 0, L, 296, R - L, 54, ID_STATUS);
    g_send = make(L"BUTTON", L"Send", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 366, 356, 102, 28, ID_SEND);
    EnableWindow(g_send, FALSE);

    reg_get("console", t, sizeof t, "0");
    i = atoi(t);
    SendMessageW(g_console, CB_SETCURSEL, (WPARAM)(i < 0 || i >= HBS_NCONSOLES ? 0 : i), 0);
    reg_get("ip", t, sizeof t, "");
    set_text(g_ip, t);
    reg_get("args", t, sizeof t, "");
    set_text(g_args, t);
    snprintf(t, sizeof t, "%d", HBS_CONSOLES[selected()].port);
    reg_get("port", t, sizeof t, t);
    set_text(g_port, t);
    set_text(g_hint, HBS_CONSOLES[selected()].hint);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE:
        g_wnd = h;
        DragAcceptFiles(h, TRUE);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_CONSOLE:
            if (HIWORD(wp) == CBN_SELCHANGE)
                console_changed();
            break;
        case ID_SCAN: do_scan(); break;
        case ID_CHOOSE: choose(); break;
        case ID_DOWNLOAD: do_download(); break;
        case ID_SEND:
        case IDOK:
            if (GetFocus() == g_url)
                do_download();
            else
                do_send();
            break;
        }
        return 0;
    case WM_DROPFILES: {
        wchar_t path[MAX_PATH];
        if (!g_busy && DragQueryFileW((HDROP)wp, 0, path, MAX_PATH))
            take_file(path);
        DragFinish((HDROP)wp);
        return 0;
    }
    case WM_PROGRESS:
        SendMessageW(g_bar, PBM_SETPOS, wp, 0);
        return 0;
    case WM_SENT: {
        result_t *r = (result_t *)lp;
        set_busy(0);
        SendMessageW(g_bar, PBM_SETPOS, 0, 0);
        if (r->ok) {
            char t[700];
            snprintf(t, sizeof t, "Sent %s. It should be starting on the %s.", g_name, HBS_CONSOLES[selected()].label);
            set_file(NULL, NULL, 0);
            set_status(t);
        } else {
            set_status(r->text);
        }
        free(r);
        return 0;
    }
    case WM_SCANNED: {
        result_t *r = (result_t *)lp;
        set_busy(0);
        if (r->ok) {
            char t[100];
            set_text(g_ip, r->text);
            save_settings();
            snprintf(t, sizeof t, "Found one at %s.", r->text);
            set_status(t);
        } else {
            char t[400], port[16];
            get_text(g_port, port, sizeof port);
            snprintf(t, sizeof t, "Nothing answered on port %s. %s", port, HBS_CONSOLES[selected()].hint);
            set_status(t);
        }
        free(r);
        return 0;
    }
    case WM_DOWNLOADED: {
        result_t *r = (result_t *)lp;
        set_busy(0);
        if (r->ok) {
            set_file(r->name, r->data, r->len);
            set_text(g_url, "");
        } else {
            set_status(r->text);
        }
        free(r);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    case WM_DESTROY:
        save_settings();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASSW wc;
    INITCOMMONCONTROLSEX icc;
    RECT r = { 0, 0, 480, 396 };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    MSG msg;
    int argc, i;
    LPWSTR *argv;
    (void)prev;
    (void)cmd;

    icc.dwSize = sizeof icc;
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS;
    InitCommonControlsEx(&icc);
    g_font = message_font();

    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(101));
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"HomebrewSender";
    RegisterClassW(&wc);

    AdjustWindowRect(&r, style, FALSE);
    g_wnd = CreateWindowExW(WS_EX_CONTROLPARENT, L"HomebrewSender", L"Homebrew Sender", style, CW_USEDEFAULT, CW_USEDEFAULT,
                            r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    if (!g_wnd)
        return 1;
    build();
    set_file(NULL, NULL, 0);
    ShowWindow(g_wnd, show);
    UpdateWindow(g_wnd);

    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (i = 1; argv && i < argc; i++) { /* a file given on the command line, or "Open with" */
        take_file(argv[i]);
        break;
    }
    if (argv)
        LocalFree(argv);

    upd_win_start(g_wnd, APP_NAME);

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(g_wnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return (int)msg.wParam;
}

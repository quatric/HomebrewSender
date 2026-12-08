/* The consoles the sender knows, shared by the Windows and Linux GUIs (the Cocoa one has its own copy). */
#ifndef CONSOLES_H
#define CONSOLES_H

#include <string.h>

typedef struct {
    const char *label;
    int port;
    int proto; /* 0 wiiload, 1 3dslink, 2 nxlink */
    const char *hint;
} hbs_console_t;

#define HBS_NCONSOLES 4
static const hbs_console_t HBS_CONSOLES[HBS_NCONSOLES] = {
    { "Wii", 4299, 0, "Start the Homebrew Channel on your Wii (it waits for a connection) and join the same network." },
    { "Wii U", 4299, 0, "Start the Homebrew Launcher on your Wii U (with the wiiload / network loader enabled) on the same network." },
    { "3DS", 17491, 1, "Open the Homebrew Launcher on your 3DS and press Y to start the NetLoader." },
    { "Switch", 28280, 2, "Open the Homebrew Menu on your Switch and press Y to start the NetLoader." },
};

/* the console a file's extension points to (keeping Wii U when a .elf is chosen for it), else `current` */
static int hbs_guess_console(const char *name, int current)
{
    const char *dot = strrchr(name, '.');
    char ext[8];
    size_t i, n;
    if (!dot || (n = strlen(dot + 1)) == 0 || n >= sizeof ext)
        return current;
    for (i = 0; i < n; i++)
        ext[i] = (char)((dot[1 + i] >= 'A' && dot[1 + i] <= 'Z') ? dot[1 + i] + 32 : dot[1 + i]);
    ext[n] = 0;
    if (!strcmp(ext, "dol"))
        return current == 1 ? 1 : 0;
    if (!strcmp(ext, "rpx") || !strcmp(ext, "wuhb"))
        return 1;
    if (!strcmp(ext, "3dsx"))
        return 2;
    if (!strcmp(ext, "nro"))
        return 3;
    return current;
}

#endif

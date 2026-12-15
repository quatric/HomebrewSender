/*
 * Homebrew Sender for old Macs: Mac OS X 10.3.9 on PowerPC and 10.4 on Intel,
 * up to 10.8 (10.9 and later run the regular, Universal 2 build of this app).
 *
 * The same sender (hbs_core.c does wiiload, 3dslink, nxlink and scanning)
 * under a Cocoa window written for the oldest AppKit: manual retain/release,
 * no blocks, no Auto Layout, no properties or fast enumeration, and no nib
 * (the window is built here).
 */
#import <Cocoa/Cocoa.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "hbs_core.h"
#include "updater.h"

#ifndef APP_VERSION
#define APP_VERSION "0.0.0-dev"
#endif

#define MAX_FILE (256ULL * 1024 * 1024)

typedef struct {
    NSString *label;
    int port;
    int proto; /* 0 wiiload, 1 3dslink, 2 nxlink */
    NSString *hint;
    NSArray *types;
} console_t;

static console_t *consoles(void)
{
    static console_t list[4];
    static int ready = 0;
    if (!ready) {
        list[0].label = @"Wii";
        list[0].port = 4299;
        list[0].proto = 0;
        list[0].hint = @"Start the Homebrew Channel on your Wii (it waits for a connection) and join the same network.";
        list[0].types = [[NSArray alloc] initWithObjects:@"dol", @"elf", nil];
        list[1].label = @"Wii U";
        list[1].port = 4299;
        list[1].proto = 0;
        list[1].hint = @"Start the Homebrew Launcher on your Wii U (with the wiiload / network loader enabled) on the same network.";
        list[1].types = [[NSArray alloc] initWithObjects:@"elf", @"rpx", @"wuhb", nil];
        list[2].label = @"3DS";
        list[2].port = 17491;
        list[2].proto = 1;
        list[2].hint = @"Open the Homebrew Launcher on your 3DS and press Y to start the NetLoader.";
        list[2].types = [[NSArray alloc] initWithObjects:@"3dsx", nil];
        list[3].label = @"Switch";
        list[3].port = 28280;
        list[3].proto = 2;
        list[3].hint = @"Open the Homebrew Menu on your Switch and press Y to start the NetLoader.";
        list[3].types = [[NSArray alloc] initWithObjects:@"nro", nil];
        ready = 1;
    }
    return list;
}

/* ---- the window's content view: takes dropped files ---- */

@class Controller;

@interface DropView : NSView {
    Controller *_controller;
}
- (void)setController:(Controller *)c;
@end

/* ---- the controller ---- */

@interface Controller : NSObject {
    NSWindow *_window;
    NSPopUpButton *_console;
    NSTextField *_hint, *_ip, *_port, *_args, *_fileLabel, *_url, *_status;
    NSButton *_scan, *_choose, *_download, *_send;
    NSProgressIndicator *_bar;
    NSData *_data;
    NSString *_name;
    BOOL _busy;
    double _lastShown;
}
- (void)show;
- (void)takeFilePath:(NSString *)path;
@end

static NSTextField *make_label(NSString *text, NSRect r)
{
    NSTextField *t = [[[NSTextField alloc] initWithFrame:r] autorelease];
    [t setStringValue:text];
    [t setEditable:NO];
    [t setSelectable:NO];
    [t setBezeled:NO];
    [t setDrawsBackground:NO];
    return t;
}

static NSButton *make_button(NSString *title, NSRect r, id target, SEL action)
{
    NSButton *b = [[[NSButton alloc] initWithFrame:r] autorelease];
    [b setTitle:title];
    [b setBezelStyle:NSRoundedBezelStyle];
    [b setTarget:target];
    [b setAction:action];
    return b;
}

static NSString *size_text(unsigned long long n)
{
    if (n < 1024ULL)
        return [NSString stringWithFormat:@"%u B", (unsigned)n];
    if (n < 1048576ULL)
        return [NSString stringWithFormat:@"%.1f KB", (double)n / 1024.0];
    return [NSString stringWithFormat:@"%.1f MB", (double)n / 1048576.0];
}

@implementation Controller

- (id)init
{
    self = [super init];
    if (self) {
        const int W = 480, H = 440;
        NSRect frame = NSMakeRect(0, 0, W, H);
        NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
        NSString *s;
        int i, sel;
        DropView *content;

        _window = [[NSWindow alloc] initWithContentRect:frame
                                              styleMask:(NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask)
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
        [_window setTitle:@"Homebrew Sender"];
        [_window setReleasedWhenClosed:NO];
        content = [[[DropView alloc] initWithFrame:frame] autorelease];
        [content setController:self];
        [_window setContentView:content];

#define Y(top, h) (H - (top) - (h))
        [content addSubview:make_label(@"Console", NSMakeRect(20, Y(22, 20), 76, 20))];
        _console = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(100, Y(18, 26), 200, 26) pullsDown:NO];
        for (i = 0; i < 4; i++)
            [_console addItemWithTitle:consoles()[i].label];
        [_console setTarget:self];
        [_console setAction:@selector(consoleChanged:)];
        [content addSubview:_console];

        _hint = make_label(@"", NSMakeRect(20, Y(52, 34), 440, 34));
        [_hint setFont:[NSFont systemFontOfSize:11]];
        [content addSubview:_hint];

        [content addSubview:make_label(@"IP address", NSMakeRect(20, Y(98, 20), 76, 20))];
        _ip = [[NSTextField alloc] initWithFrame:NSMakeRect(100, Y(94, 24), 250, 24)];
        [content addSubview:_ip];
        _scan = make_button(@"Scan", NSMakeRect(360, Y(92, 28), 100, 28), self, @selector(scan:));
        [content addSubview:_scan];

        [content addSubview:make_label(@"Port", NSMakeRect(20, Y(132, 20), 76, 20))];
        _port = [[NSTextField alloc] initWithFrame:NSMakeRect(100, Y(128, 24), 80, 24)];
        [content addSubview:_port];

        [content addSubview:make_label(@"Arguments", NSMakeRect(20, Y(166, 20), 76, 20))];
        _args = [[NSTextField alloc] initWithFrame:NSMakeRect(100, Y(162, 24), 360, 24)];
        [content addSubview:_args];

        [content addSubview:make_label(@"File", NSMakeRect(20, Y(206, 20), 76, 20))];
        _fileLabel = make_label(@"Drop a file here, or choose one", NSMakeRect(100, Y(206, 20), 250, 20));
        [[_fileLabel cell] setLineBreakMode:NSLineBreakByTruncatingMiddle];
        [_fileLabel retain];
        [content addSubview:_fileLabel];
        _choose = make_button(@"Choose…", NSMakeRect(360, Y(202, 28), 100, 28), self, @selector(choose:));
        [content addSubview:_choose];

        [content addSubview:make_label(@"Link", NSMakeRect(20, Y(246, 20), 76, 20))];
        _url = [[NSTextField alloc] initWithFrame:NSMakeRect(100, Y(242, 24), 250, 24)];
        [content addSubview:_url];
        _download = make_button(@"Download", NSMakeRect(360, Y(240, 28), 100, 28), self, @selector(download:));
        [content addSubview:_download];

        _bar = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(20, Y(292, 16), 440, 16)];
        [_bar setStyle:NSProgressIndicatorBarStyle];
        [_bar setIndeterminate:NO];
        [_bar setMinValue:0.0];
        [_bar setMaxValue:1.0];
        [_bar setDoubleValue:0.0];
        [content addSubview:_bar];

        _status = make_label(@"", NSMakeRect(20, Y(318, 56), 440, 56));
        [content addSubview:_status];

        _send = make_button(@"Send", NSMakeRect(360, Y(396, 32), 100, 32), self, @selector(send:));
        [_send setKeyEquivalent:@"\r"];
        [_send setEnabled:NO];
        [content addSubview:_send];
#undef Y

        sel = [d integerForKey:@"console"];
        if (sel < 0 || sel > 3)
            sel = 0;
        [_console selectItemAtIndex:sel];
        s = [d stringForKey:@"ip"];
        [_ip setStringValue:s ? s : @""];
        s = [d stringForKey:@"args"];
        [_args setStringValue:s ? s : @""];
        s = [d stringForKey:@"port"];
        [_port setStringValue:s ? s : [NSString stringWithFormat:@"%d", consoles()[sel].port]];
        [_hint setStringValue:consoles()[sel].hint];
        [_window center];
    }
    return self;
}

- (void)dealloc
{
    [_data release];
    [_name release];
    [_window release];
    [super dealloc];
}

- (void)show
{
    [_window makeKeyAndOrderFront:nil];
}

- (int)selected
{
    int i = [_console indexOfSelectedItem];
    return i < 0 || i > 3 ? 0 : i;
}

- (void)saveSettings
{
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    [d setInteger:[self selected] forKey:@"console"];
    [d setObject:[_ip stringValue] forKey:@"ip"];
    [d setObject:[_args stringValue] forKey:@"args"];
    [d setObject:[_port stringValue] forKey:@"port"];
}

- (void)setStatus:(NSString *)text
{
    [_status setStringValue:text ? text : @""];
}

- (void)updateButtons
{
    [_send setEnabled:(!_busy && _data != nil)];
    [_scan setEnabled:!_busy];
    [_download setEnabled:!_busy];
    [_choose setEnabled:!_busy];
}

- (void)setBusy:(BOOL)busy
{
    _busy = busy;
    [self updateButtons];
}

- (void)consoleChanged:(id)sender
{
    console_t *c = &consoles()[[self selected]];
    [_port setStringValue:[NSString stringWithFormat:@"%d", c->port]];
    [_hint setStringValue:c->hint];
    [self saveSettings];
}

/* ---- the file ---- */

- (void)setFileName:(NSString *)name data:(NSData *)data
{
    NSString *ext, *guess = nil;
    [_name release];
    [_data release];
    _name = [name retain];
    _data = [data retain];
    if (_data) {
        [_fileLabel setStringValue:[NSString stringWithFormat:@"%@  (%@)", _name, size_text([_data length])]];
        [self setStatus:@""];
        /* pick the console from the file type when it says */
        ext = [[_name pathExtension] lowercaseString];
        if ([ext isEqualToString:@"dol"])
            guess = @"Wii";
        else if ([ext isEqualToString:@"3dsx"])
            guess = @"3DS";
        else if ([ext isEqualToString:@"nro"])
            guess = @"Switch";
        else if ([ext isEqualToString:@"rpx"] || [ext isEqualToString:@"wuhb"])
            guess = @"Wii U";
        if (guess && ![[_console titleOfSelectedItem] isEqualToString:guess]
            && !([guess isEqualToString:@"Wii"] && [[_console titleOfSelectedItem] isEqualToString:@"Wii U"])) {
            [_console selectItemWithTitle:guess];
            [self consoleChanged:nil];
        }
    } else {
        [_fileLabel setStringValue:@"Drop a file here, or choose one"];
    }
    [self updateButtons];
}

- (void)takeFilePath:(NSString *)path
{
    NSData *d;
    NSDictionary *attrs = [[NSFileManager defaultManager] fileAttributesAtPath:path traverseLink:YES];
    if (attrs && [[attrs objectForKey:NSFileSize] unsignedLongLongValue] > MAX_FILE) {
        [self setStatus:@"That file is too large."];
        return;
    }
    d = [NSData dataWithContentsOfFile:path];
    if (!d) {
        [self setStatus:@"Couldn't read that file."];
        return;
    }
    [self setFileName:[path lastPathComponent] data:d];
}

- (void)choose:(id)sender
{
    NSOpenPanel *p = [NSOpenPanel openPanel];
    [p setAllowsMultipleSelection:NO];
    [p setCanChooseDirectories:NO];
    if ([p runModalForTypes:nil] == NSOKButton && [[p filenames] count])
        [self takeFilePath:[[p filenames] objectAtIndex:0]];
}

/* ---- a link ---- */

- (void)downloadThread:(NSString *)urlString
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSURL *url = [NSURL URLWithString:urlString];
    NSData *d = url ? [NSData dataWithContentsOfURL:url] : nil;
    NSString *name = url ? [[url path] lastPathComponent] : @"download";
    NSDictionary *r;
    if (!name || ![name length])
        name = @"download";
    name = [name stringByReplacingPercentEscapesUsingEncoding:NSUTF8StringEncoding];
    if (!name)
        name = @"download";
    if (d && [d length] > MAX_FILE)
        d = nil;
    r = d ? [NSDictionary dictionaryWithObjectsAndKeys:name, @"name", d, @"data", nil]
          : [NSDictionary dictionaryWithObjectsAndKeys:@"Download failed. Only http links work on this version of Mac OS X.", @"error", nil];
    [self performSelectorOnMainThread:@selector(downloadDone:) withObject:r waitUntilDone:NO];
    [pool release];
}

- (void)downloadDone:(NSDictionary *)r
{
    [self setBusy:NO];
    if ([r objectForKey:@"error"]) {
        [self setStatus:[r objectForKey:@"error"]];
        return;
    }
    [self setFileName:[r objectForKey:@"name"] data:[r objectForKey:@"data"]];
    [_url setStringValue:@""];
}

- (void)download:(id)sender
{
    NSString *u = [[_url stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    if (![u length] || _busy)
        return;
    [self setBusy:YES];
    [self setStatus:@"Downloading…"];
    [NSThread detachNewThreadSelector:@selector(downloadThread:) toTarget:self withObject:u];
}

/* ---- sending ---- */

static void progress_cb(double f, void *ctx)
{
    Controller *c = (Controller *)ctx;
    [c performSelectorOnMainThread:@selector(showProgress:) withObject:[NSNumber numberWithDouble:f] waitUntilDone:NO];
}

- (void)showProgress:(NSNumber *)n
{
    double f = [n doubleValue];
    /* a redraw per percent is plenty on a G3 */
    if (f - _lastShown >= 0.01 || f >= 1.0) {
        _lastShown = f;
        [_bar setDoubleValue:f];
    }
}

- (void)sendThread:(NSDictionary *)job
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    char err[HBS_ERRLEN] = "";
    const char *host = [[job objectForKey:@"host"] UTF8String];
    const char *name = [[job objectForKey:@"name"] UTF8String];
    const char *args = [[job objectForKey:@"args"] UTF8String];
    NSData *data = [job objectForKey:@"data"];
    int port = [[job objectForKey:@"port"] intValue];
    int proto = [[job objectForKey:@"proto"] intValue];
    int fd, rc;

    fd = hbs_connect(host, port, err, sizeof err);
    if (fd >= 0) {
        if (proto == 0)
            rc = hbs_send_wiiload(fd, [data bytes], [data length], name, args, progress_cb, self, err, sizeof err);
        else
            rc = hbs_send_netloader(fd, [data bytes], [data length], name, args, proto == 1, progress_cb, self, err, sizeof err);
        /* let the console read the end of the stream before the socket goes */
        close(fd);
    } else {
        rc = -1;
    }
    [self performSelectorOnMainThread:@selector(sendDone:)
                           withObject:(rc == 0 ? @"" : [NSString stringWithUTF8String:err])
                        waitUntilDone:NO];
    [pool release];
}

- (void)sendDone:(NSString *)error
{
    int i = [self selected];
    [self setBusy:NO];
    [_bar setDoubleValue:0.0];
    if ([error length]) {
        [self setStatus:error];
        return;
    }
    [self setStatus:[NSString stringWithFormat:@"Sent %@. It should be starting on the %@.", _name, consoles()[i].label]];
    [self setFileName:nil data:nil];
}

- (void)send:(id)sender
{
    int port = [_port intValue], i = [self selected];
    NSString *host = [[_ip stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    NSDictionary *job;
    if (_busy || !_data)
        return;
    if (![host length]) {
        [self setStatus:@"Enter the console's IP address, or press Scan."];
        return;
    }
    if (port < 1 || port > 65535) {
        [self setStatus:@"Enter a port from 1 to 65535."];
        return;
    }
    [self saveSettings];
    job = [NSDictionary dictionaryWithObjectsAndKeys:host, @"host", [NSNumber numberWithInt:port], @"port",
                        [NSNumber numberWithInt:consoles()[i].proto], @"proto", _name, @"name", _data, @"data",
                        [_args stringValue], @"args", nil];
    _lastShown = -1.0;
    [_bar setDoubleValue:0.0];
    [self setBusy:YES];
    [self setStatus:[NSString stringWithFormat:@"Sending %@ to the %@ at %@…", _name, consoles()[i].label, host]];
    [NSThread detachNewThreadSelector:@selector(sendThread:) toTarget:self withObject:job];
}

/* ---- scan ---- */

- (void)scanThread:(NSNumber *)port
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    char found[32] = "";
    NSString *r = hbs_scan([port intValue], found, sizeof found) == 0 ? [NSString stringWithUTF8String:found] : @"";
    [self performSelectorOnMainThread:@selector(scanDone:) withObject:r waitUntilDone:NO];
    [pool release];
}

- (void)scanDone:(NSString *)ip
{
    [self setBusy:NO];
    if ([ip length]) {
        [_ip setStringValue:ip];
        [self saveSettings];
        [self setStatus:[NSString stringWithFormat:@"Found one at %@.", ip]];
    } else {
        [self setStatus:[NSString stringWithFormat:@"Nothing answered on port %d. %@", [_port intValue],
                                                   consoles()[[self selected]].hint]];
    }
}

- (void)scan:(id)sender
{
    int port = [_port intValue];
    if (_busy)
        return;
    if (port < 1 || port > 65535)
        port = consoles()[[self selected]].port;
    [self setBusy:YES];
    [self setStatus:[NSString stringWithFormat:@"Looking for a %@ on your network…", consoles()[[self selected]].label]];
    [NSThread detachNewThreadSelector:@selector(scanThread:) toTarget:self withObject:[NSNumber numberWithInt:port]];
}

@end

@implementation DropView

- (void)setController:(Controller *)c
{
    _controller = c;
    [self registerForDraggedTypes:[NSArray arrayWithObject:NSFilenamesPboardType]];
}

- (NSDragOperation)draggingEntered:(id <NSDraggingInfo>)sender
{
    return NSDragOperationCopy;
}

- (BOOL)performDragOperation:(id <NSDraggingInfo>)sender
{
    NSArray *files = [[sender draggingPasteboard] propertyListForType:NSFilenamesPboardType];
    if (![files count])
        return NO;
    [_controller takeFilePath:[files objectAtIndex:0]];
    return YES;
}

@end

/* ---- the application ---- */

@interface AppDelegate : NSObject {
    Controller *_controller;
}
@end

@implementation AppDelegate

- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    if (!_controller)
        _controller = [[Controller alloc] init];
    [_controller show];
    upd_mac_start("HomebrewSender"); /* asks if a newer release is out (updater_mac.m) */
}

- (BOOL)application:(NSApplication *)app openFile:(NSString *)path
{
    if (!_controller)
        _controller = [[Controller alloc] init];
    [_controller takeFilePath:path];
    return YES;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app
{
    return YES;
}

@end

static NSMenuItem *add_item(NSMenu *menu, NSString *title, SEL action, NSString *key)
{
    NSMenuItem *it = [[[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:key] autorelease];
    [menu addItem:it];
    return it;
}

static void build_menus(void)
{
    NSMenu *bar = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    NSMenu *app = [[[NSMenu alloc] initWithTitle:@"Homebrew Sender"] autorelease];
    NSMenu *edit = [[[NSMenu alloc] initWithTitle:@"Edit"] autorelease];
    NSMenuItem *top;

    add_item(app, @"About Homebrew Sender", @selector(orderFrontStandardAboutPanel:), @"");
    [app addItem:[NSMenuItem separatorItem]];
    add_item(app, @"Hide Homebrew Sender", @selector(hide:), @"h");
    add_item(app, @"Quit Homebrew Sender", @selector(terminate:), @"q");
    top = [[[NSMenuItem alloc] initWithTitle:@"" action:NULL keyEquivalent:@""] autorelease];
    [bar addItem:top];
    [bar setSubmenu:app forItem:top];

    /* so the text fields take Cut, Copy and Paste from the keyboard */
    add_item(edit, @"Undo", @selector(undo:), @"z");
    [edit addItem:[NSMenuItem separatorItem]];
    add_item(edit, @"Cut", @selector(cut:), @"x");
    add_item(edit, @"Copy", @selector(copy:), @"c");
    add_item(edit, @"Paste", @selector(paste:), @"v");
    add_item(edit, @"Select All", @selector(selectAll:), @"a");
    top = [[[NSMenuItem alloc] initWithTitle:@"Edit" action:NULL keyEquivalent:@""] autorelease];
    [bar addItem:top];
    [bar setSubmenu:edit forItem:top];
    [NSApp setMainMenu:bar];
}

#include "crashreport.h"

int main(int argc, char **argv)
{
    crash_report_init();
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    AppDelegate *delegate;
    signal(SIGPIPE, SIG_IGN);
    [NSApplication sharedApplication];
    build_menus();
    delegate = [[AppDelegate alloc] init];
    [NSApp setDelegate:(id)delegate];
    [NSApp run];
    [pool release];
    return 0;
}

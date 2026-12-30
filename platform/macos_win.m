// Thin isolated macOS AppKit adapter for rboxb-desktop (Step 4).
// Keeps ALL pure Blood binaries 100% libSystem-only with zero AppKit/UI deps.
// Spawns `olo-screen --repl` as a child pipe and displays:
//   Left  (640x400): Screen 0 (Human Console) — click DeskCalc or type keys live
//   Right (640x400): Screen 1 (Agent Screen)  — take control to click or type
//
// Build: clang -O2 -fobjc-arc -framework AppKit platform/macos_win.m -o platform/rbd-macos-window
// Run:   ./platform/rbd-macos-window [path/to/olo-screen] [--smoke]

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// Move every endpoint clear of stdio before either dup2. The parent may
// start with any combination of standard streams closed.
static int rbdPipe(int p[2]) {
    if (pipe(p) != 0) return -1;
    for (int i = 0; i < 2; ++i) {
        if (p[i] < 3) {
            int high = fcntl(p[i], F_DUPFD_CLOEXEC, 3);
            if (high < 0) goto fail;
            close(p[i]);
            p[i] = high;
        } else if (fcntl(p[i], F_SETFD, FD_CLOEXEC) < 0) goto fail;
    }
    return 0;
fail:
    close(p[0]); close(p[1]);
    return -1;
}

static int rbdMapPipes(int input, int output) {
    if (dup2(input, STDIN_FILENO) != STDIN_FILENO) return -1;
    if (dup2(output, STDOUT_FILENO) != STDOUT_FILENO) return -1;
    return 0;
}

// Called after closing both pipes. The serial client queue owns the child
// until this returns and only then acknowledges application termination.
static void rbdReap(pid_t pid) {
    for (int i=0; i<20; ++i) {
        pid_t rc=waitpid(pid,NULL,WNOHANG);
        if (rc==pid || (rc<0 && errno!=EINTR)) return;
        usleep(10000);
    }
    kill(pid,SIGKILL);
    while (waitpid(pid,NULL,0)<0 && errno==EINTR) {}
}

#ifdef RBD_PIPE_CHECK
// Exercise the POSIX handoff without starting an application or a window.
int main(int argc, char **argv) {
    if (argc != 2) return 2;
    int mask = atoi(argv[1]), input[2], output[2];
    for (int fd = 0; fd < 3; ++fd) if (mask & (1 << fd)) close(fd);
    if (rbdPipe(input) || rbdPipe(output)) return 1;
    if (rbdMapPipes(input[0], output[1])) return 1;
    close(input[0]); close(output[1]);
    char byte;
    if (fcntl(0, F_GETFD) != 0 || fcntl(1, F_GETFD) != 0 ||
        write(input[1], "x", 1) != 1 || read(0, &byte, 1) != 1 || byte != 'x' ||
        write(1, "y", 1) != 1 || read(output[0], &byte, 1) != 1 || byte != 'y') return 1;
    if (rbdMapPipes(-1, 1) == 0 || rbdMapPipes(0, -1) == 0) return 1;
    if (!mask) {
        pid_t pid=fork();
        if (pid<0) return 1;
        if (!pid) { alarm(4); for (;;) pause(); }
        rbdReap(pid);
        if (waitpid(pid,NULL,WNOHANG)!=-1 || errno!=ECHILD) return 1;
    }
    return 0;
}
#else
#import <AppKit/AppKit.h>

#include <poll.h>
#include <time.h>

// One monotonic budget covers both directions and every partial transfer.
static int64_t nowMs(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC)/1000000; }

static ssize_t transfer(int fd, void *buf, size_t n, short event, int64_t end) {
    struct pollfd p = {fd, event, 0};
    for (;;) {
        int64_t left = end - nowMs();
        if (left <= 0) return -1;
        int ready = poll(&p, 1, (int)left);
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0 || !(p.revents & event)) return -1;
        ssize_t got = event == POLLIN ? read(fd,buf,n) : write(fd,buf,n);
        if (got < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        return got;
    }
}

@interface RbdClient : NSObject
@property (assign) int toChild;
@property (assign) int fromChild;
@property (assign) pid_t pid;
@property (assign) int keyboardScreen;
- (BOOL)startWithBinary:(NSString *)binPath;
- (NSString *)sendCmd:(NSString *)cmd;
- (NSData *)lookScreen:(int)screenId;
- (void)stop;
@end

@implementation RbdClient
- (BOOL)startWithBinary:(NSString *)binPath {
    const char *path = binPath.fileSystemRepresentation;
    if (!path) return NO;
    int inPipe[2], outPipe[2];
    if (rbdPipe(inPipe) != 0) return NO;
    if (rbdPipe(outPipe) != 0) {
        close(inPipe[0]); close(inPipe[1]);
        return NO;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(inPipe[0]); close(inPipe[1]);
        close(outPipe[0]); close(outPipe[1]);
        return NO;
    }
    if (pid == 0) {
        if (rbdMapPipes(inPipe[0], outPipe[1]) != 0) _exit(126);
        close(inPipe[0]); close(inPipe[1]);
        close(outPipe[0]); close(outPipe[1]);
        execl(path, path, "--repl", (char *)NULL);
        _exit(127);
    }
    close(inPipe[0]);
    close(outPipe[1]);
    self.pid = pid;
    self.toChild = inPipe[1];
    self.fromChild = outPipe[0];
    if (fcntl(self.toChild, F_SETNOSIGPIPE, 1) == 0 &&
        fcntl(self.toChild, F_SETFL, O_NONBLOCK) == 0 &&
        fcntl(self.fromChild, F_SETFL, O_NONBLOCK) == 0) return YES;
    [self stop];
    return NO;
}

- (BOOL)writeCmd:(NSString *)cmd until:(int64_t)end {
    if (self.pid <= 0) return NO;
    NSData *request = [[cmd stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding];
    if (!request.length || request.length > 4096) return NO;
    for (size_t at = 0; at < request.length;) {
        ssize_t n = transfer(self.toChild, (char *)request.bytes + at, request.length-at, POLLOUT, end);
        if (n <= 0) return NO;
        at += n;
    }
    return YES;
}

- (NSString *)sendCmd:(NSString *)cmd {
    int64_t end = nowMs()+2000;
    NSMutableData *out = [NSMutableData data];
    if ([self writeCmd:cmd until:end]) {
        char buf[4096];
        while (out.length < 1024*1024) {
            ssize_t n = transfer(self.fromChild, buf, sizeof buf, POLLIN, end);
            if (n <= 0 || out.length+n > 1024*1024) break;
            [out appendBytes:buf length:n];
            const char *p = out.bytes;
            size_t l = out.length;
            if (l >= 4 && (l == 4 || p[l-5] == '\n') &&
                (!memcmp(p+l-4,"END\n",4) || !memcmp(p+l-4,"bye\n",4))) {
                out.length = l-4;
                NSString *text = [[NSString alloc] initWithData:out encoding:NSUTF8StringEncoding];
                if (text) return text;
                break;
            }
        }
    }
    [self stop];
    return @"";
}

- (NSData *)lookScreen:(int)screenId {
    int64_t end = nowMs()+2000;
    NSString *cmd = [NSString stringWithFormat:@"look %d", screenId];
    if ([self writeCmd:cmd until:end]) {
        char hdr[32];
        for (size_t i=0; i<sizeof hdr; ++i) {
            if (transfer(self.fromChild, hdr+i, 1, POLLIN, end) != 1) break;
            if (hdr[i] != '\n') continue;
            if (i<5 || i>12 || memcmp(hdr,"PNG ",4)) break;
            size_t len=0;
            for (size_t j=4; j<i; ++j) {
                if (hdr[j]<'0' || hdr[j]>'9') { len=0; break; }
                len = len*10 + (hdr[j]-'0');
            }
            if (!len || len>16*1024*1024) break;
            NSMutableData *data = [NSMutableData dataWithLength:len];
            size_t at=0;
            while (at<len) {
                ssize_t n = transfer(self.fromChild, (char *)data.mutableBytes+at, len-at, POLLIN, end);
                if (n<=0) break;
                at+=n;
            }
            if (at==len) return data;
            break;
        }
    }
    [self stop];
    return nil;
}

- (void)stop {
    pid_t pid = self.pid;
    if (pid <= 0) return;
    self.pid = 0;
    close(self.toChild);
    close(self.fromChild);
    rbdReap(pid);
}
@end

@interface ScreenView : NSView
@property (strong) NSImage *img;
@property (assign) int screenId;
@property (copy) void (^onClick)(int x, int y);
@end

@implementation ScreenView
- (BOOL)isFlipped { return YES; }
- (void)drawRect:(NSRect)dirtyRect {
    [[NSColor colorWithWhite:0.15 alpha:1.0] setFill];
    NSRectFill(self.bounds);
    if (self.img) [self.img drawInRect:self.bounds];
}
- (void)mouseDown:(NSEvent *)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    int x = (int)p.x;
    int y = (int)p.y;
    if (x >= 0 && x < 640 && y >= 0 && y < 400 && self.onClick) self.onClick(x, y);
}
@end

typedef void (^ConsoleAction)(RbdClient *);
@interface AppDelegate : NSObject <NSApplicationDelegate>
@property (strong) NSWindow *win;
@property (strong) RbdClient *client;
@property (strong) ScreenView *view0;
@property (strong) ScreenView *view1;
@property (strong) NSTextField *status;
@property (strong) dispatch_queue_t io;
@property (strong) NSMutableArray<ConsoleAction> *pending;
@property BOOL busy, closing;
@end

@implementation AppDelegate
// Keep pipe traffic and keyboard routing on a single queue. Batch input
// arriving during a redraw and signal backpressure at the queue limit.
- (void)refreshBoth {
    if (self.busy || self.closing) return;
    self.busy = YES;
    NSArray *batch = self.pending.copy;
    [self.pending removeAllObjects];
    dispatch_async(self.io, ^{
        for (ConsoleAction action in batch) action(self.client);
        NSData *left = [self.client lookScreen:0], *right = [self.client lookScreen:1];
        NSString *w = [self.client sendCmd:@"windows"];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (self.closing) return;
            if (left && right && w.length) {
                self.view0.img = [[NSImage alloc] initWithData:left];
                self.view1.img = [[NSImage alloc] initWithData:right];
                [self.view0 setNeedsDisplay:YES];
                [self.view1 setNeedsDisplay:YES];
                self.status.stringValue = [w stringByReplacingOccurrencesOfString:@"\n" withString:@"  |  "];
            } else self.status.stringValue = @"Console disconnected";
            self.busy = NO;
            if (self.pending.count) [self refreshBoth];
        });
    });
}

- (void)submit:(ConsoleAction)action {
    if (self.closing || self.pending.count >= 64) { NSBeep(); return; }
    [self.pending addObject:action];
    [self refreshBoth];
}

- (void)runAgentDemo:(id)sender {
    [self submit:^(RbdClient *c) { [c sendCmd:@"set 1 C7+5="]; }];
}

- (void)takeControl:(id)sender {
    [self submit:^(RbdClient *c) {
        if ([[c sendCmd:@"take 1"] hasPrefix:@"take controller=human"]) c.keyboardScreen = 1;
    }];
}

- (void)giveAgent:(id)sender {
    [self submit:^(RbdClient *c) {
        if ([[c sendCmd:@"give 1"] hasPrefix:@"give controller=agent"]) c.keyboardScreen = 0;
    }];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note {
    self.io = dispatch_queue_create("rbd.console", DISPATCH_QUEUE_SERIAL);
    self.pending = [NSMutableArray array];
    NSRect frame = NSMakeRect(100, 120, 1296, 464);
    self.win = [[NSWindow alloc] initWithContentRect:frame
                                           styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable)
                                             backing:NSBackingStoreBuffered
                                               defer:NO];
    self.win.title = @"rboxb-desktop — Screen 0 (Human) | Screen 1 (Agent)";
    NSView *root = self.win.contentView;

    __weak typeof(self) weakSelf = self;
    self.view0 = [[ScreenView alloc] initWithFrame:NSMakeRect(4, 34, 640, 400)];
    self.view0.screenId = 0;
    self.view1 = [[ScreenView alloc] initWithFrame:NSMakeRect(652, 34, 640, 400)];
    self.view1.screenId = 1;
    for (ScreenView *view in @[self.view0, self.view1]) {
        int screen = view.screenId;
        view.onClick = ^(int x, int y) {
            [weakSelf submit:^(RbdClient *c) {
                NSString *cmd = [NSString stringWithFormat:@"xy %d %d %d", screen, x, y];
                if ([[c sendCmd:cmd] hasPrefix:@"xy status=ok"]) c.keyboardScreen = screen;
            }];
        };
    }
    [root addSubview:self.view0];
    [root addSubview:self.view1];

    NSButton *bDemo = [[NSButton alloc] initWithFrame:NSMakeRect(8, 4, 150, 24)];
    bDemo.title = @"Agent: 7+5=";
    bDemo.target = self; bDemo.action = @selector(runAgentDemo:);
    [root addSubview:bDemo];

    NSButton *bTake = [[NSButton alloc] initWithFrame:NSMakeRect(166, 4, 120, 24)];
    bTake.title = @"Take Control";
    bTake.target = self; bTake.action = @selector(takeControl:);
    [root addSubview:bTake];

    NSButton *bGive = [[NSButton alloc] initWithFrame:NSMakeRect(294, 4, 120, 24)];
    bGive.title = @"Give Agent";
    bGive.target = self; bGive.action = @selector(giveAgent:);
    [root addSubview:bGive];

    self.status = [[NSTextField alloc] initWithFrame:NSMakeRect(424, 6, 864, 20)];
    self.status.editable = NO;
    self.status.bezeled = NO;
    self.status.drawsBackground = NO;
    self.status.font = [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular];
    [root addSubview:self.status];

    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent *(NSEvent *ev) {
        if (ev.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) return ev;
        NSString *ch = ev.characters;
        if (ch.length == 1) {
            unichar c = [ch characterAtIndex:0];
            if (c == '\r' || c == '\n') c = '=';
            if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '*' || c == '/' || c == '=' || c == 'c' || c == 'C') {
                [weakSelf submit:^(RbdClient *client) {
                    [client sendCmd:[NSString stringWithFormat:@"key %d %c", client.keyboardScreen, (char)c]];
                }];
                return nil;
            }
        }
        return ev;
    }];

    [self refreshBoth];
    [self.win makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender { return YES; }
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    self.closing = YES;
    dispatch_async(self.io, ^{
        [self.client stop];
        dispatch_async(dispatch_get_main_queue(), ^{ [sender replyToApplicationShouldTerminate:YES]; });
    });
    return NSTerminateLater;
}
@end

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        NSString *binPath = @"./bin/olo-screen";
        BOOL smoke = NO;
        for (int i = 1; i < argc; i++) {
            if (strcmp(argv[i], "--smoke") == 0) smoke = YES;
            else binPath = [NSString stringWithUTF8String:argv[i]];
        }
        RbdClient *client = [[RbdClient alloc] init];
        if (![client startWithBinary:binPath]) {
            fprintf(stderr, "failed to launch %s --repl\n", binPath.UTF8String);
            return 1;
        }
        if (smoke) {
            NSData *left = [client lookScreen:0], *right = [client lookScreen:1];
            NSImage *i0 = left ? [[NSImage alloc] initWithData:left] : nil;
            NSImage *i1 = right ? [[NSImage alloc] initWithData:right] : nil;
            NSString *r = [client sendCmd:@"set 1 8*6="];
            BOOL keys = [[client sendCmd:@"key 0 4"] hasPrefix:@"key status=ok display=4"]
                     && [[client sendCmd:@"take 1"] hasPrefix:@"take controller=human"]
                     && [[client sendCmd:@"key 1 C"] hasPrefix:@"key status=ok display=0"]
                     && [[client sendCmd:@"xy 1 230 230"] hasPrefix:@"xy status=ok display=7"]
                     && [[client sendCmd:@"give 1"] hasPrefix:@"give controller=agent"]
                     && [[client sendCmd:@"key 1 5"] hasPrefix:@"err denied:console-control"];
            NSString *w = [client sendCmd:@"windows"];
            BOOL ok = i0 && i1 && (int)i0.size.width == 640 && (int)i1.size.width == 640
                   && keys && [r containsString:@"display=48"] && [w containsString:@"screen=0"];
            [client stop];
            if (!ok) { fprintf(stderr, "smoke FAIL: %s\n%s\n", r.UTF8String, w.UTF8String); return 2; }
            printf("MACOS-WINDOW SMOKE OK: screen0=640x400 screen1=640x400 agent_set=48\n");
            return 0;
        }
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        __attribute__((objc_precise_lifetime)) AppDelegate *del = [[AppDelegate alloc] init];
        del.client = client;
        app.delegate = del;
        [app run];
    }
    return 0;
}
#endif

// Thin isolated macOS AppKit adapter for rboxb-desktop (Step 4).
// Keeps ALL pure Blood binaries 100% libSystem-only with zero AppKit/UI deps.
// Spawns `olo-screen --repl` as a child pipe and displays:
//   Left  (640x400): Screen 0 (Human Console) — click DeskCalc or type keys live
//   Right (640x400): Screen 1 (Agent Screen)  — watch agent actions side-by-side
//
// Build: clang -O2 -fobjc-arc -framework AppKit platform/macos_win.m -o platform/rbd-macos-window
// Run:   ./platform/rbd-macos-window [path/to/olo-screen] [--smoke]

#include <errno.h>
#include <fcntl.h>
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
    return 0;
}
#else
#import <AppKit/AppKit.h>

@interface RbdClient : NSObject
@property (assign) FILE *toChild;
@property (assign) FILE *fromChild;
@property (assign) pid_t pid;
- (BOOL)startWithBinary:(NSString *)binPath;
- (NSString *)sendCmd:(NSString *)cmd;
- (NSImage *)lookScreen:(int)screenId;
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
    self.toChild = fdopen(inPipe[1], "w");
    self.fromChild = fdopen(outPipe[0], "r");
    if (self.toChild && self.fromChild) return YES;
    if (self.toChild) fclose(self.toChild); else close(inPipe[1]);
    if (self.fromChild) fclose(self.fromChild); else close(outPipe[0]);
    self.toChild = NULL;
    self.fromChild = NULL;
    [self stop];
    return NO;
}

- (NSString *)sendCmd:(NSString *)cmd {
    if (!self.toChild || !self.fromChild) return @"";
    fprintf(self.toChild, "%s\n", cmd.UTF8String);
    fflush(self.toChild);
    NSMutableString *out = [NSMutableString string];
    char line[4096];
    while (fgets(line, sizeof(line), self.fromChild)) {
        if (strcmp(line, "END\n") == 0 || strcmp(line, "bye\n") == 0) break;
        [out appendString:[NSString stringWithUTF8String:line]];
    }
    return out;
}

- (NSImage *)lookScreen:(int)screenId {
    if (!self.toChild || !self.fromChild) return nil;
    fprintf(self.toChild, "look %d\n", screenId);
    fflush(self.toChild);
    char hdr[128];
    if (!fgets(hdr, sizeof(hdr), self.fromChild)) return nil;
    unsigned long n = 0;
    if (sscanf(hdr, "PNG %lu", &n) != 1 || n == 0 || n > 16 * 1024 * 1024) return nil;
    void *buf = malloc(n);
    if (!buf) return nil;
    size_t got = fread(buf, 1, n, self.fromChild);
    if (got != n) { free(buf); return nil; }
    NSData *data = [NSData dataWithBytesNoCopy:buf length:n freeWhenDone:YES];
    return [[NSImage alloc] initWithData:data];
}

- (void)stop {
    if (self.toChild) {
        fprintf(self.toChild, "quit\n");
        fflush(self.toChild);
        fclose(self.toChild);
        self.toChild = NULL;
    }
    if (self.fromChild) {
        fclose(self.fromChild);
        self.fromChild = NULL;
    }
    if (self.pid > 0) {
        int st = 0;
        while (waitpid(self.pid, &st, 0) < 0 && errno == EINTR) {}
        self.pid = 0;
    }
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

@interface AppDelegate : NSObject <NSApplicationDelegate>
@property (strong) NSWindow *win;
@property (strong) RbdClient *client;
@property (strong) ScreenView *view0;
@property (strong) ScreenView *view1;
@property (strong) NSTextField *status;
@end

@implementation AppDelegate
- (void)refreshBoth {
    self.view0.img = [self.client lookScreen:0];
    self.view1.img = [self.client lookScreen:1];
    [self.view0 setNeedsDisplay:YES];
    [self.view1 setNeedsDisplay:YES];
    NSString *w = [[self.client sendCmd:@"windows"] stringByReplacingOccurrencesOfString:@"\n" withString:@"  |  "];
    self.status.stringValue = w;
}

- (void)runAgentDemo:(id)sender {
    [self.client sendCmd:@"set 1 C7+5="];
    [self refreshBoth];
}

- (void)takeControl:(id)sender {
    [self.client sendCmd:@"take 1"];
    [self refreshBoth];
}

- (void)giveAgent:(id)sender {
    [self.client sendCmd:@"give 1"];
    [self refreshBoth];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note {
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
    self.view0.onClick = ^(int x, int y) {
        [weakSelf.client sendCmd:[NSString stringWithFormat:@"xy %d %d", x, y]];
        [weakSelf refreshBoth];
    };
    self.view1 = [[ScreenView alloc] initWithFrame:NSMakeRect(652, 34, 640, 400)];
    self.view1.screenId = 1;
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
        NSString *ch = ev.characters;
        if (ch.length == 1) {
            unichar c = [ch characterAtIndex:0];
            if (c == '\r' || c == '\n') c = '=';
            if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '*' || c == '/' || c == '=' || c == 'c' || c == 'C') {
                [weakSelf.client sendCmd:[NSString stringWithFormat:@"click 0 %c", (char)c]];
                [weakSelf refreshBoth];
                return nil;
            }
        }
        return ev;
    }];

    [self refreshBoth];
    [self.win makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (void)applicationWillTerminate:(NSNotification *)note {
    [self.client stop];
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
            NSImage *i0 = [client lookScreen:0];
            NSImage *i1 = [client lookScreen:1];
            NSString *r = [client sendCmd:@"set 1 8*6="];
            NSString *w = [client sendCmd:@"windows"];
            BOOL ok = i0 && i1 && (int)i0.size.width == 640 && (int)i1.size.width == 640
                   && [r containsString:@"display=48"] && [w containsString:@"screen=0"];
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

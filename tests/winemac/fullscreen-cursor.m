/* Run with run-fullscreen-cursor.sh. Use Wine's server policy, win32u dispatch,
 * AppKit controller and confinement handler, without taking focus or moving the mouse. */
#import <Cocoa/Cocoa.h>
#import "cocoa_cursorclipping.h"
#include <assert.h>
#include "flags.inc"

static BOOL retina_on, use_confinement_cursor_clipping = YES, cursor_clipping_locks_windows = YES;
static CGRect cgrect_mac_from_win(CGRect r)
{
    if (!retina_on) return r;
    return CGRectMake(r.origin.x / 2, r.origin.y / 2, r.size.width / 2, r.size.height / 2);
}
static int macdrv_finewine_display_top_inset(unsigned display) { return display == 1 ? 33 : 0; }

static NSArray *screens;
@interface FakeScreen : NSObject
@property NSRect frame;
@property (retain) NSDictionary *deviceDescription;
@end
@implementation FakeScreen
+ (NSArray*)screens { return screens; }
@end
#define NSScreen FakeScreen

@interface WineWindow : NSObject
@property NSInteger windowNumber;
@property (retain) FakeScreen *screen;
@property BOOL finewineIsFullScreenOnDisplay, finewineDrawsWithGPU, finewineInFullScreenTransition;
@property BOOL isVisible, isMiniaturized, isOnActiveSpace;
@property (nonatomic) NSRect frame, mouseConfinementRect;
@property CGFloat titleHeight;
@property int writes;
@end
@implementation WineWindow
- (NSRect)contentRectForFrameRect:(NSRect)frame { frame.size.height -= self.titleHeight; return frame; }
- (NSRect)convertRectFromScreen:(NSRect)r { return NSOffsetRect(r, -self.frame.origin.x, -self.frame.origin.y); }
- (void)setMouseConfinementRect:(NSRect)rect { self.writes++; _mouseConfinementRect = rect; }
@end
#define NSWindow WineWindow
@interface FakeApp : NSObject
@property (retain) WineWindow *keyWindow;
@property (retain) NSArray *windows;
@property BOOL isActive;
@end
@implementation FakeApp
- (WineWindow*)windowWithWindowNumber:(NSInteger)n
{
    for (WineWindow *w in self.windows) if (w.windowNumber == n) return w;
    return nil;
}
@end
static FakeApp *app;
#undef NSApp
#define NSApp app
@interface Mouse : NSObject @end
@implementation Mouse
+ (NSPoint)mouseLocation { return NSMakePoint(300, 300); }
@end
#define NSEvent Mouse

/* Simulate the server transport, not the decision to save, replace or restore a clip. */
typedef CGRect RECT;
typedef void *HWND;
typedef unsigned int UINT;
static CGRect desktop, request;
static BOOL process_wine_clipcursor(HWND, UINT, BOOL);
struct set_cursor_request { UINT flags; NSInteger handle; RECT clip; };
struct thread_input {
    struct desktop *desktop;
    struct active_window { NSInteger active; } *shared;
    NSInteger suspended_clip_window;
    RECT suspended_clip;
};
static struct desktop {
    struct thread_input *foreground_input;
    int foreground_pid;
    UINT clip_flags;
    struct shared_desktop { struct { RECT clip; } cursor; } *shared;
} server;
static struct thread_input game, sender;
static struct { struct process { int id; } *process; } thread, *current = &thread;
static void set_clip_rectangle(struct desktop *d, const RECT *r, UINT flags, BOOL reset)
{
    d->clip_flags = flags;
    d->shared->cursor.clip = request = r ? *r : desktop;
    assert(process_wine_clipcursor(NULL, flags, reset));
}
#include "server.inc"
#define SERVER_START_REQ(name) do { struct set_cursor_request msg = {0}, *req = &msg;
#define SERVER_END_REQ } while (0)
#define wine_server_call(req) update_cursor_clip(&sender, req)
#define wine_server_user_handle(hwnd) (hwnd)
#define macdrv_get_window_hwnd(w) ((w).windowNumber)

static int warps, geometryUpdates;
@interface WineApplicationController : NSObject {
@public
    CGRect wineCursorClip;
    NSInteger wineCursorWindow, suspendedCursorWindow;
    BOOL clientWantsCursorHidden, forceNextMouseMoveAbsolute, cursorGuard;
    NSTimeInterval lastSetCursorPositionTime;
    id<WineClipCursorHandler> clipCursorHandler;
}
@property (readonly) BOOL clippingCursor, cursorClipLocksWindows;
+ (instancetype)sharedController;
- (void)flipRect:(NSRect*)rect;
@end
static WineApplicationController *controller;
#include "handler.inc"

/* The event tap isn't installed by the native-only guard. */
#define WineEventTapClipCursorHandler NSClassFromString(@"WineEventTapClipCursorHandler")
@implementation WineApplicationController
+ (instancetype)sharedController { return controller; }
- (void)flipRect:(NSRect*)rect { rect->origin.y = 949 - NSMaxY(*rect); }
- (NSPoint)flippedMouseLocation:(NSPoint)pt { return NSMakePoint(pt.x, 949 - pt.y); }
- (void)setCursorPosition:(CGPoint)pos { warps++; }
- (void)updateWindowsForCursorClipping { geometryUpdates++; }
- (void)endMouseLook:(BOOL)warp { assert(0 && "native confinement must not detach the mouse"); }
#include "mac.inc"
@end

static BOOL grab_pointer = YES;
static int clipping_cursor;
static struct user_thread_info { int clipping_reset; BOOL clipping_cursor; } fake_thread;
#define get_user_thread_info() (&fake_thread)
#define get_virtual_screen_rect(dpi, type) desktop
#define get_clip_cursor(rect, dpi, type) (*(rect) = request)
#define EqualRect(a,b) CGRectEqualToRect(*(a), *(b))
#define intersect_rect(dst,a,b) ((void)0)
#define TRACE(...) ((void)0)
#define NtGetTickCount() 1
#define InterlockedIncrement(i) (++*(i))
#define InterlockedDecrement(i) (--*(i))
#define clip_fullscreen_window(hwnd, reset) NO
static BOOL driver_clip(const RECT *r, BOOL reset)
{
    return [controller finewineUpdateCursorClip:reset || !r ? &CGRectInfinite : r];
}
static struct { BOOL (*pClipCursor)(const RECT*, BOOL); } driver = {driver_clip}, *user_driver = &driver;
#include "win.inc"

static void send_clip(UINT flags, CGRect r)
{
    struct set_cursor_request req = {.flags = flags, .clip = r};
    update_cursor_clip(&game, &req);
}
static void unlock(void) { send_clip(SET_CURSOR_NOCLIP, CGRectZero); }
static void check_rect(WineWindow *w, NSRect expected)
{
    assert(NSEqualRects(w.mouseConfinementRect, expected));
    assert(controller.clippingCursor == !NSIsEmptyRect(expected));
}
static void leave_game(WineWindow *key)
{
    app.isActive = NO;
    [controller finewineUpdateCursorClip:&CGRectInfinite];
    suspend_cursor_clip(&server);
    check_rect(key, NSZeroRect);
    assert(!clipping_cursor && CGRectEqualToRect(request, desktop));
    app.isActive = YES;
}

int main(void)
{
    @autoreleasepool {
        FakeScreen *primary = [FakeScreen new], *other = [FakeScreen new];
        primary.frame = NSMakeRect(0, 0, 1512, 982);
        primary.deviceDescription = @{@"NSScreenNumber": @1};
        other.frame = NSMakeRect(-1920, -131, 1920, 1080);
        other.deviceDescription = @{@"NSScreenNumber": @2};
        screens = @[primary];
        WineWindow *key = [WineWindow new], *panel = [WineWindow new];
        key.windowNumber = 17;
        key.finewineDrawsWithGPU = key.finewineIsFullScreenOnDisplay = YES;
        key.screen = primary;
        key.frame = NSMakeRect(0, 0, 1512, 949);
        panel.windowNumber = 23;
        panel.frame = NSMakeRect(0, 917, 1512, 32);
        panel.screen = primary;
        key.isVisible = key.isOnActiveSpace = panel.isVisible = panel.isOnActiveSpace = YES;
        app = [FakeApp new];
        app.isActive = YES;
        app.windows = @[panel, key];
        app.keyWindow = key;
        controller = [WineApplicationController new];
        controller->wineCursorClip = CGRectInfinite;
        struct active_window active = {key.windowNumber};
        struct shared_desktop shared = {0};
        struct process process = {43};
        thread.process = &process;
        server.foreground_pid = process.id;
        server.foreground_input = &game;
        server.shared = &shared;
        game.shared = &active;
        game.desktop = sender.desktop = &server;
        retina_on = YES;
        desktop = CGRectMake(0, 0, 3024, 1898);
        NSRect inner = NSMakeRect(2, 2, 1508, 945);
        send_clip(SET_CURSOR_CLIP | SET_CURSOR_FSCLIP, desktop);
        [controller finewineCursorClick:key];
        check_rect(key, NSZeroRect);
        controller->clientWantsCursorHidden = YES;
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, inner);
        assert(!controller.cursorClipLocksWindows && !warps && !geometryUpdates);
        controller->clientWantsCursorHidden = NO;
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, NSZeroRect);
        send_clip(SET_CURSOR_CLIP, desktop);
        check_rect(key, inner);
        int writes = key.writes;
        send_clip(SET_CURSOR_CLIP, desktop);
        [controller finewineCursorClick:key];
        assert(key.writes == writes && !warps);
        key.mouseConfinementRect = NSZeroRect;
        [controller finewineCursorClick:key];
        check_rect(key, inner);
        leave_game(key);
        send_clip(SET_CURSOR_CLIP | SET_CURSOR_FSCLIP, desktop);
        [controller finewineCursorClick:key];
        check_rect(key, inner);
        assert(server.clip_flags == SET_CURSOR_CLIP && !panel.writes);
        unlock();
        [controller finewineCursorClick:key];
        check_rect(key, NSZeroRect);

        CGRect tight = CGRectMake(1511, 948, 2, 2);
        send_clip(SET_CURSOR_CLIP, tight);
        NSRect local = NSMakeRect(755.5, 474, 1, 1);
        check_rect(key, local);
        assert(controller.cursorClipLocksWindows && warps == 1);
        controller->clientWantsCursorHidden = YES;
        [controller finewineUpdateCursorClip:NULL];
        key.mouseConfinementRect = NSZeroRect;
        [controller finewineCursorClick:key];
        check_rect(key, local);
        assert(warps == 1 && !panel.writes);
        send_clip(SET_CURSOR_CLIP | SET_CURSOR_FSCLIP, desktop);
        assert(CGRectEqualToRect(request, tight));
        controller->clientWantsCursorHidden = NO;
        leave_game(key);
        app.keyWindow = panel;
        [controller finewineCursorClick:panel];
        check_rect(panel, NSZeroRect);
        app.keyWindow = key;
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, NSZeroRect);
        [controller finewineCursorClick:key];
        check_rect(key, local);
        assert(CGRectEqualToRect(request, tight));
        leave_game(key);
        unlock(); /* release from the game while no native clip is installed */
        [controller finewineCursorClick:key];
        check_rect(key, NSZeroRect);
        send_clip(SET_CURSOR_CLIP, tight);
        leave_game(key);
        CGRect pixel = CGRectMake(1511, 949, 1, 1);
        send_clip(SET_CURSOR_CLIP, pixel);
        [controller finewineCursorClick:key];
        check_rect(key, NSMakeRect(755.5, 474, 0.5, 0.5));
        CGPoint point = CGPointMake(-50, 1000);
        [controller->clipCursorHandler clipCursorLocation:&point];
        assert(CGPointEqualToPoint(point, CGPointMake(755.5, 474.5)));
        leave_game(key);
        server.foreground_pid++;
        [controller finewineCursorClick:key];
        check_rect(key, NSZeroRect);
        server.foreground_pid--;
        unlock();

        key.finewineIsFullScreenOnDisplay = NO;
        key.frame = NSMakeRect(100, 120, 800, 632);
        key.titleHeight = 32;
        controller->clientWantsCursorHidden = YES;
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, NSMakeRect(0, 0, 800, 600));
        assert(!controller.cursorClipLocksWindows);
        key.frame = NSMakeRect(200, 100, 640, 512);
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, NSMakeRect(0, 0, 640, 480));
        assert(CGRectEqualToRect(controller->clipCursorHandler.cursorClipRect, CGRectMake(200, 369, 640, 480)));
        key.finewineInFullScreenTransition = YES;
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, NSZeroRect);
        key.finewineInFullScreenTransition = NO;
        key.isMiniaturized = YES;
        [controller finewineCursorClick:key];
        check_rect(key, NSZeroRect);
        key.isMiniaturized = NO;
        key.finewineDrawsWithGPU = NO;
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, NSZeroRect);
        key.finewineDrawsWithGPU = YES;
        [controller finewineCursorClick:key];
        check_rect(key, NSMakeRect(0, 0, 640, 480));
        controller->clientWantsCursorHidden = NO;
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, NSZeroRect);
        app.keyWindow = nil; /* request before AppKit finishes activating */
        send_clip(SET_CURSOR_CLIP, CGRectMake(300, 600, 400, 400));
        check_rect(key, NSZeroRect);
        app.keyWindow = key;
        [controller finewineCursorClick:key];
        check_rect(key, NSMakeRect(0, 349, 150, 131));
        key.frame = NSMakeRect(210, 100, 640, 512);
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, NSMakeRect(0, 349, 140, 131));
        unlock();
        [controller finewineCursorClick:key];
        check_rect(key, NSZeroRect);

        screens = @[primary, other];
        key.screen = other;
        key.titleHeight = 0;
        key.frame = other.frame;
        key.finewineIsFullScreenOnDisplay = YES;
        retina_on = NO;
        desktop = CGRectMake(-1920, 0, 3432, 1080);
        send_clip(SET_CURSOR_CLIP, CGRectMake(-1920, 0, 1920, 1080));
        check_rect(key, NSMakeRect(2, 2, 1916, 1076));
        assert(CGRectEqualToRect(controller->clipCursorHandler.cursorClipRect, CGRectMake(-1918, 2, 1916, 1076)));
        app.keyWindow = nil;
        [controller finewineUpdateCursorClip:NULL];
        check_rect(key, NSZeroRect);
        app.keyWindow = key;
        [controller finewineCursorClick:key];
        check_rect(key, NSMakeRect(2, 2, 1916, 1076));
        unlock();
        check_rect(key, NSZeroRect);
        puts("Windowed and full-screen cursor, focus, click recovery and release checks passed");
    }
    return 0;
}

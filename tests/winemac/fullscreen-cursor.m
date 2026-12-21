/* Run with run-fullscreen-cursor.sh. Exercise the actual win32u and winemac policy
 * with synthetic screen geometry, key windows and a clipper that records its calls. */
#import <Cocoa/Cocoa.h>
#include <assert.h>
#include "flags.inc"

static BOOL retina, use_confinement_cursor_clipping = YES, cursor_clipping_locks_windows = YES;
static CGRect cgrect_mac_from_win(CGRect r)
{
    if (!retina) return r;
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
@property BOOL finewineIsFullScreenOnDisplay, finewineDrawsWithGPU;
@end
@implementation WineWindow @end
@interface FakeApp : NSObject
@property (retain) id keyWindow;
@property BOOL isActive;
@end
@implementation FakeApp @end
static FakeApp *app;
#undef NSApp
#define NSApp app

static int guards, ordinary;
@interface WineConfinementClipCursorHandler : NSObject
@property BOOL clippingCursor;
@property CGRect cursorClipRect;
@property NSInteger owner;
@end
@implementation WineConfinementClipCursorHandler
+ (BOOL)isAvailable { return YES; }
- (BOOL)startClippingCursor:(CGRect)rect inWindow:(WineWindow*)key
{
    guards++;
    self.owner = key.windowNumber;
    self.cursorClipRect = rect;
    self.clippingCursor = YES;
    return YES;
}
- (BOOL)stopClippingCursor { self.owner = 0; self.clippingCursor = NO; return YES; }
@end

@interface Controller : NSObject {
@public
    CGRect wineCursorClip;
    NSInteger cursorGuardWindow;
    BOOL clientWantsCursorHidden, forceNextMouseMoveAbsolute;
    WineConfinementClipCursorHandler *clipCursorHandler;
}
@property (readonly) BOOL clippingCursor;
@end
@implementation Controller
- (void)flipRect:(NSRect*)rect { rect->origin.y = 949 - NSMaxY(*rect); }
- (BOOL)startClippingCursor:(CGRect)rect
{
    ordinary++;
    clipCursorHandler.clippingCursor = YES;
    clipCursorHandler.cursorClipRect = rect;
    return YES;
}
- (BOOL)stopClippingCursor { return [clipCursorHandler stopClippingCursor]; }
#include "mac.inc"
@end

/* Only exercise dispatch to the driver. The server's rectangle is already in raw pixels. */
typedef CGRect RECT;
typedef void *HWND;
static Controller *controller;
static CGRect desktop, request;
static BOOL grab_pointer = YES;
static int clipping_cursor;
typedef unsigned int UINT;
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

int main(void)
{
    @autoreleasepool {
        FakeScreen *primary = [FakeScreen new], *other = [FakeScreen new];
        primary.frame = NSMakeRect(0, 0, 1512, 982);
        primary.deviceDescription = @{@"NSScreenNumber": @1};
        other.frame = NSMakeRect(-1920, -131, 1920, 1080);
        other.deviceDescription = @{@"NSScreenNumber": @2};
        screens = @[primary];
        WineWindow *key = [WineWindow new];
        key.windowNumber = 17;
        key.finewineDrawsWithGPU = key.finewineIsFullScreenOnDisplay = YES;
        key.screen = primary;
        app = [FakeApp new];
        app.isActive = YES;
        app.keyWindow = key;
        controller = [Controller new];
        controller->clipCursorHandler = [WineConfinementClipCursorHandler new];
        WineConfinementClipCursorHandler *handler = controller->clipCursorHandler;
        retina = YES;
        desktop = request = CGRectMake(0, 0, 3024, 1898);
        assert(process_wine_clipcursor(NULL, SET_CURSOR_CLIP | SET_CURSOR_FSCLIP, NO));
        assert(!handler.clippingCursor); /* 0153: a visible free cursor */
        controller->clientWantsCursorHidden = YES;
        assert([controller finewineUpdateCursorClip:NULL]);
        assert(handler.owner == 17 && guards == 1 && ordinary == 0);
        assert(CGRectEqualToRect(handler.cursorClipRect, CGRectMake(2, 2, 1508, 945)));
        assert(!controller.cursorClipLocksWindows);
        controller->clientWantsCursorHidden = NO;
        assert([controller finewineUpdateCursorClip:NULL] && !handler.clippingCursor);
        assert(process_wine_clipcursor(NULL, SET_CURSOR_CLIP, NO));
        assert(handler.owner == 17 && guards == 2); /* same desktop rectangle, explicit */
        assert(process_wine_clipcursor(NULL, SET_CURSOR_CLIP, NO) && guards == 2);
        assert(process_wine_clipcursor(NULL, SET_CURSOR_NOCLIP, NO) && !handler.clippingCursor);
        request = CGRectMake(1511, 948, 2, 2);
        assert(process_wine_clipcursor(NULL, SET_CURSOR_CLIP, NO));
        controller->clientWantsCursorHidden = YES;
        assert([controller finewineUpdateCursorClip:NULL] && ordinary == 1 && guards == 2);
        assert(CGRectEqualToRect(handler.cursorClipRect, cgrect_mac_from_win(request)));
        assert(controller.cursorClipLocksWindows);
        app.isActive = NO;
        assert(process_wine_clipcursor(NULL, SET_CURSOR_NOCLIP, YES) && !handler.clippingCursor);
        assert(!clipping_cursor);
        app.isActive = YES;
        key.finewineDrawsWithGPU = NO;
        assert([controller finewineUpdateCursorClip:NULL] && !handler.clippingCursor);
        key.finewineDrawsWithGPU = YES;
        key.finewineIsFullScreenOnDisplay = NO;
        assert([controller finewineUpdateCursorClip:NULL] && !handler.clippingCursor);
        key.finewineIsFullScreenOnDisplay = YES;
        screens = @[primary, other];
        key.screen = other;
        retina = NO;
        desktop = CGRectMake(-1920, 0, 3432, 1080);
        assert([controller finewineUpdateCursorClip:NULL] && handler.owner == 17);
        assert(CGRectEqualToRect(handler.cursorClipRect, CGRectMake(-1918, 2, 1916, 1076)));
        key.windowNumber = 23;
        assert([controller finewineUpdateCursorClip:NULL] && handler.owner == 23);
        app.keyWindow = nil;
        assert([controller finewineUpdateCursorClip:NULL] && !handler.clippingCursor);
        app.keyWindow = key;
        controller->clientWantsCursorHidden = NO;
        request = CGRectMake(-1920, 0, 1920, 1080);
        assert(process_wine_clipcursor(NULL, SET_CURSOR_CLIP, NO) && handler.owner == 23);
        key.finewineIsFullScreenOnDisplay = NO;
        assert([controller finewineUpdateCursorClip:NULL] && !handler.clippingCursor && ordinary == 1);
        puts("Full-screen cursor checks passed");
    }
    return 0;
}

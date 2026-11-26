// Simulator display + input: a 360x360 AppKit window with a circular mask.
// Mouse maps to touch (click = tap, drag = swipe, hold ~1s = long press).
#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>

#include <functional>
#include <string>
#include <vector>

#include <lvgl.h>

#include "app/app.h"
#include "platform/desktop/desktop_platform.h"
#include "platform/desktop/sim_window.h"
#include "ui/ui.h"
#include "version.h"

extern "C" uint32_t lv_tick_src_ms(void) { return uint32_t(desktop::monoSeconds() * 1000.0); }

namespace {

constexpr int kW = 360, kH = 360;
uint32_t gFrame[kW * kH];
lv_color_t gDrawBuf[kW * 60];
lv_disp_draw_buf_t gDrawBufDesc;
lv_disp_drv_t gDispDrv;
bool gDirty = true;

struct Pointer {
  bool pressed = false;
  int x = 0, y = 0;
} gPointer;

// --shots DIR: scripted tour that saves a PNG of every screen, then quits.
struct Shot {
  double delay;  // seconds to wait before this step
  std::string name;  // non-empty: save DIR/name.png before running the action
  std::function<void()> action;
};
std::string gShotsDir;
std::vector<Shot> gShots;
size_t gShotIdx = 0;
double gShotAt = 0;

app::App* gApp = nullptr;
ui::Ui* gUi = nullptr;
desktop::SimWifi* gWifi = nullptr;
desktop::SimSystem* gSystem = nullptr;

void flushCb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  for (int y = a->y1; y <= a->y2; y++) {
    for (int x = a->x1; x <= a->x2; x++) gFrame[y * kW + x] = px->full | 0xFF000000u, px++;
  }
  gDirty = true;
  lv_disp_flush_ready(drv);
}

void savePng(const std::string& path) {
  CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
  CGContextRef ctx = CGBitmapContextCreate(nullptr, kW, kH, 8, kW * 4, cs,
                                           kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaPremultipliedFirst);
  CGDataProviderRef dp = CGDataProviderCreateWithData(nullptr, gFrame, sizeof gFrame, nullptr);
  CGImageRef img = CGImageCreate(kW, kH, 8, 32, kW * 4, cs,
                                 kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaNoneSkipFirst, dp,
                                 nullptr, false, kCGRenderingIntentDefault);
  CGContextSetRGBFillColor(ctx, 0.11, 0.11, 0.12, 1);
  CGContextFillRect(ctx, CGRectMake(0, 0, kW, kH));
  CGContextAddEllipseInRect(ctx, CGRectMake(0, 0, kW, kH));
  CGContextClip(ctx);
  CGContextDrawImage(ctx, CGRectMake(0, 0, kW, kH), img);
  CGImageRef out = CGBitmapContextCreateImage(ctx);
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, (const UInt8*)path.c_str(), CFIndex(path.size()), false);
  CGImageDestinationRef dst = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, nullptr);
  if (dst) {
    CGImageDestinationAddImage(dst, out, nullptr);
    CGImageDestinationFinalize(dst);
    CFRelease(dst);
  } else {
    fprintf(stderr, "[shots] cannot write %s\n", path.c_str());
  }
  CFRelease(url);
  CGImageRelease(out);
  CGImageRelease(img);
  CGDataProviderRelease(dp);
  CGContextRelease(ctx);
  CGColorSpaceRelease(cs);
}

void buildShotTour() {
  app::App* a = gApp;
  auto tap = [a] { a->onGesture(app::Gesture::Tap); };
  gShots.push_back({4.0, "", [] {}});  // let feeds load
  // Drive the real pointer path (mouse -> LVGL indev -> gesture recognizer) first.
  auto press = [](int x, int y) { return [x, y] { gPointer = {true, x, y}; }; };
  auto release = [] { gPointer.pressed = false; };
  gShots.push_back({0.1, "ptr0_start", press(180, 200)});       // tap: press...
  gShots.push_back({0.12, "", release});                          // ...release
  gShots.push_back({0.6, "ptr1_after_tap", press(270, 200)});   // swipe left
  gShots.push_back({0.05, "", press(230, 202)});
  gShots.push_back({0.05, "", press(170, 204)});
  gShots.push_back({0.05, "", press(110, 206)});
  gShots.push_back({0.05, "", release});
  gShots.push_back({0.7, "ptr2_after_swipe_left", press(90, 200)});  // swipe right
  gShots.push_back({0.05, "", press(150, 200)});
  gShots.push_back({0.05, "", press(230, 200)});
  gShots.push_back({0.05, "", release});
  gShots.push_back({0.7, "ptr3_after_swipe_right", press(180, 180)});  // long press
  gShots.push_back({1.3, "ptr4_long_press_held", release});
  gShots.push_back({0.4, "ptr5_menu", press(180, 290)});        // tap "Close"
  gShots.push_back({0.1, "", release});
  gShots.push_back({0.5, "ptr6_after_close", [] {}});
  app::Settings s = a->settings();
  // Subway: each favorite in its own view (tap = next favorite).
  gShots.push_back({0.3, "", [a] {
                      while (a->currentFavorite() != 0) a->onGesture(app::Gesture::Tap);
                    }});
  for (size_t f = 0; f < s.favorites.size(); f++) {
    std::string name = "fav" + std::to_string(f + 1) + "_" + app::viewId(app::initialView(s.favorites[f]));
    gShots.push_back({0.7, name, tap});
  }
  // Weather: current, hourly, 3-day (tap cycles).
  gShots.push_back({0.4, "", [a] { a->onGesture(app::Gesture::SwipeLeft); }});
  gShots.push_back({1.5, "weather1_current", tap});
  gShots.push_back({0.6, "weather2_hourly", tap});
  gShots.push_back({0.6, "weather3_daily", tap});
  // Flighty: no calendar yet, then the (mock) calendar, then tap through flights.
  gShots.push_back({0.4, "", [a] { a->onGesture(app::Gesture::SwipeLeft); }});
  gShots.push_back({0.7, "flighty_no_calendar", [a] {
                      app::Settings st = a->settings();
                      st.flighty.calendarUrl = "https://mock.test/flighty.ics";
                      std::string err;
                      a->applySettings(st, err);
                    }});
  gShots.push_back({2.5, "", [] {}});
  for (int i = 1; i <= 5; i++) gShots.push_back({0.6, "flight" + std::to_string(i), tap});
  gShots.push_back({0.4, "", [a] { a->onGesture(app::Gesture::SwipeRight); }});
  gShots.push_back({0.4, "", [a] { a->onGesture(app::Gesture::SwipeRight); }});
  gShots.push_back({0.8, "", [a] { a->openMenu(); }});
  gShots.push_back({0.5, "menu", [a] { a->startPhoneSession(); }});
  gShots.push_back({0.5, "phone_settings", [a] { a->endPhoneSession(); }});
  gShots.push_back({0.5, "", [] { gWifi->toggleOutage(); }});
  gShots.push_back({0.8, "wifi_outage", [] { gWifi->toggleOutage(); }});
  gShots.push_back({0.5, "", [a] { a->changeWifi("NETGEAR42", "wrongpass"); }});
  gShots.push_back({0.4, "wifi_connecting", [] {}});
  gShots.push_back({2.6, "wifi_failed", [] {}});
  gShots.push_back({0.3, "", [] { [NSApp terminate:nil]; }});
}

void stepShots(double now) {
  if (gShotsDir.empty() || gShotIdx >= gShots.size()) return;
  if (gShotAt == 0) gShotAt = now;
  Shot& s = gShots[gShotIdx];
  if (now - gShotAt < s.delay) return;
  if (!s.name.empty()) {
    savePng(gShotsDir + "/" + s.name + ".png");
    printf("[shots] %s\n", s.name.c_str());
  }
  gShotIdx++;
  gShotAt = now;
  s.action();
}

}  // namespace

@interface SimView : NSView
@end

@implementation SimView
- (BOOL)isFlipped {
  return YES;
}
- (BOOL)acceptsFirstResponder {
  return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent*)e {
  return YES;
}

- (void)drawRect:(NSRect)dirty {
  CGContextRef ctx = [[NSGraphicsContext currentContext] CGContext];
  CGContextSetRGBFillColor(ctx, 0.11, 0.11, 0.12, 1);
  CGContextFillRect(ctx, CGRectMake(0, 0, kW, kH));

  CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
  CGDataProviderRef dp = CGDataProviderCreateWithData(nullptr, gFrame, sizeof gFrame, nullptr);
  CGImageRef img = CGImageCreate(kW, kH, 8, 32, kW * 4, cs,
                                 kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaNoneSkipFirst, dp,
                                 nullptr, false, kCGRenderingIntentDefault);
  CGContextSaveGState(ctx);
  CGContextAddEllipseInRect(ctx, CGRectMake(0, 0, kW, kH));
  CGContextClip(ctx);
  // Flipped view: draw the image upside down so row 0 is at the top.
  CGContextTranslateCTM(ctx, 0, kH);
  CGContextScaleCTM(ctx, 1, -1);
  CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);
  CGContextDrawImage(ctx, CGRectMake(0, 0, kW, kH), img);
  // Backlight: darken the panel for brightness < 100 (0 = off).
  int b = gSystem ? gSystem->brightness() : 100;
  double alpha = b <= 0 ? 1.0 : (100 - b) / 100.0 * 0.8;
  if (alpha > 0) {
    CGContextSetRGBFillColor(ctx, 0, 0, 0, alpha);
    CGContextFillRect(ctx, CGRectMake(0, 0, kW, kH));
  }
  CGContextRestoreGState(ctx);
  // Bezel ring.
  CGContextSetRGBStrokeColor(ctx, 0.25, 0.25, 0.27, 1);
  CGContextSetLineWidth(ctx, 1.5);
  CGContextStrokeEllipseInRect(ctx, CGRectMake(0.75, 0.75, kW - 1.5, kH - 1.5));
  CGImageRelease(img);
  CGDataProviderRelease(dp);
  CGColorSpaceRelease(cs);
}

- (void)updatePointer:(NSEvent*)e pressed:(BOOL)pressed {
  NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
  gPointer.x = std::max(0, std::min(kW - 1, int(p.x)));
  gPointer.y = std::max(0, std::min(kH - 1, int(p.y)));
  gPointer.pressed = pressed;
}
- (void)mouseDown:(NSEvent*)e {
  [self updatePointer:e pressed:YES];
}
- (void)mouseDragged:(NSEvent*)e {
  [self updatePointer:e pressed:YES];
}
- (void)mouseUp:(NSEvent*)e {
  [self updatePointer:e pressed:NO];
}

- (void)keyDown:(NSEvent*)e {
  NSString* k = [[e charactersIgnoringModifiers] lowercaseString];
  if ([k isEqualToString:@"w"] && gWifi) {
    gWifi->toggleOutage();
    printf("[sim] Wi-Fi %s\n", gWifi->outage() ? "outage (router off)" : "restored");
  } else if ([k isEqualToString:@"l"] && gApp) {
    gApp->openMenu();
  } else if ([k isEqualToString:@"p"] && gApp) {
    gApp->startPhoneSession();
  } else if ([k isEqualToString:@"r"] && gApp) {
    gApp->restart();
  } else if ([k isEqualToString:@"f"] && gApp) {
    gApp->resetWifi();
  } else if ([k isEqualToString:@"h"]) {
    desktop::printSimHelp();
  } else {
    [super keyDown:e];
  }
}
@end

@interface SimDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@property(strong) NSWindow* window;
@property(strong) SimView* view;
@end

@implementation SimDelegate
- (void)applicationDidFinishLaunching:(NSNotification*)n {
  NSRect frame = NSMakeRect(0, 0, kW, kH);
  self.window = [[NSWindow alloc] initWithContentRect:frame
                                            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                      NSWindowStyleMaskMiniaturizable
                                              backing:NSBackingStoreBuffered
                                                defer:NO];
  self.window.title = @DEVICE_NAME;
  self.window.backgroundColor = [NSColor colorWithCalibratedWhite:0.11 alpha:1];
  self.window.delegate = self;
  self.view = [[SimView alloc] initWithFrame:frame];
  self.window.contentView = self.view;
  [self.window center];
  [self.window makeKeyAndOrderFront:nil];
  [self.window makeFirstResponder:self.view];
  [NSApp activateIgnoringOtherApps:YES];

  NSTimer* t = [NSTimer timerWithTimeInterval:0.005 target:self selector:@selector(tick) userInfo:nil repeats:YES];
  [[NSRunLoop currentRunLoop] addTimer:t forMode:NSRunLoopCommonModes];
}

- (void)tick {
  {
    std::lock_guard<std::recursive_mutex> l(gApp->mutex());
    gApp->loop();
    gUi->update();
    lv_timer_handler();
    stepShots(desktop::monoSeconds());
  }
  if (gDirty) {
    gDirty = false;
    [self.view setNeedsDisplay:YES];
  }
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)app {
  return YES;
}
@end

namespace desktop {

void printSimHelp() {
  printf(
      "\nSimulator controls\n"
      "  click            tap (cycle views)\n"
      "  drag left/right  swipe between favorites\n"
      "  hold ~1 s        long press (on-device menu)\n"
      "  keys: W toggle Wi-Fi outage   L open menu   P customize\n"
      "        F forget Wi-Fi (first-boot setup)   R restart   H help   Cmd-Q quit\n\n");
}

int runWindow(app::App& app, ui::Ui& u, SimWifi& wifi, SimSystem& system, const std::string& shotsDir) {
  gShotsDir = shotsDir;
  gApp = &app;
  gUi = &u;
  gWifi = &wifi;
  gSystem = &system;
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

    NSMenu* bar = [NSMenu new];
    NSMenuItem* appItem = [NSMenuItem new];
    [bar addItem:appItem];
    NSMenu* appMenu = [NSMenu new];
    [appMenu addItemWithTitle:@"Quit " DEVICE_NAME action:@selector(terminate:) keyEquivalent:@"q"];
    [appItem setSubmenu:appMenu];
    [NSApp setMainMenu:bar];

    lv_init();
    lv_disp_draw_buf_init(&gDrawBufDesc, gDrawBuf, nullptr, kW * 60);
    lv_disp_drv_init(&gDispDrv);
    gDispDrv.hor_res = kW;
    gDispDrv.ver_res = kH;
    gDispDrv.flush_cb = flushCb;
    gDispDrv.draw_buf = &gDrawBufDesc;
    lv_disp_drv_register(&gDispDrv);

    {
      std::lock_guard<std::recursive_mutex> l(app.mutex());
      u.begin([](bool& pressed, int& x, int& y) {
        pressed = gPointer.pressed;
        x = gPointer.x;
        y = gPointer.y;
      });
    }

    if (!gShotsDir.empty()) {
      if (app.screen() == app::Screen::FirstBoot) gShots.push_back({1.5, "first_boot", [] { [NSApp terminate:nil]; }});
      else buildShotTour();
    }
    SimDelegate* d = [SimDelegate new];
    [NSApp setDelegate:d];
    [NSApp run];
  }
  return 0;
}

}  // namespace desktop

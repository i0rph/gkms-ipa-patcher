// Mac에서 iPhone·iPad 앱으로 실행할 때 창 방향을 게임에 맞추고 창 크기를 자유롭게 바꾸게 한다(window.h).
// iPad와 펼친 iPhone Duo에서는 화면을 꽉 채운다(fill.h). 프레임(framerate.h)과 게임 함수를 바꾸는 설정(tweaks.h)은 모든 기기에서 쓴다.
// 한글패치의 설정(translation.h)도 여기서 바꾸고, 켤 때는 한글패치가 준비될 때까지 게임을 기다리게 한다(startup.h). iPhone과 iPad에서는 볼륨 위·아래 버튼을 함께 누르면(volume.h) 게임 안에서 설정창(panel.h)이 열린다.
//
// 게임은 화면 방향을 바꾼 뒤 "세로면 높이 >= 너비"가 될 때까지 전체 화면을 검게 덮고 기다린다.
// Mac에서는 게임이 허용 방향을 바꿔도 창이 따라 돌지 않아 검은 화면에서 멈춘다.
// 그래서 창 방향이 게임이 허용한 방향과 다르면 직접 맞춘다. 비율이 고정된 창에는 회전을 요청한다.
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <objc/message.h>
#import <objc/runtime.h>

#define S(name) sel_registerName(#name)
#define SEND(type, ...) ((type (*)(id, SEL, ##__VA_ARGS__))objc_msgSend)
static const NSTimeInterval kInterval = 0.25;
static const int kRetryTicks = 4, kMaxTries = 20;
#include "log.h"
#include "translation.h"
#include "startup.h"
#include "window.h"
#include "fill.h"
#include "tweaks.h"
#include "framerate.h"
#include "panel.h"
#include "volume.h"

/// 세로·가로만 비교한다. 게임이 기다리는 것도 높이와 너비의 비교뿐이다.
static BOOL matches(UIInterfaceOrientationMask mask, UIInterfaceOrientation now) {
    return (mask & (UIInterfaceOrientationIsPortrait(now) ? UIInterfaceOrientationMaskPortrait | UIInterfaceOrientationMaskPortraitUpsideDown
                                                          : UIInterfaceOrientationMaskLandscape)) != 0;
}

static UIViewController *gameController(UIWindowScene *scene) {
    Class base = NSClassFromString(@"UnityViewControllerBase");
    for (UIWindow *window in scene.windows)
        if (base && [window.rootViewController isKindOfClass:base]) return window.rootViewController;
    return nil;
}

/// 회전하면서 창이 화면 밖으로 나갔으면 보이는 곳으로 옮긴다.
static void keepOnScreen(void) {
    id app = ((id (*)(id, SEL))objc_msgSend)(NSClassFromString(@"NSApplication"), @selector(sharedApplication));
    for (NSObject *window in [app valueForKey:@"windows"]) {
        if (![NSStringFromClass(window.class) hasPrefix:@"UINS"] || ![[window valueForKey:@"visible"] boolValue]) continue;
        if (isFullScreen(window) || [[window valueForKey:@"inLiveResize"] boolValue]) continue;
        NSObject *screen = [window valueForKey:@"screen"];
        if (!screen) continue;
        CGRect f = [[window valueForKey:@"frame"] CGRectValue], v = [[screen valueForKey:@"visibleFrame"] CGRectValue];
        CGPoint p = f.origin;
        p.x = MAX(CGRectGetMinX(v), MIN(p.x, CGRectGetMaxX(v) - f.size.width));
        p.y = MIN(MAX(p.y, CGRectGetMinY(v)), CGRectGetMaxY(v) - f.size.height); // 다 안 들어가면 제목 막대를 우선한다
        if (!CGPointEqualToPoint(p, f.origin)) ((void (*)(id, SEL, CGPoint))objc_msgSend)(window, NSSelectorFromString(@"setFrameOrigin:"), p);
    }
}

static void tick(void) {
    static UIInterfaceOrientationMask pending;
    static int waited, tries;
    for (UIScene *s in UIApplication.sharedApplication.connectedScenes) {
        if (![s isKindOfClass:UIWindowScene.class] || s.activationState == UISceneActivationStateUnattached) continue;
        UIWindowScene *scene = (UIWindowScene *)s;
        UIViewController *vc = gameController(scene);
        if (!vc) continue;
        id window = freeWindow();
        if (window) {
            orientFreeWindow(window, scene, vc);
            return;
        }
        UIInterfaceOrientationMask mask = vc.supportedInterfaceOrientations;
        UIInterfaceOrientation now = scene.interfaceOrientation;
        if (!mask || now == UIInterfaceOrientationUnknown || matches(mask, now)) {
            if (tries) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_main_queue(), ^{ keepOnScreen(); });
            pending = 0; waited = tries = 0;
            return;
        }
        if (mask != pending) { pending = mask; waited = tries = 0; }
        // 게임이 스스로 돌고 있을 수 있으니 한 박자 기다렸다가 요청하고, 안 돌면 1초마다 다시 요청한다.
        if (tries >= kMaxTries || waited++ % kRetryTicks != 1) return;
        tries++;
        if (@available(iOS 16.0, *)) {
            NSLog(@"[GKMacFix] rotate %ld -> mask %lu (%d)", (long)now, (unsigned long)mask, tries);
            [vc setNeedsUpdateOfSupportedInterfaceOrientations];
            [scene requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:mask]
                                           errorHandler:^(NSError *error) { NSLog(@"[GKMacFix] %@", error); }];
        }
        return;
    }
}

__attribute__((constructor)) static void start(void) {
    startLog();
    holdPatch();
    startTranslation();
    [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidFinishLaunchingNotification object:nil queue:nil usingBlock:^(__unused NSNotification *note) { holdGame(); waitForTranslation(); startFill(); startTweaks(); startFrameRate(); startVolumeButtons(); startLogMenu(); }];
    if (@available(iOS 16.0, *)) {
        if (!NSProcessInfo.processInfo.isiOSAppOnMac) return;
        allowFreeWindow();
        static dispatch_source_t timer;
        timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
        dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, (uint64_t)(kInterval * NSEC_PER_SEC), NSEC_PER_SEC / 20);
        dispatch_source_set_event_handler(timer, ^{ tick(); });
        dispatch_resume(timer);
        NSLog(@"[GKMacFix] active");
    }
}

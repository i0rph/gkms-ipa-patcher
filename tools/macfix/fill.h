// iPad와 펼친 iPhone Duo에서 게임 화면을 꽉 채운다. 실행파일에 iOS 27.1 SDK로 빌드했다는 표시가 있어야 한다(js/patch.js).
//
// 게임이 세로만 허용하면 iPad에서는 창이 세로로만 열리고, 펼친 Duo를 가로로 들면 화면이 통째로 누워 보인다.
// 그래서 그동안에는 가로도 허용한다고 답해 화면을 그대로 두고 꽉 채운다. 다만 게임은 방향을 바꾼 뒤 "세로면 높이 >= 너비"가
// 될 때까지 전체 화면을 검게 덮고 기다린다. 이 확인은 tweaks.h에서 통과시키고, 그 함수를 받지 못한 IPA(이미 패치된 것)에서만 게임 화면을
// 잠시 그 방향의 모양으로 줄여 가운데에 둔다. 그 뒤로는 화면이 실제로 어떻게 놓였든 Unity에는 게임이 원한 방향이라고 알려 다시 기다리지 않게 한다.
static const UIInterfaceOrientationMask kPortraitMask = UIInterfaceOrientationMaskPortrait | UIInterfaceOrientationMaskPortraitUpsideDown;
static const CGFloat kUnfoldedSide = 600; // 다른 iPhone과 접은 화면은 짧은 쪽이 500포인트를 넘지 않는다
static const CGFloat kHoldAspect = 0.75;

static CGSize gSceneSize;
static UIInterfaceOrientationMask (*gDefaultMask)(id, SEL), (*gFixedMask)(id, SEL);
static void (*gUpdateOrientations)(id, SEL), (*gLayoutGame)(id, SEL);

API_AVAILABLE(ios(26.0)) static CGSize sceneSize(UIWindowScene *scene) { return scene.effectiveGeometry.coordinateSpace.bounds.size; }

/// 직접 고른 화면 방향. 고르면 다른 iPhone도 펼친 Duo처럼 다룬다.
enum { kFollowGame, kPortraitOnly, kLandscapeOnly, kFollowDevice };
static NSInteger gOrientation;

/// 크기와 방향이 게임 뜻대로 정해지지 않는 화면. iPad의 창과 펼친 Duo가 그렇다.
static BOOL roomy(UIWindowScene *scene) {
    if (gOrientation != kFollowGame) return scene != nil;
    if (UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad) return scene != nil;
    if (@available(iOS 27.1, *)) return scene && MIN(sceneSize(scene).width, sceneSize(scene).height) >= kUnfoldedSide;
    return NO;
}

static UIWindowScene *sceneOf(UIViewController *vc) {
    UIWindowScene *scene = vc.viewIfLoaded.window.windowScene;
    if (scene) return scene;
    for (UIScene *any in UIApplication.sharedApplication.connectedScenes)
        if ([any isKindOfClass:UIWindowScene.class]) return (UIWindowScene *)any;
    return nil;
}

static BOOL roomyNow(void) { return roomy(sceneOf(nil)); }

static UIInterfaceOrientationMask widened(UIViewController *vc, UIInterfaceOrientationMask mask) {
    // 게임은 가로 중 한쪽만 허용하는데, 펼친 Duo의 기본 가로는 그 반대쪽이다.
    if (!mask || !roomy(sceneOf(vc))) return mask;
    BOOL pad = UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad;
    if (gOrientation == kPortraitOnly) return pad ? kPortraitMask : UIInterfaceOrientationMaskPortrait;
    if (gOrientation == kLandscapeOnly) return UIInterfaceOrientationMaskLandscape;
    if (gOrientation == kFollowDevice) return pad ? UIInterfaceOrientationMaskAll : UIInterfaceOrientationMaskAllButUpsideDown;
    return mask & UIInterfaceOrientationMaskLandscape ? mask | UIInterfaceOrientationMaskLandscape : UIInterfaceOrientationMaskAll;
}
static UIInterfaceOrientationMask defaultMask(id self, SEL _cmd) { return widened(self, gDefaultMask(self, _cmd)); }
static UIInterfaceOrientationMask fixedMask(id self, SEL _cmd) { return widened(self, gFixedMask(self, _cmd)); }

static UIInterfaceOrientationMask gameMask(UIViewController *vc) {
    BOOL fixed = [vc isKindOfClass:NSClassFromString(@"UnityFixedOrientationViewController")];
    return (fixed ? gFixedMask : gDefaultMask)(vc, @selector(supportedInterfaceOrientations));
}

/// Unity가 세로만 허용하는 중인가.
static BOOL portraitOnly(void) {
    UIViewController *vc = SEND(UIViewController *)(UIApplication.sharedApplication.delegate, S(rootViewController));
    if (!vc) return NO;
    UIInterfaceOrientationMask mask = gFixedMask && gDefaultMask ? gameMask(vc) : vc.supportedInterfaceOrientations;
    return (mask & kPortraitMask) && !(mask & UIInterfaceOrientationMaskLandscape);
}

/// Unity에 알릴 방향. 게임이 세로나 가로만 허용하면 화면이 실제로 놓인 방향과 다를 수 있다.
static UIInterfaceOrientation wanted(UIInterfaceOrientationMask mask, UIInterfaceOrientation now) {
    BOOL portrait = (mask & kPortraitMask) != 0, landscape = (mask & UIInterfaceOrientationMaskLandscape) != 0;
    if (portrait == landscape || (portrait ? UIInterfaceOrientationIsPortrait(now) : UIInterfaceOrientationIsLandscape(now))) return now;
    return portrait ? UIInterfaceOrientationPortrait : (mask & UIInterfaceOrientationMaskLandscapeRight) ? UIInterfaceOrientationLandscapeRight : UIInterfaceOrientationLandscapeLeft;
}

static void fillWillOrient(id self, SEL _cmd, UIInterfaceOrientation to) {
    UIViewController *vc = SEND(UIWindow *)(self, @selector(window)).rootViewController;
    gWillOrient(self, _cmd, vc && roomy(sceneOf(vc)) ? wanted(gameMask(vc), to) : to);
}

/// 게임이 허용 방향을 바꿨는데 화면이 돌지 않았으면 Unity에 직접 알린다.
static void syncOrientation(UIViewController *vc) {
    UIWindowScene *scene = vc.viewIfLoaded.window.windowScene;
    if (!gWillOrient || gOrienting || !scene || !roomy(scene)) return;
    UIInterfaceOrientation now = SEND(UIInterfaceOrientation)(UIApplication.sharedApplication.delegate, @selector(interfaceOrientation));
    UIInterfaceOrientation to = wanted(gameMask(vc), scene.interfaceOrientation);
    if (to == UIInterfaceOrientationUnknown || to == now) return;
    NSLog(@"[GKMacFix] orient %ld -> %ld", (long)now, (long)to);
    tellUnity(vc, to);
}

/// 게임 화면을 제자리에 둔다. 옮겼으면 YES를 돌려준다.
static BOOL placeGame(UIView *view) {
    static UIInterfaceOrientationMask last;
    static CFTimeInterval holdUntil;
    UIViewController *vc = view.window.rootViewController;
    if (!view.superview || vc.viewIfLoaded != view) return NO;
    UIInterfaceOrientationMask mask = gameMask(vc);
    if (mask != last) {
        last = mask;
        NSTimeInterval hold = gTurnCheck ? 0 : holdTime();
        holdUntil = CACurrentMediaTime() + hold;
        dispatch_async(dispatch_get_main_queue(), ^{ syncOrientation(view.window.rootViewController); });
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((hold + 0.1) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ placeGame(view); });
    }
    CGRect to = view.superview.bounds;
    CGFloat w = to.size.width, h = to.size.height;
    BOOL portrait = (mask & kPortraitMask) != 0, landscape = (mask & UIInterfaceOrientationMaskLandscape) != 0;
    if (CACurrentMediaTime() < holdUntil && portrait != landscape && (portrait ? w > h : h > w) && roomy(view.window.windowScene)) {
        CGSize size = portrait ? CGSizeMake(round(h * kHoldAspect), h) : CGSizeMake(w, round(w * kHoldAspect));
        to = CGRectMake(round((w - size.width) / 2), round((h - size.height) / 2), size.width, size.height);
    }
    if (CGRectEqualToRect(view.frame, to)) return NO;
    NSLog(@"[GKMacFix] game %@", NSStringFromCGRect(to));
    view.frame = to;
    return YES;
}

static void layoutGame(id self, SEL _cmd) {
    if (!placeGame(self)) gLayoutGame(self, _cmd); // 옮겼으면 새 크기로 다시 불린다
}

/// 게임이 허용 방향을 바꿨다. 화면 크기는 그대로일 수 있으므로 여기서도 자리를 맞춘다.
static void updateOrientations(id self, SEL _cmd) {
    gUpdateOrientations(self, _cmd);
    dispatch_async(dispatch_get_main_queue(), ^{ placeGame([self viewIfLoaded]); });
}

/// 화면을 다 덮던 다른 창(한글패치의 안내창 등)은 화면 크기가 바뀌어도 예전 크기로 남아 버튼이 눌리지 않으므로 지금 크기에 맞춘다.
/// 가로와 세로가 뒤바뀐 채 뜨는 창도 있다.
static void coverScene(UIWindow *window, CGSize old, CGSize size) {
    CGSize now = window.frame.size;
    BOOL covered = CGSizeEqualToSize(now, old) || CGSizeEqualToSize(now, CGSizeMake(old.height, old.width));
    if (covered && !CGRectEqualToRect(window.frame, (CGRect){CGPointZero, size})) window.frame = (CGRect){CGPointZero, size};
}

API_AVAILABLE(ios(26.0)) static void sceneChanged(UIWindowScene *scene, UIView *game) {
    CGSize old = gSceneSize, size = sceneSize(scene);
    if (CGSizeEqualToSize(old, size)) return;
    gSceneSize = size;
    NSLog(@"[GKMacFix] scene %@", NSStringFromCGSize(size));
    for (UIWindow *window in scene.windows) if (window != game.window) coverScene(window, old, size);
    [game.window.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
    placeGame(game);
}

@interface GKSceneWatcher : NSObject
@property (nonatomic, weak) UIView *game;
@end
@implementation GKSceneWatcher
- (void)observeValueForKeyPath:(__unused NSString *)path ofObject:(id)scene change:(__unused NSDictionary *)change context:(__unused void *)context {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (@available(iOS 26.0, *)) if (self.game) sceneChanged(scene, self.game);
    });
}
@end

static BOOL hook(NSString *name, SEL selector, IMP replacement, void **original) {
    Method method = class_getInstanceMethod(NSClassFromString(name), selector);
    if (method) *original = (void *)method_setImplementation(method, replacement);
    return method != nil;
}

static BOOL fillable(void) {
    if (gOrientation != kFollowGame) return !NSProcessInfo.processInfo.isiOSAppOnMac;
    if (UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad) {
        if (@available(iOS 27.0, *)) return !NSProcessInfo.processInfo.isiOSAppOnMac; // Mac은 window.h가 맡는다
    } else if (@available(iOS 27.1, *)) return YES;
    return NO;
}

/// 게임 창이 만들어지기 전에 부른다. 창이 먼저 돌아가면 나중에 허용 방향을 넓혀도 돌아오지 않는다.
static void startFill(void) {
    gOrientation = [NSUserDefaults.standardUserDefaults integerForKey:@"GKMacFix.orientation"];
    if (gDefaultMask || !fillable()) return;
    if (!hook(@"UnityFixedOrientationViewController", @selector(supportedInterfaceOrientations), (IMP)fixedMask, (void **)&gFixedMask)
        || !hook(@"UnityDefaultViewController", @selector(supportedInterfaceOrientations), (IMP)defaultMask, (void **)&gDefaultMask)
        || !hook(@"UnityView", @selector(layoutSubviews), (IMP)layoutGame, (void **)&gLayoutGame)) { NSLog(@"[GKMacFix] fill unavailable"); return; }
    hook(@"UnityDefaultViewController", S(updateSupportedOrientations), (IMP)updateOrientations, (void **)&gUpdateOrientations);
    Method method = class_getInstanceMethod([UIApplication.sharedApplication.delegate class], S(interfaceWillChangeOrientationTo:));
    if (method) gWillOrient = (void *)method_setImplementation(method, (IMP)fillWillOrient);
}

/// 게임 화면이 창에 붙은 뒤 화면 크기를 지켜본다. 여러 번 불러도 된다.
static void watchScene(UIWindow *window) {
    static GKSceneWatcher *watcher;
    UIWindowScene *scene = window.windowScene;
    UIView *game = window.rootViewController.viewIfLoaded;
    if (@available(iOS 26.0, *)) {
        if (watcher || !gLayoutGame || !scene || !game) return;
        watcher = [GKSceneWatcher new];
        watcher.game = game;
        [scene addObserver:watcher forKeyPath:@"effectiveGeometry" options:0 context:NULL];
        sceneChanged(scene, game);
        [NSNotificationCenter.defaultCenter addObserverForName:UIWindowDidBecomeVisibleNotification object:nil queue:nil usingBlock:^(NSNotification *note) {
            UIWindow *shown = note.object;
            // 창을 띄운 쪽이 크기를 다 정한 뒤에 본다.
            dispatch_async(dispatch_get_main_queue(), ^{ if (shown != window && shown.windowScene == scene) coverScene(shown, gSceneSize, gSceneSize); });
        }];
    }
}

/// 화면 방향 설정이 바뀌었으면 바로 맞춘다.
static void readOrientation(void) {
    NSInteger before = gOrientation;
    startFill();
    if (gOrientation == before || !gDefaultMask) return;
    UIWindow *window = SEND(UIWindow *)(UIApplication.sharedApplication.delegate, @selector(window));
    watchScene(window);
    NSLog(@"[GKMacFix] orientation %ld", (long)gOrientation);
    if (@available(iOS 16.0, *)) [window.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
    placeGame(window.rootViewController.viewIfLoaded);
}

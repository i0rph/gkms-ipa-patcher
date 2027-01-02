// Mac에서 창 크기를 비율과 상관없이 바꾼다.
//
// 게임의 Info.plist에는 UIRequiresFullScreen이 있어서 macOS가 비율이 고정된 창을 만든다. 이 값을 실행 중에만 끄면
// 보통 창이 되고, 게임 화면도 창 크기를 따라간다. 파일의 값은 iPad 때문에 그대로 둔다.
// 대신 보통 창에서는 macOS가 화면 방향을 바꿔 주지 않으므로, 방향이 바뀔 때 창 모양과 방향을 직접 맞춘다.

static const CGFloat kMinSize = 320; // 게임 화면 기준. 창에서는 77%로 보인다
static const unsigned long kFullScreenStyle = 1ul << 14;

static void (*gWillOrient)(id, SEL, UIInterfaceOrientation);
static BOOL gOrienting;
static BOOL gTurnCheck; // 게임이 화면 모양을 확인하는 함수를 대신 받고 있다(tweaks.h). 그러면 화면을 잠시 줄일 필요가 없다
/// 그 함수를 받지 못했을 때(이미 패치된 IPA) 화면을 줄여 두는 시간. 켤 때는 한참 뒤에 한 번 더 확인하므로 길게 둔다.
static NSTimeInterval holdTime(void) {
    static CFTimeInterval first;
    CFTimeInterval now = CACurrentMediaTime();
    if (!first) first = now;
    return now - first < 10 ? 10 : 2;
}
static int gShape = -1; // 지금 맞춰 둔 방향. 0 세로, 1 가로

static NSString *sizeKey(int landscape) { return landscape ? @"GKMacFix.size.landscape" : @"GKMacFix.size.portrait"; }

static BOOL no(__unused id self, __unused SEL _cmd) { return NO; }

/// UIKit이 Info.plist를 언제 읽는지는 정해져 있지 않아서, 값 대신 읽은 결과를 돌려주는 메서드를 바꾼다.
static void allowFreeWindow(void) {
    Method method = class_getInstanceMethod(NSClassFromString(@"_UIApplicationInfoParser"), S(requiresFullScreen));
    if (method) method_setImplementation(method, (IMP)no);
}

/// 게임 창. 비율이 고정된 창이면 nil이다.
static id freeWindow(void) {
    id app = SEND(id)(NSClassFromString(@"NSApplication"), @selector(sharedApplication));
    Class fixed = NSClassFromString(@"UINSFullScreenWindow"), any = NSClassFromString(@"UINSWindow");
    for (id window in [app valueForKey:@"windows"])
        if (any && [window isKindOfClass:any] && !(fixed && [window isKindOfClass:fixed]) && [[window valueForKey:@"visible"] boolValue]) return window;
    return nil;
}

static BOOL isFullScreen(id window) { return ([[window valueForKey:@"styleMask"] unsignedLongValue] & kFullScreenStyle) != 0; }

static CGFloat titleHeight(id window) {
    return [[window valueForKey:@"frame"] CGRectValue].size.height - [[[window valueForKey:@"contentView"] valueForKey:@"frame"] CGRectValue].size.height;
}

static BOOL fits(CGSize content, int landscape) { return landscape ? content.width >= content.height : content.height >= content.width; }

/// 그 방향에서 마지막으로 쓰던 크기로 바꾼다. 없으면 너비와 높이를 맞바꾼다. 왼쪽 위는 그대로 두되 화면 밖으로는 나가지 않게 한다.
static void shapeWindow(id window, int landscape) {
    CGRect f = [[window valueForKey:@"frame"] CGRectValue], v = [[[window valueForKey:@"screen"] valueForKey:@"visibleFrame"] CGRectValue];
    CGFloat title = titleHeight(window), top = CGRectGetMaxY(f);
    CGSize size = {f.size.width, f.size.height - title};
    NSString *saved = [NSUserDefaults.standardUserDefaults stringForKey:sizeKey(landscape)];
    CGSize want = saved ? CGSizeFromString(saved) : CGSizeZero;
    if (want.width < 1 || want.height < 1) {
        if (fits(size, landscape)) return;
        want = CGSizeMake(size.height, size.width);
    }
    if (!CGRectIsEmpty(v)) want = CGSizeMake(MIN(want.width, v.size.width), MIN(want.height, v.size.height - title));
    CGRect to = {{f.origin.x, top - want.height - title}, {want.width, want.height + title}};
    if (!CGRectIsEmpty(v)) {
        to.origin.x = MAX(CGRectGetMinX(v), MIN(to.origin.x, CGRectGetMaxX(v) - to.size.width));
        to.origin.y = MIN(MAX(to.origin.y, CGRectGetMinY(v)), CGRectGetMaxY(v) - to.size.height);
    }
    SEND(void, CGRect, BOOL)(window, S(setFrame:display:), to, YES);
}

/// 창 모양이 방향과 다르면(전체 화면, 옆으로 넓힌 세로 창) 게임이 확인하는 동안만 게임 화면을 방향에 맞는 모양으로 줄인다.
static void shapeView(UIView *view, int landscape) {
    static int latest;
    int turn = ++latest;
    // 창 크기를 바꾼 직후에는 화면 크기가 아직 예전 값이라 조금 기다린다.
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC / 10), dispatch_get_main_queue(), ^{
        CGRect full = view.superview.bounds;
        if (turn != latest) return;
        if (gTurnCheck || fits(full.size, landscape)) { view.frame = full; return; }
        CGFloat side = MIN(full.size.width, full.size.height);
        CGSize size = landscape ? CGSizeMake(side, side * 0.6) : CGSizeMake(side * 0.6, side);
        view.frame = CGRectMake((full.size.width - size.width) / 2, (full.size.height - size.height) / 2, size.width, size.height);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(holdTime() * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ if (turn == latest) view.frame = view.superview.bounds; });
    });
}

static void willOrient(id self, SEL _cmd, UIInterfaceOrientation to) {
    // 보통 창에서 Unity가 읽는 방향은 늘 세로라서, 크기만 바뀌었을 때는 지금 방향을 지킨다.
    gWillOrient(self, _cmd, gOrienting || gShape < 0 ? to : SEND(UIInterfaceOrientation)(self, @selector(interfaceOrientation)));
}

static void saveSize(id window) {
    if (!window || gShape < 0 || isFullScreen(window)) return;
    CGSize size = [[[window valueForKey:@"contentView"] valueForKey:@"frame"] CGRectValue].size;
    [NSUserDefaults.standardUserDefaults setObject:NSStringFromCGSize(size) forKey:sizeKey(gShape)];
}

/// 화면이 이 방향으로 돌았다고 Unity에 알린다.
static void tellUnity(UIViewController *vc, UIInterfaceOrientation to) {
    id unity = UIApplication.sharedApplication.delegate;
    UIInterfaceOrientation from = SEND(UIInterfaceOrientation)(unity, @selector(interfaceOrientation));
    gOrienting = YES;
    SEND(void, UIInterfaceOrientation)(unity, S(interfaceWillChangeOrientationTo:), to);
    [vc.view setNeedsLayout];
    [vc.view layoutIfNeeded];
    SEND(void, UIInterfaceOrientation)(unity, S(interfaceDidChangeOrientationFrom:), from);
    gOrienting = NO;
}

/// 보통 창의 방향을 게임이 허용한 방향에 맞춘다. 가로세로를 모두 허용하면 창 모양을 따른다.
static void orientFreeWindow(id window, UIWindowScene *scene, UIViewController *vc) {
    static BOOL ready;
    id unity = UIApplication.sharedApplication.delegate;
    if (!ready) {
        ready = YES;
        Method method = class_getInstanceMethod([unity class], S(interfaceWillChangeOrientationTo:));
        if (method) gWillOrient = (void *)method_setImplementation(method, (IMP)willOrient);
        [NSNotificationCenter.defaultCenter addObserverForName:@"NSWindowDidEndLiveResizeNotification" object:nil queue:nil usingBlock:^(NSNotification *note) { saveSize(note.object); }];
        scene.sizeRestrictions.minimumSize = CGSizeMake(kMinSize, kMinSize);
        NSLog(@"[GKMacFix] free window");
    }
    UIInterfaceOrientationMask mask = vc.supportedInterfaceOrientations;
    BOOL portrait = (mask & (UIInterfaceOrientationMaskPortrait | UIInterfaceOrientationMaskPortraitUpsideDown)) != 0, landscape = (mask & UIInterfaceOrientationMaskLandscape) != 0;
    if (!gWillOrient || !(portrait || landscape) || [[window valueForKey:@"inLiveResize"] boolValue]) return;
    BOOL full = isFullScreen(window), either = portrait && landscape;
    CGSize size = vc.view.bounds.size;
    int shape = either ? size.width > size.height : landscape;
    // 전체 화면에서 방향이 바뀌었으면, 창으로 돌아왔을 때 모양을 맞춘다. 돌아오는 동작이 끝나기를 1초 기다린다.
    static int leaving;
    if (full) leaving = kRetryTicks;
    else if (leaving && !--leaving && shape == gShape && !either && !fits(size, shape)) shapeWindow(window, shape);
    if (shape == gShape) return;
    if (!either) {
        if (!full) shapeWindow(window, shape);
        shapeView(vc.view, shape);
    }
    UIInterfaceOrientation to = !shape ? UIInterfaceOrientationPortrait : (mask & UIInterfaceOrientationMaskLandscapeRight) ? UIInterfaceOrientationLandscapeRight : UIInterfaceOrientationLandscapeLeft;
    NSLog(@"[GKMacFix] orient %d -> %d (mask %lu)", gShape, shape, (unsigned long)mask);
    gShape = shape;
    tellUnity(vc, to);
}

static void tick(void);

static const CFTimeInterval kWindowTime = 1, kShapeTime = 0.5; // 창을 기다리는 시간. 게임과 창의 방향이 끝내 다르면 더 일찍 그만둔다

/// 보통 창이 게임이 바꾼 방향의 크기가 됐고, 게임도 그 크기(width, height)를 읽었는가. 보통 창이 아니면 기다릴 것이 없다.
///
/// 가로로 긴 창에서는 게임이 화면이 이미 돈 것으로 보고 바로 넘어가는데, 창을 그 방향에서 쓰던 크기로 바꾸는 일은 그 뒤에 일어난다.
/// 그러면 라이브가 바뀌기 전 크기에 맞춰져 양옆에 검은 띠가 남는다.
static BOOL windowReady(BOOL landscape, CGFloat width, CGFloat height, CFTimeInterval waited) {
    id window = gWillOrient && waited < kWindowTime ? freeWindow() : nil;
    if (!window || isFullScreen(window)) return YES;
    if (landscape != gShape) {
        // tick은 0.25초마다 확인한다. 당겨서 하되, 여기는 Unity가 프레임을 만드는 도중이라 끝난 뒤에 한다.
        dispatch_async(dispatch_get_main_queue(), ^{ tick(); });
        return waited >= kShapeTime;
    }
    CGSize size = [[[window valueForKey:@"contentView"] valueForKey:@"frame"] CGRectValue].size;
    return size.height <= 0 || height <= 0 || fabs(width / height - size.width / size.height) < 0.01;
}

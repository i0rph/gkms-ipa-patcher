// 프레임 설정. 고른 값을 게임이 정한 값 대신 쓴다. iPhone, iPad, Mac에서 모두 동작한다.
// 게임 안 설정창(panel.h)이나 앱 설정(Settings.bundle. Mac은 메뉴 막대의 "설정…")에서 고른다.
//
// Unity는 프레임이 바뀔 때마다 callbackFramerateChange:로 화면 갱신 주기를 정한다. 게임이 보는 목표 프레임은 그대로다.
static NSString *const kFrameRateKey = @"GKMacFix.frameRate"; // 0이면 게임 설정을 따른다
static const NSInteger kMaxFrameRate = 120;

static void (*gSetFrameRate)(id, SEL, int);
static int gGameRate = -1; // 게임이 마지막으로 정한 값. 0 이하면 Unity가 알아서 정한다

static int chosenRate(int game) {
    NSInteger rate = [NSUserDefaults.standardUserDefaults integerForKey:kFrameRateKey];
    if (rate <= 0) return game;
    // 화면이 낼 수 있는 값보다 크면 Unity가 값을 고쳐 다시 부르므로 여기서 먼저 맞춘다.
    return (int)MIN(MIN(rate, kMaxFrameRate), UIScreen.mainScreen.maximumFramesPerSecond);
}

static void setFrameRate(id self, SEL _cmd, int rate) {
    gGameRate = rate;
    gFastFrames = chosenRate(rate) > 60;
    watchScene(SEND(UIWindow *)(self, @selector(window)));
    gSetFrameRate(self, _cmd, chosenRate(rate));
}

static void startFrameRate(void) {
    id unity = UIApplication.sharedApplication.delegate;
    Method method = class_getInstanceMethod([unity class], S(callbackFramerateChange:));
    if (!method) { NSLog(@"[GKMacFix] frame rate unavailable"); return; }
    gSetFrameRate = (void *)method_setImplementation(method, (IMP)setFrameRate);
    static int applied = -1;
    void (^apply)(void) = ^{
        int rate = chosenRate(-1);
        if (rate == applied) return;
        applied = rate;
        gFastFrames = (rate > 0 ? rate : gGameRate) > 60;
        gSetFrameRate(unity, S(callbackFramerateChange:), rate > 0 ? rate : gGameRate);
        NSLog(@"[GKMacFix] frame rate %d", rate);
    };
    [NSNotificationCenter.defaultCenter addObserverForName:NSUserDefaultsDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(__unused NSNotification *note) { apply(); readTweaks(); readOrientation(); }];
    apply();
}

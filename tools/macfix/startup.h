// 켤 때 한글패치가 준비된 다음에 게임을 시작하게 하고, 그동안 한글패치가 띄우는 영어 창을 한국어로 바꾼다.
//
// 한글패치는 번역 업데이트를 확인하고, 다른 스레드에서 번역을 모두 읽은 뒤에야 게임의 글을 빠짐없이 바꾼다. 게임의 첫 안내는 첫 장면에
// 들어 있어서 그보다 먼저 만들어지고, 이미 만든 글은 다시 쓰지 않아 일본어로 남는다. 그래서 Unity를 시작하는 일을 그때까지 미룬다.

static const CFTimeInterval kLongestHold = 15; // 한글패치의 창이 떠 있는 시간은 빼고 센다. 준비되지 않아도 게임은 켜져야 한다
static const CFTimeInterval kLongestLoad = 5; // 설정을 읽은 뒤 번역을 읽는 데 걸리는 시간. 다 읽었다는 알림이 뜨지 않으면 이만큼만 기다린다
static BOOL gHolding, gPatchLoaded;
static void (*gStart)(id, SEL);
static void (*gLabelText)(id, SEL, NSString *), (*gViewText)(id, SEL, NSString *), (*gButtonTitle)(id, SEL, NSString *, UIControlState);

/// 한글패치는 게임 엔진이 준비됐는지 보지 않고 다른 스레드에서 게임 함수를 부른다. 화면 연결이 늦어 엔진이 아직 준비되지 않았으면 앱이
/// 꺼진다. 그 직전에 프레임워크 폴더의 경로를 물으므로, 게임을 시작할 차례(엔진 준비가 끝난 때)까지 그 자리에서 기다리게 한다.
static dispatch_semaphore_t gEngineReady;
static NSString *(*gFrameworksPath)(id, SEL);
static NSString *frameworksPath(id self, SEL _cmd) {
    Dl_info from;
    if (!NSThread.isMainThread && dladdr(__builtin_return_address(0), &from) && from.dli_fname && strstr(from.dli_fname, "GakumasLocalify")) {
        const CFTimeInterval began = CACurrentMediaTime();
        dispatch_semaphore_wait(gEngineReady, DISPATCH_TIME_FOREVER);
        dispatch_semaphore_signal(gEngineReady);
        NSLog(@"[GKMacFix] patch waited %.1f s for the engine", CACurrentMediaTime() - began);
    }
    return gFrameworksPath(self, _cmd);
}
static void letPatchIn(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{ if (gEngineReady) dispatch_semaphore_signal(gEngineReady); });
}
/// 한글패치가 일을 시작하기 전, 라이브러리를 불러올 때 부른다.
static void holdPatch(void) {
    gEngineReady = dispatch_semaphore_create(0);
    gFrameworksPath = (void *)method_setImplementation(class_getInstanceMethod(NSBundle.class, @selector(privateFrameworksPath)), (IMP)frameworksPath);
}

/// 한글패치가 띄우는 글. 긴 글은 처음 나오는 줄들에만 쓰고, 배포 글처럼 다른 곳에서 온 내용은 건드리지 않는다.
static NSString *koreanText(NSString *text) {
    static NSDictionary<NSString *, NSString *> *whole; static NSArray<NSArray<NSString *> *> *parts;
    if (!whole) {
        whole = @{
            @"Checking for Updates": @"업데이트 확인", @"Please wait...": @"잠시만 기다려 주세요.", @"Checking for translation updates...": @"번역 업데이트를 확인하고 있습니다.",
            @"Checking game version compatibility...": @"게임 버전을 확인하고 있습니다.", @"Check Failed": @"확인하지 못했습니다", @"Failed to fetch version info. Please check your network.": @"버전 정보를 받지 못했습니다. 인터넷 연결을 확인하세요.",
            @"OK": @"확인", @"Version Not Supported": @"지원하지 않는 버전", @"Exit Game": @"게임 종료", @"Continue Anyway": @"계속하기", @"Files Missing": @"파일 없음", @"Required files are missing from the release.": @"필요한 파일이 배포 목록에 없습니다.",
            @"Downloading": @"다운로드 중", @"Download Failed": @"다운로드하지 못했습니다", @"Retry": @"다시 시도", @"Cancel": @"취소", @"Translation Update": @"번역 업데이트", @"Update": @"업데이트", @"Skip": @"건너뛰기",
            @"Failed to download il2cpp.bin. Please check your network.": @"필요한 파일을 받지 못했습니다. 인터넷 연결을 확인하세요.", @"Failed to download il2cpp_map.json. Please check your network.": @"필요한 파일을 받지 못했습니다. 인터넷 연결을 확인하세요.",
            @"Update Failed": @"업데이트하지 못했습니다", @"Update package not found in release.": @"배포 목록에 번역 파일이 없습니다.", @"Downloading Update": @"번역 다운로드", @"Failed to download translation update. Please check your network.": @"번역을 받지 못했습니다. 인터넷 연결을 확인하세요.",
            @"Extracting": @"설치 중", @"Extracting translation files...": @"번역 파일을 설치하고 있습니다.", @"Extraction Failed": @"설치하지 못했습니다", @"Failed to extract translation files.": @"번역 파일을 설치하지 못했습니다.",
        };
        parts = @[@[@"Translation update available", @"새 번역이 있습니다."], @[@"Current: ", @"현재 버전 "], @[@"Latest: ", @"최신 버전 "], @[@"Not installed", @"없음"],
                  @[@"Downloading: ", @"다운로드 중: "], @[@"translation update", @"번역"], @[@"Downloaded", @"받은 용량"]];
    }
    if (!text.length) return text;
    if (whole[text]) return whole[text];
    static NSString *const kOld = @"The plugin does not yet support game version ";
    if ([text hasPrefix:kOld]) return [NSString stringWithFormat:@"한글패치가 아직 게임 %@ 버전을 지원하지 않습니다. 업데이트를 기다려 주세요.", [[text substringFromIndex:kOld.length] componentsSeparatedByString:@". "].firstObject];
    if (![text hasPrefix:@"Translation update available"] && ![text hasPrefix:@"⏳"] && ![text hasPrefix:@"Downloaded"]) return text;
    NSMutableArray<NSString *> *lines = [[text componentsSeparatedByString:@"\n"] mutableCopy];
    for (NSUInteger i = 0; i < MIN(lines.count, 4u); i++)
        for (NSArray<NSString *> *part in parts) lines[i] = [lines[i] stringByReplacingOccurrencesOfString:part[0] withString:part[1]];
    return [lines componentsJoinedByString:@"\n"];
}
static void labelText(id self, SEL _cmd, NSString *text) {
    if ([text hasPrefix:@"플러그인 로드 완료"]) gPatchLoaded = YES; // 한글패치가 후킹과 번역 읽기를 마치고 띄우는 알림
    gLabelText(self, _cmd, koreanText(text));
}
static void viewText(id self, SEL _cmd, NSString *text) { gViewText(self, _cmd, koreanText(text)); }
static void buttonTitle(id self, SEL _cmd, NSString *text, UIControlState state) { gButtonTitle(self, _cmd, koreanText(text), state); }

static void speakKorean(BOOL on) {
    Method label = class_getInstanceMethod(UILabel.class, @selector(setText:)), view = class_getInstanceMethod(UITextView.class, @selector(setText:)), button = class_getInstanceMethod(UIButton.class, @selector(setTitle:forState:));
    if (on) {
        gLabelText = (void *)method_setImplementation(label, (IMP)labelText);
        gViewText = (void *)method_setImplementation(view, (IMP)viewText);
        gButtonTitle = (void *)method_setImplementation(button, (IMP)buttonTitle);
    } else if (gLabelText) {
        method_setImplementation(label, (IMP)gLabelText);
        method_setImplementation(view, (IMP)gViewText);
        method_setImplementation(button, (IMP)gButtonTitle);
    }
}

/// 한글패치의 창은 게임 창과 따로 경고 높이에 뜬다.
static BOOL patchWindowShown(void) {
    for (UIScene *scene in UIApplication.sharedApplication.connectedScenes)
        if ([scene isKindOfClass:UIWindowScene.class])
            for (UIWindow *window in ((UIWindowScene *)scene).windows)
                if (!window.hidden && window.windowLevel >= UIWindowLevelAlert) return YES;
    return NO;
}

/// 게임을 시작해도 되는가.
static BOOL mayStart(void) {
    static CFTimeInterval began, last, waited, configured;
    const CFTimeInterval now = CACurrentMediaTime();
    if (!began) began = last = now;
    if (!patchWindowShown()) waited += MIN(now - last, 0.5);
    last = now;
    if (!configured && applyTranslation()) configured = now;
    if (!gPatchLoaded && !(configured && now - configured > kLongestLoad) && waited < kLongestHold) return NO;
    NSLog(@"[GKMacFix] game held %.1f s, patch %s", now - began, gPatchLoaded ? "loaded" : configured ? "configured" : "not ready");
    return YES;
}

static void waitToStart(id app, SEL _cmd) {
    // 화면이 꺼져 있을 때 시작하면 그래픽을 준비하지 못한다.
    if (UIApplication.sharedApplication.applicationState != UIApplicationStateBackground && mayStart()) {
        gHolding = NO;
        speakKorean(NO);
        gStart(app, _cmd);
        return;
    }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 30), dispatch_get_main_queue(), ^{ waitToStart(app, _cmd); });
}
static void startUnity(id self, SEL _cmd) {
    static BOOL waiting;
    letPatchIn();
    if (!gHolding) { gStart(self, _cmd); return; }
    if (waiting) return;
    waiting = YES;
    waitToStart(self, _cmd);
}

/// 한글패치가 같은 폴더에 들어 있을 때만 기다린다.
static BOOL patchInstalled(void) {
    Dl_info me;
    if (!dladdr((void *)patchInstalled, &me)) return NO;
    for (NSString *name in [NSFileManager.defaultManager contentsOfDirectoryAtPath:@(me.dli_fname).stringByDeletingLastPathComponent error:NULL])
        if ([name hasPrefix:@"GakumasLocalify"]) return YES;
    return NO;
}

/// 게임의 창이 연결되기 전에 불러야 한다.
static void holdGame(void) {
    Method start = class_getInstanceMethod(NSClassFromString(@"UnityAppController"), NSSelectorFromString(@"startUnity"));
    if (!start || !patchInstalled()) { letPatchIn(); return; }
    gHolding = YES;
    gStart = (void *)method_setImplementation(start, (IMP)startUnity);
    speakKorean(YES);
}

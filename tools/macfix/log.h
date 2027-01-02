// 버그 확인용 로그. 게임 안 "추가 설정"의 로그 보기(Mac은 메뉴 막대의 학원마스 > 로그 보기…)에서 읽고 파일로 내보낸다.
//
// 이 앱에 넣은 라이브러리들이 남긴 줄과 기기·설정 정보만 담는다. 게임과 서버가 주고받는 내용은 담지 않고, 폴더 경로의 사용자 이름처럼
// 사람이나 계정을 알아볼 수 있는 글자는 내보내기 전에 가린다. 지난번 실행의 로그도 남겨 두어 갑자기 꺼진 뒤에도 볼 수 있다.
#import <MetricKit/MetricKit.h>
#import <OSLog/OSLog.h>
#import <mach/mach.h>
#import <sys/sysctl.h>
#import <sys/time.h>
#import <sys/utsname.h>
#include <stdatomic.h>

static FILE *gLogFile;
static const int kMaxLogLines = 5000;
static NSString *const kCleanEnd = @"[app] background", *const kCleanQuit = @"[app] quit";

static NSString *logPath(NSString *name) {
    return [NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:name];
}
static NSString *readLog(NSString *name) { return [NSString stringWithContentsOfFile:logPath(name) encoding:NSUTF8StringEncoding error:NULL] ?: @""; }

/// 한글패치가 번역을 두는 폴더와, 거기 적힌 번역 버전
static NSString *patchPath(NSString *name) {
    return [[NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"gakumas-localify"] stringByAppendingPathComponent:name];
}
static NSString *patchVersion(void) {
    NSString *text = [NSString stringWithContentsOfFile:patchPath(@"version.txt") encoding:NSUTF8StringEncoding error:NULL];
    return [text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] ?: @"";
}

/// GKExtras도 dlsym으로 찾아 쓴다.
__attribute__((visibility("default"))) void GKMacFixLog(const char *text) {
    os_log(OS_LOG_DEFAULT, "%{public}s", text);
    static atomic_int lines;
    if (!gLogFile || atomic_fetch_add(&lines, 1) >= kMaxLogLines) return;
    struct timeval now; struct tm local;
    gettimeofday(&now, NULL); localtime_r(&now.tv_sec, &local);
    fprintf(gLogFile, "%02d:%02d:%02d.%03d %s\n", local.tm_hour, local.tm_min, local.tm_sec, (int)now.tv_usec / 1000, text);
    fflush(gLogFile); // 꺼지기 직전의 줄까지 남아야 한다
}
__attribute__((format(__NSString__, 1, 2))) static void GKLog(NSString *format, ...) {
    va_list args; va_start(args, format);
    NSString *text = [[NSString alloc] initWithFormat:format arguments:args];
    va_end(args);
    GKMacFixLog(text.UTF8String);
}
#define NSLog GKLog

// MARK: 갑자기 꺼진 기록

/// 시스템이 넘겨준 호출 순서에서 문제가 난 스레드만 "라이브러리 +위치" 줄로 편다.
static NSString *crashFrames(NSDictionary *tree) {
    NSMutableArray<NSString *> *lines = [NSMutableArray new];
    for (NSDictionary *stack in tree[@"callStacks"]) {
        if (![stack[@"threadAttributed"] boolValue]) continue;
        NSDictionary *frame = [stack[@"callStackRootFrames"] firstObject];
        for (; frame && lines.count < 40; frame = [frame[@"subFrames"] firstObject])
            [lines addObject:[NSString stringWithFormat:@"  %@ +0x%llx", frame[@"binaryName"] ?: @"?", [frame[@"offsetIntoBinaryTextSegment"] unsignedLongLongValue]]];
        break;
    }
    return [lines componentsJoinedByString:@"\n"];
}

@interface GKCrashes : NSObject <MXMetricManagerSubscriber>
@end
@implementation GKCrashes
- (void)didReceiveDiagnosticPayloads:(NSArray<MXDiagnosticPayload *> *)payloads {
    for (MXDiagnosticPayload *payload in payloads) for (MXCrashDiagnostic *crash in payload.crashDiagnostics) {
        NSDictionary *tree = [NSJSONSerialization JSONObjectWithData:crash.callStackTree.JSONRepresentation options:0 error:NULL];
        NSString *text = [NSString stringWithFormat:@"%@ ~ %@, 앱 %@\n예외 %@, 신호 %@, 이유 %@\n%@\n", payload.timeStampBegin, payload.timeStampEnd, crash.applicationVersion,
                          crash.exceptionType, crash.signal, crash.terminationReason ?: @"-", [tree isKindOfClass:NSDictionary.class] ? crashFrames(tree) : @""];
        [text writeToFile:logPath(@"gk-crash.txt") atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        NSLog(@"[app] crash report received");
    }
}
@end

// MARK: 남기기

static unsigned long long usedMemory(void) {
    task_vm_info_data_t info; mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) == KERN_SUCCESS ? info.phys_footprint >> 20 : 0;
}

/// 매 프레임 불린다. 1초 넘게 멈춘 때와 1분마다의 평균 프레임을 남긴다.
static void logFrame(void) {
    static CFTimeInterval last, since; static int frames;
    const CFTimeInterval now = CACurrentMediaTime();
    const BOOL active = UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
    if (!last || !active) { last = since = now; frames = 0; return; }
    if (now - last > 1) NSLog(@"[app] stalled for %.1f s", now - last);
    last = now; frames++;
    if (now - since < 60) return;
    NSLog(@"[app] %.0f fps, memory %llu MB, heat %ld", frames / (now - since), usedMemory(), (long)NSProcessInfo.processInfo.thermalState);
    since = now; frames = 0;
}

static void startLog(void) {
    NSFileManager *files = NSFileManager.defaultManager;
    if ([files fileExistsAtPath:logPath(@"gk-log.txt")]) {
        [files removeItemAtPath:logPath(@"gk-log-1.txt") error:NULL];
        [files moveItemAtPath:logPath(@"gk-log.txt") toPath:logPath(@"gk-log-1.txt") error:NULL];
    }
    gLogFile = fopen(logPath(@"gk-log.txt").fileSystemRepresentation, "w");
    NSLog(@"[app] start %@", [NSISO8601DateFormatter stringFromDate:NSDate.date timeZone:NSTimeZone.localTimeZone formatOptions:NSISO8601DateFormatWithInternetDateTime]);
    void (^on)(NSNotificationName, NSString *(^)(void)) = ^(NSNotificationName name, NSString *(^text)(void)) {
        [NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:nil usingBlock:^(__unused NSNotification *note) { NSLog(@"%@", text()); }];
    };
    on(UIApplicationDidEnterBackgroundNotification, ^{ return kCleanEnd; });
    on(UIApplicationWillTerminateNotification, ^{ return kCleanQuit; });
    on(UIApplicationWillEnterForegroundNotification, ^{ return @"[app] foreground"; });
    on(UIApplicationDidReceiveMemoryWarningNotification, ^{ return [NSString stringWithFormat:@"[app] low memory, using %llu MB", usedMemory()]; });
    on(NSProcessInfoThermalStateDidChangeNotification, ^{ return [NSString stringWithFormat:@"[app] heat %ld", (long)NSProcessInfo.processInfo.thermalState]; });
    static GKCrashes *crashes;
    [MXMetricManager.sharedManager addSubscriber:crashes = [GKCrashes new]];
}

// MARK: 보여 주기

static NSString *systemValue(const char *name) {
    char value[128] = ""; size_t size = sizeof value;
    return sysctlbyname(name, value, &size, NULL, 0) ? @"?" : @(value);
}

/// 사람이나 계정을 알아볼 수 있는 글자를 가린다. 번역 파일의 이름처럼 원인을 찾는 데 필요한 것은 남긴다.
static NSString *hidePrivate(NSString *text) {
    text = [text stringByReplacingOccurrencesOfString:NSHomeDirectory() withString:@"~"];
    for (NSArray<NSString *> *rule in @[@[@"/Users/[^/\\s]+", @"/Users/…"], @[@"[\\w.+-]+@[\\w-]+\\.[\\w.]+", @"(이메일)"], @[@"[0-9A-Fa-f]{8}-(?:[0-9A-Fa-f]{4}-){3}[0-9A-Fa-f]{12}", @"(ID)"],
                                        @[@"\\b(?=\\w*\\d)[A-Za-z0-9_]{28,}\\b", @"(긴 값)"]])
        text = [text stringByReplacingOccurrencesOfString:rule[0] withString:rule[1] options:NSRegularExpressionSearch range:NSMakeRange(0, text.length)];
    return text;
}

static NSString *settingsText(void) {
    NSMutableArray *lines = [NSMutableArray new];
    NSDictionary *root = [NSDictionary dictionaryWithContentsOfFile:[NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Settings.bundle/Root.plist"]];
    for (NSDictionary *item in root[@"PreferenceSpecifiers"]) {
        if (!item[@"Key"]) continue;
        if ([item[@"Type"] isEqual:@"PSTextFieldSpecifier"]) {
            [lines addObject:[NSString stringWithFormat:@"%@: %@", item[@"Title"], [NSUserDefaults.standardUserDefaults stringForKey:item[@"Key"]] ?: @"기본"]];
            continue;
        }
        const NSInteger value = [NSUserDefaults.standardUserDefaults integerForKey:item[@"Key"]];
        const NSUInteger at = [item[@"Values"] indexOfObject:@(value)];
        NSString *shown = !item[@"Values"] ? (value ? @"켬" : @"끔") : at < [item[@"Titles"] count] ? item[@"Titles"][at] : @(value).stringValue;
        [lines addObject:[NSString stringWithFormat:@"%@: %@", item[@"Title"], shown]];
    }
    return [lines componentsJoinedByString:@"\n"];
}

/// 화면 정보는 메인 스레드에서만 읽을 수 있어 먼저 만들어 둔다.
static NSString *deviceText(void) {
    NSProcessInfo *process = NSProcessInfo.processInfo;
    NSDictionary *info = NSBundle.mainBundle.infoDictionary;
    struct utsname machine; uname(&machine);
    UIScreen *screen = UIScreen.mainScreen;
    UIWindow *window = SEND(UIWindow *)(UIApplication.sharedApplication.delegate, @selector(window));
    NSString *translation = patchVersion();
    return [NSString stringWithFormat:@"게임 %@, 번역 %@, 추가 기능 %s\n기기 %@, %@\n화면 %@ @%.0fx, 최대 %ld fps, 창 %@\n메모리 %llu MB 중 %llu MB 사용, 발열 %ld, 저전력 모드 %@\n실행 방식 %@",
            info[@"CFBundleShortVersionString"], translation.length ? translation : @"?", GK_VERSION,
            process.isiOSAppOnMac ? systemValue("hw.model") : @(machine.machine), process.operatingSystemVersionString,
            NSStringFromCGSize(screen.bounds.size), screen.scale, (long)screen.maximumFramesPerSecond, NSStringFromCGSize(window.bounds.size),
            process.physicalMemory >> 20, usedMemory(), (long)process.thermalState, process.lowPowerModeEnabled ? @"켬" : @"끔",
            process.isiOSAppOnMac ? @"Mac" : getenv("LC_HOME_PATH") ? @"LiveContainer" : @"일반 설치"];
}

/// 한글패치 라이브러리는 시스템 로그에만 남기므로 이번 실행의 것을 거기서 가져온다. 몇 초 걸릴 수 있다.
static NSString *patchText(void) {
    NSMutableArray<NSString *> *lines = [NSMutableArray new];
    NSDateFormatter *clock = [NSDateFormatter new]; clock.dateFormat = @"HH:mm:ss.SSS";
    OSLogStore *store = [OSLogStore storeWithScope:OSLogStoreCurrentProcessIdentifier error:NULL];
    NSPredicate *ours = [NSPredicate predicateWithFormat:@"sender BEGINSWITH 'GakumasLocalify' OR sender BEGINSWITH 'GKStatic' OR sender BEGINSWITH 'GKScene'"];
    for (OSLogEntry *entry in [store entriesEnumeratorWithOptions:0 position:nil predicate:ours error:NULL]) {
        if (![entry isKindOfClass:OSLogEntryLog.class]) continue;
        if ([entry.composedMessage containsString:@"Internal_Log"]) continue; // 게임이 스스로 남긴 글에는 계정 정보가 있을 수 있다
        if ([entry.composedMessage hasSuffix:@"<private>"]) continue; // 내용이 가려져 쓸모가 없다
        [lines addObject:[NSString stringWithFormat:@"%@ %@", [clock stringFromDate:entry.date], entry.composedMessage]];
        if (lines.count > 600) [lines removeObjectAtIndex:300]; // 시작할 때와 최근 것을 남긴다
    }
    return [lines componentsJoinedByString:@"\n"];
}

/// 메인 스레드 밖에서 부른다.
static NSString *fullLog(NSString *device) {
    NSString *before = readLog(@"gk-log-1.txt"), *crash = readLog(@"gk-crash.txt");
    NSString *end = [before componentsSeparatedByString:@"\n"].count > 1 ? [before substringFromIndex:MAX((NSInteger)before.length - 200, 0)] : @"";
    const BOOL clean = !before.length || [end containsString:kCleanEnd] || [end containsString:kCleanQuit];
    NSMutableString *text = [NSMutableString stringWithFormat:@"== 기기 ==\n%@\n\n== 설정 ==\n%@\n\n== 이번 실행 ==\n%@\n== 한글패치 ==\n%@\n", device, settingsText(), readLog(@"gk-log.txt"), patchText()];
    if (before.length) [text appendFormat:@"\n== 지난 실행%@ ==\n%@", clean ? @"" : @"(갑자기 꺼짐)", before];
    if (crash.length) [text appendFormat:@"\n== 마지막으로 꺼진 기록 ==\n%@", crash];
    return hidePrivate(text);
}

/// 파일을 저장하거나 보내는 창을 띄운다. source는 iPad에서 창이 붙을 자리다.
static void exportFiles(NSArray<NSURL *> *files, UIViewController *from, id source) {
    UIViewController *sheet;
    if (NSProcessInfo.processInfo.isiOSAppOnMac) sheet = [[UIDocumentPickerViewController alloc] initForExportingURLs:files asCopy:YES]; // Mac의 공유 메뉴에는 파일로 저장이 없다
    else {
        sheet = [[UIActivityViewController alloc] initWithActivityItems:files applicationActivities:nil];
        if ([source isKindOfClass:UIBarButtonItem.class]) sheet.popoverPresentationController.barButtonItem = source;
        else { sheet.popoverPresentationController.sourceView = source; sheet.popoverPresentationController.sourceRect = [source bounds]; }
    }
    [from presentViewController:sheet animated:YES completion:nil];
}

@interface GKLogView : UIViewController
@property (nonatomic) UITextView *text;
@end
@implementation GKLogView
- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"로그";
    self.view.backgroundColor = UIColor.systemBackgroundColor;
    self.text = [[UITextView alloc] initWithFrame:self.view.bounds];
    self.text.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.text.editable = NO;
    self.text.alwaysBounceVertical = YES;
    self.text.textContainerInset = UIEdgeInsetsMake(12, 12, 24, 12);
    self.text.adjustsFontForContentSizeCategory = YES;
    self.text.font = [[UIFontMetrics metricsForTextStyle:UIFontTextStyleFootnote] scaledFontForFont:[UIFont monospacedSystemFontOfSize:12 weight:UIFontWeightRegular]];
    self.text.text = @"로그를 모으고 있습니다…";
    [self.view addSubview:self.text];
    if (self.navigationController.viewControllers.firstObject == self)
        self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemClose target:self action:@selector(close)];
    NSString *device = deviceText();
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString *log = fullLog(device);
        dispatch_async(dispatch_get_main_queue(), ^{
            self.text.text = log;
            UIBarButtonItem *share = [[UIBarButtonItem alloc] initWithTitle:@"내보내기" style:UIBarButtonItemStylePlain target:self action:@selector(share:)];
            UIBarButtonItem *copy = [[UIBarButtonItem alloc] initWithTitle:@"복사" style:UIBarButtonItemStylePlain target:self action:@selector(copyAll:)];
            self.navigationItem.rightBarButtonItems = @[share, copy];
            NSLog(@"[GKMacFix] log opened, %lu characters", (unsigned long)log.length);
        });
    });
}
- (void)close { [self dismissViewControllerAnimated:YES completion:nil]; }
- (void)copyAll:(UIBarButtonItem *)item {
    UIPasteboard.generalPasteboard.string = self.text.text;
    item.title = @"복사했습니다";
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ item.title = @"복사"; });
}
- (void)share:(UIBarButtonItem *)item {
    NSDateFormatter *day = [NSDateFormatter new]; day.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"]; day.dateFormat = @"yyyyMMdd-HHmm";
    NSURL *file = [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingFormat:@"gkms-log-%@.txt", [day stringFromDate:NSDate.date]]];
    if (![self.text.text writeToURL:file atomically:YES encoding:NSUTF8StringEncoding error:NULL]) return;
    exportFiles(@[file], self, item);
}
@end

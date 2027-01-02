// 한글패치 설정: 마스터DB 번역, 번역 데이터를 받는 주소, 번역을 만드는 사람을 위한 기능. PC판(DMM) 한글패치의 설정과 같은 일을 한다.
// PC판의 글꼴 바꾸기는 끄면 한글이 모두 깨져서 넣지 않았다.
//
// 한글패치는 켤 때마다 정해진 주소에서 최신 번역을 확인하고, 버전이 지금 것과 다르면 받을지 묻는다. 주소를 바꾸거나 확인을 꺼 두면
// 한글패치가 그 주소를 만드는 순간에 끼어들어 배포 정보를 대신 건넨다. 묻고, 받고, 푸는 일은 한글패치가 그대로 한다.
// 주소를 바꾸지 않았으면 아무것도 바꾸지 않는다.
#import <dlfcn.h>
#import <mach-o/dyld.h>

static NSString *const kMasterKey = @"GKMacFix.masterTrans", *const kUpdateKey = @"GKMacFix.patchUpdate", *const kAddressKey = @"GKMacFix.patchURL";
static NSString *const kTextTestKey = @"GKMacFix.textTest", *const kTextExportKey = @"GKMacFix.textExport", *const kTextExportedKey = @"GKMacFix.textExported"; // PC판의 Text Hook Test Mode, Export Text
static NSString *const kUpdateOnceKey = @"GKMacFix.patchUpdateOnce"; // 확인을 꺼 두었어도 다음에 켤 때 한 번은 확인한다
static NSString *const kSourceKey = @"GKMacFix.patchSource";         // 지금 있는 번역을 받은 주소. 없으면 기본 주소다
/// 한글패치에 적혀 있는 주소. 이 글자를 그대로 찾으므로 한글패치와 같아야 한다.
static NSString *const kPatchAddress = @"https://api.github.com/repos/pinisok/GakumasTranslationDataKor/releases/latest";

static NSString *trimmed(NSString *text) { return [text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] ?: @""; }
static BOOL isArchive(NSURL *url) { return [url.pathExtension.lowercaseString isEqual:@"zip"]; }

/// 적은 주소를 실제로 확인할 주소로 바꾼다. 비어 있으면 기본 주소, GitHub 저장소나 배포 페이지의 주소면 그 저장소의 배포 정보 주소가 된다. 쓸 수 없으면 nil.
static NSURL *addressFrom(NSString *text) {
    text = trimmed(text);
    NSURLComponents *url = [NSURLComponents componentsWithString:text.length ? text : kPatchAddress];
    if (![url.scheme.lowercaseString isEqual:@"https"] || !url.host.length) return nil;
    NSMutableArray<NSString *> *path = [[url.percentEncodedPath componentsSeparatedByString:@"/"] mutableCopy];
    [path removeObject:@""];
    if (![@[@"github.com", @"www.github.com"] containsObject:url.host.lowercaseString] || isArchive(url.URL) || path.count < 2) return url.URL;
    NSString *repo = [path[1] hasSuffix:@".git"] ? path[1].stringByDeletingPathExtension : path[1];
    NSString *which = path.count > 4 && [path[2] isEqual:@"releases"] && [path[3] isEqual:@"tag"] ? [@"tags/" stringByAppendingString:path[4]] : @"latest";
    return [NSURLComponents componentsWithString:[NSString stringWithFormat:@"https://api.github.com/repos/%@/%@/releases/%@", path[0], repo, which]].URL;
}
static NSURL *chosenAddress(void) { return addressFrom([NSUserDefaults.standardUserDefaults stringForKey:kAddressKey]); }
static NSString *installedFrom(void) { return [NSUserDefaults.standardUserDefaults stringForKey:kSourceKey] ?: kPatchAddress; }

/// ZIP 파일만 있는 주소에는 버전이 없으므로 파일이 올라온 때를 버전으로 쓴다.
static NSString *archiveVersion(NSHTTPURLResponse *response) {
    NSDateFormatter *format = [NSDateFormatter new];
    format.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    format.timeZone = [NSTimeZone timeZoneForSecondsFromGMT:0];
    format.dateFormat = @"EEE, dd MMM yyyy HH:mm:ss zzz";
    NSDate *date = [format dateFromString:[response valueForHTTPHeaderField:@"Last-Modified"] ?: @""];
    format.dateFormat = @"yyyyMMdd_HHmmss";
    if (date) return [format stringFromDate:date];
    NSString *mark = [response valueForHTTPHeaderField:@"ETag"];
    return mark.length ? [mark stringByReplacingOccurrencesOfString:@"\"" withString:@""] : [NSString stringWithFormat:@"%lld", response.expectedContentLength];
}

/// 배포 정보를 받아 한글패치가 읽는 모양으로 건넨다. 실패하면 이유를 건넨다. done은 다른 스레드에서 불린다.
static void fetchRelease(NSURL *address, void (^done)(NSDictionary *release, NSString *why)) {
    const BOOL archive = isArchive(address);
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:address cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:15];
    if (archive) request.HTTPMethod = @"HEAD";
    [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        if (error || ![response isKindOfClass:NSHTTPURLResponse.class]) { done(nil, @"연결하지 못했습니다. 인터넷 연결과 주소를 확인하세요."); return; }
        NSHTTPURLResponse *http = (NSHTTPURLResponse *)response;
        if (http.statusCode == 403 || http.statusCode == 429) { done(nil, @"지금은 이 주소에서 확인할 수 없습니다. 잠시 뒤 다시 시도하세요."); return; }
        if (http.statusCode != 200) { done(nil, [NSString stringWithFormat:@"주소에서 번역을 찾지 못했습니다(%ld). 주소를 확인하세요.", (long)http.statusCode]); return; }
        if (archive) { done(@{@"tag_name": archiveVersion(http), @"assets": @[@{@"name": @"translation.zip", @"browser_download_url": address.absoluteString}]}, nil); return; }
        NSDictionary *release = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
        if ([release isKindOfClass:NSDictionary.class] && [release[@"tag_name"] isKindOfClass:NSString.class] && trimmed(release[@"tag_name"]).length && [release[@"assets"] isKindOfClass:NSArray.class])
            for (NSDictionary *asset in release[@"assets"])
                if ([asset isKindOfClass:NSDictionary.class] && [asset[@"name"] isKindOfClass:NSString.class] && [asset[@"name"] hasSuffix:@".zip"]) { done(release, nil); return; }
        done(nil, @"이 주소에는 번역 파일(ZIP)이 없습니다. 주소를 확인하세요.");
    }] resume];
}

// MARK: 켤 때의 업데이트 확인

static NSString *gFrom, *gNewVersion; // 이번에 받는 주소와, 받은 뒤에 적을 버전
static BOOL (*gUnzip)(id, SEL, NSString *, NSString *, BOOL, NSString *, NSError **);
static NSURL *(*gMakeURL)(id, SEL, NSString *);

/// 한글패치는 ZIP 안의 version.txt를 버전으로 믿는다. 다른 곳의 ZIP에는 없거나 다를 수 있어서, 켤 때마다 다시 묻지 않게 받은 버전을 적는다.
static BOOL unzip(id self, SEL _cmd, NSString *file, NSString *folder, BOOL overwrite, NSString *password, NSError **error) {
    const BOOL done = gUnzip(self, _cmd, file, folder, overwrite, password, error);
    if (!done || ![folder.stringByStandardizingPath isEqual:patchPath(@"").stringByStandardizingPath]) return done;
    if (gNewVersion) [gNewVersion writeToFile:patchPath(@"version.txt") atomically:YES encoding:NSUTF8StringEncoding error:NULL];
    [NSUserDefaults.standardUserDefaults setObject:gFrom forKey:kSourceKey];
    NSLog(@"[GKMacFix] translation %@ from %@", patchVersion(), gFrom);
    return done;
}

/// 주소를 바꾼 뒤에는 버전 이름이 우연히 같아도 받아야 하므로, 지금 번역이 다른 곳에서 받은 것이면 버전 뒤에 적어 둔다.
static void markSource(BOOL elsewhere) {
    static NSString *const kMark = @" (다른 주소)";
    NSString *now = patchVersion(), *plain = [now stringByReplacingOccurrencesOfString:kMark withString:@""];
    NSString *text = elsewhere && plain.length ? [plain stringByAppendingString:kMark] : plain;
    if (![text isEqual:now]) [text writeToFile:patchPath(@"version.txt") atomically:YES encoding:NSUTF8StringEncoding error:NULL];
}

static NSURL *releaseFile(NSDictionary *release) {
    NSURL *file = [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:@"gk-release.json"]];
    [[NSJSONSerialization dataWithJSONObject:release options:0 error:NULL] writeToURL:file atomically:YES];
    return file;
}

static NSURL *makeURL(id self, SEL _cmd, NSString *text) {
    if (![text isEqual:kPatchAddress]) return gMakeURL(self, _cmd, text);
    method_setImplementation(class_getClassMethod(NSURL.class, @selector(URLWithString:)), (IMP)gMakeURL); // 켤 때 한 번만 필요하다
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    const BOOL check = [defaults boolForKey:kUpdateKey] || [defaults boolForKey:kUpdateOnceKey];
    [defaults removeObjectForKey:kUpdateOnceKey];
    NSDictionary *same = @{@"tag_name": patchVersion()}; // 지금 버전이 최신이라고 알리면 묻지 않고 넘어간다
    if (!check) { NSLog(@"[GKMacFix] translation check off"); return releaseFile(same); }

    NSURL *address = chosenAddress();
    if (!address) { NSLog(@"[GKMacFix] translation address unusable"); return releaseFile(same); }
    gFrom = address.absoluteString;
    const BOOL moved = ![gFrom isEqual:installedFrom()];
    Method method = class_getClassMethod(NSClassFromString(@"SSZipArchive"), NSSelectorFromString(@"unzipFileAtPath:toDestination:overwrite:password:error:"));
    if (method && !gUnzip) gUnzip = (void *)method_setImplementation(method, (IMP)unzip);
    if ([gFrom isEqual:kPatchAddress]) { markSource(moved); return gMakeURL(self, _cmd, text); }

    __block NSDictionary *found; __block NSString *reason = @"timeout";
    dispatch_semaphore_t finished = dispatch_semaphore_create(0);
    fetchRelease(address, ^(NSDictionary *release, NSString *why) { found = release; reason = why; dispatch_semaphore_signal(finished); });
    const CFTimeInterval limit = CACurrentMediaTime() + 20;
    BOOL ready = NO;
    while (!(ready = !dispatch_semaphore_wait(finished, DISPATCH_TIME_NOW)) && CACurrentMediaTime() < limit)
        if (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false) == kCFRunLoopRunFinished) usleep(50000); // 한글패치처럼 기다리는 동안 화면을 멈추지 않는다
    if (!ready || !found) { NSLog(@"[GKMacFix] translation check failed: %@", ready ? reason : @"timeout"); return releaseFile(same); }
    markSource(moved);
    gNewVersion = trimmed(found[@"tag_name"]);
    NSLog(@"[GKMacFix] translation latest %@ at %@", gNewVersion, gFrom);
    return releaseFile(found);
}

/// 한글패치가 확인을 시작하기 전에 불러야 한다.
static void startTranslation(void) {
    [NSUserDefaults.standardUserDefaults registerDefaults:@{kMasterKey: @YES, kUpdateKey: @YES}];
    gMakeURL = (void *)method_setImplementation(class_getClassMethod(NSURL.class, @selector(URLWithString:)), (IMP)makeURL);
}

// MARK: 한글패치가 가진 설정값

/// 한글패치가 밖에 드러낸 설정값의 자리. LiveContainer에서는 전체에서 찾을 수 없어 한글패치 라이브러리를 직접 연다.
static void *patchValue(const char *name) {
    static void *library;
    for (uint32_t i = 0; !library && i < _dyld_image_count(); i++) {
        const char *path = _dyld_get_image_name(i), *file = path ? strrchr(path, '/') : NULL;
        if (file && !strncmp(file + 1, "GakumasLocalify", 15)) library = dlopen(path, RTLD_LAZY | RTLD_NOLOAD);
    }
    return library ? dlsym(library, name) : NULL;
}

/// 한글패치가 자기 설정을 읽은 뒤에 우리 값을 쓴다. 아직 읽지 않았으면 NO. 한글패치는 글이 나올 때마다 이 값을 다시 본다.
static BOOL applyTranslation(void) {
    static volatile uint8_t *ready;
    if (!ready) ready = patchValue("_ZN12GakumasLocal6Config12isConfigInitE"); // 한글패치 라이브러리는 게임보다 늦게 열리기도 한다
    if (!ready || !*ready) return NO;
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    volatile uint8_t *master = patchValue("_ZN12GakumasLocal6Config14useMasterTransE"), *test = patchValue("_ZN12GakumasLocal6Config8textTestE"), *export = patchValue("_ZN12GakumasLocal6Config8dumpTextE");
    if (master) *master = [defaults boolForKey:kMasterKey];
    if (test) *test = [defaults boolForKey:kTextTestKey];
    if (export) *export = [defaults boolForKey:kTextExportKey];
    if (!master || !test || !export) NSLog(@"[GKMacFix] some patch settings unavailable");
    return YES;
}

/// 내보낸 글이 쌓인 파일. 한글패치가 번역이 없는 글을 찾을 때마다 여기에 적는다.
static NSArray<NSURL *> *exportedTexts(void) {
    NSMutableArray *found = [NSMutableArray new];
    NSURL *folder = [NSURL fileURLWithPath:patchPath(@"dump-files")];
    for (NSURL *file in [NSFileManager.defaultManager enumeratorAtURL:folder includingPropertiesForKeys:nil options:NSDirectoryEnumerationSkipsHiddenFiles errorHandler:nil])
        if ([file.pathExtension isEqual:@"json"] && [NSData dataWithContentsOfURL:file].length > 2) [found addObject:file]; // "{}"는 빈 파일
    return found;
}

/// "텍스트 내보내기"를 켠 적이 있는지. 한글패치는 꺼 두어도 파일을 조금 만들기 때문에, 파일이 있는지로는 알 수 없다.
static BOOL usesTextExport(void) {
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    if ([defaults boolForKey:kTextExportKey] && ![defaults boolForKey:kTextExportedKey]) [defaults setBool:YES forKey:kTextExportedKey];
    return [defaults boolForKey:kTextExportedKey];
}

/// 게임 데이터는 타이틀 화면을 지나며 읽히므로, 한글패치가 준비된 바로 다음 프레임에 쓰면 늦지 않는다.
@interface GKTranslationWait : NSObject
@end
@implementation GKTranslationWait
- (void)tick:(CADisplayLink *)link {
    if (!applyTranslation()) return;
    [link invalidate];
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    NSLog(@"[GKMacFix] master data %d, text test %d, text export %d", [defaults boolForKey:kMasterKey], [defaults boolForKey:kTextTestKey], [defaults boolForKey:kTextExportKey]);
    [NSNotificationCenter.defaultCenter addObserverForName:NSUserDefaultsDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(__unused NSNotification *note) { applyTranslation(); }];
}
@end
static void waitForTranslation(void) {
    [[CADisplayLink displayLinkWithTarget:[GKTranslationWait new] selector:@selector(tick:)] addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}

// MARK: 업데이트 확인

static UIViewController *topController(void) {
    UIViewController *top = SEND(UIWindow *)(UIApplication.sharedApplication.delegate, @selector(window)).rootViewController;
    while (top.presentedViewController && !top.presentedViewController.isBeingDismissed) top = top.presentedViewController;
    return top;
}
static void tell(NSString *title, NSString *message) {
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"확인" style:UIAlertActionStyleDefault handler:nil]];
    [topController() presentViewController:alert animated:YES completion:nil];
}

static NSString *const kBadAddress = @"https://로 시작하는 주소를 입력하세요.";

/// 새 번역이 있는지 확인해 알린다. 받는 일은 게임을 다시 켤 때 한글패치가 한다.
static void checkTranslation(void (^finished)(void)) {
    NSURL *address = chosenAddress();
    if (!address) { if (finished) finished(); tell(@"주소가 올바르지 않습니다", kBadAddress); return; }
    fetchRelease(address, ^(NSDictionary *release, NSString *why) { dispatch_async(dispatch_get_main_queue(), ^{
        if (finished) finished();
        NSString *latest = trimmed(release[@"tag_name"]), *now = patchVersion();
        NSLog(@"[GKMacFix] translation now %@, latest %@ %@", now, latest, why ?: @"");
        if (!release) { tell(@"업데이트를 확인하지 못했습니다", why); return; }
        const BOOL same = [address.absoluteString isEqual:installedFrom()];
        if (same && [latest isEqual:now]) { tell(@"최신 버전입니다", [@"번역 버전 " stringByAppendingString:now]); return; }
        [NSUserDefaults.standardUserDefaults setBool:YES forKey:kUpdateOnceKey];
        // 바꾼 주소의 번역은 더 오래된 것일 수도 있다
        if (!now.length) now = @"없음";
        if (same) tell(@"업데이트가 있습니다", [NSString stringWithFormat:@"현재 버전 %@\n최신 버전 %@\n\n게임을 다시 시작하면 업데이트할 수 있습니다.", now, latest]);
        else tell(@"번역을 찾았습니다", [NSString stringWithFormat:@"현재 버전 %@\n이 주소의 버전 %@\n\n게임을 다시 시작하면 이 번역으로 바꿀 수 있습니다.", now, latest]);
    }); });
}

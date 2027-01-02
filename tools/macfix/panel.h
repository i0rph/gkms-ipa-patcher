// 게임 안 설정창. 볼륨 위·아래 버튼을 함께 누르면 열리고, 다시 누르면 닫힌다. Mac에서는 메뉴 막대의 "설정…"을 쓴다.
//
// 항목은 앱에 들어 있는 Settings.bundle/Root.plist를 그대로 읽어 만든다. 설정 앱과 같은 값을 쓰므로 어느 쪽에서 바꿔도 같다.

static NSString *const kSaveTexts = @"텍스트 파일 저장";

@interface GKPanel : UINavigationController
@end
@implementation GKPanel
- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
    // 전체 화면으로 뜨더라도 게임 화면의 방향을 바꾸지 않는다.
    UIViewController *game = self.presentingViewController;
    return game ? game.supportedInterfaceOrientations : [super supportedInterfaceOrientations];
}
// 게임은 상태 막대를 숨긴다. iPad에서 시트를 크게 펼쳤을 때 여기서 보이게 하면 화면 여백이 끝없이 다시 계산되어,
// 게임이 느려지다가 iPadOS가 앱을 끝낸다.
- (BOOL)prefersStatusBarHidden { return YES; }
- (UIViewController *)childViewControllerForStatusBarHidden { return nil; }
@end

@interface GKSettings : UITableViewController
@property (nonatomic) NSMutableArray<NSDictionary *> *groups; // {title, items}
@end
@implementation GKSettings
- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"추가 설정";
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone target:self action:@selector(close)];
    self.tableView.backgroundColor = UIColor.systemGroupedBackgroundColor; // 뒤의 게임 화면이 비치면 글을 읽기 어렵다
    self.groups = [NSMutableArray new];
    NSString *path = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Settings.bundle/Root.plist"];
    for (NSDictionary *item in [NSDictionary dictionaryWithContentsOfFile:path][@"PreferenceSpecifiers"]) {
        if ([item[@"Type"] isEqual:@"PSGroupSpecifier"]) [self.groups addObject:@{@"title": item[@"Title"] ?: @"", @"items": [NSMutableArray new]}];
        else [self.groups.lastObject[@"items"] addObject:item];
    }
    for (NSDictionary *group in self.groups) {
        NSArray *keys = [group[@"items"] valueForKey:@"Key"];
        if ([keys containsObject:kAddressKey]) [group[@"items"] addObject:@{@"Title": @"업데이트 확인", @"Action": @"checkNow:"}];
        if ([keys containsObject:kTextExportKey] && usesTextExport() && exportedTexts().count) [group[@"items"] addObject:@{@"Title": kSaveTexts, @"Action": @"saveTexts:"}];
    }
    [self.groups addObject:@{@"title": @"", @"items": @[@{@"Title": @"로그 보기", @"Action": @"showLog:"}]}];
    [self.groups filterUsingPredicate:[NSPredicate predicateWithFormat:@"items.@count > 0"]];
}
- (void)close { [self dismissViewControllerAnimated:YES completion:nil]; }

- (NSInteger)numberOfSectionsInTableView:(__unused UITableView *)table { return (NSInteger)self.groups.count; }
- (NSInteger)tableView:(__unused UITableView *)table numberOfRowsInSection:(NSInteger)section { return (NSInteger)[self.groups[(NSUInteger)section][@"items"] count]; }
- (NSString *)tableView:(__unused UITableView *)table titleForHeaderInSection:(NSInteger)section { return self.groups[(NSUInteger)section][@"title"]; }

- (NSDictionary *)itemAt:(NSIndexPath *)index { return self.groups[(NSUInteger)index.section][@"items"][(NSUInteger)index.row]; }
/// 누르면 무언가 열리는 줄이면 부를 메서드. 스위치와 선택 단추가 있는 줄이면 nil.
- (SEL)actionAt:(NSIndexPath *)index {
    NSDictionary *item = [self itemAt:index];
    return [item[@"Type"] isEqual:@"PSTextFieldSpecifier"] ? @selector(editText:) : item[@"Action"] ? NSSelectorFromString(item[@"Action"]) : nil;
}
- (NSIndexPath *)tableView:(__unused UITableView *)table willSelectRowAtIndexPath:(NSIndexPath *)index { return [self actionAt:index] ? index : nil; }
- (void)tableView:(UITableView *)table didSelectRowAtIndexPath:(NSIndexPath *)index {
    [table deselectRowAtIndexPath:index animated:YES];
    SEND(void, NSIndexPath *)(self, [self actionAt:index], index);
}

- (void)showLog:(__unused NSIndexPath *)index { [self.navigationController pushViewController:[GKLogView new] animated:YES]; }

- (void)saveTexts:(NSIndexPath *)index { exportFiles(exportedTexts(), self, [self.tableView cellForRowAtIndexPath:index]); }

- (void)checkNow:(NSIndexPath *)index {
    UITableViewCell *cell = [self.tableView cellForRowAtIndexPath:index];
    cell.textLabel.text = @"확인하는 중…";
    cell.userInteractionEnabled = NO;
    checkTranslation(^{ [self.tableView reloadRowsAtIndexPaths:@[index] withRowAnimation:UITableViewRowAnimationNone]; });
}

/// 주소를 고친다. 저장하면 그 주소에 번역이 있는지 바로 확인한다.
- (void)editText:(NSIndexPath *)index {
    NSDictionary *item = [self itemAt:index];
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:item[@"Title"] message:nil preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField *field) {
        NSString *now = [defaults stringForKey:item[@"Key"]];
        field.text = now.length ? now : item[@"DefaultValue"];
        field.keyboardType = UIKeyboardTypeURL;
        field.autocapitalizationType = UITextAutocapitalizationTypeNone;
        field.autocorrectionType = UITextAutocorrectionTypeNo;
        field.clearButtonMode = UITextFieldViewModeWhileEditing;
        field.accessibilityLabel = item[@"Title"];
    }];
    void (^save)(NSString *) = ^(NSString *text) {
        if (!addressFrom(text)) { tell(@"주소가 올바르지 않습니다", kBadAddress); return; }
        if (trimmed(text).length && ![trimmed(text) isEqual:item[@"DefaultValue"]]) [defaults setObject:trimmed(text) forKey:item[@"Key"]];
        else [defaults removeObjectForKey:item[@"Key"]];
        [self.tableView reloadRowsAtIndexPaths:@[index] withRowAnimation:UITableViewRowAnimationNone];
        checkTranslation(nil);
    };
    __weak UIAlertController *shown = alert;
    [alert addAction:[UIAlertAction actionWithTitle:@"저장" style:UIAlertActionStyleDefault handler:^(__unused UIAlertAction *action) { save(shown.textFields.firstObject.text); }]];
    [alert addAction:[UIAlertAction actionWithTitle:@"기본 주소로 복원" style:UIAlertActionStyleDefault handler:^(__unused UIAlertAction *action) { save(@""); }]];
    [alert addAction:[UIAlertAction actionWithTitle:@"취소" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:alert animated:YES completion:nil];
}

- (UITableViewCell *)tableView:(__unused UITableView *)table cellForRowAtIndexPath:(NSIndexPath *)index {
    NSDictionary *item = [self itemAt:index];
    NSString *key = item[@"Key"];
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    const BOOL text = [item[@"Type"] isEqual:@"PSTextFieldSpecifier"];
    UITableViewCell *cell = [[UITableViewCell alloc] initWithStyle:text ? UITableViewCellStyleSubtitle : UITableViewCellStyleDefault reuseIdentifier:nil];
    cell.textLabel.text = item[@"Title"];
    cell.textLabel.numberOfLines = 0;
    if (text) {
        NSString *now = [defaults stringForKey:key];
        cell.detailTextLabel.text = now.length ? now : item[@"DefaultValue"];
        cell.detailTextLabel.numberOfLines = 0;
        cell.detailTextLabel.textColor = UIColor.secondaryLabelColor;
    }
    if (!key || text) { cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator; cell.accessibilityTraits |= UIAccessibilityTraitButton; return cell; }
    cell.selectionStyle = UITableViewCellSelectionStyleNone;
    if ([item[@"Type"] isEqual:@"PSToggleSwitchSpecifier"]) {
        UISwitch *control = [UISwitch new];
        control.on = [defaults boolForKey:key];
        control.accessibilityLabel = item[@"Title"];
        [control addAction:[UIAction actionWithHandler:^(UIAction *action) { [defaults setBool:((UISwitch *)action.sender).on forKey:key]; }] forControlEvents:UIControlEventValueChanged];
        cell.accessoryView = control;
        return cell;
    }
    NSArray<NSNumber *> *values = item[@"Values"];
    NSInteger now = [defaults integerForKey:key];
    UIButton *button = [UIButton buttonWithType:UIButtonTypeSystem];
    NSMutableArray *options = [NSMutableArray new];
    for (NSUInteger i = 0; i < values.count; i++) {
        NSInteger value = values[i].integerValue;
        if ([key isEqual:kFrameRateKey] && value > UIScreen.mainScreen.maximumFramesPerSecond) continue; // 화면이 낼 수 없는 프레임
        UIAction *option = [UIAction actionWithTitle:item[@"Titles"][i] image:nil identifier:nil handler:^(__unused UIAction *action) {
            [defaults setInteger:value forKey:key];
            [self.tableView reloadRowsAtIndexPaths:@[index] withRowAnimation:UITableViewRowAnimationNone];
        }];
        option.state = value == now ? UIMenuElementStateOn : UIMenuElementStateOff;
        if (value == now) [button setTitle:item[@"Titles"][i] forState:UIControlStateNormal];
        [options addObject:option];
    }
    button.menu = [UIMenu menuWithChildren:options];
    button.showsMenuAsPrimaryAction = YES;
    button.titleLabel.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    button.accessibilityLabel = [NSString stringWithFormat:@"%@, %@", item[@"Title"], button.currentTitle ?: @""];
    [button setImage:[UIImage systemImageNamed:@"chevron.up.chevron.down"] forState:UIControlStateNormal];
    [button setPreferredSymbolConfiguration:[UIImageSymbolConfiguration configurationWithTextStyle:UIFontTextStyleFootnote] forImageInState:UIControlStateNormal];
    button.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft; // 화살표를 글자 뒤에 둔다
    [button sizeToFit];
    button.frame = CGRectMake(0, 0, button.frame.size.width + 8, 44);
    cell.accessoryView = button;
    return cell;
}
@end

static __weak GKPanel *gPanel;

static void showPanel(UIViewController *first) {
    UIViewController *top = SEND(UIWindow *)(UIApplication.sharedApplication.delegate, @selector(window)).rootViewController;
    while (top.presentedViewController) top = top.presentedViewController;
    if (!top || top.isBeingDismissed || [top isKindOfClass:UIAlertController.class]) return;
    GKPanel *panel = [[GKPanel alloc] initWithRootViewController:first];
    panel.view.tintColor = [UIColor colorWithDynamicProvider:^(UITraitCollection *traits) {
        return traits.userInterfaceStyle == UIUserInterfaceStyleDark ? UIColor.systemOrangeColor : [UIColor colorWithRed:0.76 green:0.35 blue:0 alpha:1];
    }];
    panel.modalPresentationStyle = UIModalPresentationPageSheet;
    UISheetPresentationController *sheet = panel.sheetPresentationController;
    sheet.detents = @[UISheetPresentationControllerDetent.mediumDetent, UISheetPresentationControllerDetent.largeDetent];
    sheet.prefersGrabberVisible = YES;
    sheet.prefersEdgeAttachedInCompactHeight = YES; // 라이브처럼 가로일 때도 시트로 띄운다
    sheet.widthFollowsPreferredContentSizeWhenEdgeAttached = YES;
    [top presentViewController:panel animated:YES completion:nil];
    gPanel = panel;
    NSLog(@"[GKMacFix] panel");
}

static void togglePanel(void) {
    if (gPanel.presentingViewController) [gPanel dismissViewControllerAnimated:YES completion:nil];
    else showPanel([[GKSettings alloc] initWithStyle:UITableViewStyleInsetGrouped]);
}

// MARK: Mac의 메뉴 막대

/// Mac의 "설정…" 창에는 단추를 넣을 수 없어서, 그 아래에 "번역 업데이트 확인…", "로그 보기…", "텍스트 파일 저장…"을 둔다.
static void (*gBuildMenu)(id, SEL, id<UIMenuBuilder>);
static void buildMenu(id self, SEL _cmd, id<UIMenuBuilder> builder) {
    gBuildMenu(self, _cmd, builder);
    if (builder.system != UIMenuSystem.mainSystem || ![builder menuForIdentifier:UIMenuPreferences]) return;
    UIAction *check = [UIAction actionWithTitle:@"번역 업데이트 확인…" image:nil identifier:@"GKCheckTranslation" handler:^(__unused UIAction *action) { checkTranslation(nil); }];
    UIAction *command = [UIAction actionWithTitle:@"로그 보기…" image:nil identifier:@"GKShowLog" handler:^(__unused UIAction *action) {
        if (!gPanel.presentingViewController) showPanel([GKLogView new]);
    }];
    NSMutableArray *items = [@[check, command] mutableCopy];
    if (usesTextExport())
        [items addObject:[UIAction actionWithTitle:[kSaveTexts stringByAppendingString:@"…"] image:nil identifier:@"GKSaveTexts" handler:^(__unused UIAction *action) {
            if (exportedTexts().count) exportFiles(exportedTexts(), topController(), nil);
            else tell(@"내보낸 텍스트가 없습니다", @"번역되지 않은 텍스트가 화면에 나오면 저장할 수 있습니다.");
        }]];
    [builder insertSiblingMenu:[UIMenu menuWithTitle:@"" image:nil identifier:@"GKLog" options:UIMenuOptionsDisplayInline children:items] afterMenuForIdentifier:UIMenuPreferences];
}
static void startLogMenu(void) {
    if (!NSProcessInfo.processInfo.isiOSAppOnMac) return;
    Class app = UIApplication.sharedApplication.class;
    Method method = class_getInstanceMethod(app, @selector(buildMenuWithBuilder:));
    gBuildMenu = (void *)method_getImplementation(method);
    if (!class_addMethod(app, @selector(buildMenuWithBuilder:), (IMP)buildMenu, method_getTypeEncoding(method))) method_setImplementation(method, (IMP)buildMenu);
    [UIMenuSystem.mainSystem setNeedsRebuild];
    __block BOOL shown = usesTextExport();
    [NSNotificationCenter.defaultCenter addObserverForName:NSUserDefaultsDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(__unused NSNotification *note) {
        const BOOL now = usesTextExport();
        if (now != shown) { shown = now; [UIMenuSystem.mainSystem setNeedsRebuild]; }
    }];
}

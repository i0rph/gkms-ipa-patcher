// gkms-local(https://git.chinosk6.cn/chinosk/gkms-local, GPL-3.0)의 기능을 iOS로 옮긴 것.
// GKMacFix가 게임의 프레임마다 GKExtrasFrame을 부른다. 설정은 GKMacFix의 설정창과 같은 곳(NSUserDefaults)에 저장된다.
#include "Runtime.h"
#include "gkms-local/HomeVoiceSubtitle.hpp"
#include "gkms-local/ExchangePieceBadge.inl"
#include "gkms-local/CardListBadges.inl"
#include "gkms-local/ProduceBgm.inl"
#include "gkms-local/Unlock.inl"
#import <UIKit/UIKit.h>
#include "gkms-local/Wide.inl"
#include "gkms-local/Textures.inl"
#include "FreeCamera.inl"

using namespace GakumasLocal;

static std::atomic_bool gChanged{true};
static HookInstaller gInstaller;
static bool gFreeCamera, gVoiceText;

static void ReadSettings() {
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    auto on = [&](NSString* name) { return bool([d boolForKey:[@"GKExtras." stringByAppendingString:name]]); };
    Config::exchangeCardBadges = on(@"badges");
    Config::unlockAllLiveCostume = on(@"costumes");
    Config::unlockAllLive = on(@"lives");
    Config::produceBgmPicker = on(@"produceBgm");
    gFreeCamera = on(@"freeCamera");
}

// MARK: 음성 자막. 한글패치에 자막 파일(home_voice_subtitles.json)이 들어 있을 때만 켠다.

using VoidFn = void (*)(void*, void*);
static VoidFn gDialogueStart, gDialogueStop;
static void DialogueStart(void* self, void* method) { HomeVoiceSubtitle::NativeDialogue(self, true); gDialogueStart(self, method); }
static void DialogueStop(void* self, void* method) { gDialogueStop(self, method); HomeVoiceSubtitle::NativeDialogue(self, false); }

static void InstallVoiceText() {
    namespace vm = HomeVoiceSubtitle;
    std::error_code ec;
    if (!std::filesystem::exists(Local::GetBasePath() / "local-files/genericTrans/lyrics/home_voice_subtitles.json", ec)) return;
    Config::bubbleSubtitles = true;
    vm::Install(&gInstaller);
    auto engine = vm::Class("ADV.Runtime.dll", "Campus.ADV", "ADVEngine");
    vm::InstallOne(&gInstaller, engine, "OnPlay", 0, DialogueStart, gDialogueStart);
    vm::InstallOne(&gInstaller, engine, "OnStop", 0, DialogueStop, gDialogueStop);
    gVoiceText = true;
}

// MARK: 서버 응답. 프로듀스 음악은 어느 프로듀스에 고른 것인지 알아야 한다.

struct Span { void* data; int64_t length; };
using MergeFn = void (*)(void*, Span, bool, void*, void*);
static MergeFn gMerge;
static void Merge(void* message, Span span, bool discard, void* registry, void* method) {
    gMerge(message, span, discard, registry, method);
    if (!message) return; // 다른 스레드에서도 불린다. RunEvent는 그래도 안전하다
    auto klass = Il2cppUtils::get_class_from_instance(message);
    if (!strcmp(klass->namespaze, "Campus.Common.Proto.Client.Api")) ProduceBgm::RunEvent(message, klass->name);
}

static void Install() {
    namespace vm = HomeVoiceSubtitle;
    gInstaller.localizationFilesDir = Local::GetBasePath().string();
    vm::RuntimeInstaller() = &gInstaller;
    vm::BindGcRuntime();
    ExchangePieceBadge::Install(&gInstaller);
    CardListBadges::Install(&gInstaller);
    ProduceBgm::Install(&gInstaller);
    Unlock::Install(&gInstaller);
    Wide::Install(&gInstaller);
    for (auto install : {+[] { FreeCamera::Install(&gInstaller); }, +[] { InstallVoiceText(); }, +[] { Textures::Install(&gInstaller); }})
        try { install(); } catch (const std::exception& e) { Log::ErrorFmt("[Extras] %s", e.what()); }
    try {
        auto merge = vm::Overload(vm::Class("Google.Protobuf.dll", "Google.Protobuf", "MessageExtensions"), "MergeFrom",
            {"Google.Protobuf.IMessage", "System.ReadOnlySpan<System.Byte>", "System.Boolean", "Google.Protobuf.ExtensionRegistry"});
        if (!gInstaller.InstallHook(*static_cast<void**>(merge), reinterpret_cast<void*>(Merge), reinterpret_cast<void**>(&gMerge))) throw std::runtime_error("no planted hook");
    } catch (const std::exception& e) { Log::ErrorFmt("[Extras] responses: %s", e.what()); }
}

extern "C" __attribute__((visibility("default"))) void GKExtrasFrame() {
    enum { Waiting, Running, Off };
    static int state = Waiting;
    static unsigned frame = 0;
    if (state == Off) return;
    if (state == Waiting) {
        if (frame++ % 60) return;
        if (!RuntimeHasSites()) { state = Off; Log::InfoFmt("off: this game was not prepared for it"); return; }
        if (!RuntimeReady()) return;
        try { Install(); state = Running; Log::InfoFmt("ready, hooks %d", RuntimeHooked()); }
        catch (const std::exception& e) { state = Off; Log::ErrorFmt("off: %s", e.what()); return; }
    }
    if (gChanged.exchange(false)) ReadSettings();
    ExchangePieceBadge::FrameUpdate();
    CardListBadges::FrameUpdate();
    ProduceBgm::FrameUpdate();
    Wide::FrameUpdate();
    FreeCamera::FrameUpdate(gFreeCamera);
    if (gVoiceText) HomeVoiceSubtitle::FrameUpdate();
}

__attribute__((constructor)) static void Start() {
    [NSNotificationCenter.defaultCenter addObserverForName:NSUserDefaultsDidChangeNotification object:nil queue:nil usingBlock:^(NSNotification*) { gChanged = true; }];
}

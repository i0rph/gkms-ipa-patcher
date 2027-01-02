// 게임 함수를 바꾸는 설정(그래픽, 라이브 전체 화면, 자동 촬영 장수, SP 레슨 표시)과, 가로로 긴 화면에서 생기는 문제의 수정.
// DMM판 플러그인과 같은 함수를 같은 뜻으로 바꾼다.
//
// 게임 함수는 이름으로 찾을 수 없어서, 패처가 UnityFramework에 후킹 자리를 미리 심고 __GK_DATA+0x3000에 표를 남긴다(js/hooks.js).
// 슬롯에 함수 주소를 넣으면 게임이 그 함수를 대신 부르고, original을 부르면 원래 함수가 실행된다.
// il2cpp 함수는 맨 뒤에 MethodInfo 포인터를 하나 더 받는데, 여기서 쓰는 함수들은 이 값을 읽지 않는다.
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <stdatomic.h>
#import <Metal/Metal.h>

/// js/tweaks.js의 TWEAK_TARGETS와 순서가 같아야 한다.
enum { kApplySetting, kSetResolution, kSetVolume, kSetSystem, kSetReflection, kSetLOD, kQualityUpdate, kPhotoLimit, kTrackSize, kSpToNormal, kTurnCheck, kStepDrag, kRefineDrag, kHandDrag, kScreenWidth, kScreenHeight, kStepScale, kRefineScale, kHandView, kHandScaleX, kHandScaleY, kHandViewScale, kLiveView, kLiveCamera, kSheetInit, kSheetTurn, kSheetResize, kAutoDirection, kSetDirection, kSetAspect, kSheetCanvas, kSheetArea, kFitterUpdate, kFitterRect, kFitterMode, kGetName, kGetRect, kGetSizeDelta, kSetSizeDelta, kStartupWidth, kSetOrientation, kTurnType, kTurning, kActorUpdate, kBoneReset, kBreastReset, kActorRig, kJobSwing, kSwingBones, kSwingBreasts, kBoneSize, kBoneRest, kBoneSelf, kBoneParent, kBoneSpeed, kBoneHit, kBoneHitEnd, kBoneTrail, kBreastSize, kBreastLeft, kBreastRight, kSideEnd, kSideSpeed, kPoseTurn, kAutoCanvas, kPhotoLabel, kGetTransform, kChildCount, kGetChild, kSetScale, kSetPivot, kLoadingView, kSimpleTurn, kAngyaTurn, kTourTurn, kSimplePattern, kAngyaPattern, kTourPattern, kStoryRect, kStoryEngine, kStorySetting, kStoryWidth, kStoryRatio, kWipeSeek, kWipePlayer, kExamWipe, kExamPlayer, kMemoryBack, kResultReward, kPropLayout, kPropTransform, kGetScale, kHeroArea, kHeroPlace, kHeroRoot, kGameObject, kIsActive, kMemoryButtons, kObjectID, kObjectWithID, kCardBack, kCardView, kGetParent, kCardPage, kPickedPage, kGetPlace, kContentArea, kContentLimit, kResultMemory, kGetLocal, kFindPart, kGetTiles, kSetTiles, kListPadding, kPaddingStart, kPaddingEnd, kPaddingTarget, kPictureFit, kSetAngles, kSetBright, kClone, kGetPicture, kSetPicture, kSetColor, kBlit, kGetSheet, kSetAlpha, kBlitPart, kNativePicture, kTweakCount };
/// 함수가 아니라 객체 안에서 그 필드가 있는 자리다.
#define IS_FIELD(id) (((id) >= kStepScale && (id) <= kHandViewScale) || (id) == kSheetCanvas || (id) == kSheetArea || (id) == kFitterMode || (id) == kTurnType || (id) == kTurning || ((id) >= kActorRig && (id) <= kAutoCanvas) || ((id) >= kSimplePattern && (id) <= kTourPattern) || ((id) >= kStoryEngine && (id) <= kStoryRatio) || (id) == kWipePlayer || (id) == kExamPlayer || (id) == kPropTransform || (id) == kHeroRoot || (id) == kCardView || (id) == kCardPage || (id) == kContentLimit || ((id) >= kPaddingStart && (id) <= kPaddingTarget))
#define FIELD(object, id, type) (*(type *)((char *)(object) + (uintptr_t)gOriginal[id]))

static NSString *const kQualityKey = @"GKMacFix.quality", *const kAutoPhotoKey = @"GKMacFix.autoPhoto" /*, *const kShowSpKey = @"GKMacFix.showSp"*/, *const kFullLiveKey = @"GKMacFix.fullLive";
static void *gOriginal[kTweakCount];
static const uint32_t *gSites[kTweakCount]; // 게임 안의 원래 자리
#define ORIGINAL(id, type, ...) ((type (*)(__VA_ARGS__, void *))gOriginal[id])

// MARK: 그래픽

typedef struct { int quality, pixels, volume, level; float scale; } Quality;
/// 40은 게임의 VeryHigh, 100은 게임에 있지만 고를 수 없는 최고 단계의 값이다.
static const Quality kVeryHigh = {3, 3384, 3, 40, 0.77f}, kHighest = {3, 8190, 3, 100, 1};

static int gQuality; // 지금 고른 값. 0이면 게임 설정을 따른다
static BOOL gQualityDirty;
static Quality gGame; // 게임이 마지막으로 정한 값
static BOOL gGameKnown;
static int gGameLevel[kSetLOD + 1]; // 항목별로 따로 정한 값. 0이면 없음(가장 낮은 단계도 10이다)

/// 항목마다 따로 고른 값. 0이면 위의 그래픽 설정(또는 게임 설정)을 따른다. scale은 %, 나머지는 게임의 값 + 1이다.
typedef struct { int scale, volume, reflection, lod; } Detail;
static Detail gDetail;
static BOOL customQuality(void) { return gQuality || gDetail.scale || gDetail.volume || gDetail.reflection || gDetail.lod; }

static void applyQuality(void *self) {
    if (!gQuality && !gGameKnown) return; // 게임이 곧 정하고, 그때 다시 불린다
    Quality q = gQuality >= 100 ? kHighest : gQuality ? kVeryHigh : gGame;
    int lod = gDetail.lod ? gDetail.lod - 1 : gQuality ? q.level : gGameLevel[kSetLOD];
    int reflection = gDetail.reflection ? gDetail.reflection - 1 : gQuality ? q.level : gGameLevel[kSetReflection];
    if (gDetail.scale) { q.scale = gDetail.scale / 100.0f; q.pixels = kHighest.pixels; }
    if (gDetail.volume) q.volume = gDetail.volume - 1;
    if (lod || gDetail.lod) ORIGINAL(kSetLOD, void, void *, int)(self, lod, NULL);
    if (reflection || gDetail.reflection) ORIGINAL(kSetReflection, void, void *, int)(self, reflection, NULL);
    ORIGINAL(kApplySetting, void, void *, int, int, float, int)(self, q.quality, q.pixels, q.scale, q.volume, NULL);
    if (gQuality) return;
    if (gGameLevel[kSetResolution] && !gDetail.scale) ORIGINAL(kSetResolution, void, void *, int)(self, gGameLevel[kSetResolution], NULL);
    if (gGameLevel[kSetVolume] && !gDetail.volume) ORIGINAL(kSetVolume, void, void *, int)(self, gGameLevel[kSetVolume], NULL);
    if (gGameLevel[kSetSystem]) ORIGINAL(kSetSystem, void, void *, int)(self, gGameLevel[kSetSystem], NULL);
}

static void applySetting(void *self, int quality, int pixels, float scale, int volume, void *method) {
    gGame = (Quality){quality, pixels, volume, 0, scale};
    gGameKnown = YES;
    for (int i = kSetResolution; i <= kSetSystem; i++) gGameLevel[i] = 0; // 이 값들은 방금 받은 값으로 덮인다
    if (customQuality()) applyQuality(self);
    else ORIGINAL(kApplySetting, void, void *, int, int, float, int)(self, quality, pixels, scale, volume, method);
}

/// 게임이 항목 하나만 바꾼다. 직접 고른 값이 있으면 기억해 두고 다음 프레임에 함께 맞춘다.
#define LEVEL_HOOK(name, id) static void name(void *self, int level, void *method) { gGameLevel[id] = level; if (customQuality()) gQualityDirty = YES; else ORIGINAL(id, void, void *, int)(self, level, method); }
LEVEL_HOOK(setResolution, kSetResolution)
LEVEL_HOOK(setVolume, kSetVolume)
LEVEL_HOOK(setSystem, kSetSystem)
LEVEL_HOOK(setReflection, kSetReflection)
LEVEL_HOOK(setLOD, kSetLOD)

/// 게임 데이터를 다루는 기능은 GKExtras(tools/extras)에 있다. 게임의 프레임마다 불러 준다.
static void runExtras(void) {
    static void (*frame)(void);
    static BOOL looked;
    if (!looked) { looked = YES; frame = (void (*)(void))dlsym(RTLD_DEFAULT, "GKExtrasFrame"); }
    if (frame) frame();
}

static void settleStrip(void); // edges.h
static void settlePosters(void);
static void settleExam(void);
static void settleSize(void);
static void settleRows(void);
static void settlePatterns(void);

/// 설정은 게임이 한 프레임을 처리하는 도중에 바꿔야 안전하므로 매 프레임 불리는 이 함수를 빌린다.
static void watchDirection(void);
static void qualityUpdate(void *self, void *method) {
    ORIGINAL(kQualityUpdate, void, void *)(self, method);
    logFrame();
    runExtras();
    settleStrip();
    settlePosters();
    settleExam();
    settleSize();
    settleRows();
    settlePatterns();
    watchDirection();
    if (!gQualityDirty) return;
    gQualityDirty = NO;
    NSLog(@"[GKMacFix] quality %d scale %d volume %d reflection %d lod %d", gQuality, gDetail.scale, gDetail.volume, gDetail.reflection, gDetail.lod);
    if (customQuality()) { applyQuality(self); return; }
    if (gGameKnown) ORIGINAL(kApplySetting, void, void *, int, int, float, int)(self, gGame.quality, gGame.pixels, gGame.scale, gGame.volume, NULL);
    for (int i = kSetResolution; i <= kSetLOD; i++) if (gGameLevel[i]) ORIGINAL(i, void, void *, int)(self, gGameLevel[i], NULL);
}

// MARK: 자동 촬영 장수, SP 레슨

static int gPhotoCount; // 0이면 게임 설정대로
static BOOL gShowSp;

/// 게임의 선택지는 10장, 5장, 1장이고 10장은 0으로 저장한다. 저장되는 값은 그대로 두고 10장의 실제 장수와 이름만 바꾼다.
static int photoLimit(void *method) {
    int n = ((int (*)(void *))gOriginal[kPhotoLimit])(method);
    return n >= 10 ? MAX(gPhotoCount, 10) : n;
}
/// 0 말고 다른 숫자를 주면 그 장수의 이름을 돌려준다.
static void *photoLabel(int count, void *method) { return ORIGINAL(kPhotoLabel, void *, int)(count ? count : gPhotoCount, method); }

static int spToNormal(int step, void *method) { return gShowSp ? step : ORIGINAL(kSpToNormal, int, int)(step, method); }

// MARK: 라이브 전체 화면

static BOOL gFullLive;
static float *gLiveAspect, gLiveDefault[2]; // 게임이 읽는 라이브 화면비 두 개(기본, 영화풍)와 그 원래 값

/// 게임은 화면을 가로로 돌린 뒤 이 함수에서 라이브 화면을 만들고, 이어서 카메라도 같은 비율로 맞춘다.
/// 그 사이에 값이 달라지면 그림이 눌리므로, 창 크기나 설정이 바뀌어도 라이브마다 여기서 한 번만 정한다.
static void liveView(void *self, void *method) {
    float width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    BOOL full = gFullLive && width > 0 && height > 0;
    float fill = full ? MIN(MAX(width, height) / MIN(width, height), 3) : 0;
    for (int i = 0; i < 2; i++) gLiveAspect[i] = full ? fill : gLiveDefault[i];
    NSLog(@"[GKMacFix] live aspect %.3f (%.0fx%.0f)", gLiveAspect[0], width, height);
    ORIGINAL(kLiveView, void, void *)(self, method);
}

// MARK: 화면 방향

static const int kTurnFrames = 15;

/// 게임이 지금 쓰는 방향을 적어 두는 객체. 방향을 바꿀 때마다 setOrientation이 알려 준다.
static void *gTurner, *gTurnerKind;

static BOOL landscapeGame(void);

/// 게임은 방향을 바꾼 뒤 화면을 검게 덮고, 화면 모양이 그 방향과 맞을 때까지 매 프레임 이 함수로 확인한다.
/// 화면이 돌지 않는 곳(iPad, 펼친 Duo, Mac)에서는 끝나지 않으므로 잠시 기다린 뒤 맞다고 답한다.
/// Mac에서는 창 크기까지 다 바뀐 뒤에 답한다. 게임은 이 답을 받으면 바로 라이브 화면을 그때 크기로 만든다.
static BOOL turnCheck(void *self, void *method) {
    static int waited;
    static CFTimeInterval began, last;
    CFTimeInterval now = CACurrentMediaTime();
    if (!last || now - last > 5) { waited = 0; began = now; } // 처음이거나, 앞의 확인이 도중에 취소됐다
    last = now;
    if (!ORIGINAL(kTurnCheck, BOOL, void *)(self, method) && ++waited < kTurnFrames) return NO;
    if (gTurner && !windowReady(landscapeGame(), ((int (*)(void *))gOriginal[kScreenWidth])(NULL), ((int (*)(void *))gOriginal[kScreenHeight])(NULL), now - began)) return NO;
    last = 0;
    return YES;
}

/// 게임이 가로 화면을 쓰는 중인가(가로부터 시작, 가로 고정, 왼쪽 가로 고정).
static BOOL landscapeGame(void) {
    void *kind = NULL;
    vm_size_t size = 0;
    if (!gTurner || vm_read_overwrite(mach_task_self(), (vm_address_t)gTurner, sizeof(kind), (vm_address_t)&kind, &size) || kind != gTurnerKind) return NO;
    int type = FIELD(gTurner, kTurnType, int);
    return type == 1 || type == 3 || type == 4;
}

/// 게임이 세로 화면만 쓰는 중인가. 창이 가로로 길어도 이때는 화면을 세로용으로 그린다.
///
/// 가로로 든 iPad에서는 Unity가 이미 가로인 줄 알아서, 게임이 가로로 바꿔도 허용 방향이 세로로 남을 때가 있다. 그래서 게임이 적어 둔 방향도 본다.
static BOOL uprightGame(void) { return portraitOnly() && !landscapeGame(); }

/// 로그인한 뒤나 상점, 이벤트 화면에 들어갈 때 게임은 알림을 차례로 보여 주고, 그때 "너비 > 높이"이면 가로 화면을 쓰는 알림이 있었던 것으로 보고
/// 로딩 화면을 띄운 뒤 세로를 다시 요청한다. 가로로 든 iPad와 Duo, 가로로 긴 Mac 창은 늘 이 조건에 걸려 그때마다 화면이 검게 깜박인다.
/// 그래서 그 확인에만, 이미 세로 전용이면 세로로 긴 화면이라고 답한다.
static int startupWidth(void *method) {
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(method), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    return uprightGame() ? MIN(width, height) : width;
}

/// 게임은 지금과 같은 방향을 다시 요청해도 화면을 검게 덮었다가 연다. 돌지 않는 화면에서 이미 세로 전용이면 할 일이 없으므로 바로 끝난 것으로 답한다.
/// 화면을 덮은 동안 할 일(work)이 있거나 이미 바꾸는 중이면 원래대로 한다. 끝난 UniTask는 모두 0인 값이다.
typedef struct { void *source; intptr_t token; } UniTask;
static UniTask setOrientation(void *self, int type, void *work, void *method) {
    gTurner = self;
    gTurnerKind = *(void **)self;
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    if (!work && width > height && FIELD(self, kTurnType, int) == type && !FIELD(self, kTurning, BOOL) && portraitOnly()) return (UniTask){0};
    return ORIGINAL(kSetOrientation, UniTask, void *, int, void *)(self, type, work, method);
}

// MARK: 누른 위치

/// 레슨 선택과 손패는 누른 픽셀을 UI 좌표로 직접 바꿔 무엇을 골랐는지 정하는데, 늘 "1080 / 화면 너비"를 곱한다.
/// UI는 1080x1920이 화면에 다 들어가게 커지므로 가로로 긴 화면에서는 높이에 맞춰지고, 그 값으로는 누른 곳이 가운데로 쏠린다.
/// 그래서 누를 때마다 실제 배율로 바꿔 둔다. 세로로 긴 화면에서는 원래 값과 같다.
static float unitsPerPixel(float *vertical) {
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    if (width <= 0 || height <= 0) return 0;
    *vertical = 1920.0f / height;
    return MAX(1080.0f / width, *vertical);
}

static void setScale(float *scale, float value) {
    if (fabsf(*scale - value) > 0.01f) NSLog(@"[GKMacFix] touch scale %.3f -> %.3f", *scale, value);
    *scale = value;
}

typedef struct { void *source; uint64_t token; } Task;

static Task stepDrag(void *self, void *cancel, void *method) {
    float vertical, scale = unitsPerPixel(&vertical);
    if (scale > 0) setScale(&FIELD(self, kStepScale, float), scale);
    return ORIGINAL(kStepDrag, Task, void *, void *)(self, cancel, method);
}

static Task refineDrag(void *self, void *cancel, void *method) {
    float vertical, scale = unitsPerPixel(&vertical);
    if (scale > 0) setScale(&FIELD(self, kRefineScale, float), scale);
    return ORIGINAL(kRefineDrag, Task, void *, void *)(self, cancel, method);
}

/// 손패의 위치는 손패 영역의 너비를 1080으로 본 좌표라서 그 비율도 곱한다.
static Task handDrag(void *self, void *gesture, void *cancel, void *method) {
    float vertical, scale = unitsPerPixel(&vertical);
    void *view = FIELD(self, kHandView, void *);
    float area = view ? FIELD(view, kHandViewScale, float) : 0;
    if (scale > 0 && isfinite(area) && area > 0) {
        setScale(&FIELD(self, kHandScaleX, float), scale * area);
        setScale(&FIELD(self, kHandScaleY, float), vertical);
    }
    return ORIGINAL(kHandDrag, Task, void *, void *, void *)(self, gesture, cancel, method);
}

// MARK: 가로로 긴 화면의 팝업과 타이틀 로고

/// 팝업은 화면이 가로로 길기만 하면 1920x1080에 맞춘 가로용으로 바뀐다. 세로용으로 만든 내용은 그 높이에 다 들어가지 않아 위로 넘친다.
static BOOL uprightSheet(void *self) {
    void *canvas = FIELD(self, kSheetCanvas, void *), *area = FIELD(self, kSheetArea, void *);
    if (!canvas || !area || !uprightGame()) return NO;
    ORIGINAL(kSetDirection, void, void *, int)(canvas, 0, NULL);
    ORIGINAL(kSetAspect, void, void *, BOOL)(area, YES, NULL);
    return YES;
}
static void sheetInit(void *self, void *method) { ORIGINAL(kSheetInit, void, void *)(self, method); uprightSheet(self); }
static void sheetTurn(void *self, void *method) { if (!uprightSheet(self)) ORIGINAL(kSheetTurn, void, void *)(self, method); }
static void sheetResize(void *self, void *rect, void *method) { if (!uprightSheet(self)) ORIGINAL(kSheetResize, void, void *, void *)(self, rect, method); }
/// 로딩, 알림처럼 늘 떠 있는 화면도 같은 식으로 바뀐다.
///
/// 게임은 화면이 실제로 돌면 크기가 바뀌면서 이 함수를 다시 부를 것으로 믿는다. 돌지 않는 화면에서는 불리지 않으므로, 명함 편집처럼 가로로 바꾸기 직전에
/// 만들어진 화면이 세로용으로 남는다. 그래서 만들어진 것을 기억해 두었다가 게임의 방향이 바뀌면 다시 맞춘다.
typedef struct { void *object, *kind, *native; } AutoCanvas; // kind와 native는 il2cpp 클래스와 Unity 객체. 사라졌거나 다른 것이 됐는지 알아보는 데 쓴다
static AutoCanvas gAutoCanvases[128];

static BOOL alive(AutoCanvas canvas) {
    void *now[3] = {0};
    vm_size_t size = 0;
    if (!canvas.object || vm_read_overwrite(mach_task_self(), (vm_address_t)canvas.object, sizeof(now), (vm_address_t)now, &size)) return NO;
    return now[0] == canvas.kind && now[2] == canvas.native && FIELD(canvas.object, kAutoCanvas, void *);
}

static void autoDirection(void *self, BOOL portrait, void *method) {
    static int next;
    AutoCanvas canvas = {self, *(void **)self, *(void **)((char *)self + 0x10)};
    const int count = sizeof(gAutoCanvases) / sizeof(*gAutoCanvases);
    int at = -1;
    for (int i = 0; i < count && at < 0; i++) if (gAutoCanvases[i].object == self) at = i;
    for (int i = 0; i < count && at < 0; i++) if (!alive(gAutoCanvases[i])) at = i;
    gAutoCanvases[at < 0 ? next++ % count : at] = canvas;
    ORIGINAL(kAutoDirection, void, void *, BOOL)(self, portrait || uprightGame(), method);
}

/// 매 프레임 부른다.
static void watchDirection(void) {
    static BOOL known, last;
    if (!gOriginal[kAutoDirection] || !gOriginal[kAutoCanvas] || !gOriginal[kScreenWidth] || !gOriginal[kScreenHeight]) return;
    BOOL upright = uprightGame();
    if (known && upright == last) return;
    BOOL first = !known;
    known = YES;
    last = upright;
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    if (first || width <= height) return; // 세로로 긴 화면에서는 어느 쪽이든 세로용이다
    int count = 0;
    for (size_t i = 0; i < sizeof(gAutoCanvases) / sizeof(*gAutoCanvases); i++) {
        AutoCanvas canvas = gAutoCanvases[i];
        if (!alive(canvas)) { gAutoCanvases[i] = (AutoCanvas){0}; continue; }
        ORIGINAL(kAutoDirection, void, void *, BOOL)(canvas.object, upright, NULL);
        count++;
    }
    NSLog(@"[GKMacFix] %s layout for %d screens", upright ? "portrait" : "landscape", count);
}

typedef struct { float x, y, width, height; } Rect4;
typedef struct { float x, y; } Vector2;
/// 게임이 3:4 화면(세로로 든 iPad)에서 보여 주는 너비. 그보다 넓은 화면에서는 더 키우지 않는다.
static const float kLogoWidth = 1360;

/// il2cpp 문자열은 0x10에 길이, 0x14부터 UTF-16 글자가 있다.
static BOOL nameMatches(void *object, const char *want, BOOL whole) {
    char *name = ORIGINAL(kGetName, char *, void *)(object, NULL);
    int length = (int)strlen(want), i = 0, actual = name ? *(int *)(name + 0x10) : -1;
    if (whole ? actual != length : actual < length) return NO;
    while (i < length && ((uint16_t *)(name + 0x14))[i] == want[i]) i++;
    return i == length;
}
static BOOL isNamed(void *object, const char *want) { return nameMatches(object, want, YES); }
static BOOL nameStarts(void *object, const char *want) { return nameMatches(object, want, NO); } // Unity가 복사한 객체는 이름 뒤에 (Clone)이 붙는다

/// 타이틀 로고는 화면 너비에서 양옆 여백만 뺀 크기라서 가로로 긴 화면에서는 화면을 거의 다 덮는다.
/// 높이는 이 함수가 너비에 맞추므로 그 전에 너비만 줄인다. 화면이 다시 좁아지면 원래 여백으로 돌아간다.
static void coverBack(void *fitter); // edges.h
static void fitterUpdate(void *self, void *method) {
    static float margin = NAN;
    void *rect = FIELD(self, kFitterMode, int) == 1 && (isNamed(self, "LogoWhite") || isNamed(self, "LogoColor")) ? ORIGINAL(kFitterRect, void *, void *)(self, NULL) : NULL;
    if (rect) {
        Vector2 size = ORIGINAL(kGetSizeDelta, Vector2, void *)(rect, NULL);
        float parent = ORIGINAL(kGetRect, Rect4, void *)(rect, NULL).width - size.x;
        if (isnan(margin)) margin = size.x;
        float want = MIN(margin, kLogoWidth - parent);
        if (parent > 0 && fabsf(size.x - want) > 0.5f) {
            size.x = want;
            ORIGINAL(kSetSizeDelta, void, void *, Vector2)(rect, size, NULL); // 크기가 바뀌면 이 함수가 다시 불린다
        }
    }
    ORIGINAL(kFitterUpdate, void, void *)(self, method);
    coverBack(self);
}

#include "margin.h"
#include "edges.h"

// MARK: 흔들림 속도

#include "swing.h"

// MARK: 연결

static void readTweaks(void) {
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    int quality = (int)[defaults integerForKey:kQualityKey];
    int (^number)(NSString *) = ^(NSString *key) { return (int)[defaults integerForKey:key]; };
    Detail detail = {number(@"GKMacFix.renderScale"), number(@"GKMacFix.volume"), number(@"GKMacFix.reflection"), number(@"GKMacFix.lod")};
    if (quality != gQuality || memcmp(&detail, &gDetail, sizeof(detail))) { gQuality = quality; gDetail = detail; gQualityDirty = YES; }
    gPhotoCount = number(kAutoPhotoKey);
    // 예전에는 켜고 끄는 설정이어서 1이 남아 있을 수 있다. 설정창에도 맞게 보이도록 저장값까지 바꾼다
    if (gPhotoCount == 1) [NSUserDefaults.standardUserDefaults setInteger:gPhotoCount = 30 forKey:kAutoPhotoKey];
    // gShowSp = [defaults boolForKey:kShowSpKey]; // 설정에서 가려 둔 동안에는 전에 켜 둔 값도 쓰지 않는다(js/tweaks.js)
    gFullLive = [defaults boolForKey:kFullLiveKey];
}

static char *hookTable(intptr_t *slide) {
    for (uint32_t i = 0; i < _dyld_image_count(); i++) {
        const char *name = strrchr(_dyld_get_image_name(i), '/');
        if (!name || strcmp(name, "/UnityFramework")) continue;
        unsigned long size = 0;
        char *data = (char *)getsegmentdata((const struct mach_header_64 *)_dyld_get_image_header(i), "__GK_DATA", &size);
        *slide = _dyld_get_image_vmaddr_slide(i);
        return data && size >= 0x4000 && !strcmp(data + 0x3000, "GKTWK1") ? data + 0x3000 : NULL;
    }
    return NULL;
}

/// 게임 코드가 돌기 전에 부른다.
static void startTweaks(void) {
    static void *const handlers[kTweakCount] = {applySetting, setResolution, setVolume, setSystem, setReflection, setLOD, qualityUpdate, photoLimit, trackSize, spToNormal, turnCheck, stepDrag, refineDrag, handDrag, [kLiveView] = liveView,
        [kSheetInit] = sheetInit, [kSheetTurn] = sheetTurn, [kSheetResize] = sheetResize, [kAutoDirection] = autoDirection, [kFitterUpdate] = fitterUpdate, [kStartupWidth] = startupWidth, [kSetOrientation] = setOrientation,
        [kActorUpdate] = actorUpdate, [kBoneReset] = resetBone, [kBreastReset] = resetBreast, [kPhotoLabel] = photoLabel,
        [kLoadingView] = loadingView, [kSimpleTurn] = simpleTurn, [kAngyaTurn] = angyaTurn, [kTourTurn] = tourTurn, [kStoryRect] = storyRect, [kWipeSeek] = wipeSeek, [kExamWipe] = examWipe, [kMemoryBack] = memoryBack, [kResultReward] = resultReward, [kPropLayout] = propLayout, [kHeroArea] = heroArea, [kHeroPlace] = heroPlace, [kMemoryButtons] = memoryButtons, [kCardBack] = cardBack, [kPickedPage] = pickedPage, [kResultMemory] = resultMemory, [kContentArea] = contentArea, [kListPadding] = listPadding, [kPictureFit] = pictureFit, [kSetPicture] = setPicture};
    intptr_t slide = 0;
    char *table = hookTable(&slide);
    if (!table) { NSLog(@"[GKMacFix] no game hooks"); return; }
    uint32_t count = *(uint32_t *)(table + 8);
    struct { uint64_t id, site, original, slot; } *entry = (void *)(table + 16);
    for (uint32_t i = 0; i < count; i++) if (entry[i].id < kTweakCount) {
        gOriginal[entry[i].id] = (void *)(entry[i].original + (IS_FIELD(entry[i].id) ? 0 : slide));
        gSites[entry[i].id] = (void *)(entry[i].site + slide);
    }
    BOOL quality = YES;
    for (int i = kApplySetting; i <= kQualityUpdate; i++) quality = quality && gOriginal[i];
    BOOL photo = gOriginal[kPhotoLimit] && gOriginal[kPhotoLabel], screen = gOriginal[kScreenWidth] && gOriginal[kScreenHeight];
    BOOL hand = screen && gOriginal[kHandView] && gOriginal[kHandScaleX] && gOriginal[kHandScaleY] && gOriginal[kHandViewScale];
    BOOL sheet = gOriginal[kSetDirection] && gOriginal[kSetAspect] && gOriginal[kSheetCanvas] && gOriginal[kSheetArea];
    BOOL logo = YES;
    for (int i = kFitterUpdate; i <= kSetSizeDelta; i++) logo = logo && gOriginal[i];
    BOOL edges = gOriginal[kGetName] && gOriginal[kGetRect] && gOriginal[kGetSizeDelta] && gOriginal[kSetSizeDelta], story = screen;
    for (int i = kGetTransform; i <= kTourPattern; i++) edges = edges && gOriginal[i];
    for (int i = kStoryRect; i <= kStoryRatio; i++) story = story && gOriginal[i];
    gPosters = edges && gOriginal[kGetParent] && gOriginal[kFindPart] && gOriginal[kObjectID] && gOriginal[kObjectWithID] && gOriginal[kGetTiles] && gOriginal[kSetTiles] && gOriginal[kGetLocal];
    for (int i = kClone; i <= kSetAlpha; i++) gPosters = gPosters && gOriginal[i];
    if (screen && gOriginal[kLiveView] && gOriginal[kLiveCamera] && !strcmp(table - 0x1000, "GKLIVE1")) {
        gLiveAspect = (float *)(table - 0x1000 + 16);
        memcpy(gLiveDefault, gLiveAspect, sizeof(gLiveDefault));
    }
    BOOL swing = prepareSwing();
    if (!swing) NSLog(@"[GKMacFix] swing speed unavailable");
    readTweaks();
    for (uint32_t i = 0; i < count; i++) {
        uint64_t id = entry[i].id;
        // 함께 있어야 하는 함수가 하나라도 빠졌으면 그 기능은 통째로 쓰지 않는다. 설정 목록에도 나오지 않는다.
        if (id >= kTweakCount || (id <= kQualityUpdate && !quality) || ((id == kPhotoLimit || id == kPhotoLabel) && !photo)) continue;
        if (!entry[i].slot || !handlers[id] || (id >= kActorUpdate && id <= kBreastReset && !swing)) continue;
        if ((id == kStepDrag && !(screen && gOriginal[kStepScale])) || (id == kRefineDrag && !(screen && gOriginal[kRefineScale])) || (id == kHandDrag && !hand) || (id == kLiveView && !gLiveAspect) || (id >= kSheetInit && id <= kSheetResize && !sheet) || (id == kFitterUpdate && !logo) || (id >= kLoadingView && id <= kTourTurn && !edges) || (id == kStoryRect && !story) || (id == kWipeSeek && !(edges && gOriginal[kWipePlayer])) || (id == kExamWipe && !(edges && gOriginal[kExamPlayer])) || (id == kMemoryBack && !(edges && screen)) || (id == kResultReward && !edges) || ((id == kHeroArea || id == kHeroPlace) && !(edges && gOriginal[kGetScale] && gOriginal[kHeroRoot] && gOriginal[kGameObject] && gOriginal[kIsActive])) || ((id == kMemoryButtons || id == kPickedPage || id == kResultMemory) && !(edges && gOriginal[kGetParent] && gOriginal[kGameObject] && gOriginal[kIsActive] && gOriginal[kObjectID] && gOriginal[kObjectWithID])) || (id == kCardBack && !(edges && screen && gOriginal[kCardView] && gOriginal[kCardPage] && gOriginal[kObjectID] && gOriginal[kObjectWithID])) || (id == kPropLayout && !(screen && gOriginal[kGetName] && gOriginal[kPropTransform] && gOriginal[kGetScale] && gOriginal[kSetScale])) || (id == kContentArea && !(edges && gOriginal[kGetParent] && gOriginal[kContentLimit] && gOriginal[kGetSizeDelta] && gOriginal[kChildCount] && gOriginal[kGetChild])) || (id == kPictureFit && !(edges && gOriginal[kGetParent] && gOriginal[kSetAngles] && gOriginal[kSetBright] && gOriginal[kFindPart])) || (id == kListPadding && !(screen && gOriginal[kGetName] && gOriginal[kGetTransform] && gOriginal[kGetParent] && gOriginal[kPaddingStart] && gOriginal[kPaddingEnd] && gOriginal[kPaddingTarget])) || (id == kSetPicture && !gPosters) || (id == kStartupWidth && !screen) || (id == kSetOrientation && !(screen && gOriginal[kTurnType] && gOriginal[kTurning]))) continue;
        *(void **)(entry[i].slot + slide) = handlers[id];
    }
    gTurnCheck = gOriginal[kTurnCheck] != NULL;
    NSLog(@"[GKMacFix] game hooks %u", count);
}

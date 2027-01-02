// 트윅의 코드(tweaks.h)를 그대로 넣어, UnityFramework라는 이름의 시험용 라이브러리에 연결한다.
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#include <dlfcn.h>
static BOOL gTurnCheck;
static BOOL gUpright;
static BOOL portraitOnly(void) { return gUpright; }
static BOOL roomyNow(void) { return YES; }
#pragma clang diagnostic ignored "-Wunused-function"
static void logFrame(void) {} // log.h는 UIKit이 필요하다
/// window.h의 것을 대신한다. Mac 창이 게임의 방향에 맞게 다 바뀔 때까지 아니라고 답한다.
static BOOL gWindowTurned;
static int gWindowAsked, gWindowSaw[3];
static BOOL windowReady(BOOL landscape, CGFloat width, CGFloat height, __unused CFTimeInterval waited) {
    gWindowAsked++; gWindowSaw[0] = landscape; gWindowSaw[1] = width; gWindowSaw[2] = height;
    return gWindowTurned;
}
#include "../tools/macfix/tweaks.h"

static uint32_t (*view)(uint64_t), (*camera)(uint64_t);
static int *screen;

/// 라이브를 한 번 시작하고 카메라가 받는 두 비율을 확인한다.
static BOOL live(BOOL full, int width, int height, float normal, float cinema) {
    [NSUserDefaults.standardUserDefaults registerDefaults:@{kFullLiveKey: @(full)}]; // 파일로 저장되지 않는 값
    readTweaks();
    screen[0] = width; screen[1] = height;
    view(0);
    screen[0] = 1; // 시작한 뒤에 바뀐 크기는 다음 라이브부터 쓴다
    uint32_t bits[2] = {camera(0), camera(1)};
    float got[2];
    memcpy(got, bits, sizeof(got));
    if (fabsf(got[0] - normal) < 1e-4f && fabsf(got[1] - cinema) < 1e-4f) return YES;
    printf("full=%d %dx%d: %f %f\n", full, width, height, got[0], got[1]);
    return NO;
}

// 게임 대신 쓰는 팝업과 로고. 무엇이 불렸는지만 적어 둔다.
static struct { void *canvas, *area, *rest[4]; } sheetObject = {&sheetObject, &sheetObject, {0}};
static struct { int mode; const char *name; float parent, delta; } logoObject;
static int gDirection, gPortraitArea, gOriginalTurns, gFits;
static float gFitWidth;
static void setDirection(__unused void *canvas, int direction, __unused void *m) { gDirection = direction; }
static void setAspect(__unused void *area, BOOL portrait, __unused void *m) { gPortraitArea = portrait; }
static void turnOriginal(__unused void *self, __unused void *m) { gOriginalTurns++; gDirection = 1; gPortraitArea = 0; }
static void directOriginal(__unused void *self, BOOL portrait, __unused void *m) { gDirection = !portrait; }
static void *sameObject(void *self, __unused void *m) { return self; }
static void *objectName(__unused void *self, __unused void *m) {
    static char text[0x14 + 64];
    int n = *(int *)(text + 0x10) = (int)strlen(logoObject.name);
    for (int i = 0; i < n; i++) ((uint16_t *)(text + 0x14))[i] = logoObject.name[i];
    return text;
}
static Rect4 objectRect(__unused void *self, __unused void *m) { return (Rect4){0, 0, logoObject.parent + logoObject.delta, 0}; }
static Vector2 objectDelta(__unused void *self, __unused void *m) { return (Vector2){logoObject.delta, 7}; }
static void setObjectDelta(__unused void *self, Vector2 size, __unused void *m) { logoObject.delta = size.y == 7 ? size.x : NAN; }
static void fitOriginal(__unused void *self, __unused void *m) { gFits++; gFitWidth = logoObject.parent + logoObject.delta; }

static BOOL logo(const char *name, int mode, float parent, float width) {
    logoObject.name = name; logoObject.mode = mode; logoObject.parent = parent;
    int before = gFits;
    fitterUpdate(&logoObject, NULL);
    if (gFits == before + 1 && fabsf(gFitWidth - width) < 0.01f) return YES;
    printf("%s mode %d in %g: %g, not %g\n", name, mode, parent, gFitWidth, width);
    return NO;
}

/// 가로로 긴 화면에서도 세로 전용인 동안에는 팝업이 세로용으로 그려지고 로고가 커지지 않는다.
static BOOL wideScreen(void) {
    gOriginal[kSheetCanvas] = (void *)0; gOriginal[kSheetArea] = (void *)8;
    gOriginal[kSetDirection] = (void *)setDirection; gOriginal[kSetAspect] = (void *)setAspect;
    gOriginal[kSheetInit] = gOriginal[kSheetTurn] = (void *)turnOriginal; gOriginal[kAutoDirection] = (void *)directOriginal;
    BOOL ok = YES;
    for (int upright = 0; upright < 2; upright++) {
        gUpright = upright; gOriginalTurns = 0;
        sheetInit(&sheetObject, NULL);
        ok = ok && gDirection == !upright && gPortraitArea == upright && gOriginalTurns == 1;
        sheetTurn(&sheetObject, NULL);
        ok = ok && gDirection == !upright && gPortraitArea == upright && gOriginalTurns == (upright ? 1 : 2);
        autoDirection(&sheetObject, NO, NULL);
        ok = ok && gDirection == !upright;
        autoDirection(&sheetObject, YES, NULL);
        ok = ok && gDirection == 0;
    }
    if (!ok) printf("sheet: direction %d portrait %d turns %d\n", gDirection, gPortraitArea, gOriginalTurns);
    gOriginal[kFitterMode] = (void *)0; gOriginal[kFitterUpdate] = (void *)fitOriginal; gOriginal[kFitterRect] = (void *)sameObject;
    gOriginal[kGetName] = (void *)objectName; gOriginal[kGetRect] = (void *)objectRect; gOriginal[kGetSizeDelta] = (void *)objectDelta; gOriginal[kSetSizeDelta] = (void *)setObjectDelta;
    logoObject.delta = -80;
    return ok && logo("LogoWhite", 1, 1080, 1000) // 휴대폰은 그대로
        && logo("LogoWhite", 1, 1440, 1360)       // 세로로 든 iPad도 그대로
        && logo("LogoColor", 1, 2560, 1360) && logo("LogoColor", 1, 5000, 1360)
        && logo("LogoWhite", 1, 1080, 1000)       // 창을 다시 좁히면 원래 여백
        && logo("LogoWhite", 4, 2560, 2480) && logo("LogoBlack", 1, 2560, 2480) && logo("Logo", 1, 2560, 2480); // 다른 그림은 건드리지 않는다
}

static int gScreen[2], gRequests;
static int fakeWidth(__unused void *m) { return gScreen[0]; }
static int fakeHeight(__unused void *m) { return gScreen[1]; }
static UniTask requestOriginal(__unused void *self, __unused int type, __unused void *work, __unused void *m) { gRequests++; return (UniTask){&gRequests, 3}; }

/// 가로로 긴 화면에서 이미 세로 전용이면 세로를 다시 요청해도 화면을 덮지 않고, 그 밖에는 모두 원래대로 요청한다.
static BOOL repeatedTurn(void) {
    void *saved[2] = {gOriginal[kScreenWidth], gOriginal[kScreenHeight]};
    gOriginal[kScreenWidth] = (void *)fakeWidth; gOriginal[kScreenHeight] = (void *)fakeHeight;
    gOriginal[kSetOrientation] = (void *)requestOriginal; gOriginal[kTurnType] = (void *)0; gOriginal[kTurning] = (void *)4;
    struct { int type; BOOL turning; } now = {2, NO};
    BOOL ok = YES;
    for (int bits = 0; bits < 32; bits++) { // 모든 조건이 맞을 때만 건너뛴다
        gUpright = bits & 1; now.type = bits & 2 ? 2 : 3; now.turning = !(bits & 4);
        gScreen[0] = 1000; gScreen[1] = bits & 8 ? 700 : 1600;
        gRequests = 0;
        UniTask task = setOrientation(&now, 2, bits & 16 ? NULL : &now, NULL);
        BOOL skipped = !gRequests && !task.source && !task.token, passed = gRequests == 1 && task.source == &gRequests && task.token == 3;
        if (bits == 31 ? !skipped : !passed) { printf("turn request %d: %d\n", bits, gRequests); ok = NO; }
        // 알림을 띄우기 전에는 세로 화면만 쓰는 중이면 늘 세로로 긴 화면으로 답한다. 게임이 가로로 바꾼 뒤라면 허용 방향이 세로로 남아 있어도 아니다
        if (startupWidth(NULL) != (gUpright && now.type == 2 ? MIN(gScreen[0], gScreen[1]) : gScreen[0])) { printf("startup width %d\n", bits); ok = NO; }
    }
    for (int type = 0; type < 7; type++) {
        gUpright = YES; now.type = type; now.turning = NO; gTurnerKind = *(void **)&now;
        if (uprightGame() != (type != 1 && type != 3 && type != 4)) { printf("orientation %d\n", type); ok = NO; }
    }
    gTurnerKind = NULL; // 그 자리를 다른 것이 쓴다
    now.type = 3;
    if (!uprightGame()) { printf("stale orientation\n"); ok = NO; }
    gTurner = (void *)0x10; // 읽을 수 없는 주소
    if (!uprightGame()) { printf("bad orientation address\n"); ok = NO; }
    gTurner = NULL;
    gOriginal[kScreenWidth] = saved[0]; gOriginal[kScreenHeight] = saved[1];
    return ok;
}

// 게임의 배우 대신 쓰는 것. 뼈 하나의 배치는 실제와 다르지만 필드의 자리는 같은 방법으로 알려 준다.
typedef struct { int setting; float rest[4], self[7], parent[7], speed[3], hit[3], trail[4]; } Bone;
typedef struct { int setting; struct { float end[7], speed[3]; } side[2]; } Breast;
typedef struct { Bone bones[8]; Breast breast; } Body;
static struct { void *kind, *lists[2]; } gJob;
static void *fakeJob(void *rig, __unused void *m) { return rig; }

static void turnBy(float *q, float angle) { // z축 회전. 부호를 뒤집어도 같은 회전이다
    float half = atan2f(q[2], q[3]) + angle / 2;
    q[0] = q[1] = 0; q[2] = sinf(half); q[3] = cosf(half);
}

/// 게임처럼 부를 때마다 1/60초씩 나아가는 흔들림. time은 몸이 움직이는 시각이다.
static void simulate(Body *body, double time) {
    for (int i = 0; i < 8; i++) {
        Bone *b = body->bones + i;
        for (int n = 0; n < 3; n++) {
            float parent = sinf((float)time * 3 + n + i) * 0.5f;
            b->speed[n] = b->speed[n] * 0.9f + (parent - b->self[n]) * 0.15f + (parent - b->parent[n]) * 0.2f;
            b->self[n] += b->speed[n];
            b->parent[n] = parent;
            b->hit[n] += 1;
        }
        turnBy(b->self + 3, b->speed[0]);
        b->trail[b->setting++ % 4] = b->self[0];
    }
    for (int k = 0; k < 2; k++) {
        body->breast.side[k].speed[0] = body->breast.side[k].speed[0] * 0.9f + (sinf((float)time * 5) - body->breast.side[k].end[0]) * 0.2f;
        body->breast.side[k].end[0] += body->breast.side[k].speed[0];
    }
}

static void newBody(Body *body, BoneList lists[2]) {
    memset(body, 0, sizeof(*body));
    for (int i = 0; i < 8; i++) body->bones[i].rest[3] = body->bones[i].self[6] = body->bones[i].parent[6] = 1;
    for (int k = 0; k < 2; k++) body->breast.side[k].end[6] = 1;
    lists[0] = (BoneList){(uint8_t *)body->bones, 8, 8}; lists[1] = (BoneList){(uint8_t *)&body->breast, 1, 1};
    gJob.lists[0] = lists; gJob.lists[1] = lists + 1;
}

/// 움직임만 비교한다(부딪힘처럼 섞지 않는 값은 뺀다).
static float distance(const Body *a, const Body *b) {
    float worst = 0;
    for (int i = 0; i < 8; i++) for (int n = 0; n < 21; n++) worst = MAX(worst, fabsf(a->bones[i].rest[n] - b->bones[i].rest[n]));
    for (int k = 0; k < 2; k++) for (int n = 0; n < 10; n++) worst = MAX(worst, fabsf(a->breast.side[k].end[n] - b->breast.side[k].end[n]));
    return worst;
}

#define CHECK(value, ...) do { if (!(value)) { printf(__VA_ARGS__); printf("\n"); return NO; } } while (0)

static BOOL swingSpeed(void) {
    const uintptr_t at[] = {[kJobSwing] = 8, [kSwingBones] = 0x10, [kSwingBreasts] = 0x18, [kBoneSize] = sizeof(Bone) + 0x10,
#define AT(id, type, field) [id] = offsetof(type, field) + 0x10
        AT(kBoneRest, Bone, rest), AT(kBoneSelf, Bone, self), AT(kBoneParent, Bone, parent), AT(kBoneSpeed, Bone, speed), AT(kBoneHit, Bone, hit), AT(kBoneHitEnd, Bone, trail), AT(kBoneTrail, Bone, trail),
        [kBreastSize] = sizeof(Breast) + 0x10, AT(kBreastLeft, Breast, side[0]), AT(kBreastRight, Breast, side[1]), [kSideEnd] = 0x10, [kSideSpeed] = 0x10 + 28, [kPoseTurn] = 0x10 + 12};
    for (int i = kJobSwing; i <= kPoseTurn; i++) gOriginal[i] = (void *)at[i];
    // OnUpdate와 그 안에서 부르는 함수를 흉내 낸 명령
    static const uint32_t code[] = {0xd503201f, 0xd503201f, 0xd503201f, 0xd503201f, 0x94000004, 0xb4000040, 0xd503201f, 0xd65f03c0, 0x39452008, 0x7100051f, 0x54000061, 0xf9409c00, 0xd65f03c0};
    gOriginal[kActorUpdate] = gOriginal[kBoneReset] = gOriginal[kBreastReset] = gOriginal[kActorRig] = (void *)1;
    gSites[kActorUpdate] = code;
    CHECK(prepareSwing() && (void *)gSwingJob == (void *)(code + 8), "swing setup");
    static uint32_t wrong[13];
    memcpy(wrong, code, sizeof(code)); wrong[9] ^= 0x400; gSites[kActorUpdate] = wrong;
    CHECK(!prepareSwing(), "unknown code must turn it off");
    gSwingJob = fakeJob;

    static Body at60[400], body, slow; // at60[k]는 60프레임에서 k번 나아간 모습
    BoneList lists[2], other[2];
    newBody(&body, lists);
    for (int k = 0; k < 400; k++) { at60[k] = body; simulate(&body, (k + 1) / 60.0); }

    // 120: 두 프레임마다 60프레임의 결과와 완전히 같고, 그 사이의 프레임은 앞뒤의 가운데에 있다
    gFastFrames = YES;
    newBody(&body, lists);
    double time = 100, error = 0, moved = 0;
    for (int f = 0; f < 600; f++, time += 1.0 / 120) {
        stepSwing(&gJob, time);
        if (f % 7 == 0) stepSwing(&gJob, time + 0.0001); // 한 프레임에 두 번 불려도 같다
        BOOL between = swingFor(&gJob, time, NO)->between;
        CHECK(between == (f % 2 == 1), "120: frame %d between %d", f, between);
        simulate(&body, (f / 2.0 + 1) / 60);
        const Body *near = at60 + f / 2 + 1;
        if (!between) { CHECK(distance(&body, near) == 0 && body.bones[3].hit[1] == near->bones[3].hit[1], "120: frame %d differs by %g", f, distance(&body, near)); continue; }
        Body half = near[0];
        for (int i = 0; i < 8; i++) for (int n = 0; n < 21; n++) half.bones[i].rest[n] = (near[0].bones[i].rest[n] + near[1].bones[i].rest[n]) / 2;
        for (int k = 0; k < 2; k++) for (int n = 0; n < 10; n++) half.breast.side[k].end[n] = (near[0].breast.side[k].end[n] + near[1].breast.side[k].end[n]) / 2;
        error += distance(&body, &half); moved += distance(near, near + 1);
    }
    CHECK(body.bones[0].setting == 600, "the game's own values must stay: %d", body.bones[0].setting);
    CHECK(error < moved * 0.1, "120: in-between frames are off by %g of %g", error, moved);

    // 섞인 프레임 뒤에 프레임 설정을 낮추면 확정된 상태로 돌아온다
    gFastFrames = NO;
    stepSwing(&gJob, time);
    CHECK(distance(&body, at60 + 300) == 0 && !swingFor(&gJob, time, NO), "turning it off");
    stepSwing(&gJob, time + 0.01);
    CHECK(!swingFor(&gJob, time, NO), "60 or lower must not be touched");
    gFastFrames = YES;

    // 그 밖의 프레임: 1초에 60번 나아가고, 60 이하에서는 원래처럼 프레임마다 나아간다
    static const struct { double rate, jitter; } rates[] = {{120, 0}, {120, 0.3}, {100, 0.2}, {90, 0}, {75, 0.2}, {60, 0}, {60, 0.2}, {45, 0.1}, {30, 0}};
    for (size_t r = 0; r < sizeof(rates) / sizeof(*rates); r++) {
        newBody(&body, lists);
        int steps = 0, frames = (int)(rates[r].rate * 4);
        srand48(7);
        double from = time;
        for (int f = 0; f < frames; f++) {
            time += (1 + rates[r].jitter * (drand48() * 2 - 1)) / rates[r].rate;
            stepSwing(&gJob, time);
            steps += !swingFor(&gJob, time, NO)->between;
            simulate(&body, 0);
        }
        double want = MIN((time - from) * 60, frames);
        CHECK(fabs(steps - want) <= 3 && (rates[r].rate > 60 || rates[r].jitter > 0.15 || steps == frames), "%g fps: %d steps, not %g", rates[r].rate, steps, want);
        forgetSwing(swingFor(&gJob, time, NO));
    }

    // 섞은 뒤 계산하기 전에 게임이 자세를 새로 잡으면 그 자세를 지킨다
    newBody(&body, lists);
    for (int f = 0; f < 4; f++, time += 1.0 / 120) { if (f) simulate(&body, f / 120.0); stepSwing(&gJob, time); }
    CHECK(swingFor(&gJob, time, NO)->between, "expected an in-between frame");
    gBoneResets++;
    body = at60[200];
    simulate(&body, 201 / 60.0);
    stepSwing(&gJob, time);
    CHECK(distance(&body, at60 + 201) == 0 && !swingFor(&gJob, time, NO)->between, "a reset pose was undone");

    // 게임이 뼈를 다시 만들면 새 목록에서 처음부터 센다
    simulate(&body, 202 / 60.0);
    stepSwing(&gJob, time += 1.0 / 120);
    static Body moved_body;
    moved_body = at60[50];
    slow = body;
    other[0] = (BoneList){(uint8_t *)moved_body.bones, 5, 8}; other[1] = (BoneList){0};
    gJob.lists[0] = other; gJob.lists[1] = other + 1;
    stepSwing(&gJob, time += 1.0 / 120);
    CHECK(distance(&moved_body, at60 + 50) == 0 && distance(&body, &slow) == 0, "new bones were overwritten");
    gJob.lists[0] = NULL;
    stepSwing(&gJob, time += 1.0 / 120); // 목록이 없어도 된다

    // 같은 회전을 뜻하는 부호가 뒤집힌 값도 가까운 쪽으로 섞는다
    newBody(&body, lists);
    stepSwing(&gJob, time += 1.0 / 120);
    float *turn = body.bones[2].self + 3;
    turn[2] = -sinf(0.5f); turn[3] = -cosf(0.5f);
    stepSwing(&gJob, time += 1.0 / 120);
    CHECK(fabsf(fabsf(turn[2]) - sinf(0.25f)) < 1e-3f && fabsf(fabsf(turn[3]) - cosf(0.25f)) < 1e-3f && turn[2] * turn[3] > 0, "blended turn %g %g", turn[2], turn[3]);

    // 사라진 배우의 자리는 비운다
    swingFor(&body, time + 6, NO);
    CHECK(!swingFor(&gJob, time + 6, NO), "old actors must be dropped");
    return YES;
}

static struct { void *kind, *monitor, *native, *more, *extra, *canvas; int direction, calls; } screens[3];
static void turnScreen(void *self, BOOL portrait, __unused void *m) { __typeof__(*screens) *s = self; s->direction = !portrait; s->calls++; }

/// 가로로 바꾸기 직전에 만들어진 화면도 방향이 바뀌면 다시 맞추고, 사라진 화면은 건드리지 않는다.
static BOOL lateTurn(void) {
    void *saved[2] = {gOriginal[kScreenWidth], gOriginal[kScreenHeight]};
    gOriginal[kScreenWidth] = (void *)fakeWidth; gOriginal[kScreenHeight] = (void *)fakeHeight;
    gOriginal[kAutoDirection] = (void *)turnScreen; gOriginal[kAutoCanvas] = (void *)offsetof(__typeof__(*screens), canvas);
    memset(gAutoCanvases, 0, sizeof(gAutoCanvases));
    gScreen[0] = 1500; gScreen[1] = 900;
    gUpright = YES;
    watchDirection();
    for (int i = 0; i < 3; i++) { screens[i].kind = &screens; screens[i].native = screens[i].canvas = screens + i; autoDirection(screens + i, NO, NULL); autoDirection(screens + i, NO, NULL); }
    watchDirection();
    CHECK(screens[0].direction == 0 && screens[0].calls == 2, "portrait screens: %d %d", screens[0].direction, screens[0].calls);
    screens[1].native = NULL; // Unity가 없앴다
    gUpright = NO;
    watchDirection(); watchDirection();
    CHECK(screens[0].direction == 1 && screens[0].calls == 3 && screens[1].calls == 2 && screens[2].calls == 3, "landscape: %d %d %d %d", screens[0].direction, screens[0].calls, screens[1].calls, screens[2].calls);
    screens[2].kind = NULL; // 다른 것이 그 자리를 쓴다
    gUpright = YES;
    watchDirection();
    CHECK(screens[0].direction == 0 && screens[0].calls == 4 && screens[2].calls == 3, "portrait again");
    gScreen[0] = 900; gScreen[1] = 1500; gUpright = NO;
    watchDirection(); // 세로로 긴 화면(휴대폰)은 그대로 둔다
    CHECK(screens[0].calls == 4, "tall screens must be left alone");
    gAutoCanvases[5] = (AutoCanvas){(void *)0x10, (void *)1, (void *)1}; // 읽을 수 없는 주소
    CHECK(!alive(gAutoCanvases[5]), "bad address");
    for (int i = 0; i < 300; i++) { static __typeof__(*screens) many[300]; many[i].kind = &many; many[i].native = many[i].canvas = many + i; autoDirection(many + i, NO, NULL); }
    gOriginal[kScreenWidth] = saved[0]; gOriginal[kScreenHeight] = saved[1];
    return YES;
}

/// 양옆에 흐린 여백(left, right는 %)이 있는 그림을 만들어, 찾은 너비를 확인한다. want가 거짓이면 여백으로 보지 않아야 한다.
static BOOL margins(const char *what, float left, float right, BOOL detail, BOOL want) {
    enum { W = 1536, H = 256 };
    static uint8_t pixels[W * H * 4];
    const int first = W * left / 100, last = W - W * right / 100;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        BOOL inside = x >= first && x < last;
        int soft = 120 + 40 * sinf(x / 300.0f) + 30 * sinf(y / 60.0f), sharp = 40 + (x * 7 + y * 13) % 90 + (x / 24 + y / 16) % 2 * 60;
        for (int c = 0; c < 3; c++) pixels[(y * W + x) * 4 + c] = inside || detail ? sharp : soft + c * 10;
        pixels[(y * W + x) * 4 + 3] = 255;
    }
    float got[2] = {0, 0};
    BOOL found = findMargins(pixels, W, H, got);
    if (found == want && (!want || (fabsf(got[0] * 100 - left) < 0.4f && fabsf(got[1] * 100 - right) < 0.4f))) return YES;
    printf("margins %s: found=%d %.2f%% %.2f%%\n", what, found, got[0] * 100, got[1] * 100);
    return NO;
}

static BOOL gTurned;
static BOOL turnOriginalCheck(__unused void *self, __unused void *m) { return gTurned; }

/// 화면 모양이 이미 맞아도(가로로 긴 Mac 창) 창 크기가 다 바뀐 뒤에야 돌았다고 답하고, 모양이 끝내 안 맞으면 15번째에 답한다.
static BOOL waitForWindow(void) {
    void *saved[2] = {gOriginal[kScreenWidth], gOriginal[kScreenHeight]};
    gOriginal[kScreenWidth] = (void *)fakeWidth; gOriginal[kScreenHeight] = (void *)fakeHeight;
    gOriginal[kTurnCheck] = (void *)turnOriginalCheck; gOriginal[kTurnType] = (void *)0;
    gScreen[0] = 1347; gScreen[1] = 917;
    BOOL ok = YES;
    int type[2] = {3, 0}, count = 0; // 객체의 앞 8바이트를 읽으므로 두 칸을 둔다
    gTurned = YES; gWindowTurned = NO;
    if (!turnCheck(NULL, NULL) || gWindowAsked) { printf("waits for a window before any turn\n"); ok = NO; }
    gTurner = type; gTurnerKind = *(void **)type;
    for (int i = 0; i < 40; i++) count += turnCheck(NULL, NULL);
    if (count || gWindowAsked != 40 || !gWindowSaw[0] || gWindowSaw[1] != 1347 || gWindowSaw[2] != 917) { printf("window: %d %d %d\n", count, gWindowAsked, gWindowSaw[1]); ok = NO; }
    gWindowTurned = YES;
    if (!turnCheck(NULL, NULL)) { printf("window turned\n"); ok = NO; }
    for (int round = 0; round < 2; round++) { // 앞에서 센 횟수가 다음 번에 남지 않는다
        gTurned = NO; count = 1;
        while (!turnCheck(NULL, NULL) && count < 99) count++;
        if (count != kTurnFrames) { printf("gave up after %d\n", count); ok = NO; }
    }
    gTurner = gTurnerKind = NULL;
    gOriginal[kScreenWidth] = saved[0]; gOriginal[kScreenHeight] = saved[1];
    return ok;
}

int main(__unused int argc, char **argv) {
    void *lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) { printf("%s\n", dlerror()); return 1; }
    view = dlsym(lib, "aspect"); camera = dlsym(lib, "aspect_camera"); screen = dlsym(lib, "screen");
    startTweaks();
    const float normal = 16.0f / 9, cinema = 2.35f;
    BOOL ok = live(NO, 2622, 1206, normal, cinema)
        && live(YES, 2622, 1206, 2622.0f / 1206, 2622.0f / 1206)
        && live(YES, 1000, 640, 1.5625f, 1.5625f)      // Mac이나 iPad의 창
        && live(YES, 1536, 2048, 2048.0f / 1536, 2048.0f / 1536) // 돌지 않는 화면
        && live(YES, 4000, 1000, 3, 3)
        && live(YES, 0, 0, normal, cinema)
        && live(NO, 1000, 640, normal, cinema);        // 끄면 원래대로
    if (camera(0) != 0x3fe38e3b || camera(1) != 0x40166666) { printf("not restored exactly\n"); return 1; }
    ok = wideScreen() && ok;
    ok = repeatedTurn() && ok;
    ok = waitForWindow() && ok;
    ok = swingSpeed() && ok;
    ok = lateTurn() && ok;
    ok = margins("both sides", 6, 6, NO, YES) && ok;
    ok = margins("uneven", 4, 3.2f, NO, YES) && ok;
    ok = margins("no margin", 0, 0, NO, NO) && ok;
    ok = margins("detailed edges", 6, 6, YES, NO) && ok;
    ok = margins("one side", 6, 0, NO, NO) && ok;
    ok = margins("plain wall", 2, 2, NO, NO) && ok;
    ok = margins("too wide", 20, 20, NO, NO) && ok;
    if (ok) printf("ok\n");
    return !ok;
}

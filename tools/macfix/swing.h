// 60보다 높은 프레임에서 머리카락, 옷, 장식의 흔들림이 빨라지지 않게 한다.
//
// 게임은 흔들림을 애니메이션을 계산할 때마다 1/60초씩 진행한다. 그래서 120프레임에서는 두 배로 빨리 흔들린다.
// 진행 시간만 줄이면 감쇠는 그대로라서 움직임이 달라진다. 그래서 계산식은 두고, 1/60초마다 한 번만 진행시킨다(확정 프레임).
// 그 사이의 프레임에는 앞의 두 상태를 섞은 값에서 한 번 계산하게 한다. 그러면 정확히 그 사이의 모습이 나오고, 결과는 다음 확정 프레임 전에 버린다.
//
// 상태는 네이티브 목록의 뼈마다 들어 있다. 애니메이션 계산은 다른 스레드에서 하지만 배우의 OnUpdate가 불릴 때는 늘 끝나 있다.
// 게임이 따로 고치는 설정을 되돌리지 않도록 계산이 쓰는 자리만 저장한다.

typedef struct { uint8_t *data; int length, capacity; } BoneList;
typedef struct { uint16_t at, words; enum { kKeep, kBlend, kTurn } kind; } Span; // 그대로 되돌리기, 섞기, 회전으로 섞기
typedef struct { Span spans[8]; int count, words, stride; } Shape;

typedef struct {
    void *rig;
    BoneList lists[2]; // 저장할 때의 목록. 달라졌으면 게임이 뼈를 다시 만든 것이다
    float *last, *now; // 확정된 마지막 두 상태
    size_t words;
    double time, debt; // debt는 아직 진행하지 않은 1/60초 단위의 시간
    unsigned resets;
    BOOL between, paired;
} Swing;

static const double kSwingStep = 60, kSwingDue = 0.75, kSwingMaxDebt = 0.5;
static Swing gSwings[64];
static Shape gShapes[2];
static BOOL gFastFrames; // 직접 고른 프레임이 60보다 높다
static unsigned gBoneResets;
static void *(*gSwingJob)(void *rig, void *method);

static void addSpan(Shape *shape, uintptr_t at, int words, int kind) {
    shape->spans[shape->count++] = (Span){(uint16_t)at, (uint16_t)words, kind};
    shape->words += words;
}

/// 회전 네 값 앞에 위치 세 값이 있는 자리
static void addPose(Shape *shape, uintptr_t at) {
    uintptr_t turn = (uintptr_t)gOriginal[kPoseTurn] - 0x10;
    addSpan(shape, at, 3, kBlend);
    addSpan(shape, at + turn, 4, kTurn);
}

/// 필드의 자리는 객체 머리 0x10을 포함한 값이다.
#define RAW(id) ((uintptr_t)gOriginal[id] - 0x10)

/// 리그에서 작업을 꺼내는 함수. 제네릭이라 이름으로 찾을 수 없어서, OnUpdate가 부르는 것을 모양으로 찾는다.
/// "초기화됐으면 작업을, 아니면 NULL을 돌려준다"는 다섯 명령이 정확히 맞을 때만 쓴다.
static void *findSwingJob(const uint32_t *code) {
    for (int i = 4; i < 64; i++) {
        if (code[i] == 0xd65f03c0) break;
        if ((code[i] & 0xfc000000) != 0x94000000 || (code[i + 1] & 0xff00001f) != 0xb4000000) continue; // bl f; cbz x0
        const uint32_t *f = code + i + ((int32_t)(code[i] << 6) >> 6);
        if ((f[0] & 0xffc003ff) == 0x39400008 && f[1] == 0x7100051f && (f[2] & 0xff00001f) == 0x54000001 && (f[3] & 0xffc003ff) == 0xf9400000 && f[4] == 0xd65f03c0) return (void *)f;
    }
    return NULL;
}

static BOOL prepareSwing(void) {
    for (int i = kActorUpdate; i <= kPoseTurn; i++) if (!gOriginal[i]) return NO;
    gSwingJob = findSwingJob(gSites[kActorUpdate]);
    Shape bone = {.stride = (int)RAW(kBoneSize)}, breast = {.stride = (int)RAW(kBreastSize)};
    addSpan(&bone, RAW(kBoneRest), 4, kTurn);
    addPose(&bone, RAW(kBoneSelf));
    addPose(&bone, RAW(kBoneParent));
    addSpan(&bone, RAW(kBoneSpeed), 3, kBlend);
    addSpan(&bone, RAW(kBoneHit), (int)(RAW(kBoneHitEnd) - RAW(kBoneHit)) / 4, kKeep);
    addSpan(&bone, RAW(kBoneTrail), (int)(RAW(kBoneSize) - RAW(kBoneTrail)) / 4, kKeep);
    for (int i = kBreastLeft; i <= kBreastRight; i++) {
        addPose(&breast, RAW(i) + RAW(kSideEnd));
        addSpan(&breast, RAW(i) + RAW(kSideSpeed), 3, kBlend);
    }
    gShapes[0] = bone;
    gShapes[1] = breast;
    for (int k = 0; k < 2; k++) for (int i = 0; i < gShapes[k].count; i++) {
        Span s = gShapes[k].spans[i];
        if (s.at % 4 || !s.words || s.words > 32 || s.at + s.words * 4 > gShapes[k].stride) return NO;
    }
    return gSwingJob != NULL;
}

/// 목록과 저장한 값을 같은 순서로 훑는다.
#define EACH_SPAN(swing, ...) do { \
    size_t at = 0; \
    for (int k = 0; k < 2; k++) for (int e = 0; e < (swing)->lists[k].length; e++) for (int i = 0; i < gShapes[k].count; i++) { \
        Span span = gShapes[k].spans[i]; \
        float *live = (float *)((swing)->lists[k].data + (size_t)e * gShapes[k].stride + span.at); \
        __VA_ARGS__ \
        at += span.words; \
    } \
} while (0)

static void saveSwing(Swing *s) { EACH_SPAN(s, memcpy(s->now + at, live, span.words * 4);); }
static void loadSwing(Swing *s) { EACH_SPAN(s, memcpy(live, s->now + at, span.words * 4);); }

static void blendSwing(Swing *s, float t) {
    EACH_SPAN(s, {
        if (span.kind == kKeep) { at += span.words; continue; }
        const float *a = s->last + at, *b = s->now + at;
        float sign = 1, scale = 1;
        if (span.kind == kTurn) {
            sign = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0 ? -1 : 1;
            float sum = 0;
            for (int n = 0; n < 4; n++) { float v = a[n] * sign * (1 - t) + b[n] * t; sum += v * v; }
            if (!(sum > 1e-6f)) { at += span.words; continue; }
            scale = 1 / sqrtf(sum);
        }
        for (int n = 0; n < span.words; n++) live[n] = (a[n] * sign * (1 - t) + b[n] * t) * scale;
    });
}

static void forgetSwing(Swing *s) {
    free(s->last);
    free(s->now);
    *s = (Swing){0};
}

/// 이 배우의 자리. 없으면 새로 만들고, 자리가 없으면 오래 안 쓴 것을 비운다.
static Swing *swingFor(void *rig, double time, BOOL create) {
    Swing *spare = NULL;
    for (size_t i = 0; i < sizeof(gSwings) / sizeof(*gSwings); i++) {
        Swing *s = gSwings + i;
        if (s->rig == rig) return s;
        if (s->rig && time - s->time > 5) forgetSwing(s);
        if (!s->rig && !spare) spare = s;
    }
    if (!create || !spare) return NULL;
    spare->rig = rig;
    return spare;
}

/// 지금 상태를 확정된 것으로 보고 처음부터 센다.
static void startSwing(Swing *s, const BoneList *lists, double time) {
    size_t words = (size_t)lists[0].length * gShapes[0].words + (size_t)lists[1].length * gShapes[1].words;
    if (words != s->words || !s->now) {
        free(s->last);
        free(s->now);
        s->last = malloc(words * 4 + 4);
        s->now = malloc(words * 4 + 4);
        s->words = words;
    }
    memcpy(s->lists, lists, sizeof(s->lists));
    saveSwing(s);
    s->time = time;
    s->debt = 0;
    s->resets = gBoneResets;
    s->between = s->paired = NO;
}

/// 애니메이션 계산 전에 배우마다 한 프레임에 한 번 부른다.
static void stepSwing(void *rig, double time) {
    char *job = rig ? gSwingJob(rig, NULL) : NULL;
    Swing *s = job ? swingFor(rig, time, gFastFrames) : NULL;
    if (!s) return;
    BoneList lists[2] = {{0}};
    for (int k = 0; k < 2; k++) {
        BoneList *list = *(BoneList **)(job + (uintptr_t)gOriginal[kJobSwing] + RAW(k ? kSwingBreasts : kSwingBones));
        if (list && list->data && list->length > 0 && list->length <= 4096) lists[k] = *list;
    }
    BOOL same = s->now && s->resets == gBoneResets;
    for (int k = 0; k < 2; k++) same = same && lists[k].data == s->lists[k].data && lists[k].length == s->lists[k].length;
    if (!same) { startSwing(s, lists, time); return; }

    double passed = time - s->time;
    if (passed < 0.002) return; // 같은 프레임에 또 불렸다
    s->time = time;
    if (s->between) loadSwing(s);
    if (!gFastFrames) { forgetSwing(s); return; }
    if (!s->between) {
        float *old = s->last;
        s->last = s->now;
        s->now = old;
        saveSwing(s);
        s->paired = YES;
    }
    s->debt += passed * kSwingStep;
    s->between = s->paired && s->debt < kSwingDue;
    if (s->between) blendSwing(s, (float)MAX(s->debt, 0));
    else s->debt = MIN(s->debt - 1, kSwingMaxDebt); // 프레임이 60 아래로 떨어지면 원래처럼 프레임마다 한 번 진행한다
}

static void actorUpdate(void *self, void *method) {
    stepSwing(FIELD(self, kActorRig, void *), CACurrentMediaTime());
    ORIGINAL(kActorUpdate, void, void *)(self, method);
}

/// 자세를 새로 잡을 때는 뼈를 처음 상태로 되돌린다. 섞은 값으로 덮지 않도록 표시해 둔다.
static void resetBone(void *self, void *pose, int count, void *method) { gBoneResets++; ORIGINAL(kBoneReset, void, void *, void *, int)(self, pose, count, method); }
static void resetBreast(void *self, void *left, void *right, int count, void *method) { gBoneResets++; ORIGINAL(kBreastReset, void, void *, void *, void *, int)(self, left, right, count, method); }

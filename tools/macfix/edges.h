// 가로로 긴 화면에서 양 끝이 비는 곳을 채운다. tweaks.h가 읽어 들인다.
//
// 세로 화면을 가로로 긴 창에 띄우면 캔버스가 3000x1920처럼 넓어진다. 게임의 배경은 대부분 거기 맞춰 늘어나지만, 크기가 정해진 무늬와 스토리 화면은 그대로 남는다.

typedef struct { float x, y, z; } Vector3;

static void *transformOf(void *component) { return ORIGINAL(kGetTransform, void *, void *)(component, NULL); }

/// 이름이 같은 첫 자식을 depth 단계까지 내려가며 찾는다.
static void *findChild(void *parent, const char *name, int depth) {
    int count = ORIGINAL(kChildCount, int, void *)(parent, NULL);
    for (int i = 0; i < count; i++) {
        void *child = ORIGINAL(kGetChild, void *, void *, int)(parent, i, NULL);
        if (isNamed(child, name)) return child;
        void *found = depth > 0 ? findChild(child, name, depth - 1) : NULL;
        if (found) return found;
    }
    return NULL;
}

/// 화면의 높이를 1920으로 놓았을 때의 너비. 게임의 캔버스가 이 크기다.
static float canvasWidth(void) {
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    return height > 0 ? 1920.f * (float)width / (float)height : 0;
}

/// 이름으로 컴포넌트를 찾는다. 찾는 함수가 C# 문자열을 받으므로, 있는 문자열의 형식을 빌려 같은 모양으로 만들어 넘긴다. 부르는 동안에만 읽는다.
static void *component(void *part, const char *name) {
    static struct { void *type, *monitor; int length; uint16_t text[64]; } string;
    void *any = part && gOriginal[kFindPart] ? ORIGINAL(kGetName, void *, void *)(part, NULL) : NULL;
    size_t length = strlen(name);
    if (!any || length > 63) return NULL;
    string.type = *(void **)any;
    string.length = (int)length;
    for (size_t i = 0; i <= length; i++) string.text[i] = (uint16_t)name[i];
    return ORIGINAL(kFindPart, void *, void *, void *)(part, &string, NULL);
}

static void zoom(void *rect, float scale) { ORIGINAL(kSetScale, void, void *, Vector3)(rect, (Vector3){scale, scale, 1}, NULL); }

// MARK: 로딩 화면

/// 흰 로딩 화면의 무늬는 가로로 길면 90도 돌려 긴 쪽을 채우게 되어 있다. 게임은 화면 크기가 바뀔 때만 돌리는데, 꺼져 있는 동안 바뀐 것은 모른 채 나타난다.
/// 그래서 나타나기 전에도 부른다(fitLoading). 돌린 무늬가 확실히 덮는 길이는 3240이므로 그보다 긴 화면에서는 그만큼 키운다.
static void turnPattern(void *self, void *method, int turn, int pattern) {
    ORIGINAL(turn, void, void *)(self, method);
    void *root = FIELD(self, pattern, void *);
    if (!root) return;
    Rect4 area = ORIGINAL(kGetRect, Rect4, void *)(transformOf(self), NULL);
    float scale = MAX(1, MAX(area.width, area.height) / 3240);
    zoom(root, scale);
    if (scale == 1) return;
    BOOL turned = area.width >= area.height;
    Vector2 size = {(turned ? area.height : area.width) / scale - area.width, (turned ? area.width : area.height) / scale - area.height};
    ORIGINAL(kSetSizeDelta, void, void *, Vector2)(root, size, NULL);
}
static void simpleTurn(void *self, void *method) { turnPattern(self, method, kSimpleTurn, kSimplePattern); }
static void angyaTurn(void *self, void *method) { turnPattern(self, method, kAngyaTurn, kAngyaPattern); }
/// 투어의 무늬만 가림막(RectMask2D) 안에 있다. 가림막은 90도 돌아가면 너비가 음수로 계산되어 무늬를 통째로 숨기므로, 위아래를 뒤집어 양수로 만든다.
static void tourTurn(void *self, void *method) {
    turnPattern(self, method, kTourTurn, kTourPattern);
    void *root = FIELD(self, kTourPattern, void *);
    if (!root) return;
    Rect4 area = ORIGINAL(kGetRect, Rect4, void *)(transformOf(self), NULL);
    if (area.width < area.height) return;
    float scale = MAX(1, area.width / 3240);
    ORIGINAL(kSetScale, void, void *, Vector3)(root, (Vector3){scale, -scale, 1}, NULL);
}

/// "이동 중", 시험, 라이브 앞의 화면은 선 무늬가 가운데에서 왼쪽 716, 오른쪽 2292까지만 있고 천천히 왼쪽으로 흐른다. 세로 화면(너비 1080)에는 넉넉하지만 넓은 화면에서는 왼쪽이 빈다.
/// 무늬를 화면 왼쪽 끝에 붙이고, 흐르는 동안(왼쪽으로 1000까지) 오른쪽이 비지 않게 조금 키운다.
/// 다른 화면은 무늬를 담은 묶음의 부모가 흐르지만, 시험과 라이브 앞의 화면은 이 묶음이 직접 흐르며 자기 위치를 화면 가운데 기준으로 다시 쓴다.
/// 그래서 두 화면에서는 기준점(pivot)이 가운데에 있어도 무늬가 왼쪽 끝에서 시작하도록 기준점을 무늬 안쪽으로 옮긴다.
/// 라이브 앞의 화면은 왼쪽에 무늬가 한 벌 더 있는데 188만큼 겹쳐 그려진다. 겹친 곳이 화면 밖에 있도록 그만큼 더 왼쪽에서 시작한다.
static void fitLoading(void *view) {
    const char *kind = (*(char ***)view)[2]; // il2cpp 클래스 이름
    if (!strcmp(kind, "SimpleLoadingView")) simpleTurn(view, NULL);
    else if (!strcmp(kind, "AngyaLoadingView")) angyaTurn(view, NULL);
    else if (!strcmp(kind, "TourLoadingView")) tourTurn(view, NULL);

    void *screen = transformOf(view);
    Rect4 area = ORIGINAL(kGetRect, Rect4, void *)(screen, NULL);
    const float left = 716, whole = 3008, flow = 1000;
    void *deco = findChild(screen, "DecoRoot", 7), *lines = deco ? findChild(deco, "Normal", 0) : NULL, *festival = deco ? findChild(deco, "Hif", 0) : NULL;
    if (lines) {
        BOOL wide = area.width > left * 2;
        BOOL live = !strcmp(kind, "LiveTransitionLoading"), moves = live || !strcmp(kind, "ExamLoadingView");
        float overlap = live ? 188 : 0, scale = wide ? MAX(1, (area.width + flow) / (whole - overlap)) : 1;
        float pivot = !wide ? 0.5f : moves ? 0.5f + (area.width / 2 / scale - left + overlap) / (left * 2) : 0;
        ORIGINAL(kSetPivot, void, void *, Vector2)(lines, (Vector2){pivot, 0.5f}, NULL);
        ORIGINAL(kSetSizeDelta, void, void *, Vector2)(lines, (Vector2){wide ? left * 2 - area.width : 0, 0}, NULL);
        zoom(lines, scale);
    }
    // 하츠보시 IDOL FESTIVAL의 무늬는 가운데에서 왼쪽 1024, 오른쪽 3072까지 있고 왼쪽으로 2048을 흐른다.
    if (festival) zoom(festival, MAX(1, MAX(area.width / 2048, (area.width / 2 + 2048) / 3072)));
    // 하츠보시 IDOL FESTIVAL에서만 나오는 색 띠. 45도로 돌려 둔 너비 2500짜리라서 넓은 화면의 모서리에 닿지 않는다.
    void *colors = findChild(screen, "HifGradientColor", 7);
    if (colors) colors = findChild(colors, "Root", 0);
    if (colors) zoom(colors, MAX(1, (area.width + area.height) / 2 * (float)M_SQRT1_2 / 1250));
    // 레슨과 시험, HIF 일정으로 들어가는 화면은 45도 기울인 색 띠(흰색, 레슨 색, 흰색)가 가운데에서 퍼지며 걷힌다. 띠가 화면을 덮은 순간에 불러오기 그림이 꺼진다.
    // 띠의 길이는 3000이고 퍼지는 폭도 세로 화면(1080x1920)에 맞춰져 있어, 넓은 화면에서는 띠의 잘린 끝이 보이고 그림이 꺼지는 것도 드러난다. 움직임은 그대로 두고 묶음을 대각선 길이만큼 키운다.
    void *stripes = findChild(screen, "OutRoot", 1);
    if (stripes) zoom(stripes, MAX(1, (area.width + area.height) / (1080 + 1920)));
}

/// 열릴 때 한 번만 맞추는 것들. 열려 있는 동안 창 크기가 바뀌면 다시 맞추도록 번호를 적어 둔다(settleSize).
static int gLoading, gMemoryBack, gReward, gTabs, gHead, gBase;
static int objectNumber(void *object) { return object && gOriginal[kObjectID] ? ORIGINAL(kObjectID, int, void *)(object, NULL) : 0; }

static void *loadingView(void *self, int type, void *method) {
    void *view = ORIGINAL(kLoadingView, void *, void *, int)(self, type, method);
    if (view) fitLoading(view);
    gLoading = objectNumber(view);
    return view;
}

// MARK: 화면을 쓸고 지나가는 막대

/// 막대의 너비가 정해져 있어 넓은 화면에서는 양옆으로 앞뒤 장면이 보인다. 막대를 담은 묶음(Images)을 가로로만 늘리면 막대의 너비와 움직이는 거리가 함께 늘어난다.
static void widenBars(void *player, float covered) {
    if (!player || !((void **)player)[2]) return; // 이미 사라진 Unity 객체는 이 자리가 비어 있다
    void *screen = transformOf(player), *bars = findChild(screen, "Images", 0);
    float width = ORIGINAL(kGetRect, Rect4, void *)(screen, NULL).width;
    if (bars) ORIGINAL(kSetScale, void, void *, Vector3)(bars, (Vector3){MAX(1, width / covered), 1, 1}, NULL);
}

/// 스토리에서 장면이 바뀔 때. 막대 너비는 2000이고, 가운데의 점 세 개는 다른 묶음이라 그대로다.
static void wipeSeek(void *self, int type, double time, void *method) {
    widenBars(FIELD(self, kWipePlayer, void *), 1960);
    ORIGINAL(kWipeSeek, void, void *, int, double)(self, type, time, method);
}

/// 프로듀스의 시험 주간으로 넘어갈 때. 막대 너비는 2500이다.
typedef struct { float r, g, b, a; } Color4;
static UniTask examWipe(void *self, BOOL visible, Color4 color, void *cancel, void *method) {
    widenBars(FIELD(self, kExamPlayer, void *), 2450);
    return ORIGINAL(kExamWipe, UniTask, void *, BOOL, Color4, void *)(self, visible, color, cancel, method);
}

// MARK: 메모리 생성

/// 메모리를 만들 때의 남색 배경은 3000x3000으로 정해져 있다. 1920에 맞춘 화면이 그보다 넓으면 배경을 통째로 키운다.
static void fitMemoryBack(void *self) { zoom(transformOf(self), MAX(1, canvasWidth() / 2990)); }

static void memoryBack(void *self, void *character, BOOL trueEnd, BOOL other, void *method) {
    ORIGINAL(kMemoryBack, void, void *, void *, BOOL, BOOL)(self, character, trueEnd, other, method);
    fitMemoryBack(self);
    gMemoryBack = objectNumber(self);
}

// MARK: 프로듀스 결과

/// 획득 아이템과 업적을 보여 줄 때 글자 뒤에 까는 어두운 판. 화면 오른쪽 끝에 붙은 너비 540짜리라서, 넓은 화면에서는 글자가 있는 가운데까지 오지 않는다.
/// 세로 화면에서처럼 가운데부터 오른쪽 끝까지 덮도록 늘린다.
static void fitReward(void *self) {
    void *info = findChild(transformOf(self), "InfoContainer", 6), *full = info ? findChild(info, "FullScreen", 0) : NULL, *panel = full ? findChild(full, "InfoBg", 0) : NULL;
    if (!panel) return;
    float half = ORIGINAL(kGetRect, Rect4, void *)(full, NULL).width / 2;
    Rect4 area = ORIGINAL(kGetRect, Rect4, void *)(panel, NULL);
    float left = -area.x; // 늘릴 때 움직이지 않는 점에서 판의 왼쪽 끝까지
    if (left <= 0) return;
    ORIGINAL(kSetScale, void, void *, Vector3)(panel, (Vector3){MAX(1, (half - (area.width - left)) / left), 1, 1}, NULL);
}

static void resultReward(void *self, void *level, void *method) {
    ORIGINAL(kResultReward, void, void *, void *)(self, level, method);
    fitReward(self);
    gReward = objectNumber(self);
}

// MARK: 스토리

/// 스토리는 정해 둔 비율(세로용은 3:4까지, 가로용은 16:9부터) 밖의 화면에서는 남는 곳을 검게 비운다. 그 한계를 지금 화면까지 넓히면 게임이 화면을 다 쓴다.
/// 가로용은 세로가 늘지 않고 양옆이 잘리므로 4:3에 가까운 화면(13인치 iPad)에서는 원래대로 둔다. 2.35:1보다 긴 화면은 세로용도 거기까지만 채운다.
static void storyRect(void *self, void *rect, void *other, void *method) {
    ORIGINAL(kStoryRect, void, void *, void *, void *)(self, rect, other, method);
    void *setting = FIELD(self, kStorySetting, void *);
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    if (!setting || FIELD(setting, kStoryWidth, float) <= 0 || width <= 0 || height <= 0) return; // 한계에 걸리지 않아 다 채우는 설정은 가로세로가 -1이다
    float ratio = (float)width / (float)height, *limit = &FIELD(setting, kStoryRatio, float);
    BOOL cut = FIELD(self, kStoryEngine, int) == 0 ? ratio >= 1.4f && *limit > ratio : *limit < ratio;
    float want = MIN(ratio, 2.35f);
    if (!cut || *limit == want) return;
    NSLog(@"[GKMacFix] story ratio %.3f -> %.3f", *limit, want);
    *limit = want;
    ORIGINAL(kStoryRect, void, void *, void *, void *)(self, rect, other, method);
}

/// 속마음 장면은 인물 뒤에 반투명한 검은 판을 세워 배경을 어둡게 한다. 판의 너비가 스토리의 원래 비율인 3:4에 맞춰져 있어 넓은 화면에서는 양옆이 밝게 남는다.
/// 게임은 배치할 때마다 크기를 새로 정하므로 그 직후에 이 판만 가로로 늘린다. 자리를 잡은 뒤에는 게임이 다시 배치하지 않으므로, 창 크기가 바뀌면 적어 둔 너비로 다시 늘린다(settleSize).
static int gPlate;
static float gPlateWidth;

static void fitPlate(void *transform) {
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    Vector3 size = ORIGINAL(kGetScale, Vector3, void *)(transform, NULL);
    float wide = gPlateWidth * (height > 0 ? MAX(1, MIN((float)width / (float)height, 2.35f) / 0.75f) : 1);
    if (size.x == wide) return;
    size.x = wide;
    ORIGINAL(kSetScale, void, void *, Vector3)(transform, size, NULL);
}

static void propLayout(void *self, void *layout, void *method) {
    ORIGINAL(kPropLayout, void, void *, void *)(self, layout, method);
    void *transform = FIELD(self, kPropTransform, void *);
    if (!layout || !transform || !((void **)transform)[2] || !nameStarts(transform, "mdl_env_cmn-parts_city-black-00_black0")) return;
    gPlateWidth = ORIGINAL(kGetScale, Vector3, void *)(transform, NULL).x;
    gPlate = objectNumber(transform);
    fitPlate(transform);
}

// MARK: 흐르는 무늬

/// 성적표와 이벤트 화면의 바탕에는 같은 무늬가 한 칸(1080이나 360)만큼 왼쪽으로 밀린 자리에서 시작해 천천히 돌아온다. 너비가 3240이라 넓은 화면에서는 오른쪽이 빈다.
/// 무늬는 이어 붙는 그림이므로, 가장 많이 밀렸을 때도 오른쪽 끝에 닿도록 칸 수를 늘린다. 왼쪽 끝에 묶여 있어 오른쪽으로만 넓어진다.
static void widenScroll(void *part, float wide) {
    void *pattern = part ? findChild(part, "RawImage", 0) : NULL, *image = NULL;
    if (pattern && gOriginal[kFindPart] && gOriginal[kGetTiles] && gOriginal[kSetTiles]) image = ORIGINAL(kFindPart, void *, void *, void *)(pattern, ORIGINAL(kGetName, void *, void *)(pattern, NULL), NULL); // 이름이 곧 컴포넌트 이름이다
    if (!image) return;
    Rect4 tiles = ORIGINAL(kGetTiles, Rect4, void *)(image, NULL);
    float own = ORIGINAL(kGetRect, Rect4, void *)(pattern, NULL).width, tile = own / tiles.width;
    if (!(tiles.width >= 1 && tile > 100) || own >= wide + tile) return;
    tiles.width = ceilf(wide / tile) + 1;
    ORIGINAL(kSetSizeDelta, void, void *, Vector2)(pattern, (Vector2){tile * tiles.width, ORIGINAL(kGetSizeDelta, Vector2, void *)(pattern, NULL).y}, NULL);
    ORIGINAL(kSetTiles, void, void *, Rect4)(image, tiles, NULL);
}

// MARK: 내용 영역

/// 안전 영역이 없는 화면(Mac)에서는 게임이 세로 화면의 내용 영역을 1536(높이의 0.8배)까지로 좁힌다. 내용은 대부분 가운데에 모여 있어 괜찮지만,
/// 화면 위쪽의 배경까지 내용 영역에 넣어 둔 화면은 그 바깥이 뚝 끊긴다. 그런 화면만 iPad에서처럼 좁히지 않게 한다. 게임이 한계를 다시 정할 수 있어 잴 때마다 본다.
static bool backInContent(void *screen) {
    static const char *const screens[] = {
        "AngyaBattleConfirmScreen", "AngyaMainMemorySelectScreen", "AngyaSlotEditScreen", "AngyaSubMemorySelectScreen",
        "AuditionBattleStartScreen", "CardSupportCardDetailScreen",
        "CompetitionBattleLogScreen", "CompetitionResultLogScreen", "CompetitionUnitCopyScreen",
        "CompetitionUnitTemplateScreen", "ContestLogDetailScreen", "ContestSlotDetailScreen",
        "MeishiEditScreen", "MeishiTopScreen", "MemoryInheritResultScreen", "MemoryRemakeMemorySelectScreen",
        "MissionTopScreen", "ProduceChallengeItemDeckEditScreen", "ProduceDeckCopyTemplateScreen",
        "ProduceDeckTemplateListScreen", "ProduceMemorySelectListScreen", "ProduceSupportCardDetailScreen",
        "ProduceSupportCardSelectListScreen", "ProfileBadgeSelectScreen", "ProfileMemorySelectScreen", "ProfileSupportSelectScreen",
        "PvpRateMainMemorySelectScreen", "PvpRateSlotDetailScreen", "PvpRateSlotEditScreen", "PvpRateSubMemorySelectScreen",
        "PvpRateUnitTemplateEditScreen", "PvpRateUnitTemplateMainMemorySelectScreen", "PvpRateUnitTemplateSubMemorySelectScreen",
        "RefineAuditionStartScreen",
        "RefineDeckCopyTemplateScreen", "RefineDeckTemplateListScreen", "RefineMainMemoryListScreen", "RefineSubMemoryListScreen",
        "ResearchEventAbilityRerollScreen", "ResearchEventRankingScreen", "RosterCommonVoiceScreen", "RosterIdolCardVoiceScreen",
        "ProduceHifReleaseOverlay", "RosterTopScreen", "RosterVoiceTopScreen", "ScheduleCustomizeScreen", "SelectionMemoryListScreen",
        "SupportCardUpgradeLevelLimitOverlay", "TourBattleConfirmScreen", "TourMainMemorySelectScreen", "TourSubMemorySelectScreen", "TowerBattleConfirmScreen",
        "TowerMainMemorySelectScreen", "TowerSubMemorySelectScreen"
    };
    for (size_t i = 0; i < sizeof(screens) / sizeof(*screens); i++) if (nameStarts(screen, screens[i])) return true;
    return false;
}

/// 화면 안에 따로 만든 내용 영역(서포트 카드 상세, 콘테스트 기록)도 함께 넓힌다. 제목과 아래쪽 단추가 있는 층은 제자리에 둔다.
static bool widerArea(void *layer) {
    for (int i = 0; layer && i < 7; i++, layer = ORIGINAL(kGetParent, void *, void *)(layer, NULL)) {
        if (isNamed(layer, "ScreenHeaderFooterCanvas")) return false;
        if (backInContent(layer)) return true;
    }
    return false;
}

/// 틀의 양 끝에 맞춰 늘어나는 조각을, 가운데는 그대로 둔 채 화면 너비로 늘린다. 이미 늘린 것을 다시 불러도 같다.
/// 화면의 내용은 안전 영역에 맞춰 조금 줄어들 수 있어 5% 넉넉하게 늘린다. 틀이 이미 화면만큼 넓으면(iPhone 세로) 그대로 둔다.
static void fillWidth(void *piece, float own, float wide) {
    if (!piece) return;
    Vector2 size = ORIGINAL(kGetSizeDelta, Vector2, void *)(piece, NULL);
    if (fabsf(ORIGINAL(kGetRect, Rect4, void *)(piece, NULL).width - size.x - own) < 1) ORIGINAL(kSetSizeDelta, void, void *, Vector2)(piece, (Vector2){wide > own + 1 ? wide * 1.05f - own : 0, size.y}, NULL);
}

/// 화면 아래쪽에서 아이돌 목록을 담는 흰 띠도 내용 영역만큼만 그려진다. 목록은 가운데에 두고 띠의 바탕과 위아래 선만 화면 너비로 늘린다.
static void widenStrip(void *part, float wide, int depth) {
    void *top = findChild(part, "TopLine", 0), *bottom = top ? findChild(part, "BottomLine", 0) : NULL;
    if (bottom) {
        float own = ORIGINAL(kGetRect, Rect4, void *)(part, NULL).width;
        fillWidth(top, own, wide);
        fillWidth(bottom, own, wide);
        fillWidth(findChild(part, "Background", 0), own, wide);
    } else if (depth > 0) for (int i = 0, count = ORIGINAL(kChildCount, int, void *)(part, NULL); i < count; i++) widenStrip(ORIGINAL(kGetChild, void *, void *, int)(part, i, NULL), wide, depth - 1);
}

/// 위쪽의 배경을 제목과 같은 층에 둔 화면. 영역을 넓히면 제목이 창의 끝으로 가 버리므로 배경만 늘린다.
static void widenHeader(void *area, void *screen, float wide) {
    static const char *const pieces[][4] = {
        {"CompetitionUnitEditScreen", "Header", "Background"}, {"CompetitionUnitEditScreen", "Header", "Line"},
        {"CompetitionUnitSlotEditScreen", "UnitSlotEditInfoView", "MoveRoot", "Background"}, {"MissionDailyReleaseScreen", "Header"},
        {"ProduceResultLastNiaScreen", "InfoUIRoot", "White"}, {"StoryEventMissionMainStoryScreen", "Header", "Background"},
        {"RosterIdolCardVoiceScreen", "WhiteOverlay"}, {"StoryIdolSupportCardScreen", "BottomRoot", "ListRoot"}, {"StoryIdolSupportCardScreen", "BottomRoot", "ListRoot", "Background"}
    };
    for (size_t i = 0; i < sizeof(pieces) / sizeof(*pieces); i++) {
        if (!nameStarts(screen, pieces[i][0])) continue;
        void *frame = NULL, *piece = area;
        for (int step = 1; piece && step < 4 && pieces[i][step]; step++) piece = findChild(frame = piece, pieces[i][step], 0);
        if (piece) fillWidth(piece, ORIGINAL(kGetRect, Rect4, void *)(frame, NULL).width, wide);
    }
    // 서포트 커뮤의 얼굴 목록은 흰 띠 안에 있어 띠와 함께 넓어진다. 목록은 제자리에 둔다
    void *strip = nameStarts(screen, "StoryIdolSupportCardScreen") ? findChild(area, "BottomRoot", 0) : NULL, *list = strip ? findChild(strip, "ListRoot", 0) : NULL, *faces = list ? findChild(list, "Buttons", 0) : NULL;
    if (faces) ORIGINAL(kSetSizeDelta, void, void *, Vector2)(faces, (Vector2){MIN(0, ORIGINAL(kGetRect, Rect4, void *)(strip, NULL).width - ORIGINAL(kGetRect, Rect4, void *)(list, NULL).width), ORIGINAL(kGetSizeDelta, Vector2, void *)(faces, NULL).y}, NULL);
}

/// 너비가 1080으로 정해져 가운데에 놓인 띠. 가로로 긴 화면에서만 양 끝까지 늘린다.
static void widenFixed(void *piece, float wide) {
    if (piece) ORIGINAL(kSetSizeDelta, void, void *, Vector2)(piece, (Vector2){wide > 1920 ? wide * 1.05f : 1080, ORIGINAL(kGetSizeDelta, Vector2, void *)(piece, NULL).y}, NULL);
}

/// 메뉴(☰)는 단추 둘레에 반투명한 타일을 깔아 창 밖까지 이어지게 한다. 맨 바깥 타일은 가운데에서 1500까지라서, 그보다 넓은 창에서는 양 끝에 어두운 틈이 남는다.
/// 맨 바깥 타일과 그 뒤의 바탕만 바깥쪽으로 늘린다. 안쪽 끝과 단추는 제자리다. 프로듀스 안의 메뉴도 틀이 같다.
static void widenTiles(void *area, void *panels, float wide) {
    static const struct { const char *name; float width, inner; } tiles[] = {
        {"Top", 1984, 0}, {"Left", 1000, 504}, {"Right", 1000, 504}, {"SubLeft", 1000, 504}, {"SubRight", 1000, 504}, {"BottomLeft", 990, 507}, {"BottomRight", 990, 507}
    };
    float half = wide * 0.525f;
    for (size_t i = 0; i < sizeof(tiles) / sizeof(*tiles); i++) {
        void *tile = findChild(panels, tiles[i].name, 0);
        if (!tile) continue;
        float width = MAX(tiles[i].width, tiles[i].inner ? half - tiles[i].inner : half * 2);
        // 아래쪽 타일은 가운데가 기준점이라, 안쪽 끝이 움직이지 않게 기준점을 옮긴다
        if (nameStarts(tile, "Bottom")) ORIGINAL(kSetPivot, void, void *, Vector2)(tile, (Vector2){isNamed(tile, "BottomLeft") ? 1 - 495 / width : 495 / width, 1}, NULL);
        ORIGINAL(kSetSizeDelta, void, void *, Vector2)(tile, (Vector2){width, ORIGINAL(kGetSizeDelta, Vector2, void *)(tile, NULL).y}, NULL);
    }
    void *back = findChild(area, "Background", 0); // 두 배로 키워 둔 바탕
    if (back) ORIGINAL(kSetSizeDelta, void, void *, Vector2)(back, (Vector2){MAX(0, half - ORIGINAL(kGetRect, Rect4, void *)(area, NULL).width), ORIGINAL(kGetSizeDelta, Vector2, void *)(back, NULL).y}, NULL);
}

static void innerPicture(void *layer, void *area, float wide);

/// 제목 아래의 색 띠나 아래쪽의 흰 띠가 가운데에만 그려지는 화면.
static void widenBands(void *layer, void *area, float wide) {
    void *part, *inner;
    if (isNamed(layer, "ScreenCanvas")) {
        // 기록 상세(투어, 안교)와 메모리 계승의 도형 무늬. 무늬의 크기는 게임이 틀의 너비에 맞춘다
        fillWidth(findChild(area, "DecoPattern", 0), ORIGINAL(kGetRect, Rect4, void *)(area, NULL).width, wide);
        // 학생 명부의 P 아이돌 목록. 같은 띠를 쓰는 보이스 화면은 띠가 처음부터 화면만큼 넓다
        if (wide > 1920 && (part = findChild(area, "CharacterBustUpHeader", 0))) {
            float own = ORIGINAL(kGetRect, Rect4, void *)(part, NULL).width;
            fillWidth(findChild(part, "Mask", 0), own, wide);
            fillWidth(findChild(part, "Background", 0), own, wide);
        }
        // 프로듀스 준비의 아이돌 목록. 고른 아이돌의 이름과 능력치 뒤에 깐 흰 판이다. 안의 글자는 모두 가운데가 기준점이라 움직이지 않는다
        if ((part = findChild(area, "HeaderArea", 0)) && (inner = findChild(part, "IdolCardListDetailInfoView", 0))) {
            float own = ORIGINAL(kGetRect, Rect4, void *)(part, NULL).width;
            void *shade = findChild(part, "Background", 0);
            fillWidth(shade, own, wide);
            fillWidth(inner, own, wide);
            gHead = objectNumber(shade);
        }
        // 메모리 합성에서 고른 메모리의 정보 뒤와, 선발시험 메모리 변환의 제목 뒤에 깐 회색 판
        if ((part = findChild(area, "InheritSkillCandidateInfo", 0))) fillWidth(findChild(part, "BaseMemoryInfoBase", 0), ORIGINAL(kGetRect, Rect4, void *)(part, NULL).width, wide);
        if ((part = findChild(area, "HeaderBg", 0))) {
            fillWidth(part, ORIGINAL(kGetRect, Rect4, void *)(area, NULL).width, wide);
            gHead = objectNumber(part);
        }
        // 프로듀스 편성의 이름 띠와 그 아래의 흰 바탕
        if ((part = findChild(area, "ParameterRoot", 0)) && (inner = findChild(part, "DeckNameBg", 0))) {
            widenFixed(inner, wide);
            widenFixed(findChild(part, "ParameterBg", 0), wide);
        }
    } else if (isNamed(layer, "ScreenFrontCanvas")) {
        // 스토리 이벤트의 상자 가챠. 아래쪽의 흰 바탕과 그 위의 그러데이션이다. 바탕 안의 무늬는 처음부터 넓다
        if ((part = findChild(area, "BottomSimpleWhite", 0))) {
            fillWidth(part, ORIGINAL(kGetRect, Rect4, void *)(area, NULL).width, wide);
            gBase = objectNumber(part);
        }
    } else if (isNamed(layer, "ScreenHeaderFooterCanvas")) {
        // 모의 프로듀스 편성의 이름 띠. 흰 바탕은 처음부터 넓다
        if ((part = findChild(area, "TopContent", 0)) && (inner = findChild(part, "TitleContent", 0))) widenFixed(findChild(inner, "Base", 0), wide);
    } else if (isNamed(layer, "Canvas")) {
        // 미션 패스의 아래쪽 흰 띠
        if ((part = findChild(area, "ContentRoot", 0)) && (inner = findChild(part, "PtLabelBase", 0))) fillWidth(findChild(inner, "Shadow", 0), ORIGINAL(kGetRect, Rect4, void *)(inner, NULL).width, wide);
        if (!(part = ORIGINAL(kGetParent, void *, void *)(layer, NULL))) return;
        // 의상 화면의 의상 목록과 랜덤 설정. 아이돌 목록을 담는 흰 띠
        if (nameStarts(part, "CostumeListOverlay") || nameStarts(part, "CostumeRandomSettingOverlay")) widenStrip(area, wide, 2);
        // 프로듀스의 카드 커스터마이즈와 카드 외형 미리 보기. 카드 목록 뒤의 흐린 바탕
        else if (nameStarts(part, "ProduceCustomizeCardSelectorOverlay")) fillWidth(findChild(area, "BottomBase", 1), ORIGINAL(kGetRect, Rect4, void *)(area, NULL).width, wide);
        else if (nameStarts(part, "ProduceCardSkinPreviewOverlay") && (inner = findChild(area, "CardListComponent", 1))) fillWidth(findChild(inner, "background", 0), ORIGINAL(kGetRect, Rect4, void *)(inner, NULL).width, wide);
        else if (nameStarts(part, "PhotoFullScreenOverlay") || nameStarts(part, "MeishiDetailSheet")) innerPicture(layer, area, wide);
    } else if (isNamed(layer, "BackgroundRoot") && (part = findChild(area, "PanelRoot", 0))) widenTiles(area, part, wide);
}

/// 레슨과 시험에서 손패가 없을 때 뜨는 어두운 띠. 카드가 놓이는 영역에 있어 영역을 넓히지 않고 띠만 늘린다.
static void emptyHand(void *area) {
    void *message = findChild(area, "NoHandMessage", 1), *band = message ? findChild(message, "Bg", 0) : NULL;
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    if (band && height > 0) fillWidth(band, ORIGINAL(kGetRect, Rect4, void *)(message, NULL).width, 1920.f * (float)width / (float)height);
}

static void *aliveObject(int number) {
    void *object = number ? ORIGINAL(kObjectWithID, void *, int)(number, NULL) : NULL;
    return object && ((void **)object)[2] ? object : NULL;
}

/// 아이템 교환소처럼 아래쪽에 탭을 둔 화면의 흰 띠. 게임이 화면 너비로 늘려 두지만, 연 채로 창 크기를 바꾸면 바로 전 크기에 맞춰 버린다.
/// 게임이 정하는 값을 새 크기로 똑같이 넣는다. 탭이 알약 모양인 화면에서는 이 띠가 꺼져 있어 건드리지 않는다.
static void fitTabs(void *strip) {
    if (!ORIGINAL(kIsActive, bool, void *)(ORIGINAL(kGameObject, void *, void *)(strip, NULL), NULL)) return;
    void *group = ORIGINAL(kGetParent, void *, void *)(strip, NULL), *area = group;
    while (area && !isNamed(area, "ContentArea")) area = ORIGINAL(kGetParent, void *, void *)(area, NULL);
    float scale = area ? ORIGINAL(kGetScale, Vector3, void *)(area, NULL).x : 0; // 내용 영역은 안전 영역에 맞춰 조금 줄어든다
    if (scale > 0) ORIGINAL(kSetSizeDelta, void, void *, Vector2)(strip, (Vector2){MAX(1080, canvasWidth()) / scale, ORIGINAL(kGetSizeDelta, Vector2, void *)(strip, NULL).y}, NULL);
}

/// 옆으로 넘기는 띠와 탭은 게임이 왼쪽부터 채운다. 세로 화면에서는 늘 화면보다 길어서 괜찮지만, 넓은 화면에서는 다 들어가고도 남아 왼쪽에 몰린다.
/// 담는 틀을 내용만큼만 남기고 줄이면 게임이 그 틀을 화면 가운데에 두므로, 내용도 가운데로 온다. 내용이 창보다 길면 창 너비만큼 늘려 전처럼 넘겨 보게 한다.
/// 내용은 화면이 열린 뒤에 채워지고 고르는 조건에 따라 바뀌므로 매 프레임 본다. 어긋났을 때만 고친다.
enum { kRows = 12 };
static int gRows[kRows], gRowTurn;

static void setWidth(void *part, float width) {
    Vector2 size = ORIGINAL(kGetSizeDelta, Vector2, void *)(part, NULL);
    if (fabsf(size.x - width) > 0.5f) ORIGINAL(kSetSizeDelta, void, void *, Vector2)(part, (Vector2){width, size.y}, NULL);
}

static void *areaOf(void *part) {
    while (part && !isNamed(part, "ContentArea") && !isNamed(part, "UIContentArea") && !isNamed(part, "FrontUIContentArea")) part = ORIGINAL(kGetParent, void *, void *)(part, NULL);
    return part;
}

/// 띠가 쓸 수 있는 너비. 내용 영역은 안전 영역에 맞춰 조금 줄어들어 있어 그만큼 되돌린다.
static float rowRoom(void *part) {
    void *area = areaOf(part);
    float scale = area ? ORIGINAL(kGetScale, Vector3, void *)(area, NULL).x : 0;
    return scale > 0 ? canvasWidth() / scale : 0;
}

/// 아이돌 얼굴을 고르는 흰 띠와 의상 목록. 왼쪽에 "ALL"이 있는 화면에서는 그것까지 함께 옮긴다. 칸을 만들기 전에 줄이면 칸이 모자라므로 만든 뒤에 맞춘다.
static void centerRow(void *row) {
    void *scroll = findChild(row, "Scroll", 0) ?: findChild(row, "CampusHorizontalScrollView", 0), *view = scroll ? findChild(scroll, "Viewport", 0) : NULL, *content = view ? findChild(view, "Content", 0) : NULL;
    if (!content || ORIGINAL(kChildCount, int, void *)(content, NULL) < 1) return;
    float own = ORIGINAL(kGetRect, Rect4, void *)(ORIGINAL(kGetParent, void *, void *)(row, NULL), NULL).width, width = own;
    if (canvasWidth() > 1536) {
        float other = ORIGINAL(kGetRect, Rect4, void *)(row, NULL).width - ORIGINAL(kGetRect, Rect4, void *)(view, NULL).width;
        width = MIN(rowRoom(row), ORIGINAL(kGetSizeDelta, Vector2, void *)(content, NULL).x + other);
    }
    setWidth(row, width - own);
}

/// 교환소처럼 아래쪽에 둔 탭. 보이는 틀이 1000으로 정해져 있어 다 들어가는 창에서도 옆으로 넘어가 있다. 탭의 너비는 틀과 상관없이 정해진다.
static void centerTabs(void *strip) {
    void *group = ORIGINAL(kGetParent, void *, void *)(strip, NULL), *view = findChild(group, "ViewPort", 0), *content = view ? findChild(group, "Content", 0) : NULL;
    if (!content) return;
    float width = ORIGINAL(kGetSizeDelta, Vector2, void *)(content, NULL).x;
    setWidth(view, canvasWidth() > 1536 && width > 1 ? MIN(width, MAX(1000, rowRoom(group) - 80)) : 1000);
}

/// 선발시험 대전에서 상대와 나의 카드를 늘어놓는 줄. 게임은 이번 턴의 카드가 보이게 줄을 미는데, 카드가 틀보다 짧으면 거꾸로 밀어 오른쪽 끝에 붙인다.
/// 틀을 카드만큼 줄여 밀 곳을 없애고, 위의 이름과 턴 수도 같은 너비로 모은다. 그 사이의 선은 너비가 정해져 있어(1080일 때 818) 벌어진 만큼 늘린다.
static int gDecks[2];

static void centerDeck(void *deck) {
    void *list = findChild(deck, "ListContent", 0), *scroll = list ? findChild(list, "CampusHorizontalScrollView", 0) : NULL, *view = scroll ? findChild(scroll, "Viewport", 0) : NULL, *content = view ? findChild(view, "Content", 0) : NULL;
    void *top = findChild(deck, "TopRoot", 0), *name = top ? findChild(top, "Name", 0) : NULL, *line = top ? findChild(top, "Line", 0) : NULL;
    if (!content || !name || !line) return;
    float own = ORIGINAL(kGetRect, Rect4, void *)(ORIGINAL(kGetParent, void *, void *)(deck, NULL), NULL).width, cards = ORIGINAL(kGetSizeDelta, Vector2, void *)(content, NULL).x, width = own;
    if (canvasWidth() > 1536 && cards > 1) width = MIN(rowRoom(deck), MAX(1080, cards));
    setWidth(deck, width - own);
    setWidth(scroll, canvasWidth() > 1536 && cards > 1 ? MIN(0, cards - width) : 0);
    setWidth(line, MAX(0, width - 198 - ORIGINAL(kGetRect, Rect4, void *)(name, NULL).width));
}

/// 머리글, 정렬 단추, 개수처럼 내용 영역의 양 끝에 묶인 조각. 세로 화면에서는 목록 바로 위나 옆에 있지만, 넓은 화면에서는 목록이 가운데 1080 안에 남고 이 조각들만 창 끝으로 떨어져 나간다.
/// 세로 화면에서처럼 가운데 1080의 끝에 놓는다. 자리를 정하는 값은 게임이 움직이기도 하므로 두고, 기준점(pivot)을 옮긴 만큼만 조각을 옆으로 민다. pivot은 원본의 값이다.
/// 기준점은 조각의 너비에 대한 비율이라 글자가 바뀌어 너비가 달라지면 다시 계산해야 한다. 그래서 매 프레임 보고 어긋났을 때만 고친다.
enum { kToLeft = -1, kNarrow, kToRight, kOutRight, kIndent };
typedef struct { const char *screen, *root, *part; float pivot; int move; } Pull;
static const Pull kPulls[] = {
    {"", NULL, "ListOpenCloseButton", 1, kToLeft}, // 메모리를 고르는 화면 열두 곳
    {"PvpRate", NULL, "SortFilterButtons", 0.5f, kToLeft}, {"PvpRateUnitTemplateScreen", NULL, "ConfiguredCountLabel", 1, kToLeft},
    {"PvpRate", "StageDetailButton", "InfoButton", 0.5f, kToLeft}, {"ContestSlotDetailScreen", "StageDetailButton", "InfoButton", 0.5f, kToLeft},
    {"RefineSubMemoryListScreen", "RefineSubMemoryListSelectInfoView", "SwitchButton", 1, kToLeft},
    {"ItemExchangeScreen", NULL, "AllOnOffButton", 0, kToRight}, {"ItemExchangeScreen", NULL, "SurplusCheckBox", 1, kToLeft}, {"ItemExchangeScreen", NULL, "CoinHeader", 1, kToLeft},
    {"ExchangeItemListScreen", "Upper", "FadeRoot", 0, kNarrow}, {"GuildDonationScreen", "Upper", "DonationLimit", 1, kToLeft},
    {"ProduceCardConvertDetailScreen", NULL, "GuideButton", 0, kToRight}, {"ProduceCardConvertDetailScreen", NULL, "PlanFilterCheckBoxSubButton", 0.5f, kToLeft},
    {"ProducerRankingRecommendReplayScreen", NULL, "Header", 0, kNarrow}, {"ResearchEventRankingScreen", NULL, "Term", 0.5f, kToLeft},
    {"ProduceResultPhotoSave", NULL, "Count", 1, kToLeft}, {"CompetitionRewardScreen", NULL, "CompetitionGradeThumbnailView", 1, kToLeft},
    {"ProfileOthersScreen", "Upper", "SubButtons", 1, kToLeft}, {"ProfileOthersScreen", "Upper", "MeishiBlockButton", 0.5f, kToLeft},
    {"ProduceChallengeItemDeckEditScreen", "IdolHeader", "IdolCardProduceInfoChallengeView", 1, kToLeft}, {"ProduceChallengeItemDeckEditScreen", "ItemDeckView", "LimitUpLabel", 0.5f, kToLeft},
    {"ProduceChallengeItemDeckEditScreen", "ItemDeckView", "Line", 1, kToLeft}, {"ProduceChallengeItemDeckEditScreen", "ItemDeckView", "LimitUpSumLabel", 1, kToLeft},
    {"ProduceChallengeItemDeckEditScreen", "ItemDeckView", "LimitUpIcon", 1, kToLeft}, {"ProduceChallengeItemDeckEditScreen", "ItemDeckView", "LimitUpSumValue", 1, kToLeft},
    {"AngyaPreparationScreen", "ButtonArea", "SkipButton", 0.5f, kToLeft},
    {"StoryEventListScreen", "BottomRoot", "ListButton", 1, kToLeft}, {"StoryCampaignListScreen", "BottomRoot", "ListButton", 1, kToLeft},
    {"CostumeRandomSettingOverlay", "ContentRoot", "AllButton", 0, kToRight}, {"CostumeRandomSettingOverlay", "ContentRoot", "UseDefaultCostumeHeadSwitchButton", 1, kToLeft},
    {"SelectionMemorySellScreen", NULL, "SelectionMemoryInfoContainer", 0, kNarrow},
    {"SelectionMemoryListScreen", "SelectionMemoryContainer", "MemoryGradeIcon", 0, kToRight}, {"SelectionMemoryListScreen", "SelectionMemoryContainer", "SelectionMemoryThumbnail", 0, kToRight},
    {"SelectionMemoryListScreen", "SelectionMemoryContainer", "IdolCardThumbnail", 0, kToRight}, {"SelectionMemoryListScreen", "SelectionMemoryContainer", "IdolCardNameView", 0, kToRight},
    {"SelectionMemoryListScreen", "SelectionMemoryContainer", "MemoryTagIcon", 1, kToLeft}, {"SelectionMemoryListScreen", "SelectionMemoryContainer", "FullScreenButton", 1, kToLeft},
    {"SelectionMemoryListScreen", "SelectionMemoryContainer", "LockButton", 1, kToLeft},
    // 프로듀스 중의 "종료"는 화면의 오른쪽 끝에 붙은 반쪽 알약이다. 안전 영역이 없는 화면(Mac)에서는 좁힌 내용 영역의 끝에 붙어 창 한가운데서 잘려 보이므로 창 끝까지 내보낸다
    {"ScheduleShopScreen", NULL, "GoNextButton", 1, kOutRight}, {"ScheduleCustomizeScreen", "ButtonRoot", "GoNextButton", 1, kOutRight},
    {"ScheduleIntervalScreen", NULL, "CloseButton", 1, kOutRight}, {"RefineSetupScreen", NULL, "CloseButton", 1, kOutRight},
    {"ProduceCustomizeCardSelectorOverlay", "SelectCustomizeButtonRoot", "EndButton", 1, kOutRight},
    // 프로듀스 시작 확인. 이 화면만 게임이 내용 영역을 좁히지 않아, Mac에서는 단계 표시가 앞의 세 화면과 달리 창 왼쪽 끝으로 간다. 좁힌 내용 영역이 시작하는 자리로 들여놓는다
    {"ProduceStartScreen", "ProducePrepareProgressTitle", "DefaultTitle", 0, kIndent}, {"ProduceStartScreen", "ProducePrepareProgressTitle", "HifFinalRoundTitle", 0, kIndent}
};
static float gAreaLeft; // 게임이 좁힌 내용 영역의 왼쪽 끝. 좁히지 않는 화면(iPad)에서는 0이다
enum { kPulled = 64 };
static struct { int part; const Pull *how; } gPulled[kPulled];
static int gPullTurn;

static void pullPart(void *part, const Pull *how) {
    void *parent = ORIGINAL(kGetParent, void *, void *)(part, NULL);
    float own = parent ? ORIGINAL(kGetRect, Rect4, void *)(parent, NULL).width : 0;
    bool wide = canvasWidth() > 1536;
    if (own < 1 && how->move != kIndent) return;
    if (how->move == kNarrow) { setWidth(part, wide ? MIN(0, 1080 - own) : 0); return; }
    Rect4 now = ORIGINAL(kGetRect, Rect4, void *)(part, NULL);
    if (now.width < 1 || now.height < 1) return; // 아직 크기가 정해지지 않았다
    void *area = how->move == kOutRight ? areaOf(part) : NULL;
    if (area) own = ORIGINAL(kGetRect, Rect4, void *)(area, NULL).width;
    float shift = !wide ? 0 : how->move == kIndent ? -gAreaLeft * rowRoom(part) / canvasWidth() : area ? -MAX(0, rowRoom(part) - own) / 2 : -how->move * MAX(0, own - 1080) / 2;
    float pivot = how->pivot + shift / now.width;
    if (fabsf(pivot + now.x / now.width) * now.width > 0.5f) ORIGINAL(kSetPivot, void, void *, Vector2)(part, (Vector2){pivot, -now.y / now.height}, NULL);
}

static void watchPulls(void *layer, void *area) {
    if (!gOriginal[kSetPivot] || !gOriginal[kObjectWithID]) return;
    for (size_t i = 0; i < sizeof(kPulls) / sizeof(*kPulls); i++) {
        const Pull *how = &kPulls[i];
        void *screen = layer, *root = area, *part;
        for (int up = 0; screen && up < 5 && !nameStarts(screen, how->screen); up++) screen = ORIGINAL(kGetParent, void *, void *)(screen, NULL);
        if (!screen || !nameStarts(screen, how->screen)) continue;
        if (how->root) root = findChild(area, how->root, 4);
        if (!root || !(part = findChild(root, how->part, 0))) continue;
        int number = objectNumber(part), known = 0, slot = -1;
        for (int j = kPulled - 1; j >= 0; j--) { known |= gPulled[j].part == number; if (!gPulled[j].part) slot = j; }
        if (!number || known) continue;
        if (slot < 0) slot = gPullTurn++ % kPulled;
        gPulled[slot].part = number;
        gPulled[slot].how = how;
    }
}

static void watchRow(void *row) {
    int number = row ? objectNumber(row) : 0;
    if (!number) return;
    for (int i = 0; i < kRows; i++) if (gRows[i] == number) return;
    gRows[gRowTurn++ % kRows] = number;
}

/// 고른 칸을 가운데에 두고 옆으로 넘기는 줄. Mac에서는 게임이 내용 영역을 좁혀 줄도 거기서 잘리므로, 창 한가운데에서 칸이 반으로 끊긴다.
/// 줄의 너비가 바뀌면 양 끝의 여백은 게임이 다시 계산하지만, 칸의 수는 화면이 열릴 때 한 번만 정한다. 창에 맞춰 늘리면 좁은 창에서 열어 넓혔을 때 칸이 모자라 한쪽이 빈다.
/// 그래서 게임이 칸을 만들기 전에 가장 납작한 창(2.7:1)도 덮는 너비로 늘리고, 창 크기가 바뀌거나 화면이 돌아도 그대로 둔다. 창 밖으로 나간 만큼은 보이지 않는다.
/// 접힌 Duo와 다른 iPhone에서 연 줄은 원래대로 둔다. 연 채로 펼쳐도 바꾸지 않는다.
static struct { int row; float width; } gCarousels[4];
static int gCarouselTurn;

static void widenCarousel(void *area) {
    static const struct { const char *name; int depth; } rows[] = {
        {"PictureBookLiveSelectMusicList", 1}, {"MusicPlayerList", 2}, {"TourStageDetailList", 1}, {"AngyaStageDetailList", 1}
    };
    void *row = NULL;
    for (size_t i = 0; !row && i < sizeof(rows) / sizeof(*rows); i++) row = findChild(area, rows[i].name, rows[i].depth);
    int number = row ? objectNumber(row) : 0, slot = 0;
    if (!number) return;
    while (slot < 4 && gCarousels[slot].row != number) slot++;
    if (slot == 4) {
        slot = gCarouselTurn++ % 4;
        gCarousels[slot].row = number;
        gCarousels[slot].width = roomyNow() ? MAX(5200, rowRoom(row)) : 0;
    }
    if (gCarousels[slot].width) setWidth(row, gCarousels[slot].width - ORIGINAL(kGetRect, Rect4, void *)(ORIGINAL(kGetParent, void *, void *)(row, NULL), NULL).width);
}

/// 서클의 반응 상세. 아래쪽 흰 띠는 내용 영역만큼만 그려지고, 그 안의 탭은 왼쪽 끝에서 시작한다. 띠는 창 끝까지 늘리고, 탭을 보여 주는 틀은 탭의 너비로 줄여 가운데에 놓는다.
static int gReactions;

static void centerReactions(void *strip) {
    void *view = findChild(strip, "ViewPort", 0), *tabs = view ? findChild(view, "Root", 0) : NULL;
    if (!tabs) return;
    bool wide = canvasWidth() > 1536;
    float own = ORIGINAL(kGetRect, Rect4, void *)(ORIGINAL(kGetParent, void *, void *)(strip, NULL), NULL).width, width = ORIGINAL(kGetRect, Rect4, void *)(tabs, NULL).width, room = MAX(own, rowRoom(strip));
    setWidth(strip, wide ? room - own : 0);
    setWidth(view, wide && width > 1 ? MIN(0, width - room) : 0);
}

/// 세로로 긴 화면에 맞춘 팝업 가운데 높이가 고정된 것은 창보다 길어 제목이 창 위로 잘린다(콘테스트 자동 편성). 팝업 위에 조언을 띄우는 것(연수)도 그렇다. 아래 끝은 그대로 두고 창에 들어갈 만큼만 줄인다.
/// 게임이 크기를 다시 정하기도 하므로 매 프레임 본다. 넘친 적이 없는 팝업은 건드리지 않는다.
enum { kSheets = 4 };
static struct { int area; bool shrunk[2]; } gSheets[kSheets];
static int gSheetTurn;

static void shrink(void *part, float tall, float room, bool *shrunk) {
    if (tall <= room + 2 && !*shrunk) return;
    float scale = tall > room + 2 ? (room - 16) / tall : 1;
    *shrunk = scale < 1;
    if (fabsf(ORIGINAL(kGetScale, Vector3, void *)(part, NULL).x - scale) > 0.001f) zoom(part, scale);
}

static void fitSheet(int index) {
    void *area = aliveObject(gSheets[index].area), *move = area ? findChild(area, "SheetMoveRoot", 0) : NULL, *sheet = move ? findChild(move, "SheetRoot", 0) : NULL, *guide;
    if (!sheet) { gSheets[index].area = 0; return; }
    float room = ORIGINAL(kGetRect, Rect4, void *)(move, NULL).height, tall = ORIGINAL(kGetRect, Rect4, void *)(sheet, NULL).height;
    if (room < 100) return;
    shrink(sheet, tall, room, &gSheets[index].shrunk[0]);
    if (!(guide = findChild(area, "GuideRoot", 0))) return;
    float base = tall + 40; // 조언은 팝업의 40 위에 놓이고, 얼굴 그림이 조언의 위로 151 더 나온다
    if (room > base + 100) shrink(guide, ORIGINAL(kGetRect, Rect4, void *)(guide, NULL).height + 151, room - base, &gSheets[index].shrunk[1]);
}

static void watchSheet(void *area) {
    int number = findChild(area, "SheetMoveRoot", 0) ? objectNumber(area) : 0;
    if (!number) return;
    for (int i = 0; i < kSheets; i++) if (gSheets[i].area == number) return;
    int slot = -1;
    for (int i = 0; i < kSheets; i++) if (!gSheets[i].area) slot = i;
    if (slot < 0) { // 빈자리가 없으면 오래된 것을 밀어낸다. 줄여 둔 크기는 되돌려 놓는다
        slot = gSheetTurn++ % kSheets;
        void *old = aliveObject(gSheets[slot].area), *move = old ? findChild(old, "SheetMoveRoot", 0) : NULL, *parts[2] = { move ? findChild(move, "SheetRoot", 0) : NULL, old ? findChild(old, "GuideRoot", 0) : NULL };
        for (int i = 0; i < 2; i++) if (parts[i] && gSheets[slot].shrunk[i]) zoom(parts[i], 1);
    }
    gSheets[slot].area = number;
    gSheets[slot].shrunk[0] = gSheets[slot].shrunk[1] = false;
}

static void settleRows(void) {
    if (!gOriginal[kObjectWithID] || !gOriginal[kGetParent] || !gOriginal[kGetScale]) return;
    for (int i = 0; i < kRows; i++) {
        void *row = aliveObject(gRows[i]);
        if (row) centerRow(row);
        else gRows[i] = 0;
    }
    void *tabs = aliveObject(gTabs);
    if (tabs) centerTabs(tabs);
    if ((tabs = aliveObject(gReactions))) centerReactions(tabs);
    for (int i = 0; i < 2; i++) {
        void *deck = gDecks[i] ? aliveObject(gDecks[i]) : NULL;
        if (deck) centerDeck(deck);
    }
    for (int i = 0; i < kPulled; i++) {
        void *part = gPulled[i].part ? aliveObject(gPulled[i].part) : NULL;
        if (part) pullPart(part, gPulled[i].how);
        else gPulled[i].part = 0;
    }
    if (gOriginal[kSetScale]) for (int i = 0; i < kSheets; i++) if (gSheets[i].area) fitSheet(i);
}

/// 화면의 끝에 붙는 조각은 게임의 CampusAnchor나 CustomAnchor가 자리를 잡는다. 연 채로 창 크기를 바꾸면 바로 전 크기에 맞추거나 다시 맞추지 않아 틈이 생긴다.
/// 게임이 자리를 잡는 함수를 새 크기에서 한 번 더 부른다. 후킹 목록에는 빈자리가 없어 객체의 가상 함수표에서 이름으로 찾는다. 표의 길이는 0x12a에 있고, 찾은 자리의 [0]이 함수, [1]이 그 함수의 정보다.
static void *const *virtualCall(void *object, const char *call) {
    const char *type = *(const char **)object;
    void *const *table = (void *const *)(type + 0x138);
    for (int i = 0, count = *(const uint16_t *)(type + 0x12a); i < count; i++) {
        const char *info = table[i * 2 + 1], *name = info ? *(const char *const *)(info + 0x18) : NULL;
        if (name && !strcmp(name, call)) return &table[i * 2];
    }
    return NULL;
}

static void applyAnchor(void *anchor, const char *call) {
    void *const *fit = virtualCall(anchor, call), *const *shown = virtualCall(anchor, "IsActive");
    // 숨은 화면은 다시 나타날 때 게임이 맞춘다
    if (fit && shown && ((bool (*)(void *, void *))shown[0])(anchor, shown[1])) ((void (*)(void *, void *))fit[0])(anchor, fit[1]);
}

static void anchorAgain(int number, const char *call) {
    void *part = aliveObject(number), *anchor = part ? component(part, "CustomAnchor") : NULL;
    if (anchor) applyAnchor(anchor, call);
}

/// CampusAnchor는 모두 한 관리자의 집합(0x20)에 들어 있다. 화면이 돌거나 창 크기가 바뀌면 게임도 이 집합을 다시 맞추지만, 화면마다 새 크기가 되는 때가 달라 옛 크기로 셈한 것이 남는다.
/// 그러면 위쪽 배경이 얇은 띠로 줄거나 목록의 아래쪽이 빈다(이벤트 랭킹, 메모리 고르기, 카드 변환). 관리자는 아무 CampusAnchor에게나 물어서 찾는다.
static int gAnchors;

static void anchorsAgain(void) {
    void *manager = gAnchors ? aliveObject(gAnchors) : NULL;
    const char *set = manager ? *(const char **)((char *)manager + 0x20) : NULL, *name = set ? *(const char *const *)(*(const char *const *)set + 0x10) : NULL;
    if (!manager) gAnchors = 0;
    if (!name || strcmp(name, "HashSet`1")) return;
    // HashSet의 0x18이 칸의 배열이고 0x24가 써 본 칸의 수다. 칸은 해시(음수면 빈칸), 다음 칸, 값으로 16바이트씩이다. 부르는 동안 바뀔 수 있어 매번 새로 읽는다
    for (int i = 0; i < *(const int *)(set + 0x24); i++) {
        const char *slots = *(const char *const *)(set + 0x18);
        if (!slots || i >= *(const int *)(slots + 0x18)) return;
        const char *slot = slots + 0x20 + i * 16;
        void *anchor = *(const int *)slot < 0 ? NULL : *(void *const *)(slot + 8);
        if (anchor && *(void **)((char *)anchor + 0x10)) applyAnchor(anchor, "ApplyAnchors"); // 0x10이 비면 이미 없어진 것이다
    }
}

static bool findAnchors(void *parent, int depth) {
    for (int i = 0, count = ORIGINAL(kChildCount, int, void *)(parent, NULL); i < count; i++) {
        void *part = ORIGINAL(kGetChild, void *, void *, int)(parent, i, NULL), *anchor = part ? component(part, "CampusAnchor") : NULL;
        void *const *ask = anchor ? virtualCall(anchor, "get_Manager") : NULL, *manager = ask ? ((void *(*)(void *, void *))ask[0])(anchor, ask[1]) : NULL;
        if (manager && (gAnchors = objectNumber(manager))) return true;
        if (part && depth && findAnchors(part, depth - 1)) return true;
    }
    return false;
}

/// 뮤직의 곡 제목과 그 아래 가수·작사가 줄. 게임은 글이 틀보다 길면 왼쪽 끝에서 시작해 옆으로 흘리고, 짧으면 가운데에 놓는다. 곡이 바뀔 때만 견주므로
/// 연 채로 화면을 돌리거나 창을 넓히면 이제 다 들어가는 글이 왼쪽 끝에 붙은 채 계속 흐르고, 반대로 좁히면 양 끝이 잘린 채 멈춰 있다. 게임이 쓰는 함수를 새 너비에서 한 번 더 부른다.
/// 함수와 필드는 형식의 목록에서 이름으로 찾는다. 0x80이 필드(이름 0, 자리 24, 32바이트씩)이고 0x124가 그 수, 0x98이 함수이고 0x120이 그 수다.
static int gMusic;

static void *fieldPlace(void *object, const char *want) {
    for (const char *type = *(const char **)object; type; type = *(const char *const *)(type + 0x58)) { // 0x58은 부모 형식
        const char *fields = *(const char *const *)(type + 0x80);
        for (int i = 0, count = fields ? *(const uint16_t *)(type + 0x124) : 0; i < count; i++) {
            const char *name = *(const char *const *)(fields + i * 32);
            if (name && !strcmp(name, want)) return (char *)object + *(const int *)(fields + i * 32 + 24);
        }
    }
    return NULL;
}

static void *fieldNamed(void *object, const char *want) {
    void **place = fieldPlace(object, want);
    return place ? *place : NULL;
}

/// 찾은 자리의 [0]이 함수이고, 그 자리 자체를 함수의 정보로 넘긴다.
static void *const *methodNamed(void *object, const char *want) {
    for (const char *type = object ? *(const char **)object : NULL; type; type = *(const char *const *)(type + 0x58)) {
        void *const *const *calls = *(void *const *const *const *)(type + 0x98);
        for (int i = 0, count = calls ? *(const uint16_t *)(type + 0x120) : 0; i < count; i++) {
            const char *name = calls[i] ? calls[i][3] : NULL;
            if (name && !strcmp(name, want)) return calls[i][0] ? calls[i] : NULL;
        }
    }
    return NULL;
}

static void creditsAgain(void *screen) {
    void *view = component(screen, "MusicPlayerScreenView"), *const *update = methodNamed(view, "UpdateInfoScrollText");
    static const char *const rows[][2] = {{"_titleScrollerView", "_currentTitleText"}, {"_infoScrollerView", "_currentInfoText"}};
    for (int i = 0; update && i < 2; i++) {
        void **scroller = fieldNamed(view, rows[i][0]), **text = fieldNamed(view, rows[i][1]);
        if (scroller && scroller[2] && text && text[2]) ((void (*)(void *, void *, void *))update[0])(scroller, text, (void *)update);
    }
}

/// 교환소의 탭은 넓은 창에서 모두 보이다가 창이 좁아지면 줄의 가운데만 남아, 고른 탭이 끝에서 잘린다. 잘렸을 때만 게임이 탭을 고를 때와 같은 자리로 민다.
/// 고른 탭의 번호는 화면마다 다른 곳에 있어, 고른 탭을 따라다니는 줄(bar)과 가장 가까운 탭으로 찾는다. 사람이 줄을 밀고 있으면 두지만, 다 들어갈 때는 가운데에 있으므로 밀 것이 없다.
static void tabsAgain(void *strip) {
    void *group = component(ORIGINAL(kGetParent, void *, void *)(strip, NULL), "CampusDynamicSimpleTabButtonGroup");
    char *scroll = group ? fieldNamed(group, "_scrollRect") : NULL, *tabs = group ? fieldNamed(group, "<ActiveTabButtons>k__BackingField") : NULL;
    void *view = scroll ? fieldNamed(scroll, "m_Viewport") : NULL;
    void *const *findBar = methodNamed(group, "get_SelectedBarRect"), *const *place = methodNamed(group, "GetButtonBarPosition"), *const *left = methodNamed(group, "GetButtonScrollPosition");
    void *const *now = methodNamed(group, "GetCurrentScrollPosition"), *const *want = methodNamed(group, "GetButtonFixedScrollPosition"), *const *move = methodNamed(group, "SetScroll");
    if (!view || !tabs || !findBar || !place || !left || !now || !want || !move) return;
    const char *kind = *(const char *const *)(*(const char *const *)tabs + 0x10);
    if (!strchr(kind, '[') || (uintptr_t)fieldNamed(scroll, "m_Dragging") & 0xff) return; // 배열이 아니면 모르는 모양이다. m_Dragging은 1바이트다
    void *bar = ((void *(*)(void *, void *))findBar[0])(group, (void *)findBar), *const *where = methodNamed(bar, "get_position");
    if (!where) return;
    float at = ((Vector3 (*)(void *, void *))where[0])(bar, (void *)where).x, near = INFINITY;
    int count = *(const int *)(tabs + 0x18), picked = -1;
    for (int i = 0; i < count; i++) {
        float far = fabsf(((Vector3 (*)(void *, int, void *))place[0])(group, i, (void *)place).x - at);
        if (far < near) near = far, picked = i;
    }
    void *tab = picked < 0 ? NULL : ((void **)(tabs + 0x20))[picked];
    if (!tab) return;
    float from = ((float (*)(void *, int, void *))left[0])(group, picked, (void *)left), to = from + ORIGINAL(kGetRect, Rect4, void *)(transformOf(tab), NULL).width;
    float shown = ((float (*)(void *, void *))now[0])(group, (void *)now), width = ORIGINAL(kGetRect, Rect4, void *)(view, NULL).width;
    if (from > shown - 1 && to < shown + width + 1) return;
    ((void (*)(void *, float, void *))move[0])(group, ((float (*)(void *, int, void *))want[0])(group, picked, (void *)want), (void *)move);
}

/// 창 크기가 바뀌면, 열릴 때 한 번만 맞춘 것을 다시 맞춘다. 화면의 배치가 새 크기로 바뀌는 데 몇 프레임이 걸리므로 그동안 되풀이한다.
static void settleSize(void) {
    static float last;
    static int turns;
    float now = canvasWidth();
    if (now != last) turns = 10;
    last = now;
    if (turns <= 0 || !gOriginal[kObjectID] || !gOriginal[kObjectWithID]) return;
    turns--;
    void *view;
    if ((view = aliveObject(gLoading))) fitLoading(view);
    if ((view = aliveObject(gMemoryBack))) fitMemoryBack(view);
    if ((view = aliveObject(gReward))) fitReward(view);
    if ((view = aliveObject(gPlate))) fitPlate(view);
    if ((view = aliveObject(gTabs))) fitTabs(view);
    anchorsAgain();
    // 아이돌 목록과 메모리 변환의 위쪽 판, 상자 가챠의 아래쪽 바탕. CustomAnchor는 설정에 따라 OnEnable과 Start 가운데 하나에서만 자리를 잡는다.
    // 메모리 변환의 판은 위 끝을 CampusAnchor가, 아래 끝을 CustomAnchor가 정하므로 이 순서여야 한다
    for (int i = 0; i < 2; i++) {
        int number = i ? gBase : gHead;
        anchorAgain(number, "OnEnable");
        anchorAgain(number, "Start");
    }
    if (!turns && (view = aliveObject(gMusic))) creditsAgain(view); // 부를 때마다 처음부터 다시 흐르므로 마지막에 한 번만 부른다
    if (!turns && (view = aliveObject(gTabs))) tabsAgain(view); // 탭을 담는 틀이 새 너비로 바뀐 뒤에 본다
}

/// "남은 3턴"처럼 레슨과 시험의 한가운데를 가로지르는 띠와, 콘테스트에서 턴이 바뀔 때 아래쪽을 덮는 어두운 막. 모두 내용 영역만큼만 그려진다.
/// 레슨, 시험, 콘테스트마다 다른 이 부분은 게임이 화면을 연 뒤에 따로 만들어 넣는다. 그래서 넣을 자리를 적어 두었다가 들어오면 늘린다.
static int gExamSlot, gExamView;

static void settleExam(void) {
    void *slot = gExamSlot ? aliveObject(gExamSlot) : NULL;
    int count = slot ? ORIGINAL(kChildCount, int, void *)(slot, NULL) : 0;
    if (!count) return;
    void *view = ORIGINAL(kGetChild, void *, void *, int)(slot, count - 1, NULL), *head, *low, *part;
    int number = ORIGINAL(kObjectID, int, void *)(view, NULL);
    if (number == gExamView) return;
    gExamView = number;
    float own = ORIGINAL(kGetRect, Rect4, void *)(view, NULL).width;
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    if (height <= 0) return;
    float wide = 1920.f * (float)width / (float)height;
    if ((head = findChild(view, "HeaderRoot", 0)) && (part = findChild(head, "OverlayTurn", 1))) fillWidth(findChild(part, "Base", 0), own, wide);
    if (!(low = findChild(view, "BottomContent", 0))) return;
    fillWidth(findChild(low, "ScoreRoot", 0), own, wide);
    for (int i = 0, parts = ORIGINAL(kChildCount, int, void *)(low, NULL); i < parts; i++) {
        part = ORIGINAL(kGetChild, void *, void *, int)(low, i, NULL);
        fillWidth(findChild(part, "OverlayBase", 0), own, wide);
        fillWidth(findChild(part, "TurnOverlayMask", 0), own, wide);
    }
}

/// 화면을 열 때와 창 크기가 바뀔 때마다 다시 맞춘다. 하드 보너스가 시작될 때 지나가는 띠는 처음부터 들어 있다.
static void examBands(void *area, float wide) {
    void *user = findChild(area, "ExamUserContents", 0), *slot = user ? findChild(user, "TypeContainer", 0) : NULL;
    if (!slot || !gOriginal[kObjectID] || !gOriginal[kObjectWithID]) return;
    fillWidth(findChild(user, "HardBonusStartAnimationView", 0), ORIGINAL(kGetRect, Rect4, void *)(user, NULL).width, wide);
    gExamSlot = ORIGINAL(kObjectID, int, void *)(slot, NULL);
    gExamView = 0;
}

static void laterPattern(void *area, float wide);
static void stretch(void *rect, float wide);

/// 스킬 카드 스킨을 얻을 때 40도로 기울어 지나가는 색 띠 세 장. 길이가 2500이라 넓은 화면에서는 양 끝이 잘려 보인다.
/// 연출이 띠마다 자리와 굵기를 움직이므로, 셋을 담은 묶음을 띠 방향으로만 늘려 길이와 움직이는 거리를 함께 키운다.
static void skinBands(void *area, float wide) {
    void *player = findChild(area, "ProduceCardSkinGashaCutinPlayer", 2), *turned = player ? findChild(player, "Rotate", 1) : NULL;
    float shrink = ORIGINAL(kGetScale, Vector3, void *)(area, NULL).x;
    if (turned && shrink > 0) stretch(findChild(turned, "Base", 0), (wide * 0.766f + 1920 * 0.643f) / shrink / 2500);
}

/// "TAP으로 진행"처럼 빈 곳을 눌러 넘기거나 닫는 화면. 누르는 영역이 내용 영역만큼이라 넓은 화면에서는 양옆을 눌러도 반응이 없다.
/// 크기는 그대로 두고 누름을 판정하는 여백만 창 밖까지 넓힌다. 다른 버튼은 이 영역보다 위에 있어 그대로 눌린다. 창보다 넓어도 상관없어 크기가 바뀔 때 다시 계산하지 않는다.
static const struct { const char *screen, *root, *part; } kTouches[] = {
    {"ProduceBeforeLiveEvaluate", "InfoUIRoot", "NextTouchArea"}, {"ContestMatchResultScreen", "ButtonRoot", "NextButton"},
    {"AuditionStartCharacterInfoAnimOverlay", "FrontUIContentArea", "DismissButton"}, {"DearnessLevelUpReceiveOverlay", "TapButtonRoot", "Button"},
    {"CompetitionTopScreen", "CompetitionTopRankRewardResultView", "OvelayButton"}, {"CompetitionTopScreen", "CompetitionTopGradeResultView", "OvelayButton"},
    {"PvpRateTopScreen", "PvpRateRankRewardResult", "OvelayButton"}, {"PvpRateTopScreen", "PvpRateGradeResult", "OvelayButton"},
    {"MemoryReviewPhotoSelectScreen", "FullImageRoot", "FullCloseButton"}, {"PhotographyPhotoSaveScreen", "FullImageRoot", "Button"},
    {"MeishiDetailSheet", "UIContentArea", "FullScreenMeishi"}, {"ProduceAuditionSelectScreen", "ContentArea", "ClearButton"}, {"AngyaPreparationScreen", "ScreenHeaderFooterCanvas", "BackgroundButton"}
};

static void widenTouches(void *layer) {
    for (size_t i = 0; i < sizeof(kTouches) / sizeof(*kTouches); i++) {
        void *screen = layer, *root, *part, *touch;
        for (int up = 0; screen && up < 5 && !nameStarts(screen, kTouches[i].screen); up++) screen = ORIGINAL(kGetParent, void *, void *)(screen, NULL);
        if (!screen || !(root = findChild(screen, kTouches[i].root, 4)) || !(part = findChild(root, kTouches[i].part, 3)) || !(touch = component(part, "BoxTouchArea"))) continue;
        float *margin = fieldPlace(touch, "m_RaycastPadding"); // 왼쪽, 아래, 오른쪽, 위. 음수면 넓어진다
        if (margin) margin[0] = margin[2] = -4000;
    }
}

static void contentArea(void *self, void *area, void *canvas, void *method) {
    void *layer = area ? ORIGINAL(kGetParent, void *, void *)(area, NULL) : NULL, *screen, *header;
    if (layer && FIELD(self, kContentLimit, float) < 1 && widerArea(layer)) FIELD(self, kContentLimit, float) = 100;
    ORIGINAL(kContentArea, void, void *, void *, void *)(self, area, canvas, method);
    if (layer && isNamed(layer, "HandPresenter")) emptyHand(area);
    if (layer && isNamed(layer, "ScreenCanvas") && (header = findChild(area, "CharacterBustUpHeader", 0))) widenScroll(findChild(header, "SimpleScrollResearchBackground", 0), ORIGINAL(kGetRect, Rect4, void *)(area, NULL).width); // 이벤트 순위
    if (!layer) return;
    float wide = ORIGINAL(kGetRect, Rect4, void *)(layer, NULL).width;
    if (FIELD(self, kContentLimit, float) < 1 && fabsf(wide - canvasWidth()) < 1) {
        float inside = ORIGINAL(kGetRect, Rect4, void *)(area, NULL).width * ORIGINAL(kGetScale, Vector3, void *)(area, NULL).x;
        gAreaLeft = inside > 1 && inside < wide * 0.9f ? (wide - inside) / 2 : 0;
    }
    widenBands(layer, area, wide);
    if ((header = findChild(area, "BodyCostumeList", 2)) && (header = ORIGINAL(kGetParent, void *, void *)(header, NULL))) { // 의상 목록 뒤의 반투명한 띠. 목록이 내용 영역보다 길어질 수 있다
        float own = ORIGINAL(kGetRect, Rect4, void *)(header, NULL).width;
        fillWidth(findChild(header, "BackgroundTop", 0), own, wide);
        fillWidth(findChild(header, "BackgroundBottom", 0), own, wide);
    }
    laterPattern(area, wide * 1.05f); // 내용 영역은 안전 영역에 맞춰 조금 줄어들 수 있어 5% 넉넉하게 키운다
    if (isNamed(layer, "ScreenCanvas")) examBands(area, wide);
    skinBands(area, wide);
    static const char *const sides[] = {"RivalRoot", "PlayerRoot"};
    for (int i = 0; i < 2; i++) if ((header = findChild(area, sides[i], 0)) && (header = findChild(header, "MemoryRemakeBattlePlayerDeckView", 0))) gDecks[i] = objectNumber(header);
    if (gOriginal[kFindPart] && gOriginal[kObjectWithID] && !(gAnchors && aliveObject(gAnchors))) findAnchors(area, 2);
    watchPulls(layer, area);
    widenTouches(layer);
    watchSheet(area);
    if ((header = findChild(area, "AchievementReceiveResultList", 1))) fillWidth(findChild(header, "TopFade", 0), ORIGINAL(kGetRect, Rect4, void *)(header, NULL).width, canvasWidth()); // 업적 보상 위쪽의 그늘
    if ((header = findChild(area, "ReactionTab", 1))) gReactions = objectNumber(header);
    widenCarousel(area);
    watchRow(findChild(area, "CharacterCircleThumbnailSelectList", 2));
    watchRow(findChild(area, "BodyCostumeList", 2));
    watchRow(findChild(area, "HairCostumeList", 2));
    if ((screen = ORIGINAL(kGetParent, void *, void *)(layer, NULL)) && nameStarts(screen, "MusicPlayerScreen")) gMusic = objectNumber(screen);
    if ((screen = ORIGINAL(kGetParent, void *, void *)(layer, NULL)) && nameStarts(screen, "StoryIdolSupportCardScreen") && (header = findChild(area, "ListRoot", 1))) watchRow(findChild(header, "Buttons", 0));
    if (!isNamed(layer, "ScreenHeaderFooterCanvas")) return;
    widenStrip(area, wide, 2);
    if ((header = findChild(area, "CampusDynamicSimpleTabButtonGroup", 1)) && (header = findChild(header, "BackgroundType02", 0))) gTabs = objectNumber(header);
    if ((screen = ORIGINAL(kGetParent, void *, void *)(layer, NULL))) widenHeader(area, screen, wide);
}

// MARK: 명함

/// 명함 화면의 위쪽에는 고른 명함을 크게 키워 흐리게 깐다. 그 너비가 1536이라 넓은 화면에서는 양옆이 빈다.
/// 화면을 열 때와 창 크기가 바뀔 때 맞춘다. 명함을 까는 SetBackMeishiView는 부르는 쪽에 합쳐져 있어 걸 수 없다. 그사이 화면이 사라질 수 있어 번호로 다시 찾는다.
static int gCard;

static void fitCard(void) {
    void *card = gCard ? ORIGINAL(kObjectWithID, void *, int)(gCard, NULL) : NULL;
    if (!card || !((void **)card)[2]) { gCard = 0; return; }
    int width = ((int (*)(void *))gOriginal[kScreenWidth])(NULL), height = ((int (*)(void *))gOriginal[kScreenHeight])(NULL);
    // 화면의 내용은 안전 영역에 맞춰 조금 줄어들 수 있어 5% 넉넉하게 키운다
    if (height > 0) zoom(transformOf(card), MAX(1, 1920.f * (float)width / (float)height * 1.05f / 1536));
}

static void cardBack(void *self, void *method) {
    ORIGINAL(kCardBack, void, void *)(self, method);
    void *page = FIELD(self, kCardPage, void *), *view = page ? FIELD(page, kCardView, void *) : NULL;
    if (!view) return;
    gCard = ORIGINAL(kObjectID, int, void *)(view, NULL);
    fitCard();
}

// MARK: 메뉴 화면 위쪽의 그림

/// 소지품, 상점, 앨범처럼 위쪽에 그림을 둔 화면 54개는 틀이 같다. 그림의 너비가 1440이라 넓은 화면에서는 양옆이 세로로 뚝 끊긴다.
/// 아래쪽 곡선을 만드는 원과 그 위의 유리판, 선은 가로로만 늘려 높이를 지키고, 그림은 비율을 지키며 키운다.
static void heroPicture(void *part, void *root, float wide) {
    void *image = findChild(root, "HeroImage", 0), *picture = image ? findChild(image, "RawImage", 0) : NULL;
    if (!picture) return;
    float own = ORIGINAL(kGetScale, Vector3, void *)(image, NULL).x; // 줄여서 쓰는 화면이 하나 있다
    // 게임이 그림의 중심으로 삼는 높이(아래에서 65%)를 움직이지 않고 키운다. 원으로 자르지 않는 '아이돌 길'은 그림에 제목이 있어, 한가운데를 기준으로 키워야 제목이 단추에 가리지 않는다
    void *circle = findChild(part, "CircleMaskTarget", 0);
    bool round = circle && ORIGINAL(kIsActive, bool, void *)(ORIGINAL(kGameObject, void *, void *)(circle, NULL), NULL);
    ORIGINAL(kSetPivot, void, void *, Vector2)(picture, (Vector2){0.5f, wide > 1 && round ? 0.65f : 0.5f}, NULL);
    zoom(picture, wide > 1 && own > 0 && own < 1 ? wide / own : wide);
}

// MARK: 로고가 들어 있는 그림

/// 이벤트 커뮤의 그림과 교환소의 위쪽 그림에는 로고가 그려져 있다. 키우면 로고가 잘리고, 그대로 두면 그림이 가운데에서 끊긴다.
/// 그래서 게임의 그림은 크기도 내용도 건드리지 않고, 그 바깥에만 같은 그림을 화면 너비만큼 키워 흐리게 깐다. 게임의 가챠 화면과 같은 모양이다. 깔지 못해도 게임이 그린 그대로 남는다.
/// 왼쪽과 오른쪽 조각은 게임의 그림 안에 넣어 함께 켜지고 꺼지고 움직이게 한다. 가운데는 비워 두므로 로고가 겹쳐 비치지 않는다.
enum { kPosterSides = 2, kPosters = 32 };
typedef struct {
    int picture, source, drawn, measured, sides[kPosterSides], sheet; // source는 지금 그림, drawn은 판에 그린 그림, measured는 여백을 찾아본 그림
    float width, wide, placed, margin[2]; // placed는 조각을 놓을 때의 wide
    Rect4 color;
    bool shown;
} Poster;
static Poster gPoster[kPosters];
static BOOL gPosters; // 필요한 함수가 모두 있는지
static float gScreenWide; // 화면 너비를 3:4 화면의 너비(1440)로 나눈 값

/// 그림이 실제로 켜져 있는지(IsActive)와 색(get_color)은 객체의 가상 함수표에서 이름으로 찾아 부른다. 찾은 자리의 [0]이 함수, [1]이 그 함수의 정보다.
static void **pictureCall(void *image, bool color) {
    static void *type, **found[2];
    if (type != *(void **)image) {
        void **table = (void **)(*(char **)image + 0x138);
        type = *(void **)image;
        found[0] = found[1] = NULL;
        for (int i = 4; i < 40; i++) {
            const char *info = table[i * 2 + 1], *name = info ? *(const char **)(info + 0x18) : NULL;
            if (name && !strcmp(name, "IsActive")) found[0] = &table[i * 2];
            if (name && !strcmp(name, "get_color")) found[1] = &table[i * 2];
        }
        if (!found[0] || !found[1]) NSLog(@"[GKMacFix] picture calls missing");
    }
    return found[0] && found[1] ? found[color] : NULL;
}
static bool pictureOn(void *image) {
    void **call = pictureCall(image, false);
    return call && ((bool (*)(void *, void *))call[0])(image, call[1]);
}

/// 흐린 그림을 담는 작은 판. 한 번 만들면 계속 쓴다. 화면에 나와 있는 동안에는 돌려주면 안 되고, 그림 하나에 0.1MB쯤 든다. 게임이 지난 화면을 숨긴 채 남겨 둘 수 있어 자리는 넉넉히 둔다.
static void *posterSheet(int *number, int width, int height) {
    void *sheet = aliveObject(*number);
    if (sheet || !(sheet = ORIGINAL(kGetSheet, void *, int, int)(width, height, NULL))) return sheet;
    *number = objectNumber(sheet);
    return sheet;
}

/// 절반씩 줄였다가 다시 키우면 고르게 흐려진다.
static bool blurPoster(Poster *poster, void *source) {
    if (poster->drawn == poster->source && aliveObject(poster->sheet)) return true;
    static const int size[][2] = {{360, 270}, {180, 135}, {90, 68}, {45, 34}, {90, 68}};
    static int number[5];
    void *step[6];
    for (int i = 0; i < 5; i++) if (!(step[i] = posterSheet(&number[i], size[i][0], size[i][1]))) return false;
    if (!(step[5] = posterSheet(&poster->sheet, 180, 135))) return false;
    const float *margin = poster->margin;
    if (margin[0] > 0) ORIGINAL(kBlitPart, void, void *, void *, Vector2, Vector2)(source, step[0], (Vector2){1 - margin[0] - margin[1], 1}, (Vector2){margin[0], 0}, NULL); // 여백을 빼고 본래 그림만 담는다
    else ORIGINAL(kBlit, void, void *, void *)(source, step[0], NULL);
    for (int i = 0; i < 5; i++) ORIGINAL(kBlit, void, void *, void *)(step[i], step[i + 1], NULL);
    poster->drawn = poster->source;
    return true;
}

/// 게임은 그림을 불러오는 동안 꺼 두었다가 내용을 넣은 다음에 켠다. 꺼진 그림을 복사하면 조각도 꺼진 채로 남으므로, 켜져 있을 때만 부른다.
static void *copySide(Poster *poster, void *image) {
    void *base = image;
    for (int i = 0; i < kPosterSides && base == image; i++) base = aliveObject(poster->sides[i]) ?: image; // 두 번째부터는 안이 빈 조각에서 만든다
    void *copy = ORIGINAL(kClone, void *, void *, void *, bool)(base, transformOf(image), false, NULL);
    void *fade = copy ? component(transformOf(copy), "CanvasGroup") : NULL;
    if (fade) ORIGINAL(kSetAlpha, void, void *, float)(fade, 1, NULL); // 투명도는 바탕의 것이 함께 걸린다
    return copy;
}

/// 조각을 그림의 바깥 자리에 놓는다. 틀에 맞춰 늘어나는 그림과 가운데에 묶인 그림이 있어, 크기를 맞춘 다음 어긋난 만큼 기준점(pivot)을 옮긴다.
static void placeSide(const Poster *poster, void *image, void *copy, bool right) {
    void *rect = transformOf(copy);
    Rect4 area = ORIGINAL(kGetRect, Rect4, void *)(transformOf(image), NULL), now = ORIGINAL(kGetRect, Rect4, void *)(rect, NULL), tiles = ORIGINAL(kGetTiles, Rect4, void *)(image, NULL);
    Vector2 size = ORIGINAL(kGetSizeDelta, Vector2, void *)(rect, NULL);
    const float *margin = poster->margin, whole = area.width;
    if (margin[0] > 0) { // 여백은 없는 셈 치고 본래 그림의 끝에 놓는다
        float first = MAX(tiles.x, margin[0]), last = MIN(tiles.x + tiles.width, 1 - margin[1]), inner = 1 - margin[0] - margin[1];
        area.x += (first - tiles.x) / tiles.width * whole;
        area.width = (last - first) / tiles.width * whole;
        tiles.x = (first - margin[0]) / inner;
        tiles.width = (last - first) / inner;
    }
    float screen = 1440 * poster->wide + 80, zoom = MAX(1, screen / area.width); // 여백이 양쪽에서 달라 그림이 가운데에서 조금 벗어나도 화면 끝까지 닿게 한다
    float from = -2, to = MAX(40, (screen - area.width) / 2 + 40), width = to - from; // 틈이 보이지 않게 안쪽으로 2만큼 겹친다
    bool tied = fabsf(size.x - now.width) < 1;
    ORIGINAL(kSetSizeDelta, void, void *, Vector2)(rect, (Vector2){size.x + width - now.width, size.y + area.height - now.height}, NULL);
    now = ORIGINAL(kGetRect, Rect4, void *)(rect, NULL);
    float left = ORIGINAL(kGetLocal, Vector3, void *)(rect, NULL).x + now.x - area.x, want = right ? area.width + from : -to;
    ORIGINAL(kSetPivot, void, void *, Vector2)(rect, (Vector2){-now.x / width + (want - left) / (tied ? -width : whole - width), -now.y / now.height}, NULL);
    ORIGINAL(kSetPicture, void, void *, void *)(copy, aliveObject(poster->sheet), NULL);
    // 그림의 한가운데를 기준으로 zoom배 키운 그림에서 이 조각의 자리에 오는 부분
    float part = .5f + (want / area.width - .5f) / zoom, low = .5f - .5f / zoom;
    ORIGINAL(kSetTiles, void, void *, Rect4)(copy, (Rect4){tiles.x + tiles.width * part, tiles.y + tiles.height * low, tiles.width * width / area.width / zoom, tiles.height / zoom}, NULL);
}

/// 게임의 그림이 켜져 있고 내용이 있을 때만 조각을 보여 준다. 매 프레임 부르므로 달라진 것만 고친다.
static void showPoster(Poster *poster) {
    void *image = aliveObject(poster->picture);
    if (!image) { poster->picture = 0; return; }
    void *source = poster->wide > 0.85f && pictureOn(image) ? ORIGINAL(kGetPicture, void *, void *)(image, NULL) : NULL;
    float width = source ? ORIGINAL(kGetRect, Rect4, void *)(transformOf(image), NULL).width : 0;
    if (source && (!((void **)source)[2] || width <= 0)) source = NULL;
    int number = source ? objectNumber(source) : 0;
    if (number && poster->source != number) {
        poster->source = number;
        poster->margin[0] = poster->margin[1] = 0;
    }
    int drawn = poster->drawn;
    bool show = source && (poster->wide > 1 || poster->margin[0] > 0) && blurPoster(poster, source); // 3:4보다 좁아도 여백은 덮는다
    if (!show && !poster->shown) return;
    void **call = show ? pictureCall(image, true) : NULL;
    // 나타날 때의 투명도까지 바탕을 따르고, 숨길 때는 투명하게 한다. 배율을 0으로 해서 숨기면 곡선으로 자르는 부품(GraphicMask)이 그때 만든 망가진 도형을 되돌린 뒤에도 계속 써서 가운데를 덮는다
    Rect4 color = call ? ((Rect4 (*)(void *, void *))call[0])(image, call[1]) : (Rect4){0};
    bool place = show && (!poster->shown || width != poster->width || poster->wide != poster->placed || drawn != poster->drawn), paint = place || !show || memcmp(&color, &poster->color, sizeof(color));
    for (int i = 0; i < kPosterSides; i++) {
        void *side = aliveObject(poster->sides[i]);
        bool fresh = !side && show && (side = copySide(poster, image));
        if (!side) continue;
        if (fresh) poster->sides[i] = objectNumber(side);
        if (place || fresh) placeSide(poster, image, side, i);
        if (paint || fresh) ORIGINAL(kSetColor, void, void *, Rect4)(side, color, NULL);
    }
    poster->shown = show;
    poster->width = width;
    poster->placed = poster->wide;
    poster->color = color;
}

/// 그림의 픽셀은 그래픽 칩에만 있다. 게임이 작은 판에 옮겨 그린 것을 따로 읽어, 다른 스레드에서 여백을 찾는다. 다 되면 reading이 2가 된다.
enum { kProbeWidth = 1536, kProbeHeight = 256 };
static void readProbe(void *native, float *margin, atomic_int *reading) {
    static id<MTLCommandQueue> queue;
    id<MTLTexture> sheet = (__bridge id<MTLTexture>)native;
    MTLPixelFormat format = sheet ? sheet.pixelFormat : MTLPixelFormatInvalid;
    bool plain = format == MTLPixelFormatRGBA8Unorm || format == MTLPixelFormatRGBA8Unorm_sRGB || format == MTLPixelFormatBGRA8Unorm || format == MTLPixelFormatBGRA8Unorm_sRGB;
    if (!plain || sheet.width != kProbeWidth || sheet.height != kProbeHeight || sheet.sampleCount != 1 || sheet.storageMode == MTLStorageModeMemoryless) {
        NSLog(@"[GKMacFix] picture not readable: format %lu", (unsigned long)format);
        return;
    }
    if (!queue) queue = [sheet.device newCommandQueue];
    id<MTLBuffer> pixels = [sheet.device newBufferWithLength:kProbeWidth * kProbeHeight * 4 options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> work = [queue commandBuffer];
    id<MTLBlitCommandEncoder> copy = pixels ? [work blitCommandEncoder] : nil;
    if (!copy) return;
    [copy copyFromTexture:sheet sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(kProbeWidth, kProbeHeight, 1)
                 toBuffer:pixels destinationOffset:0 destinationBytesPerRow:kProbeWidth * 4 destinationBytesPerImage:kProbeWidth * kProbeHeight * 4];
    [copy endEncoding];
    atomic_store(reading, 1);
    [work addCompletedHandler:^(id<MTLCommandBuffer> done) {
        if (done.status == MTLCommandBufferStatusCompleted) findMargins(pixels.contents, kProbeWidth, kProbeHeight, margin);
        atomic_store(reading, 2);
    }];
    [work commit];
}

/// 그림마다 한 번, 한 번에 하나씩 여백을 찾는다. 찾기 전까지는 여백이 없는 그림처럼 깔아 두었다가 찾으면 고쳐 놓는다.
static void probePosters(void) {
    static int sheet, source, wait;
    static Poster *poster;
    static float margin[2];
    static atomic_int reading;
    if (!gOriginal[kBlitPart] || !gOriginal[kNativePicture]) return;
    if (atomic_load(&reading) == 1) return;
    if (atomic_load(&reading) == 2) {
        atomic_store(&reading, 0);
        if (margin[0] <= 0 || poster->source != source) return;
        NSLog(@"[GKMacFix] picture margins %.1f%% %.1f%%", margin[0] * 100, margin[1] * 100);
        memcpy(poster->margin, margin, sizeof(margin));
        poster->drawn = 0;
        return;
    }
    if (wait) { // 옮겨 그리는 일은 그래픽 스레드에서 뒤늦게 끝난다
        void *small = aliveObject(sheet);
        margin[0] = margin[1] = 0;
        if (!--wait && small) readProbe(ORIGINAL(kNativePicture, void *, void *)(small, NULL), margin, &reading);
        return;
    }
    for (int i = 0; i < kPosters && !wait; i++) {
        Poster *next = &gPoster[i];
        if (!next->picture || !next->source || next->measured == next->source) continue;
        void *picture = aliveObject(next->source), *small = picture ? posterSheet(&sheet, kProbeWidth, kProbeHeight) : NULL;
        next->measured = next->source;
        if (!small) continue;
        ORIGINAL(kBlit, void, void *, void *)(picture, small, NULL);
        poster = next;
        source = next->source;
        wait = 5;
    }
}

/// 로고가 있는 그림이면 맞추고 참을 돌려준다. holder는 그림을 담은 HeroImage나 OverrideHeaderImage다.
static bool fitPoster(void *holder) {
    static const char *const screens[] = {"StoryEventSectionScreen", "StoryCampaignSectionScreen", "StoryEventMissionScreen"};
    void *picture = gPosters && holder ? findChild(holder, "RawImage", 0) : NULL, *image;
    bool logo = picture && isNamed(holder, "OverrideHeaderImage");
    for (void *part = holder; picture && !logo && part; part = ORIGINAL(kGetParent, void *, void *)(part, NULL))
        for (int i = 0; i < 3; i++) logo = logo || nameStarts(part, screens[i]);
    if (!logo || !(image = component(picture, "RawImage"))) return false;
    int number = objectNumber(image);
    Poster *poster = NULL;
    for (int i = 0; i < kPosters; i++) if (gPoster[i].picture == number) poster = &gPoster[i];
    for (int i = 0; i < kPosters && !poster; i++) if (!aliveObject(gPoster[i].picture)) poster = &gPoster[i];
    if (!poster) return true; // 자리가 없으면 게임이 그린 그대로 둔다
    if (poster->picture != number) {
        poster->picture = number;
        memset(poster->sides, 0, sizeof(poster->sides));
        poster->shown = false;
    }
    poster->wide = gScreenWide;
    showPoster(poster);
    return true;
}

/// 그림은 화면이 열린 뒤에 도착하고, 교환소에서는 갈래를 바꿀 때마다 바뀐다. 지난 그림의 조각이 한 프레임이라도 남지 않게 바로 맞춘다.
static void setPicture(void *self, void *texture, void *method) {
    ORIGINAL(kSetPicture, void, void *, void *)(self, texture, method);
    int number = 0;
    for (int i = 0; i < kPosters; i++) {
        if (!gPoster[i].picture) continue;
        if (!number) number = objectNumber(self);
        if (gPoster[i].picture == number) showPoster(&gPoster[i]);
    }
}

/// 게임이 그림을 켜고 끄는 것을 매 프레임 따라간다.
static void settlePosters(void) {
    probePosters();
    for (int i = 0; i < kPosters; i++) if (gPoster[i].picture) showPoster(&gPoster[i]);
}

static void stretch(void *rect, float wide) {
    if (rect) ORIGINAL(kSetScale, void, void *, Vector3)(rect, (Vector3){MAX(1, wide), 1, 1}, NULL);
}

static void heroPart(void *part, float wide) {
    for (int i = 0, items = ORIGINAL(kChildCount, int, void *)(part, NULL); i < items; i++) {
        void *item = ORIGINAL(kGetChild, void *, void *, int)(part, i, NULL);
        if (isNamed(item, "HeroImageRoot")) { if (!fitPoster(findChild(item, "HeroImage", 0))) heroPicture(part, item, wide); }
        else if (isNamed(item, "OverrideHeaderImage")) fitPoster(item); // 교환소. HeroImageRoot 위에 겹쳐 그린다
        else if (isNamed(item, "CircleMaskTarget") || isNamed(item, "CircleMask") || isNamed(item, "HeroGlassMask") || isNamed(item, "CurveMask")) {
            float round = ORIGINAL(kGetSizeDelta, Vector2, void *)(item, NULL).y;
            ORIGINAL(kSetSizeDelta, void, void *, Vector2)(item, (Vector2){round * wide, round}, NULL);
        } else if (isNamed(item, "Bg")) {
            Vector2 size = ORIGINAL(kGetSizeDelta, Vector2, void *)(item, NULL);
            if (size.x) ORIGINAL(kSetSizeDelta, void, void *, Vector2)(item, (Vector2){1440 * wide, size.y}, NULL); // 0이면 화면에 맞춰 늘어나는 배경이다
        } else if (isNamed(item, "HeroGlass") || isNamed(item, "Mask") || nameStarts(item, "Line")) stretch(item, wide);
    }
}

/// 뮤직 화면은 같은 틀을 전체 화면 영역이 아니라 그 옆의 내용 영역에 둔다. 내용 영역은 안전 영역에 맞춰 조금 줄어들 수 있어 5% 넉넉하게 늘린다.
static void musicPart(void *area, float wide) {
    static const char *const path[] = {"UIContentArea", "MoveRoot", "Lower", "Background"};
    void *part = gOriginal[kGetParent] ? ORIGINAL(kGetParent, void *, void *)(area, NULL) : NULL;
    for (int i = 0; part && i < 4; i++) part = findChild(part, path[i], 0);
    if (part && findChild(part, "CurveMask", 0)) heroPart(part, wide > 1 ? wide * 1.05f : 1);
}

/// 콘테스트 대전 화면의 위쪽에는 무대를 보여 주고 양옆은 흐린 무대로 채운다. 이 띠는 내용 영역 안에 있는데, 게임이 세로 화면의
/// 내용 영역을 1536(높이의 0.8배)까지로 좁혀서 넓은 화면에서는 그 바깥이 빈다. 띠의 틀만 화면 너비로 늘린다. 가운데의 무대는 그대로다.
static void contestBack(void *area, float width) {
    void *parent = gOriginal[kGetParent] ? ORIGINAL(kGetParent, void *, void *)(area, NULL) : NULL;
    void *head = parent ? findChild(parent, "ExamContestHeaderBackground", 0) : NULL;
    if (!head) return;
    Vector2 size = ORIGINAL(kGetSizeDelta, Vector2, void *)(head, NULL);
    size.x = MAX(0, size.x + width - ORIGINAL(kGetRect, Rect4, void *)(head, NULL).width);
    ORIGINAL(kSetSizeDelta, void, void *, Vector2)(head, size, NULL);
}

/// 소지품, 상점, 프로필, 메모리처럼 바탕에 3240x3240 무늬를 까는 화면이 많다. 3240보다 넓은 화면에서는 그만큼 키운다.
/// 대부분은 배치 묶음(LayoutGroup)이 무늬를 가운데에 놓지만, 선발시험 메모리 상세와 촬영 장소 선택처럼 왼쪽 끝에서 540(세로 화면의 가운데)에 묶어 둔 화면도 있다.
/// 묶인 무늬는 넓은 화면에서 오른쪽이 비므로 기준점(pivot)을 옆으로 옮겨 화면 가운데에 놓는다.
static void centerPattern(void *pattern, float middle, float wide) {
    const float own = 3240, scale = MAX(1, wide / (own - 10)), tied = 540 - middle;
    float x = ORIGINAL(kGetLocal, Vector3, void *)(pattern, NULL).x;
    if (component(ORIGINAL(kGetParent, void *, void *)(pattern, NULL), "VerticalLayoutGroup")) x = 0; // 꺼져 있는 무늬는 켜질 때 가운데로 온다
    if (fabsf(x) > 2 && fabsf(x - tied) > 2) return; // 다른 곳에 묶인 무늬
    zoom(pattern, scale);
    if (fabsf(x) > 2 || fabsf(tied) <= 2) ORIGINAL(kSetPivot, void, void *, Vector2)(pattern, (Vector2){0.5f + tied / (own * scale), -ORIGINAL(kGetRect, Rect4, void *)(pattern, NULL).y / own}, NULL); // 위아래는 화면마다 기준이 다르므로 그대로 둔다
}

/// 무늬를 담은 칸은 모두 화면만큼 넓다. 그런 칸만 따라 내려가며 찾는다. 흐르는 무늬(SimpleScroll)는 widenScroll이 맡는다.
static void widePattern(void *part, float wide, int depth) {
    if (!part || !gOriginal[kGetLocal] || !gOriginal[kSetPivot] || !gOriginal[kGetParent]) return;
    float area = ORIGINAL(kGetRect, Rect4, void *)(part, NULL).width;
    for (int i = 0, items = ORIGINAL(kChildCount, int, void *)(part, NULL); i < items; i++) {
        void *item = ORIGINAL(kGetChild, void *, void *, int)(part, i, NULL);
        if ((*(char ***)item)[2][0] != 'R') continue; // RectTransform이 아니면 크기가 없다
        Rect4 size = ORIGINAL(kGetRect, Rect4, void *)(item, NULL);
        if (fabsf(size.width - 3240) <= 1 && fabsf(size.height - 3240) <= 1) centerPattern(item, area / 2, wide);
        else if (depth > 0 && size.width > area - 10 && !nameStarts(item, "SimpleScroll")) widePattern(item, wide, depth - 1);
    }
}

/// 화면이 만들어진 순간에는 배치가 끝나지 않아 무늬의 크기와 자리를 알 수 없다. 몇 프레임 뒤에 본다.
enum { kPatternAreas = 64 };
static struct { int area, turns; float wide; } gPatternAreas[kPatternAreas];

static void laterPattern(void *area, float wide) {
    int number = objectNumber(area), slot = 0;
    if (!number || !gOriginal[kObjectWithID]) return;
    for (int i = 0; i < kPatternAreas; i++) {
        if (gPatternAreas[i].area == number) { slot = i; break; }
        if (gPatternAreas[i].turns < gPatternAreas[slot].turns) slot = i;
    }
    gPatternAreas[slot].area = number;
    gPatternAreas[slot].turns = 3;
    gPatternAreas[slot].wide = wide;
}

static void settlePatterns(void) {
    for (int i = 0; i < kPatternAreas; i++) if (gPatternAreas[i].turns > 0 && !--gPatternAreas[i].turns) widePattern(aliveObject(gPatternAreas[i].area), gPatternAreas[i].wide, 3);
}

/// 아이돌 길의 단계 목록은 너비 1080짜리 무늬 세 장을 가운데에서 오른쪽으로 이어 놓고, 왼쪽 아래로 한 장만큼 천천히 흘린다. 그래서 늘 덮이는 곳은 가운데에서 왼쪽 540, 오른쪽 1620까지다.
/// 기준점(pivot)을 옮겨 반 장만큼 왼쪽에 놓으면 양쪽이 1080씩으로 같아진다. 그보다 넓은 화면에서는 바탕째 키운다.
static void driftPattern(void *back, float wide) {
    void *move = findChild(back, "Move", 0);
    if (!move || !findChild(move, "DecoBackground", 0)) return;
    BOOL spread = wide > 1920;
    zoom(back, spread ? MAX(1, wide / 2160 * 1.02f) : 1);
    for (int i = 0, tiles = ORIGINAL(kChildCount, int, void *)(move, NULL); i < tiles; i++) {
        void *tile = ORIGINAL(kGetChild, void *, void *, int)(move, i, NULL);
        if (nameStarts(tile, "DecoBackground")) ORIGINAL(kSetPivot, void, void *, Vector2)(tile, (Vector2){spread ? 1 : 0.5f, 0.5f}, NULL);
    }
}

/// 추억의상의 아이돌별 화면은 들어오는 움직임이 길의 너비를 원래 값인 2664로 되돌려 놓는다. 늘려 둔 길을 적어 두었다가 그 값을 바꿔 준다.
/// 기울기를 꼭짓점에 직접 넣는 그림이라, 배율로 늘리면 각도까지 눕는다.
enum { kBands = 16 };
static struct { int band; float length; } gBands[kBands];

static void layBand(void *band, float length) {
    if (!band) return;
    ORIGINAL(kSetSizeDelta, void, void *, Vector2)(band, (Vector2){length, ORIGINAL(kGetSizeDelta, Vector2, void *)(band, NULL).y}, NULL);
    if (!gOriginal[kObjectID] || !gOriginal[kObjectWithID]) return;
    int name = ORIGINAL(kObjectID, int, void *)(band, NULL), slot = -1;
    for (int i = 0; i < kBands; i++) if (gBands[i].band == name || (slot < 0 && !aliveObject(gBands[i].band))) slot = i;
    if (slot < 0) return;
    gBands[slot].band = length > 2664 ? name : 0;
    gBands[slot].length = length;
}

/// 게임의 움직임이 크기를 바꿀 때마다 부른다.
static void trackSize(void *self, void *rect, Vector2 size, void *method) {
    int name = 0;
    for (int i = 0; rect && i < kBands; i++) {
        if (!gBands[i].band) continue;
        if (!name) name = ORIGINAL(kObjectID, int, void *)(rect, NULL);
        if (gBands[i].band == name) size.x = gBands[i].length;
    }
    ORIGINAL(kTrackSize, void, void *, void *, Vector2)(self, rect, size, method);
}

/// 이벤트의 길은 27도 기울여 화면을 가로지르게 깔아 둔 띠다. 길이가 2664라서 넓은 화면에서는 잘린 끝이 보인다. 길을 따라서만 늘리므로 굵기와 기울기는 그대로다.
/// 들어올 때 길이 움직이며 커지는 동안에도 끝이 보이지 않게, 멈춰 있을 때 필요한 길이보다 800쯤 길게 한다.
static void longRoad(void *root, float wide) {
    void *road = findChild(root, "ListBg", 0), *arrow;
    if (!road) road = findChild(root, "StageBg", 0);
    if (!road) return;
    static const char *const bands[] = {"StageBgImage", "StageBgWhite"};
    float length = wide > 1920 ? wide * 0.891f + 1672 : 2664;
    for (int i = 0; i < 2; i++) {
        layBand(findChild(road, bands[i], 0), length);
    }
    // 길 위의 화살표. 오른쪽 끝은 제자리에 두고 왼쪽으로만 늘린다. 1.5배로 키워 둔 너비 415짜리다
    if (!(arrow = findChild(road, "StageArrowImage", 0))) return;
    float trail = wide > 1440 ? (length / 2 - 102) / 1.5f : 415;
    ORIGINAL(kSetPivot, void, void *, Vector2)(arrow, (Vector2){1 - 0.5f * 415 / trail, 0.5f}, NULL);
    ORIGINAL(kSetSizeDelta, void, void *, Vector2)(arrow, (Vector2){trail, ORIGINAL(kGetSizeDelta, Vector2, void *)(arrow, NULL).y}, NULL);
}

static void fullPhoto(void *area, void *photo, float width, float height);

/// 프리마 스텔라 연출의 바탕은 15도 기울인 그라데이션이다. 크기가 화면을 따라가지만 너비가 2200을 넘으면 기울기 때문에 오른쪽 아래 모서리가 빈다.
/// 세로 화면(1080x1920)에서 모서리까지 닿던 만큼의 여유가 넓은 화면에서도 남게 키운다. 게임이 정해 둔 배율은 2.5다.
static void tiltedBack(void *root, Rect4 screen) {
    void *back = findChild(root, "BackgroundRoot", 0), *tilted = back ? findChild(back, "BackgroundImage", 0) : NULL;
    if (tilted && findChild(tilted, "gradientImage", 0)) zoom(tilted, 2.5f * MAX(1, (0.966f * screen.height + 0.259f * screen.width) / (0.966f * screen.height + 0.259f * 1080)));
}

/// 홈에서 아이돌을 바꾸는 동안 화면을 가리는 흰 막과 그 위의 색 띠. 둘 다 45도로 기울어 있어 넓은 화면에서는 막의 두 모서리가 비고 띠의 잘린 끝이 보인다.
/// 게임은 띠의 배율만 움직이므로 배율 대신 길이를 늘린다. 막의 길이는 화면 높이에 더하는 값(1080)으로, 띠의 길이는 그대로(3000) 적혀 있다.
static void changeCurtain(void *root, void *band, Rect4 screen) {
    void *veil = findChild(root, "white", 0);
    if (!veil || !gOriginal[kGetSizeDelta] || !gOriginal[kSetSizeDelta]) return;
    ORIGINAL(kSetSizeDelta, void, void *, Vector2)(veil, (Vector2){ORIGINAL(kGetSizeDelta, Vector2, void *)(veil, NULL).x, MAX(1080, (screen.width + screen.height) * (float)M_SQRT1_2 * 1.03f - screen.height)}, NULL);
    ORIGINAL(kSetSizeDelta, void, void *, Vector2)(band, (Vector2){ORIGINAL(kGetSizeDelta, Vector2, void *)(band, NULL).x, screen.width > 1440 ? MAX(3000, screen.height * (float)M_SQRT2 + 1100) : 3000}, NULL);
}

/// 화면이 만들어지거나 창 크기가 바뀔 때마다 게임이 전체 화면 영역을 다시 정한다. 그 직후에 맞춘다.
static void heroArea(void *self, void *area, void *canvas, void *method) {
    ORIGINAL(kHeroArea, void, void *, void *, void *)(self, area, canvas, method);
    fitCard();
    if (!area) return;
    Rect4 screen = ORIGINAL(kGetRect, Rect4, void *)(area, NULL);
    gScreenWide = screen.width / 1440;
    float wide = MAX(1, gScreenWide);
    laterPattern(area, screen.width);
    for (int i = 0, parts = ORIGINAL(kChildCount, int, void *)(area, NULL); i < parts; i++) {
        void *part = ORIGINAL(kGetChild, void *, void *, int)(area, i, NULL), *inner;
        if (isNamed(part, "Upper") || isNamed(part, "Lower")) heroPart(part, wide);
        else if (isNamed(part, "Mask") && (inner = findChild(part, "Lower", 0))) heroPart(inner, wide); // 콘테스트 리허설
        else if (isNamed(part, "Glass")) musicPart(area, wide);
        else if (nameStarts(part, "SimpleScroll")) widenScroll(part, screen.width);
        else if (isNamed(part, "ProfileReportScrollView")) widenScroll(findChild(part, "SimpleScrollDecoBackground", 0), screen.width);
        else if (isNamed(part, "StageRoot") || isNamed(part, "ListBgRoot")) longRoad(part, screen.width);
        else if (isNamed(part, "Background")) driftPattern(part, screen.width);
        else if (isNamed(part, "BottomContent")) contestBack(area, screen.width);
        else if (isNamed(part, "BackgroundRoot")) tiltedBack(part, screen);
        else if (isNamed(part, "Root") && (inner = findChild(part, "MainColorImage", 0))) changeCurtain(part, inner, screen);
        else if (isNamed(part, "FullPhotoImage")) fullPhoto(area, part, screen.width, screen.height);
        else if (isNamed(part, "FullPhoto") && (inner = findChild(part, "FullPhotoImage", 0))) fullPhoto(area, inner, screen.width, screen.height); // 프로듀스 결과
        else if (isNamed(part, "ExamHardTransition")) stretch(findChild(part, "Images", 0), screen.width / 2450); // 최종 시험이 시작될 때 지나가는 막대. 너비 2500
        else if (isNamed(part, "HardRoot")) {
            // 시험 직전의 레슨이 시작될 때 한가운데를 45도로 가로지르는 "追い込み" 띠. 길이 2338, 굵기는 1000까지
            // 연출이 띠의 배율을 다시 쓰므로(굵기를 0에서 1로, 길이는 늘 1로) 배율 대신 길이를 늘린다. 모서리까지의 길이와, 띠가 위아래로 빠져나가는 데까지의 길이 가운데 짧은 쪽이면 된다
            float length = MIN((screen.width + screen.height) * (float)M_SQRT1_2, MIN(screen.width, screen.height) * (float)M_SQRT2 + 1000);
            length = length > 2338 ? length + 40 : 2338;
            if ((inner = findChild(part, "Bg", 0))) setWidth(inner, length);
            if ((inner = findChild(part, "WhiteBg", 0))) setWidth(inner, length);
        } else if (isNamed(part, "HifGradientColor") && (inner = findChild(part, "Root", 0)) && ORIGINAL(kChildCount, int, void *)(inner, NULL)) {
            // 45도로 돌려 둔 색 띠. 띠의 너비는 화면마다 2500이나 3000이다
            float half = ORIGINAL(kGetRect, Rect4, void *)(ORIGINAL(kGetChild, void *, void *, int)(inner, 0, NULL), NULL).width / 2;
            if (half > 500) zoom(inner, MAX(1, (screen.width + screen.height) / 2 * (float)M_SQRT1_2 / half));
        }
    }
}

/// 게임은 그림까지 포함한 크기를 재서 위치를 정한다. 키운 채로 재면 위로 밀리므로 재는 동안만 원래 크기로 둔다.
static void heroPlace(void *self, void *method) {
    void *root = FIELD(self, kHeroRoot, void *), *picture = root && ((void **)root)[2] ? findChild(root, "RawImage", 1) : NULL;
    float scale = picture ? ORIGINAL(kGetScale, Vector3, void *)(picture, NULL).x : 1;
    if (scale != 1) zoom(picture, 1);
    ORIGINAL(kHeroPlace, void, void *)(self, method);
    if (scale != 1) zoom(picture, scale);
}

// MARK: 비율이 정해진 배경

/// 프로듀스의 휴식(2DBG)과 투어의 전투 확인(Background)은 3:4 그림을 화면 높이에 맞춰서만 그린다. 넓은 화면에서는 양옆이 비므로 너비까지 덮도록 키운다.
/// 양 끝이 화면에 묶여 있어, 그림의 너비에서 sizeDelta를 빼면 화면의 너비가 된다.
static void coverBack(void *fitter) {
    if (FIELD(fitter, kFitterMode, int) != 2 || !(isNamed(fitter, "2DBG") || isNamed(fitter, "Background")) || !gOriginal[kSetScale]) return; // 2: 높이에 맞춰 너비를 정한다
    void *rect = ORIGINAL(kFitterRect, void *, void *)(fitter, NULL);
    if (!rect) return;
    Rect4 own = ORIGINAL(kGetRect, Rect4, void *)(rect, NULL);
    if (own.height < 1800 || own.width <= 0) return; // 화면 전체의 배경이 아니다
    zoom(rect, MAX(1, (own.width - ORIGINAL(kGetSizeDelta, Vector2, void *)(rect, NULL).x) / own.width));
}

// MARK: 메모리 상세

/// 사진 아래의 회색 띠는 창의 양 끝에 맞춰 너비를 정하는데, 화면이 미끄러져 들어오거나 버튼 줄이 자리를 잡기 전에 재면 그만큼 어긋난 채로 남는다.
/// 띠의 크기가 바뀌면 게임이 다시 재므로, 띠가 보이기 시작하고 몇 초 동안 크기를 살짝 건드려 제자리에서 다시 재게 한다.
/// 프로듀스 결과의 메모리 화면은 미리 만들어 숨겨 두었다가 생성 연출이 끝난 뒤에야 켠다. 숨어 있는 동안 건드리면 소용이 없으므로 켜진 때부터 센다.
/// 그사이 다른 메모리 화면이 열리기도 해서 여러 개를 함께 지켜본다. 화면이 사라질 수 있어 객체를 쥐고 있지 않고 번호로 다시 찾는다.
enum { kStrips = 8 };
static struct { int view, strip, tries; bool shown; Vector3 place; } gStrips[kStrips];
static int gStripTurn;
static CFTimeInterval gStripNext;

static void watchStrip(void *view) {
    int number = ORIGINAL(kObjectID, int, void *)(view, NULL), slot = -1;
    for (int i = 0; i < kStrips && slot < 0; i++) if (gStrips[i].view == number) slot = i;
    for (int i = 0; i < kStrips && slot < 0; i++) if (!gStrips[i].view) slot = i;
    if (slot < 0) slot = gStripTurn++ % kStrips;
    memset(&gStrips[slot], 0, sizeof(gStrips[slot]));
    gStrips[slot].view = number;
}

static void memoryButtons(void *self, void *method) {
    ORIGINAL(kMemoryButtons, void, void *)(self, method);
    watchStrip(self);
}
/// 셀렉션 메모리의 상세 화면에도 같은 띠가 있다. 화면에 따라 버튼 줄을 꺼 두기도 한다.
static void pickedPage(void *self, void *method) {
    ORIGINAL(kPickedPage, void, void *)(self, method);
    watchStrip(self);
}
/// 프로듀스 결과의 메모리 화면을 켜고 끈다.
static void resultMemory(void *self, bool visible, void *method) {
    ORIGINAL(kResultMemory, void, void *, bool)(self, visible, method);
    if (visible) watchStrip(self);
}

/// 자기만이 아니라 감싸고 있는 것까지 모두 켜져 있는지.
static bool isShown(void *part) {
    for (int i = 0; part && i < 20; i++, part = ORIGINAL(kGetParent, void *, void *)(part, NULL))
        if (!ORIGINAL(kIsActive, bool, void *)(ORIGINAL(kGameObject, void *, void *)(part, NULL), NULL)) return false;
    return true;
}

static void settleStrip(void) {
    if (CACurrentMediaTime() < gStripNext) return;
    gStripNext = CACurrentMediaTime() + 0.25;
    for (int i = 0; i < kStrips; i++) {
        if (!gStrips[i].view) continue;
        void *strip = aliveObject(gStrips[i].strip);
        if (!strip) {
            void *view = aliveObject(gStrips[i].view), *area = view ? findChild(transformOf(view), "ButtonArea", 8) : NULL;
            strip = area ? findChild(area, "base", 0) : NULL;
            if (!strip) { gStrips[i].view = 0; continue; }
            gStrips[i].strip = ORIGINAL(kObjectID, int, void *)(strip, NULL);
        }
        void *area = ORIGINAL(kGetParent, void *, void *)(strip, NULL);
        bool shown = isShown(area); // 버튼 줄이 꺼져 있으면 켜질 때까지 기다린다
        if (shown && !gStrips[i].shown) gStrips[i].tries = 16;
        gStrips[i].shown = shown;
        if (!shown) continue;
        if (gOriginal[kGetPlace]) {
            Vector3 place = ORIGINAL(kGetPlace, Vector3, void *)(area, NULL);
            if (memcmp(&place, &gStrips[i].place, sizeof(place))) gStrips[i].tries = MAX(gStrips[i].tries, 3); // 멈춘 뒤에도 두 번은 더 잰다
            gStrips[i].place = place;
        }
        if (!gStrips[i].tries) continue;
        gStrips[i].tries--;
        Vector2 size = ORIGINAL(kGetSizeDelta, Vector2, void *)(strip, NULL);
        ORIGINAL(kSetSizeDelta, void, void *, Vector2)(strip, (Vector2){size.x + 1, size.y}, NULL);
    }
}

// MARK: 옆으로 넘기는 목록의 여백

/// 촬영과 라이브의 의상 화면에서는 줄의 이름(헤어스타일, 의상)이 너비 100인 칸에 들어 있다. "髪型"에 맞춘 칸이라 "헤어스타일"은 두 줄이 되어 위의 카드에 겹친다.
/// 글이 왼쪽에 맞춰져 있어 줄만 바꾸지 않게 하면 자리는 그대로다. 이 화면에는 끼어들 곳이 따로 없어 줄의 여백을 정할 때 함께 고친다.
static void costumeLabel(void *row) {
    void *group = ORIGINAL(kGetParent, void *, void *)(row, NULL), *root = group, *label = group ? findChild(group, "Description", 0) : NULL;
    while (root && !isNamed(root, "PhotographySettingContent(Clone)") && !isNamed(root, "PhotographySettingContentVertical(Clone)")) root = ORIGINAL(kGetParent, void *, void *)(root, NULL);
    void *text = root && label ? component(label, "CampusText") : NULL, *const *wrap = text ? methodNamed(text, "set_textWrappingMode") : NULL;
    if (wrap) ((void (*)(void *, int, void *))wrap[0])(text, 0, (void *)wrap);
}

/// 단계별 랭킹의 STAGE 줄은 첫 칸과 마지막 칸이 내용 영역의 끝에 오도록 여백을 넣는다. 게임은 그 여백을 좁히지 않은 내용 영역(안전 영역)에 맞춰 정하는데, 줄은 좁힌 내용 영역(높이의 0.8배까지)
/// 안에서 잘린다. 그래서 넓은 화면에서는 여백이 크게 음수가 되어, 끝까지 넘겨도 양 끝의 칸이 보이지 않는다. 줄이 실제로 들어 있는 영역에 맞춰 다시 재게 한다.
/// 같은 여백을 쓰는 다른 목록(미디어, 이벤트 길드 미션)은 가리개를 꺼 두어 창 끝까지 보이므로 그대로 둔다.
/// 종류 0은 좁히지 않은 영역에, 2는 정해 준 것(_customTarget)에 맞춘다.
static void listPadding(void *self, void *list, float *start, float *end, void *method) {
    ORIGINAL(kListPadding, void, void *, void *, float *, float *)(self, list, start, end, method);
    int *first = &FIELD(self, kPaddingStart, int), *last = &FIELD(self, kPaddingEnd, int);
    void **target = &FIELD(self, kPaddingTarget, void *), *own = *target, *area = transformOf(self);
    if (isNamed(area, "PhotographyCostumeSettingList")) costumeLabel(area);
    if (*first || *last || canvasWidth() <= 1536 || !isNamed(area, "TowerRankingStageNumberList")) return;
    for (int i = 0; area && i < 5 && !isNamed(area, "ContentArea"); i++) area = ORIGINAL(kGetParent, void *, void *)(area, NULL);
    if (!area || !isNamed(area, "ContentArea")) return;
    *target = area;
    *first = *last = 2;
    ORIGINAL(kListPadding, void, void *, void *, float *, float *)(self, list, start, end, method);
    *target = own;
    *first = *last = 0;
}

// MARK: 사진과 카드를 크게 보기

/// 사진, 명함, 서포트 카드는 가로 그림이라, 크게 보면 게임이 90도 돌려 세로 화면을 채운다. 창이 가로로 길면 똑바로 세워 창에 맞춘다.
/// 뒤에 까는 흐린 판은 아래 화면이 거의 그대로 비치므로, 세워 둔 동안만 어둡게 한다.
static void dimBack(void *back, bool dim) {
    static void *dark;
    void *blur = back && gOriginal[kSetBright] ? component(back, "BackgroundBlur") : NULL;
    if (blur && (dim || blur == dark)) ORIGINAL(kSetBright, void, void *, int)(blur, dim ? -85 : 0, NULL);
    dark = dim ? blur : NULL;
}

/// 메모리와 서포트 카드. 게임이 창에 맞춰 크기와 각도를 정한 직후에 고친다. 창의 모양이 바뀌면 게임이 다시 부른다.
static void pictureFit(void *self, void *picture, void *canvas, void *method) {
    ORIGINAL(kPictureFit, void, void *, void *, void *)(self, picture, canvas, method);
    void *root = picture ? ORIGINAL(kGetParent, void *, void *)(picture, NULL) : NULL, *back = root ? findChild(root, "Blur", 0) : NULL;
    if (!back) return; // 크게 보는 화면이 아니다
    Rect4 room = ORIGINAL(kGetRect, Rect4, void *)(root, NULL);
    Vector2 size = ORIGINAL(kGetSizeDelta, Vector2, void *)(picture, NULL);
    bool upright = gOriginal[kSetAngles] && room.width > room.height && size.x > size.y && size.y > 0;
    if (upright) {
        float scale = MIN(room.width / size.x, room.height / size.y);
        ORIGINAL(kSetAngles, void, void *, Vector3)(picture, (Vector3){0, 0, 0}, NULL);
        ORIGINAL(kSetSizeDelta, void, void *, Vector2)(picture, (Vector2){size.x * scale, size.y * scale}, NULL);
    }
    dimBack(back, upright);
}

/// 1920x1080짜리 그림을 게임이 처음부터 돌려 둔 화면. 크기는 그대로 두고 각도와 배율만 바꾸므로, 창이 세로로 길어지면 원래 각도(angle)로 되돌린다.
static bool turnPicture(void *picture, float width, float height, bool cover, float angle) {
    if (!picture || !gOriginal[kSetAngles]) return false;
    bool upright = width > height;
    float x = width / 1920, y = height / 1080;
    ORIGINAL(kSetAngles, void, void *, Vector3)(picture, (Vector3){0, 0, upright ? 0 : angle}, NULL);
    zoom(picture, !upright ? 1 : cover ? MAX(x, y) : MIN(x, y));
    return upright;
}

/// 포토 앨범의 사진과 명함. 그림이 내용 영역 안에 있고, 내용 영역은 안전 영역에 맞춰 줄어들 수 있어 그만큼 키워 잰다.
static void innerPicture(void *layer, void *area, float wide) {
    void *card = findChild(area, "FullScreenMeishi", 0), *full = findChild(layer, "FullScreen", 0);
    float shrink = ORIGINAL(kGetScale, Vector3, void *)(area, NULL).x, tall = ORIGINAL(kGetRect, Rect4, void *)(area, NULL).height;
    if (shrink <= 0) return;
    bool upright = turnPicture(card ? findChild(card, "FullScreenMeishiImage", 0) : findChild(area, "RawImage", 0), wide / shrink, tall, false, 270);
    if (!card && full) dimBack(findChild(full, "BackgroundBlur", 0), upright);
}

/// 촬영한 사진을 고르는 화면들. 뒤에는 같은 사진을 한 장 더 깔아 흐리게 한다. 프로듀스 결과에서는 뒤의 사진을 게임이 창에 맞춘다.
static void fullPhoto(void *area, void *photo, float width, float height) {
    void *root = ORIGINAL(kGetParent, void *, void *)(area, NULL);
    turnPicture(photo, width, height, false, 270);
    if (root && isNamed(root, "FullImageRoot")) turnPicture(findChild(root, "FullPhotoImageBlur", 0), width, height, true, 90);
}

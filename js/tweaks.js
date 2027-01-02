// 게임 안 설정창(GKMacFix)으로 켜고 끄는 기능. DMM판 플러그인(Graphics, AutoPhoto, ScheduleSp)과 같은 함수를 바꾼다.
// 10~21번과 24번부터는 설정이 아니다. 화면이 돌지 않는 기기에서 검은 화면에 멈추지 않게 하고(10), 가로로 긴 화면에서 누른 곳이 어긋나거나(11~21)
// 팝업이 화면 밖으로 넘치고 타이틀 로고가 너무 커지지 않게 하고(24~38, 64), 알림을 띄울 때 화면이 깜박이지 않게 하고(39~42),
// 120프레임에서 머리카락과 옷의 흔들림이 빨라지지 않게 하고(43~63), 로딩 화면의 무늬와 스토리 화면, 장면이 바뀌는 막대, 메뉴 화면 위쪽의 그림이 양 끝까지 차게 한다(66~95).
// 이 게임 버전에서 함수를 찾지 못하면 그 기능만 빠지고 나머지는 그대로 패치된다.
import { serializePlist } from "./plist.js";

const quality = (method, ...parameters) => ({ image: "campus-submodule.Runtime.dll", namespace: "Campus.Common", class: "CampusQualityManager", method, parameters });
const game = (namespace, cls, method, ...parameters) => ({ image: "Assembly-CSharp.dll", namespace, class: cls, method, parameters });

const field = (namespace, cls, name) => ({ image: "Assembly-CSharp.dll", namespace, class: cls, field: name, plain: true });
const common = (cls, method, ...parameters) => game("Campus.Common", cls, method, ...parameters);
const fitter = { image: "UnityEngine.UI.dll", namespace: "UnityEngine.UI", class: "AspectRatioFitter" };
const turning = { image: "campus-submodule.Runtime.dll", namespace: "Campus.Common", class: "ScreenOrientationControllerBase" };
const engine = (cls, method, ...parameters) => ({ image: "UnityEngine.CoreModule.dll", namespace: "UnityEngine", class: cls, method, parameters, plain: true });
const screen = method => ({ image: "UnityEngine.CoreModule.dll", namespace: "UnityEngine", class: "Screen", method, parameters: [], plain: true });
const actor = { image: "campus-submodule.Runtime.dll", namespace: "Campus.Common" };
const swing = (cls, name) => ({ image: "ActorAnimation.Runtime.dll", namespace: "ActorAnimation", class: cls, ...(name && { field: name }), plain: !!name });
const story = (cls, rest) => ({ image: "ADV.Runtime.dll", namespace: cls === "Setting" ? "" : "Campus.ADV", class: cls, ...rest });
const CANCEL = "System.Threading.CancellationToken";

/**
 * 순서가 곧 번호다. tools/macfix/tweaks.h의 enum과 맞춰야 한다. 전에 만든 IPA를 다시 패치할 수 있으므로 새 것은 맨 뒤에 붙인다.
 * plain은 바꾸지 않고 위치만 알려 주는 것이고, call은 그 함수가 이 이름의 함수를 부르는 한 곳만 바꾸는 것이고, aspect는 안에 있는 라이브 화면비 상수도 바꾸는 것이다(js/hooks.js).
 */
export const TWEAK_TARGETS = [
  quality("ApplySetting", "Int32", "Int32", "Single", "Int32"),
  quality("SetResolutionQuality", "QualityLevel"),
  quality("SetVolumeQuality", "QualityLevel"),
  quality("SetSystemQuality", "QualityLevel"),
  quality("SetReflectionQuality", "QualityLevel"),
  quality("SetLODQuality", "QualityLevel"),
  quality("Update"),
  game("Campus.Live", "LiveUtility", "GetAutoPhotoLimitCount"),
  { image: "Titan.Runtime.dll", namespace: "Titan", class: "SizeDeltaTrack", method: "SetValue", argc: 2 }, // 전에는 이제 쓰지 않는 AutoPhotoCountTypeValues의 자리였다
  game("Campus.InGame", "ExamExtensions", "ExchangeSpToNormal", "Campus.Common.Proto.Client.Enums.ProduceStepType"),
  { image: "campus-submodule.Runtime.dll", namespace: "", class: "<>c__DisplayClass26_0", method: "<AfterChangeOrientationAsync>b__0", parameters: [] },
  game("Campus.InGame.Schedule", "ScheduleScreenStepView", "CheckDragAsync", CANCEL),
  game("Campus.InGame.Refine", "RefineScheduleScreenStepView", "CheckDragAsync", CANCEL),
  game("Campus.InGame.Exam", "HandPresenter", "CheckDragAsync", "Qua.UI.LongTapGesture", CANCEL),
  screen("get_width"),
  screen("get_height"),
  field("Campus.InGame.Schedule", "ScheduleScreenStepView", "_screenWidthCorrection"),
  field("Campus.InGame.Refine", "RefineScheduleScreenStepView", "_screenWidthCorrection"),
  field("Campus.InGame.Exam", "HandPresenter", "_view"),
  field("Campus.InGame.Exam", "HandPresenter", "_screenWidthCorrection"),
  field("Campus.InGame.Exam", "HandPresenter", "_screenHeightCorrection"),
  field("Campus.InGame.Exam", "HandView", "_screenWidthCorrection"),
  { ...game("Campus.Live", "LiveScenePresenter", "InitializeView"), aspect: true },
  { ...game("Campus.Live", "LiveSceneCameraHelper", "SetVLCameraAspectRatio", "Boolean"), aspect: true, plain: true },
  common("SheetCommonView", "Initialize"),
  common("SheetCommonView", "UpdateOrientation"),
  common("SheetCommonView", "<Initialize>b__45_0", "UnityEngine.RectTransform"),
  common("CanvasAutoDirection", "ApplyDirection", "Boolean"),
  { image: "campus-submodule.Runtime.dll", namespace: "Campus.Common", class: "CampusCanvas", method: "set_Direction", parameters: ["CanvasDirection"], plain: true },
  { ...game("Campus.Common.Extensions", "UIContentAreaExtensions", "SetAspect", "Qua.UI.UIContentArea", "Boolean"), plain: true },
  field("Campus.Common", "SheetCommonView", "_canvas"),
  field("Campus.Common", "SheetCommonView", "_uiContentArea"),
  { ...fitter, method: "UpdateRect", parameters: [] },
  { ...fitter, method: "get_rectTransform", parameters: [], plain: true },
  { ...fitter, field: "m_AspectMode", plain: true },
  engine("Object", "get_name"),
  engine("RectTransform", "get_rect"),
  engine("RectTransform", "get_sizeDelta"),
  engine("RectTransform", "set_sizeDelta", "UnityEngine.Vector2"),
  { ...game("", "<WaitEndStartupScreensAsync>d__5", "MoveNext"), call: "get_width" },
  { ...turning, method: "SetOrientationAsync", parameters: ["Campus.Common.OrientationType", "System.Func`1[Cysharp.Threading.Tasks.UniTask]"] },
  { ...turning, field: "<CurrentOrientationType>k__BackingField", plain: true },
  { ...turning, field: "<IsOrientating>k__BackingField", plain: true },
  { ...actor, class: "CampusActorAnimation", method: "OnUpdate", parameters: [] },
  { ...swing("ActorSwingJobDynamicBone"), method: "Reset", parameters: ["ActorAnimation.InitialTransform", "Int32"] },
  { ...swing("ActorSwingJobBreastBone"), method: "Reset", parameters: ["ActorAnimation.InitialTransform", "ActorAnimation.InitialTransform", "Int32"] },
  { ...actor, class: "CampusActorAnimation", field: "_actorAnimationRig", plain: true },
  { ...actor, namespace: "ActorAnimation", class: "CampusActorAnimationJob", field: "_swingJobSkeleton", plain: true },
  swing("ActorAnimationSwingJobSkeleton", "dynamicBones"),
  swing("ActorAnimationSwingJobSkeleton", "breastBones"),
  { ...swing("ActorSwingJobDynamicBone"), size: true, plain: true },
  swing("ActorSwingJobDynamicBone", "defaultRotation"),
  swing("ActorSwingJobDynamicBone", "selfTx"),
  swing("ActorSwingJobDynamicBone", "parentTx"),
  swing("ActorSwingJobDynamicBone", "childSpeed"),
  swing("ActorSwingJobDynamicBone", "collision"),
  swing("ActorSwingJobDynamicBone", "depth"),
  swing("ActorSwingJobDynamicBone", "cachedTransform"),
  { ...swing("ActorSwingJobBreastBone"), size: true, plain: true },
  swing("ActorSwingJobBreastBone", "leftBreastSetting"),
  swing("ActorSwingJobBreastBone", "rightBreastSetting"),
  swing("ActorSwingJobBreastBoneSetting", "selfEndTx"),
  swing("ActorSwingJobBreastBoneSetting", "childSpeed"),
  swing("ActorSwingAffineTransform", "rotation"),
  field("Campus.Common", "CanvasAutoDirection", "_canvas"),
  { ...game("Campus.Live", "LiveUtility", "GetLocalizeText"), parameters: undefined, argc: 1 },
  engine("Component", "get_transform"),
  engine("Transform", "get_childCount"),
  engine("Transform", "GetChild", "Int32"),
  engine("Transform", "set_localScale", "UnityEngine.Vector3"),
  engine("RectTransform", "set_pivot", "UnityEngine.Vector2"),
  { ...common("LoadingManager", "GetLoadingView"), parameters: undefined, argc: 1 },
  common("SimpleLoadingView", "OnRectTransformDimensionsChange"),
  common("AngyaLoadingView", "OnRectTransformDimensionsChange"),
  common("TourLoadingView", "OnRectTransformDimensionsChange"),
  field("Campus.Common", "SimpleLoadingView", "_backgroundRoot"),
  field("Campus.Common", "AngyaLoadingView", "_backgroundRoot"),
  field("Campus.Common", "TourLoadingView", "_backgroundRoot"),
  story("ADVAspectFitter", { method: "UpdateRect", argc: 2 }),
  story("ADVAspectFitter", { field: "_engineType", plain: true }),
  story("ADVAspectFitter", { field: "<CurrentSetting>k__BackingField", plain: true }),
  story("Setting", { field: "_x", plain: true }),
  story("Setting", { field: "<Ratio>k__BackingField", plain: true }),
  story("TransitionPlayerData", { method: "Seek", argc: 2 }),
  story("TransitionPlayerData", { field: "player", plain: true }),
  { ...game("Campus.InGame.Produce", "ProduceSceneView", "PlayExamWeeklyTransitionAsync"), parameters: undefined, argc: 3 },
  field("Campus.InGame.Produce", "ProduceSceneView", "_weeklyTransitionPlayer"),
  { ...game("Campus.InGame.Produce", "MemoryGenerationBackGroundEffectView", "SetData"), parameters: undefined, argc: 3 },
  { ...game("Campus.InGame.Produce", "ProduceResultScreenView", "PrepareReward"), parameters: undefined, argc: 1 },
  { image: "ADV.Runtime.dll", namespace: "", class: "Prop", method: "SetLayout", argc: 1 },
  { image: "ADV.Runtime.dll", namespace: "", class: "Prop", field: "_transform", plain: true },
  engine("Transform", "get_localScale"),
  { image: "quaunity-ui.Runtime.dll", namespace: "Qua.UI", class: "FullScreen", method: "UpdateRect", argc: 2 },
  common("HeroLayoutPresenter", "UpdateHeroImageRoot"),
  field("Campus.Common", "HeroLayoutPresenter", "_heroImageRoot"),
  engine("Component", "get_gameObject"),
  engine("GameObject", "get_activeSelf"),
  { ...game("Campus.OutGame", "MemoryDetailView", "UpdateButtonAreaRoot"), parameters: undefined, argc: 0 },
  engine("Object", "GetInstanceID"),
  engine("Object", "FindObjectFromInstanceID", "Int32"),
  { ...game("Campus.OutGame", "MeishiTopTabPage", "Bind"), parameters: undefined, argc: 0 },
  field("Campus.OutGame", "MeishiTopTabPageView", "_backMeishiView"),
  engine("Transform", "get_parent"),
  field("Campus.OutGame", "MeishiTopTabPage", "_view"),
  { ...game("Campus.OutGame", "SelectionMemoryDetailTabBasicInfoPage", "OnEnable"), parameters: undefined, argc: 0 },
  engine("Transform", "get_position"),
  { image: "quaunity-ui.Runtime.dll", namespace: "Qua.UI", class: "UIContentArea", method: "UpdateRect", argc: 2 },
  { image: "quaunity-ui.Runtime.dll", namespace: "Qua.UI", class: "UIContentArea", field: "_maxAspect", plain: true },
  game("Campus.InGame.Produce", "ProduceResultMemoryDetailView", "SetVisible", "Boolean"),
  engine("Transform", "get_localPosition"),
  engine("Component", "GetComponent", "String"),
  { ...fitter, class: "RawImage", method: "get_uvRect", parameters: [], plain: true },
  { ...fitter, class: "RawImage", method: "set_uvRect", parameters: ["UnityEngine.Rect"], plain: true },
  { ...common("CampusListPaddingAdjust", "AdjustPadding"), parameters: undefined, argc: 3 },
  field("Campus.Common", "CampusListPaddingAdjust", "_startAdjustType"),
  field("Campus.Common", "CampusListPaddingAdjust", "_endAdjustType"),
  field("Campus.Common", "CampusListPaddingAdjust", "_customTarget"),
  { ...common("HorizontalCardViewFitter", "UpdateRect"), parameters: undefined, argc: 2 },
  engine("Transform", "set_localEulerAngles", "UnityEngine.Vector3"),
  { image: "campus-submodule.Runtime.dll", namespace: "Campus.Common", class: "BackgroundBlur", method: "set_Brightness", parameters: ["Int32"], plain: true },
  engine("Object", "Instantiate", "UnityEngine.Object", "UnityEngine.Transform", "Boolean"),
  { ...fitter, class: "RawImage", method: "get_texture", parameters: [], plain: true },
  { ...fitter, class: "RawImage", method: "set_texture", parameters: ["UnityEngine.Texture"] },
  { ...fitter, class: "Graphic", method: "set_color", parameters: ["UnityEngine.Color"], plain: true },
  engine("Graphics", "Blit", "UnityEngine.Texture", "UnityEngine.RenderTexture"),
  engine("RenderTexture", "GetTemporary", "Int32", "Int32"),
  { ...engine("CanvasGroup", "set_alpha", "Single"), image: "UnityEngine.UIModule.dll" },
  engine("Graphics", "Blit", "UnityEngine.Texture", "UnityEngine.RenderTexture", "UnityEngine.Vector2", "UnityEngine.Vector2"),
  engine("Texture", "GetNativeTexturePtr"),
].map(t => ({ ...t, optional: true }));

const integer = n => ({ tag: "integer", text: String(n) });
const group = title => new Map([["Type", "PSGroupSpecifier"], ["Title", title]]);
const choice = (title, key, options) => new Map([["Type", "PSMultiValueSpecifier"], ["Title", title], ["Key", key], ["DefaultValue", integer(0)],
  ["Titles", options.map(o => o[0])], ["Values", options.map(o => integer(o[1]))]]);
const toggle = (title, key, on = false) => new Map([["Type", "PSToggleSwitchSpecifier"], ["Title", title], ["Key", key], ["DefaultValue", on]]);
const address = (title, key, value) => new Map([["Type", "PSTextFieldSpecifier"], ["Title", title], ["Key", key], ["DefaultValue", value],
  ["KeyboardType", "URL"], ["AutocapitalizationType", "None"], ["AutocorrectionType", "No"]]);

/** 한글패치가 새 번역을 확인하는 주소 */
export const PATCH_URL = "https://api.github.com/repos/pinisok/GakumasTranslationDataKor/releases/latest";

const SAME = "화질 설정대로", QUALITY = [0, 1, 2, 3, 4, 5, 6];
const LEVELS = [["매우 낮음", 11], ["낮음", 21], ["보통", 31], ["높음", 41], ["최고", 101]]; // 게임의 QualityLevel + 1
/** 묶음 이름 → [필요한 함수, 항목]. 필요한 함수가 모두 있어야 보여 준다. */
const SETTINGS = Object.entries({
  "화면": [
    [[], choice("프레임 레이트", "GKMacFix.frameRate", [["게임 설정대로", 0], ["60fps", 60], ["120fps", 120]])],
    [QUALITY, choice("화질", "GKMacFix.quality", [["게임 설정대로", 0], ["매우 높음", 40], ["최고", 100]])],
    [QUALITY, choice("3D 해상도", "GKMacFix.renderScale", [[SAME, 0], ...[50, 60, 70, 80, 90, 100].map(n => [n + "%", n])])],
    [QUALITY, choice("화면 효과", "GKMacFix.volume", [[SAME, 0], ["낮음", 1], ["보통", 2], ["높음", 3], ["매우 높음", 4]])],
    [QUALITY, choice("반사 품질", "GKMacFix.reflection", [[SAME, 0], ...LEVELS])],
    [QUALITY, choice("모델 품질", "GKMacFix.lod", [[SAME, 0], ...LEVELS])],
    [[], choice("화면 방향", "GKMacFix.orientation", [["게임 설정대로", 0], ["세로 고정", 1], ["가로 고정", 2], ["자동 회전", 3]])],
  ],
  "라이브": [
    [[14, 15, 22, 23], toggle("라이브 전체 화면", "GKMacFix.fullLive")],
    [["lives"], toggle("잠긴 라이브 보기", "GKExtras.lives")],
    [["freeCamera"], toggle("자유 카메라", "GKExtras.freeCamera")],
    [[7, 65], choice("자동 촬영 최대 매수", "GKMacFix.autoPhoto", [["10장 (기본)", 0], ["20장", 20], ["30장", 30], ["50장", 50]])],
  ],
  "의상·카드": [
    [["costumes"], toggle("미보유 의상 보기", "GKExtras.costumes")],
    [["badges"], toggle("카드 보유 상태 표시", "GKExtras.badges")],
  ],
  "프로듀스": [
    // 잠시 가려 둔다. 다시 넣을 때는 tools/macfix/tweaks.h의 gShowSp 줄도 되살린다.
    // [[9], toggle("SP 레슨 미리 보기", "GKMacFix.showSp")],
    [["produceBgm"], toggle("배경 음악 선택", "GKExtras.produceBgm")],
  ],
  "한글패치 (재시작 후 적용)": [
    [[], toggle("마스터DB 번역", "GKMacFix.masterTrans", true)],
    [[], toggle("자동 업데이트 확인", "GKMacFix.patchUpdate", true)],
    [[], address("번역 데이터 주소", "GKMacFix.patchURL", PATCH_URL)],
  ],
  "번역 작업": [
    [[], toggle("텍스트 후킹 테스트", "GKMacFix.textTest")],
    [[], toggle("텍스트 내보내기", "GKMacFix.textExport")],
  ],
});

/** 이미 있는 설정 목록을 보고 전에 심어 둔 함수의 번호를 알아낸다. */
export const hookedIn = plist => new Set(SETTINGS.flatMap(([, items]) => items).filter(([, item]) => plist.includes(item.get("Key"))).flatMap(([needs]) => needs));

/** iPhone과 iPad의 설정 앱, Mac의 "설정…" 메뉴, 게임 안 설정창이 모두 이 목록을 읽는다. */
export const settingsPlist = (hooked = new Set()) => serializePlist(new Map([["PreferenceSpecifiers", SETTINGS.flatMap(([title, items]) => {
  const ready = items.filter(([needs]) => needs.every(n => hooked.has(n))).map(([, item]) => item);
  return ready.length ? [group(title), ...ready] : [];
})]]));

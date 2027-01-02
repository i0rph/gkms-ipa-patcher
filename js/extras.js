// GKExtras(tools/extras)가 바꾸는 함수. 여기에 적은 함수에만 후킹 자리가 심어진다. 라이브러리는 실행 중에 이름으로 찾은 주소를 자리의 주소와 맞춰 본다.
// 이 게임 버전에서 찾지 못한 함수가 있으면 그 기능의 설정만 보이지 않는다.
const at = (image, namespace, cls, method, argc, more) => ({ image, namespace, class: cls, method, argc, optional: true, ...more });
const game = (namespace, cls, method, argc, more) => at("Assembly-CSharp.dll", namespace, cls, method, argc, more);
const OUT = "Campus.OutGame", WEAR = "Campus.OutGame.Costume", PHOTO = "Campus.Photography", USER = "Campus.Common.User";
const owned = (method, argc) => at("quaunity-userdata-manager.Runtime.dll", "Qua.UserDataManagement", "UserDataCollectionBase`2", method, argc, { shared: true });
const cells = list => list.map(([cls, method = "SetView", ns = OUT]) => game(ns, cls, method, 1));

const sound = (method, argc) => at("campus-submodule.Runtime.dll", "Campus.Common.Sound", "CampusSoundPlayer", method, argc);

/** 기능 이름 → 함수들. 이름은 js/tweaks.js의 needs에서 쓴다. */
const FEATURES = {
  badges: cells([["ExchangeItemMixGridListCommonCellView"], ["ItemListCellView"], ["ItemSellListCellView"], ["ItemIdolPieceListCellView"],
    ["SupportCardGridListCellView"], ["SupportCardExchangeConfirmGridListCellView"]]),
  costumes: [
    ...cells([["IdolCardGridListCellView"], ["IdolCardHorizontalListCellView"], ["IdolCardSkinGridSelectListCellView"], ["RosterIdolCardListCellView"],
      ["CostumeListCellThumbnailView", "OnSetView"], ["CostumeRandomSettingListThumbnailView", "OnSetView"], ["CostumeSelectCostumeListCellView", "SetView", WEAR],
      ["PhotographyCostumeSettingListCellView", "SetView", PHOTO], ["PictureBookLiveCostumeSelectCostumeGridListCellView", "OnSetView"]]),
    game(WEAR, "CostumeListCellThumbnailView", "Set", 2),
    game(WEAR, "CostumeSelectCostumeListCellPresenter", "OnSetItemModel", 1),
    game(OUT, "CostumeSelectScreenView", "SetBodyName", 1),
    game(OUT, "CostumeSelectScreenView", "SetHeadName", 1),
    game(OUT, "CostumeSelectScreenPresenter", "SetEvent", 0),
    game(OUT, "CostumeSelectScreenPresenter", "OnDestroy", 0),
    game(OUT, "CostumeRandomSettingOverlayPresenter", "OnClickedExecuteButton", 0),
    game(WEAR, "CostumeSelectConfirmSheetView", "SetCostume", 1),
    game(OUT, "CostumeDetailSheetView", "Set", 3),
    at("quaunity-ui.Runtime.dll", "Qua.UI", "ButtonBase", "OnClickedHandler", 0),
    game(OUT, "PhotographyPhotoSaveScreenPresenter", "OnClickedExecuteButton", 0),
    game("Campus.Common.Data", "HomeCharacterData", "GetRandomCostume", 2),
    game("Campus.Common.Data", "HomeCharacterData", "GetRandomCostumeHead", 2),
    game("", "<>c__DisplayClass*", "<GetCostumeRandomCharacterList>b__*", 1),
    game("", "<>c__DisplayClass*", "<GetCostumeHeadRandomCharacterList>b__*", 1),
    owned("FindBy", 1), owned("GetAll", 0),
    game(PHOTO, "PhotographyCostumeSettingListItemModel", "get_IsDisabled", 0),
    game(PHOTO, "PhotographyCostumeSettingData", "GetCostumes", 1),
    game(PHOTO, "PhotographyCostumeSettingData", "GetCostumeHeads", 1),
  ],
  // 없어도 목록의 순서만 달라진다
  costumeOrder: [game(OUT, "PictureBookLiveCostumeSelectSheetPresenter", "SetData", 5)],
  lives: [
    owned("Exists", 1),
    game(OUT, "PictureBookWindowPresenter", "GetLiveMusics", 1),
    game("Campus.OutGame.Live", "PictureBookLiveSelectScreenModel", "SetCurrentSkinId", 1),
    game("Campus.OutGame.Live", "PictureBookLiveSelectScreenModel", "SetLiveSelectData", 1),
    game(USER, "UserProduceLiveCollection", "IsViewed", 3),
    game(OUT, "PictureBookLiveSelectScreenPresenter", "MoveLiveScene", 2),
    game("Campus.Live", "LiveUtility", "LoadLiveScene", 1),
    game(PHOTO, "PhotographySceneModel", ".ctor", 2),
    game("Campus.Common.Photography", "PhotoMissionReporter", "AddManualShooting", 1),
    game("Campus.Common.Photo", "PhotoImageManager", "CreatePhotoImage", 3),
    game("Campus.OutGame.PictureBook", "PictureBookLiveThumbnailView", "SetReleaseDataAsync", 6),
    game("Campus.OutGame.PictureBook", "PictureBookLiveThumbnailView", "SetUnReleaseDataAsync", 4),
  ],
  produceBgm: [
    at("campus-submodule.Runtime.dll", "Campus.Common", "CampusButtonBase", "OnClicked", 0),
    game("Campus.InGame", "InGameScreenPresenterBase`2", "get_BgmId", 0, { shared: true }),
    game("Campus.InGame.Refine", "RefineBgmUtility", "GetInGameBgmId", 0),
    game(OUT, "ProduceStartScreenPresenter", "SaveLastPlayedProduceGroup", 0),
    game(OUT, "ProducePrepareWindowPresenter", "PlayCurrentMusic", 0),
    game(OUT, "ProduceStartScreenView", "Initialize", 0),
  ],
  freeCamera: [
    at("campus-submodule.Runtime.dll", "Campus.Common", "CampusActorController", "LateUpdate", 0),
    at("UnityEngine.CoreModule.dll", "UnityEngine.Rendering", "RenderPipelineManager", "DoRenderLoop_Internal", 3),
    at("Unity.RenderPipelines.Universal.Runtime.dll", "VL.Rendering", "VLDOF", "IsActive", 0),
  ],
  // 설정 없이 늘 켜져 있다
  wide: [
    at("quaunity-ui.Runtime.dll", "Qua.UI", "ListViewBase", "GetReusableCellCount", 0),
    at("quaunity-ui.Runtime.dll", "Qua.UI", "QuaScrollRect", "OnRectTransformDimensionsChange", 0),
    game("Campus.InGame", "LiveLoading", "OnShowAsync", 2),
  ],
  // 바꿀 이미지가 있을 때만 켜진다
  textures: [at("UnityEngine.UIModule.dll", "UnityEngine", "CanvasRenderer", "SetTexture", 1)],
  // 한글패치에 음성 자막 파일이 있을 때만 켜진다
  voiceText: [
    game(OUT, "HomePageViewBase", "Initialize", 0), game(OUT, "HomePageViewBase", "OnToggle", 2),
    game(OUT, "HomePageGroupPresenter", "OnScreenVisitStart", 0), game(OUT, "HomePageGroupPresenter", "OnScreenVisitEnd", 0),
    game(OUT, "HomeActorBase", "OnLoadEnd", 0), game(OUT, "HomeTopActor", "OnLoadEnd", 0),
    game(OUT, "HomeTopScreenPresenter", "OnDestroy", 0), game(OUT, "HomeTopScreenPresenter", "OnOpenOutInactive", 0),
    game(OUT, "Home3DManager", "SetFreeLookEnable", 1),
    sound("PlayWith", 2), sound("Play", 0), sound("Stop", 0), sound("ResetState", 0),
    at("campus-submodule.Runtime.dll", "Campus.Common", "CampusSoundManager", "OnSoundPlayed", 1),
    game("Campus.InGame.Schedule", "ScheduleScreenPresenter", "OnTapClearSchedule", 0),
    at("ADV.Runtime.dll", "Campus.ADV", "ADVEngine", "OnPlay", 0), at("ADV.Runtime.dll", "Campus.ADV", "ADVEngine", "OnStop", 0),
  ],
};

export const EXTRA_TARGETS = Object.entries(FEATURES).flatMap(([feature, list]) => list.map(t => ({ ...t, feature })));

/** 심은 자리(주소)를 보고 쓸 수 있는 기능을 고른다. */
export const readyFeatures = (addrs, planted) =>
  Object.keys(FEATURES).filter(f => EXTRA_TARGETS.every((t, i) => t.feature !== f || planted.has(addrs[i])));

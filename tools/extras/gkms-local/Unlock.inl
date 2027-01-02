// 미보유 의상 표시, 라이브 해금. gkms-local(GPL-3.0)의 Hook.cpp에서 해당 부분을 iOS의 호출 방식에 맞춰 옮긴 것. (2026-12-30)
#pragma once
#include <ctime>
#import <Foundation/Foundation.h>

namespace GakumasLocal::Unlock {
    using namespace Il2cppUtils;
    using String = UnityResolve::UnityType::String;
    using List = UnityResolve::UnityType::List<void*>;
    using Ids = std::unordered_set<std::string>;
    struct UniTask { void* source; int64_t token; };
    inline constexpr auto Game = "Assembly-CSharp.dll", Row = "Campus.Common.Proto.Client.Master", Mine = "Campus.Common.Proto.Client.Transaction", Tables = "Campus.Common.Master";

    inline std::string Str(MethodInfo* getter, void* object) {
        auto text = getter && object ? getter->Invoke<String*>(object) : nullptr;
        return text ? text->ToString() : std::string{};
    }
    /// 게임 데이터 표의 모든 행. 아직 불러오기 전이면 비어 있다.
    inline std::vector<void*> All(const char* table) {
        auto get = GetMethod(Game, Tables, "MasterManager", (std::string("get_") + table).c_str(), 0);
        auto rows = GetMethod(Game, Tables, table, "GetAllWithSortByKey", 1);
        auto master = get && rows ? get->Invoke<void*>() : nullptr;
        return master ? ListSnapshot(rows->Invoke<List*>(master, 0)) : std::vector<void*>{};
    }

    // MARK: 의상

    inline std::vector<std::string> SkinCostumes(bool hair) {
        static auto body = GetMethod(Game, Row, "IdolCardSkin", "get_CostumeId", 0), head = GetMethod(Game, Row, "IdolCardSkin", "get_CostumeHeadId", 0);
        std::vector<std::string> result; Ids seen;
        for (auto skin : All("IdolCardSkinMaster")) {
            auto value = Str(hair ? head : body, skin);
            if (!value.empty() && seen.insert(value).second) result.push_back(value);
        }
        return result;
    }

    /// 게임이 촬영에 쓸 수 있다고 적어 둔 의상
    inline Ids PhotoCostumes() {
        Ids result;
        auto get = GetMethod(Game, Row, "CostumePhotoGroup", "get_CostumeIds", 0);
        if (get) for (auto group : All("CostumePhotoGroupMaster")) {
            auto ids = get->Invoke<void*>(group);
            if (!ids) continue;
            for (auto id : Tools::CSListEditor(ids)) if (id) result.insert(static_cast<String*>(id)->ToString());
        }
        return result;
    }

    /// 색만 다른 의상, 촬영용 의상, 이미 공개된 의상. 공개 전인 의상은 파일이 없어 화면이 멈추므로 뺀다.
    inline std::vector<std::string> MasterCostumes(bool hair, const Ids& base) {
        std::vector<std::string> result;
        auto at = [](const char* name) { return GetMethod(Game, Row, "Costume", name, 0); };
        static auto id = at("get_Id"), head = at("get_CostumeHeadId"), usual = at("get_DefaultCostumeHeadId"), color = at("get_CostumeColorGroupId"), start = at("get_ViewStartTime");
        if (!id || !head || !usual || !color || !start) return result;
        const auto photo = PhotoCostumes();
        if (photo.empty()) return result;
        const auto rows = All("CostumeMaster");
        Ids colors, seen;
        for (auto row : rows) {
            const auto name = Str(id, row), group = Str(color, row);
            if (!group.empty() && (photo.contains(name) || base.contains(name))) colors.insert(group);
        }
        const auto now = static_cast<int64_t>(time(nullptr));
        for (auto row : rows) {
            const auto name = Str(id, row);
            auto from = start->Invoke<int64_t>(row);
            if (from > 4000000000LL) from /= 1000;
            if (from > now || !(photo.contains(name) || colors.contains(Str(color, row)) || from > 0)) continue;
            if (!hair) { if (!name.empty() && seen.insert(name).second) result.push_back(name); continue; }
            for (auto getter : {head, usual}) {
                auto value = Str(getter, row);
                if (!value.empty() && seen.insert(value).second) result.push_back(value);
            }
        }
        return result;
    }

    struct Record {
        MethodInfo *clone, *get, *set, *check;
        explicit operator bool() const { return clone && get && set && check; }
        /// 가지고 있는 항목을 복사해 만든다. 확인한 것으로 표시하지 않으면 골랐을 때 게임이 서버에 확인했다고 알린다.
        void* Make(void* from, String* id) const { auto copy = clone->Invoke<void*>(from); set->Invoke<void>(copy, id); check->Invoke<void>(copy, true); return copy; }
    };
    inline Record& RecordOf(bool hair) {
        static auto find = [](const char* cls, const char* get, const char* set) { return Record{GetMethod(Game, Mine, cls, "Clone", 0), GetMethod(Game, Mine, cls, get, 0), GetMethod(Game, Mine, cls, set, 1), GetMethod(Game, Mine, cls, "set_Checked", 1)}; };
        static Record body = find("UserCostume", "get_CostumeId", "set_CostumeId"), head = find("UserCostumeHead", "get_CostumeHeadId", "set_CostumeHeadId");
        return hair ? head : body;
    }
    /// 의상 0, 머리 1, 그 밖의 것 -1. 이 함수들은 모든 보유 목록이 같이 쓰는 코드라서 자주 불린다.
    inline int KindOf(void* collection) {
        auto name = collection ? get_class_from_instance(collection)->name : "";
        return !strcmp(name, "UserCostumeCollection") ? 0 : !strcmp(name, "UserCostumeHeadCollection") ? 1 : -1;
    }

    inline Ids Existing(Tools::CSListEditor& rows, Record& record) {
        Ids result;
        for (auto row : rows) { auto id = Str(record.get, row); if (!id.empty()) result.insert(id); }
        return result;
    }

    using FindByFn = void* (*)(void*, void*, void*);
    inline FindByFn findByOrig{};
    inline void* FindBy(void* self, void* predicate, void* method) {
        auto result = findByOrig(self, predicate, method);
        const int kind = CardListBadges::Warnings() ? KindOf(self) : -1;
        if (kind < 0) return result;
        try {
            auto& record = RecordOf(kind);
            auto all = il2cpp_class_get_method_from_name(get_class_from_instance(self), "GetAllList", 1);
            if (!record || !all) return result;
            auto list = all->Invoke<void*>(self, static_cast<void*>(nullptr));
            Tools::CSListEditor rows(list);
            if (rows.get_Count() <= 0) return result;
            const auto owned = Existing(rows, record);
            CardListBadges::Capture(self, kind, owned);
            for (auto& id : SkinCostumes(kind)) {
                if (owned.contains(id)) continue;
                auto copy = record.Make(rows.get_Item(0), String::New(id));
                if (CardListBadges::ObservePreview(self, kind, id, copy, true)) rows.Add(copy);
            }
            return list;
        } catch (const std::exception& e) { Log::ErrorFmt("[Unlock] costume list: %s", e.what()); }
        return result;
    }

    inline int Count(void* collection) {
        auto get = il2cpp_class_get_method_from_name(get_class_from_instance(collection), "get_Count", 0);
        return get ? get->Invoke<int>(collection) : -1;
    }

    /// 목록 자체에 넣으므로, 홈의 무작위 의상에서 다시 걸러 낼 수 있을 때만 한다.
    inline bool AddMissing(void* self, bool hair) {
        auto klass = get_class_from_instance(self);
        auto find = [&](const char* name, int count) { return il2cpp_class_get_method_from_name(klass, name, count); };
        auto all = find("GetAllList", 1), add = find("Add", 1), exists = find("Exists", 1);
        auto& record = RecordOf(hair);
        if (!CardListBadges::filterReady[hair] || !record || !all || !add || !exists || !find("Remove", 1) || !find("TryGetValue", 2)) return false;
        Tools::CSListEditor rows(all->Invoke<void*>(self, static_cast<void*>(nullptr)));
        if (rows.get_Count() <= 0) return false; // 아직 불러오기 전이다
        auto known = Existing(rows, record);
        CardListBadges::Capture(self, hair, known);
        const auto body = SkinCostumes(false);
        auto ids = hair ? SkinCostumes(true) : body;
        for (auto& id : MasterCostumes(hair, Ids(body.begin(), body.end()))) ids.push_back(id);
        for (auto& id : ids) {
            if (!known.insert(id).second) continue;
            auto text = String::New(id);
            if (exists->Invoke<bool>(self, text)) continue;
            auto copy = record.Make(rows.get_Item(0), text);
            if (CardListBadges::ObservePreview(self, hair, id, copy)) add->Invoke<void>(self, copy);
        }
        return true;
    }

    using GetAllFn = void* (*)(void*, void*);
    inline GetAllFn getAllOrig{};
    inline void* GetAll(void* self, void* method) {
        static bool busy = false;
        const int kind = !busy && CardListBadges::Warnings() ? KindOf(self) : -1;
        if (kind >= 0) {
            busy = true;
            try {
                if (!CardListBadges::AlreadyExpanded(self, kind, Count(self)) && AddMissing(self, kind)) CardListBadges::Expanded(self, kind, Count(self));
            } catch (const std::exception& e) { Log::ErrorFmt("[Unlock] costumes: %s", e.what()); }
            busy = false;
        }
        return getAllOrig(self, method);
    }

    /// 라이브의 의상 목록. 다른 아이돌의 의상도 나오고 게임이 표시 순서로 다시 정렬하므로, 고른 아이돌의 것이 앞에 오게 옮긴다.
    using SheetFn = void (*)(void*, String*, void*, void*, void*, void*, void*);
    inline SheetFn sheetOrig{};
    inline void OwnFirst(void* model, const char* field, const std::string& character) {
        auto rows = HomeVoiceSubtitle::Field<HomeVoiceSubtitle::ArrayHeader*>(model, field);
        if (!rows || !rows->length) return;
        auto items = reinterpret_cast<void**>(rows + 1);
        std::vector<void*> order(items, items + rows->length);
        std::stable_partition(order.begin(), order.end(), [&](void* row) {
            auto id = row ? HomeVoiceSubtitle::Field<String*>(row, "characterId_") : nullptr;
            return id && id->ToString() == character;
        });
        // 자리를 바꾸는 동안 배열에서 잠시 빠지는 항목도 게임 데이터 표가 계속 가지고 있어 지워지지 않는다.
        for (uintptr_t i = 0; i < rows->length; ++i)
            if (items[i] != order[i]) HomeVoiceSubtitle::Api<void>("il2cpp_gc_wbarrier_set_field", rows, items + i, order[i]);
    }
    inline void CostumeSheet(void* self, String* character, void* body, void* head, void* bodies, void* heads, void* method) {
        sheetOrig(self, character, body, head, bodies, heads, method);
        if (!CardListBadges::Warnings() || !character) return;
        try {
            auto model = HomeVoiceSubtitle::Field<void*>(self, "_model");
            const auto id = character->ToString();
            for (auto field : {"heads", "bodies"}) OwnFirst(model, field, id);
        } catch (const std::exception& e) { Log::ErrorFmt("[Unlock] costume order: %s", e.what()); }
    }

    using BoolFn = bool (*)(void*, void*);
    inline BoolFn disabledOrig{};
    inline bool PhotoDisabled(void* self, void* method) { return CardListBadges::Warnings() ? false : disabledOrig(self, method); }

    using PhotoFn = void* (*)(void*, String*, void*);
    template<bool Hair> inline PhotoFn photoOrig{};
    template<bool Hair> inline void* PhotoCostumeList(void* self, String* character, void* method) {
        auto list = photoOrig<Hair>(self, character, method);
        if (!CardListBadges::Warnings() || !list || !character) return list;
        try {
            static auto item = GetMethod(Game, Row, "IdolCardSkin", Hair ? "GetCostumeHead" : "GetCostume", 0);
            static auto id = GetMethod(Game, Row, Hair ? "CostumeHead" : "Costume", "get_Id", 0), card = GetMethod(Game, Row, "IdolCardSkin", "get_IdolCardId", 0);
            if (!item || !id || !card) return list;
            Tools::CSListEditor rows(list);
            Ids known;
            for (auto row : rows) known.insert(Str(id, row));
            const auto prefix = "i_card-" + character->ToString();
            for (auto skin : All("IdolCardSkinMaster")) {
                if (!Str(card, skin).starts_with(prefix)) continue;
                auto costume = item->Invoke<void*>(skin);
                if (costume && known.insert(Str(id, costume)).second) rows.Add(costume);
            }
        } catch (const std::exception& e) { Log::ErrorFmt("[Unlock] photo costumes: %s", e.what()); }
        return list;
    }

    // MARK: 라이브
    // 라이브 목록 화면이 확인할 때만 갖고 있다고 답한다. 스킨 변경이나 교환소 같은 다른 화면은 실제 보유 상태를 봐야 하고, 거기서 고른 것은 서버로 간다.
    // 열리지 않은 라이브를 재생한 일은 서버에 남기지 않는다. 본 것으로 알리지 않고, 촬영 횟수에서 빼고, 사진을 앨범에 저장하지 못하게 한다.

    inline int gallery = 0;
    struct Gallery { Gallery() { ++gallery; } ~Gallery() { --gallery; } };
    inline bool borrowed = false;             // 고른 곡의 스킨을 갖고 있지 않다
    inline std::string borrowedMusic;         // 그 곡. 비어 있으면 모른다
    inline std::unordered_set<void*> locked;  // 목록에 있는 라이브 가운데 열리지 않은 것
    inline bool armed = false;                // 열리지 않은 라이브를 시작하는 중이다
    inline bool preview = false;              // 지금(또는 마지막) 라이브가 열리지 않은 것이었다
    inline NSString* const PreviewKey = @"GKExtras.previewLive"; // 라이브 도중에 꺼지면 게임이 다음에 켤 때 사진을 되살린다

    inline void SetPreview(bool value) {
        if (preview == value) return;
        preview = value;
        [NSUserDefaults.standardUserDefaults setBool:value forKey:PreviewKey];
    }

    using ReleaseFn = UniTask (*)(void*, void*, void*, bool, bool, bool, void*, void*);
    inline ReleaseFn releaseOrig{};
    inline UniTask Release(void* self, void* live, void* character, bool unlocked, bool isNew, bool skin, void* token, void* method) {
        const bool on = Config::unlockAllLive;
        if (unlocked && skin) locked.erase(live); else locked.insert(live);
        return releaseOrig(self, live, character, unlocked || on, isNew, skin || on, token, method);
    }
    using UnreleaseFn = UniTask (*)(void*, void*, bool, void*, void*, void*);
    inline UnreleaseFn unreleaseOrig{};
    inline UniTask Unrelease(void* self, void* live, bool exempt, void* character, void* token, void* method) {
        locked.insert(live);
        return unreleaseOrig(self, live, exempt || Config::unlockAllLive, character, token, method);
    }
    using ExistsFn = bool (*)(void*, String*, void*);
    inline ExistsFn existsOrig{};
    inline bool Exists(void* self, String* id, void* method) {
        const bool result = existsOrig(self, id, method);
        if (result || !gallery || !id || strcmp(get_class_from_instance(id)->name, "String")) return result; // 모든 보유 목록이 같이 쓰는 코드라서 다른 값도 온다
        const auto text = id->ToString();
        if (!text.starts_with("music") && !text.starts_with("i_card-skin")) return result;
        borrowed = true;
        return true;
    }

    using ListFn = void* (*)(void*, void*, void*);
    using SelectFn = void (*)(void*, void*, void*);
    using VoidFn = void (*)(void*, void*);
    inline ListFn musicsOrig{};
    inline void* Musics(void* self, void* character, void* method) {
        if (!Config::unlockAllLive) return musicsOrig(self, character, method);
        Gallery scope;
        return musicsOrig(self, character, method);
    }
    inline SelectFn skinOrig{}, selectOrig{};
    inline void SelectSkin(void* self, void* skin, void* method) {
        borrowed = false; borrowedMusic.clear(); locked.clear();
        if (!Config::unlockAllLive) return skinOrig(self, skin, method);
        Gallery scope;
        skinOrig(self, skin, method);
    }
    /// 부를 아이돌들의 의상을 정한다. 갖고 있는 라이브에서는 게임이 하던 대로 둔다.
    inline void SelectLive(void* self, void* live, void* method) {
        if (!Config::unlockAllLive || !borrowed) return selectOrig(self, live, method);
        static auto music = GetMethod(Game, "Campus.OutGame.Live", "PictureBookLiveSelectScreenModel", "get_CurrentMusicId", 0);
        borrowedMusic = Str(music, self);
        Gallery scope;
        selectOrig(self, live, method);
    }
    using ViewedFn = bool (*)(void*, String*, int, void*, void*);
    inline ViewedFn viewedOrig{};
    inline bool Viewed(void* self, String* music, int type, void* character, void* method) {
        if (viewedOrig(self, music, type, character, method)) return true;
        return borrowed && Config::unlockAllLive && music && (borrowedMusic.empty() || music->ToString() == borrowedMusic);
    }
    using MoveFn = void (*)(void*, void*, void*, void*);
    inline MoveFn moveOrig{};
    inline void MoveLive(void* self, void* live, void* extra, void* method) {
        static auto chosen = GetMethod(Game, "Campus.OutGame.Live", "PictureBookLiveSelectScreenModel", "get_SelectLive", 0);
        auto model = HomeVoiceSubtitle::Field<void*>(self, "_model");
        armed = Config::unlockAllLive && (borrowed || locked.contains(live) || (chosen && model && locked.contains(chosen->Invoke<void*>(model))));
        moveOrig(self, live, extra, method);
        armed = false;
    }
    using LoadFn = void* (*)(void*, void*, void*);
    inline LoadFn loadOrig{};
    /// 프로듀스의 라이브도 모두 여기를 지난다.
    inline void* LoadLive(void* data, void* method, void* unused) {
        SetPreview(armed);
        if (preview) Log::InfoFmt("[Unlock] locked live: kept off the server");
        return loadOrig(data, method, unused);
    }
    using PhotoModeFn = void (*)(void*, void*, void*, void*);
    inline PhotoModeFn photoModelOrig{};
    inline void PhotoMode(void* self, void* a, void* b, void* method) { SetPreview(false); photoModelOrig(self, a, b, method); }
    inline VoidFn countOrig{};
    inline void CountShot(void* character, void* method) { if (!preview) countOrig(character, method); }
    using PhotoImageFn = void* (*)(void*, void*, void*, void*, void*);
    inline PhotoImageFn imageOrig{};
    inline void* LivePhoto(void* self, void* a, void* b, void* c, void* method) {
        auto image = imageOrig(self, a, b, c, method);
        if (preview && image) {
            static auto guid = GetMethod(Game, "Campus.Common.Photo", "PhotoImage", "get_Guid", 0);
            const auto id = Str(guid, image);
            if (!id.empty()) CardListBadges::PreviewShots().insert(id);
        }
        return image;
    }

    // MARK: 설치

    template<class Fn> inline bool Hook(HookInstaller* installer, const char* ns, const char* cls, const char* name, int count, Fn hook, Fn& original) {
        try {
            auto klass = HomeVoiceSubtitle::Class(Game, ns, cls);
            return HomeVoiceSubtitle::InstallOne(installer, klass, name, count, hook, original);
        } catch (const std::exception& e) { Log::ErrorFmt("[Unlock] %s: %s", name, e.what()); return false; }
    }
    inline void Install(HookInstaller* installer) {
        Hook(installer, "Campus.Common.User", "UserCostumeCollection", "FindBy", 1, FindBy, findByOrig);
        Hook(installer, "Campus.Common.User", "UserCostumeCollection", "GetAll", 0, GetAll, getAllOrig);
        Hook(installer, "Campus.Common.User", "UserIdolCardSkinCollection", "Exists", 1, Exists, existsOrig);
        constexpr auto Out = "Campus.OutGame", Live = "Campus.OutGame.Live";
        preview = [NSUserDefaults.standardUserDefaults boolForKey:PreviewKey];
        Hook(installer, Out, "PictureBookWindowPresenter", "GetLiveMusics", 1, Musics, musicsOrig);
        Hook(installer, Live, "PictureBookLiveSelectScreenModel", "SetCurrentSkinId", 1, SelectSkin, skinOrig);
        Hook(installer, Live, "PictureBookLiveSelectScreenModel", "SetLiveSelectData", 1, SelectLive, selectOrig);
        Hook(installer, "Campus.Common.User", "UserProduceLiveCollection", "IsViewed", 3, Viewed, viewedOrig);
        Hook(installer, Out, "PictureBookLiveSelectScreenPresenter", "MoveLiveScene", 2, MoveLive, moveOrig);
        Hook(installer, "Campus.Live", "LiveUtility", "LoadLiveScene", 1, LoadLive, loadOrig);
        Hook(installer, "Campus.Photography", "PhotographySceneModel", ".ctor", 2, PhotoMode, photoModelOrig);
        Hook(installer, "Campus.Common.Photography", "PhotoMissionReporter", "AddManualShooting", 1, CountShot, countOrig);
        Hook(installer, "Campus.Common.Photo", "PhotoImageManager", "CreatePhotoImage", 3, LivePhoto, imageOrig);
        Hook(installer, "Campus.OutGame", "PictureBookLiveCostumeSelectSheetPresenter", "SetData", 5, CostumeSheet, sheetOrig);
        Hook(installer, "Campus.Photography", "PhotographyCostumeSettingListItemModel", "get_IsDisabled", 0, PhotoDisabled, disabledOrig);
        Hook(installer, "Campus.Photography", "PhotographyCostumeSettingData", "GetCostumes", 1, PhotoCostumeList<false>, photoOrig<false>);
        Hook(installer, "Campus.Photography", "PhotographyCostumeSettingData", "GetCostumeHeads", 1, PhotoCostumeList<true>, photoOrig<true>);
        Hook(installer, "Campus.OutGame.PictureBook", "PictureBookLiveThumbnailView", "SetReleaseDataAsync", 6, Release, releaseOrig);
        Hook(installer, "Campus.OutGame.PictureBook", "PictureBookLiveThumbnailView", "SetUnReleaseDataAsync", 4, Unrelease, unreleaseOrig);
    }
}

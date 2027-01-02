// gkms-local(GPL-3.0)에서 가져와 화면에 나오는 글을 한국어로 바꾸고 iOS에 맞게 고쳤다. (2026-12-30)
#pragma once
// Pooled inventory / idol badges and local outfit save warnings.
#include <chrono>
#include <mutex>
#include <unordered_set>
#include <unordered_map>

namespace GakumasLocal::CardListBadges {
    namespace vm = HomeVoiceSubtitle;
    namespace ex = ExchangePieceBadge;
    using vm::Call;
    using vm::Unbox;

    enum class Kind { Item, Piece, SupportStock, SupportConfirm, Idol, Skin, Costume, DirectCostume, Selector, RandomItem };
    inline bool Inventory(Kind k) { return k <= Kind::SupportConfirm; }
    inline std::atomic_bool saveReady{false};
    inline bool Warnings() { return Config::dbgMode.load() && Config::unlockAllLiveCostume.load() && saveReady.load(); }

    // The iOS map exposes strong handles only. Root a managed WeakReference,
    // never a pooled cell, its model or an account record.
    struct Weak {
        vm::GcRef ref;
        void Set(void* value) {
            static auto klass = vm::Class("mscorlib.dll", "System", "WeakReference");
            static auto ctor = vm::Method(klass, ".ctor", 1);
            auto object = vm::Api<void*>("il2cpp_object_new", klass);
            if (!object) throw std::runtime_error("WeakReference allocation");
            ref.Set(object);
            vm::Invoke(ctor, object, {value});
        }
        void* Get() const {
            auto object = ref.Get();
            if (!object) return nullptr;
            static auto get = vm::Method(vm::Class("mscorlib.dll", "System", "WeakReference"), "get_Target", 0);
            return vm::Invoke(get, object);
        }
    };

    enum class Ownership { Unknown, Owned, Missing };
    struct Wardrobe {
        Weak collection;
        bool used = false;
        int count = -2; // -1 denotes an unavailable count.
        std::unordered_set<std::string> owned;
        std::unordered_map<std::string, Weak> previews;
    };
    struct Wardrobes {
        std::mutex mutex;
        Wardrobe body, head;
        Wardrobe& For(bool hair) { return hair ? head : body; }
    };
    inline Wardrobes& Records() { static auto* data = new Wardrobes; return *data; }
    inline std::atomic<unsigned> revision{0};

    // Both GetAll and FindBy start with the complete, unfiltered account list.
    // Never take a second snapshot from the expanded list. A different account
    // gets a different collection, even when the managed address is reused.
    inline void Capture(void* collection, bool hair, const std::unordered_set<std::string>& ids) noexcept {
        if (!collection || ids.empty()) return;
        try {
            auto& data = Records();
            std::lock_guard lock(data.mutex);
            auto& state = data.For(hair);
            if (state.collection.Get() == collection) return;
            Wardrobe fresh;
            fresh.collection.Set(collection);
            fresh.owned = ids;
            state = std::move(fresh);
            ++revision;
            Log::InfoFmt("[Wardrobe] %s before preview: %d", hair ? "hair" : "body", int(ids.size()));
        } catch (...) { Log::ErrorFmt("[Wardrobe] could not read original collection"); }
    }

    // Record a preview before Add can notify UI observers. FindBy only returns
    // a detached list, so those copies must never replace a collection record.
    inline bool ObservePreview(void* collection, bool hair, const std::string& id, void* row, bool detached = false) noexcept {
        if (!Warnings()) return false;
        try {
            auto& data = Records();
            std::lock_guard lock(data.mutex);
            auto& state = data.For(hair);
            if (!collection || !row || state.collection.Get() != collection) return false;
            if (detached && (state.owned.contains(id) || state.previews.contains(id))) return true;
            auto& preview = state.previews[id];
            preview.Set(row);
            if (preview.Get() != row) return false;
            state.used = true;
            state.owned.erase(id);
            return true;
        } catch (...) {
            static std::atomic_bool reported{false};
            if (!reported.exchange(true)) Log::ErrorFmt("[Wardrobe] preview record tracking unavailable");
            return false;
        }
    }

    // A view can retain a selection even after the underlying collection is restored.
    inline bool ProtectSave() {
        if (Warnings()) return true;
        auto& data = Records();
        std::lock_guard lock(data.mutex);
        return data.body.used || data.head.used;
    }
    inline bool AlreadyExpanded(void* collection, bool hair, int count) {
        auto& data = Records();
        std::lock_guard lock(data.mutex);
        auto& state = data.For(hair);
        return state.count == count && state.collection.Get() == collection;
    }
    inline void Expanded(void* collection, bool hair, int count) {
        auto& data = Records();
        std::lock_guard lock(data.mutex);
        auto& state = data.For(hair);
        if (state.collection.Get() == collection) state.count = count;
    }

    // Run on Unity's thread. Remove(data) can notify observers, so no lock may
    // span the call. Never remove a genuine replacement with the same ID.
    inline void RestorePreviews(bool hair) {
        auto& data = Records();
        auto& state = data.For(hair);
        vm::GcRef collection;
        std::vector<std::string> ids;
        {
            std::lock_guard lock(data.mutex);
            state.count = -2;
            if (state.previews.empty()) return;
            auto owner = state.collection.Get();
            if (!owner) { state = Wardrobe{}; return; }
            collection.Set(owner);
            ids.reserve(state.previews.size());
            for (const auto& entry : state.previews) ids.push_back(entry.first);
        }
        for (const auto& id : ids) {
            if (Warnings()) return;
            auto owner = collection.Get();
            void* row = nullptr;
            if (Unbox<bool>(Call(owner, "TryGetValue", {vm::Text(id), &row})) && row) {
                {
                    std::lock_guard lock(data.mutex);
                    if (state.collection.Get() != owner) return;
                    auto it = state.previews.find(id);
                    if (it == state.previews.end() || it->second.Get() != row) continue;
                }
                if (!Unbox<bool>(Call(owner, "Remove", {row}))) continue;
            }
            std::lock_guard lock(data.mutex);
            if (state.collection.Get() != owner || Warnings()) return;
            state.previews.erase(id);
        }
    }

    inline Ownership Lookup(void* getter, const std::string& id, bool costume, bool hair = false) {
        if (id.empty()) return Ownership::Unknown;
        auto list = vm::Invoke(getter, nullptr);
        if (!list) return Ownership::Unknown;
        if (!costume && Unbox<int>(Call(list, "get_Count")) <= 0) return Ownership::Unknown;
        // Snapshot IDs are authoritative for the current account. A preview
        // can become owned if a real account update replaces its record.
        if (costume) {
            auto& data = Records();
            std::lock_guard lock(data.mutex);
            auto& state = data.For(hair);
            if (state.collection.Get() == list && state.owned.contains(id))
                return Ownership::Owned;
        }
        void* row = nullptr;
        try {
            if (!Unbox<bool>(Call(list, "TryGetValue", {vm::Text(id), &row}))) return Ownership::Missing;
        } catch (const std::exception&) {
            if (!costume) throw;
            auto& data = Records();
            std::lock_guard lock(data.mutex);
            auto& state = data.For(hair);
            if (state.collection.Get() == list && state.previews.contains(id)) return Ownership::Missing;
            throw;
        }
        if (!row) return Ownership::Unknown;
        if (costume) {
            auto& data = Records();
            std::lock_guard lock(data.mutex);
            auto& state = data.For(hair);
            if (state.collection.Get() == list) {
                auto it = state.previews.find(id);
                if (it != state.previews.end()) {
                    if (!it->second.ref.Get() || it->second.Get() == row) return Ownership::Missing;
                    // A real account update replaced the plugin's object.
                    state.previews.erase(it);
                    state.owned.insert(id);
                    ++revision;
                }
            }
        }
        return Ownership::Owned;
    }

    inline Ownership CardOwnership(void* model, Kind kind) {
        if (kind == Kind::Skin || kind == Kind::Idol) {
            auto card = Call(model, kind == Kind::Skin ? "get_IdolCardSkin" : "get_UserCard");
            if (!card) return Ownership::Unknown;
            auto skin = ex::Id(card, kind == Kind::Skin ? "get_Id" : "get_SkinId");
            if (!skin.empty()) {
                static auto getter = vm::Method(ex::UserManager(), "get_UserIdolCardSkinList", 0);
                return Lookup(getter, skin, false);
            }
            if (kind == Kind::Skin) return Ownership::Unknown;
            static auto getter = vm::Method(ex::UserManager(), "get_UserIdolCardList", 0);
            return Lookup(getter, ex::Id(card, "get_CardId"), false);
        }
        auto costume = kind == Kind::DirectCostume ? model : Call(model, "get_Costume");
        if (!costume) return Ownership::Unknown;
        const auto id = ex::Id(costume, "get_Id");
        static auto headClass = vm::Class("Assembly-CSharp.dll", "Campus.Common.Proto.Client.Master", "CostumeHead");
        static auto bodyClass = vm::Class("Assembly-CSharp.dll", "Campus.Common.Proto.Client.Master", "Costume");
        auto klass = *static_cast<void**>(costume);
        if (klass == headClass) {
            static auto getter = vm::Method(ex::UserManager(), "get_UserCostumeHeadList", 0);
            return Lookup(getter, id, true, true);
        }
        if (klass == bodyClass) {
            static auto getter = vm::Method(ex::UserManager(), "get_UserCostumeList", 0);
            return Lookup(getter, id, true);
        }
        return Ownership::Unknown;
    }

    inline ex::CardStatus InventoryStatus(void* model, Kind kind, const ex::TypeTag*& type) {
        if (kind == Kind::SupportStock || kind == Kind::SupportConfirm) {
            // The normal support library shares this view with the spare-copy list.
            if (kind == Kind::SupportStock && Unbox<int>(Call(model, "get_StockQuantity")) <= 0) return {};
            return ex::ResourceStatus(4, static_cast<vm::String*>(Call(model, "get_SupportCardId")), type);
        }
        if (kind == Kind::Piece) {
            auto piece = Call(model, "get_Piece");
            if (piece) return ex::ResourceStatus(2, static_cast<vm::String*>(Call(piece, "get_ItemId")), type);
        }
        auto resource = Call(model, "get_ResourceData");
        if (resource) {
            const int category = Unbox<int>(Call(resource, "get_ResourceType"));
            if (category == 2 || category == 4) {
                auto id = static_cast<vm::String*>(Call(resource, "get_ResourceId"));
                if (id && !id->ToString().empty()) return ex::ResourceStatus(category, id, type);
            }
        }
        auto item = Call(model, "get_Item");
        return item ? ex::ResourceStatus(2, static_cast<vm::String*>(Call(item, "get_ItemId")), type) : ex::CardStatus{};
    }

    // Cells have no shop SoldOut template. Create a non-interactive UI layer
    // with the cell's font and keep the original quantity and selection controls.
    inline void Draw(void* parent, void* root, const std::string& caption, vm::Color color,
                     float width, vm::V2 anchor, vm::V2 pivot, vm::V2 offset, bool type, const char* name = nullptr) {
        static auto textClass = vm::Class("campus-submodule.Runtime.dll", "Campus.Common", "CampusText");
        static auto imageClass = vm::Ui("Image");
        bool off = false, on = true;
        void* label = nullptr;
        void* image = nullptr;
        if (!root) {
            auto nativeText = ex::Child(Call(parent, "get_gameObject"), textClass);
            root = vm::NewObject(name ? name : (type ? ex::TypeName : ex::BadgeName), parent);
            try {
                try {
                    auto layout = vm::Add(root, vm::Ui("LayoutElement"));
                    Call(layout, "set_ignoreLayout", {&on});
                } catch (const std::exception&) { /* Non-layout cells do not require it. */ }
                image = vm::Add(root, imageClass);
                Call(image, "set_raycastTarget", {&off});
                auto textObject = vm::NewObject("Caption", Call(root, "get_transform"));
                label = vm::Add(textObject, textClass);
                if (nativeText) {
                    auto font = Call(nativeText, "get_font");
                    if (font) Call(label, "set_font", {font});
                }
                Call(label, "set_LocalizeKey", {vm::Text("")});
                Call(label, "set_raycastTarget", {&off});
                int center = 514;
                Call(label, "set_alignment", {&center});
                vm::Color white{1, 1, 1, 1};
                Call(label, "set_color", {&white});
                float lo = 12, hi = 24;
                Call(label, "set_fontSizeMin", {&lo});
                Call(label, "set_fontSizeMax", {&hi});
                Call(label, "set_fontSize", {&hi});
                Call(label, "set_enableWordWrapping", {&off});
                Call(label, "set_enableAutoSizing", {&on});
                vm::Stretch(textObject, {8, 0});
                Call(textObject, "SetActive", {&on});
            } catch (...) {
                vm::Destroy(root);
                throw;
            }
        } else {
            label = ex::Child(root, textClass);
            image = ex::Child(root, imageClass);
        }
        auto rect = Call(root, "get_transform");
        struct Bounds { float x, y, width, height; };
        const auto box = Unbox<Bounds>(Call(parent, "get_rect"));
        float scale = box.width > 0.f ? std::clamp(box.width / 188.f, 0.55f, 1.f) : 1.f;
        vm::V3 factor{scale, scale, 1.f};
        Call(rect, "SetAsLastSibling");
        Call(rect, "set_localScale", {&factor});
        Call(rect, "set_anchorMin", {&anchor});
        Call(rect, "set_anchorMax", {&anchor});
        Call(rect, "set_pivot", {&pivot});
        vm::V2 size{width, 34.f};
        Call(rect, "set_sizeDelta", {&size});
        Call(rect, "set_anchoredPosition", {&offset});
        Call(image, "set_color", {&color});
        Call(label, "set_text", {vm::Text(caption)});
        Call(root, "SetActive", {&on});
    }

    inline void Render(void* view, void* model, Kind kind) {
        // Use the actual button rectangle for home and produce; the reusable
        // cell itself can be an empty layout container.
        auto target = kind == Kind::Selector ? Call(view, "get_Button") : nullptr;
        auto parent = Call(target ? target : view, "get_transform");
        auto statusRoot = vm::ChildObject(parent, ex::BadgeName);
        auto typeRoot = vm::ChildObject(parent, ex::TypeName);
        bool off = false;
        if (statusRoot) Call(statusRoot, "SetActive", {&off});
        if (typeRoot) Call(typeRoot, "SetActive", {&off});
        if (!model) return;
        const vm::Color missing{0.90f, 0.12f, 0.32f, 0.97f};
        if (!Inventory(kind)) {
            if (!Warnings()) return;
            auto status = CardOwnership(model, kind);
            static unsigned seen = 0;
            const auto bit = 1u << static_cast<unsigned>(kind);
            if (!(seen & bit)) {
                Log::InfoFmt("[Wardrobe] first cell kind=%d status=%d", int(kind), int(status));
                seen |= bit;
            }
            if (kind == Kind::RandomItem && status != Ownership::Missing &&
                Unbox<bool>(Call(model, "IsActiveDefaultCostumeHead"))) {
                auto hair = Call(model, "get_DefaultCostumeHead");
                if (hair && CardOwnership(hair, Kind::DirectCostume) == Ownership::Missing)
                    status = Ownership::Missing;
            }
            if (status != Ownership::Missing) return;
#if defined(LOCALIFY_EN) && LOCALIFY_EN
            constexpr auto warning = "Unowned";
#else
            constexpr auto warning = "미보유";
#endif
            Draw(parent, statusRoot, warning, missing, 106, {0, 1}, {0, 1}, {6, -6}, false);
            static unsigned logged = 0;
            if (!(logged & bit)) Log::InfoFmt("[Wardrobe] unowned badge drawn, kind=%d", int(kind));
            logged |= bit;
            return;
        }
        if (!Config::exchangeCardBadges.load()) return;
        const ex::TypeTag* type = nullptr;
        auto status = InventoryStatus(model, kind, type);
        if (status.text) {
            std::string caption = status.text;
            if (status.nextCost > 0) caption += "/" + std::to_string(status.nextCost);
            const auto color = status.state == ex::CardState::Missing ? missing :
                status.state == ex::CardState::Maxed ? vm::Color{0.43f, 0.29f, 0.74f, 1.f}
                                                     : vm::Color{0.f, 0.47f, 0.50f, 1.f};
            const float width = status.nextCost > 0 ? 116.f : status.state == ex::CardState::Owned ? 68.f : 104.f;
            Draw(parent, statusRoot, caption, color, width, {0, 0.20f}, {0, 0}, {4, 0}, false);
        }
        if (type) Draw(parent, typeRoot, type->text, {0.20f, 0.26f, 0.32f, 0.96f},
                       type->width, {1, 1}, {1, 1}, {-4, -4}, true);
    }

#if defined(LOCALIFY_EN) && LOCALIFY_EN
    inline constexpr auto missingName = "[Unowned] ";
    inline constexpr auto blocked = "Unowned · Preview only";
    inline constexpr auto unavailable = "Ownership unknown · Not saved";
    inline constexpr auto photoBlocked = "Unowned outfit · Device save only";
#else
    inline constexpr auto missingName = "[미보유] ";
    inline constexpr auto blocked = "보유하지 않은 의상은 설정할 수 없습니다.";
    inline constexpr auto unavailable = "보유한 의상인지 확인하지 못했습니다.";
    inline constexpr auto photoBlocked = "이 사진은 단말기에만 저장할 수 있습니다.";
#endif
    struct Selection {
        Weak view, button, model, body, hair;
        std::chrono::steady_clock::time_point nextRead{};
    };
    struct OutfitPair { void* body; void* hair; };
    inline OutfitPair ReadSelection(const Selection& state) {
        if (auto model = state.model.Get())
            return Unbox<OutfitPair>(Call(model, "get_SelectedCostume"));
        return {state.body.Get(), state.hair.Get()};
    }
    inline Ownership SaveStatus(OutfitPair pair) {
        if (!pair.body && !pair.hair) return Ownership::Unknown;
        auto result = Ownership::Owned;
        for (auto item : {pair.body, pair.hair}) {
            if (!item) continue;
            const auto status = CardOwnership(item, Kind::DirectCostume);
            if (status == Ownership::Missing) return status;
            if (status == Ownership::Unknown) result = status;
        }
        return result;
    }
    inline Selection& Current() { static auto* state = new Selection; return *state; }
    /// 게임이 안내를 띄울 때 쓰는 알림을 그대로 쓴다.
    inline void Notice(const char* message) {
        try {
            static auto show = vm::Method(vm::Class("Assembly-CSharp.dll", "Campus.Common", "ToastManager"), "Show", 1);
            vm::Invoke(show, nullptr, {vm::Text(message)});
        } catch (const std::exception& e) { Log::ErrorFmt("[Wardrobe] notice: %s", e.what()); }
    }

    inline bool Missing(void* costume) {
        return costume && CardOwnership(costume, Kind::DirectCostume) == Ownership::Missing;
    }
    inline void MarkName(void* view, const char* field, bool missing) {
        auto label = vm::Field<void*>(view, field);
        if (!label) return;
        auto text = ex::Id(label, "get_text");
        const std::string prefix = missingName;
        if (missing && !text.starts_with(prefix)) Call(label, "set_text", {vm::Text(prefix + text)});
        if (!missing && text.starts_with(prefix)) Call(label, "set_text", {vm::Text(text.substr(prefix.size()))});
    }
    inline void ShowSelection(Selection& state) {
        auto view = state.view.Get();
        if (!vm::Alive(view)) return;
        const bool body = Warnings() && Missing(state.body.Get());
        const bool head = Warnings() && Missing(state.hair.Get());
        MarkName(view, "_costumeNameText", body);
        MarkName(view, "_hairNameText", head);
    }
    inline void SelectView(void* view) {
        auto& state = Current();
        if (state.view.Get() == view) return;
        state = Selection{};
        state.view.Set(view);
        state.button.Set(Call(view, "get_SetButton"));
    }

    using Unary = void (*)(void*, void*);
    inline Unary setEvents{}, destroyScreen{}, randomSave{};
    inline void ScreenEvents(void* self, void* method) {
        setEvents(self, method);
        try {
            auto view = vm::Field<void*>(self, "_view");
            if (!view) return;
            SelectView(view);
            Current().model.Set(vm::Field<void*>(self, "_model"));
            Current().nextRead = {};
        } catch (const std::exception& e) { Log::ErrorFmt("[Wardrobe] screen: %s", e.what()); }
    }
    inline void LeaveScreen(void* self, void* method) {
        Current() = Selection{};
        destroyScreen(self, method);
    }
    template<bool Hair> inline ex::SetView nameOriginal = nullptr;
    template<bool Hair> inline void OnName(void* view, void* costume, void* method) {
        nameOriginal<Hair>(view, costume, method);
        try {
            SelectView(view);
            auto& state = Current();
            auto& part = Hair ? state.hair : state.body;
            if (part.Get() != costume) {
                part.Set(costume);
            }
            if (Warnings()) {
                ShowSelection(state);
                Log::InfoFmt("[Wardrobe] %s selection: %s", Hair ? "hair" : "body",
                             !costume ? "empty" : Missing(costume) ? "preview" : "account");
            }
        } catch (const std::exception& e) { Log::ErrorFmt("[Wardrobe] name: %s", e.what()); }
    }

    // Qua.UI.ButtonBase.OnClickedHandler runs both the inner OnClicked
    // (feedback) and, separately, the listener that saves the selection.
    // Returning from the inner method alone still runs the listener.
    inline Unary clickHandler{};
    inline void OnButtonDispatch(void* button, void* method) {
        bool saveButton = false;
        try {
            auto& state = Current();
            if (button && state.button.ref.Get() && state.button.Get() == button && ProtectSave()) {
                saveButton = true;
                const auto choice = ReadSelection(state);
                const auto status = SaveStatus(choice);
                if (status != Ownership::Owned) {
                    Notice(status == Ownership::Missing ? blocked : unavailable);
                    Log::InfoFmt("[Wardrobe] save blocked before dispatch: %s",
                                 status == Ownership::Missing ? "unowned" : "unknown");
                    return;
                }
                Log::InfoFmt("[Wardrobe] owned selection: native save allowed");
            }
        } catch (const std::exception& e) {
            Log::ErrorFmt("[Wardrobe] dispatch: %s", e.what());
            if (saveButton) return;
        }
        clickHandler(button, method);
    }

    // Home refresh and the random outfit editor both use these two predicates.
    // Filter the transaction row before the game's exclusions and its retry
    // from the complete candidate list. Never touch the manual try-on list.
    using RandomPredicate = bool (*)(void*, void*, void*);
    using RandomPick = void* (*)(void*, void*, void*, void*);
    template<bool Hair> inline RandomPredicate predicateOrig{};
    template<bool Hair> inline RandomPick pickOrig{};
    inline std::atomic_bool filterReady[2]{};

    template<bool Hair> inline bool RandomCandidate(void* context, void* row, void* method) {
        if (!row || !predicateOrig<Hair>(context, row, method)) return false;
        // Preview rows can outlive the switch that created them. Compare the
        // actual object so a newly acquired outfit with the same ID can enter.
        try {
            auto& records = Records();
            std::lock_guard lock(records.mutex);
            auto& state = records.For(Hair);
            if (state.previews.empty()) return true;
            auto id = static_cast<vm::String*>(vm::Field<void*>(row, Hair ? "costumeHeadId_" : "costumeId_"));
            if (!id) return false;
            auto it = state.previews.find(id->ToString());
            if (it == state.previews.end()) return true;
            return it->second.ref.Get() && it->second.Get() != row;
        } catch (const std::exception& e) {
            static std::atomic_bool reported{false};
            if (!reported.exchange(true)) Log::ErrorFmt("[Wardrobe] random candidate: %s", e.what());
            return false;
        }
    }

    template<bool Hair> inline void* PickHome(void* home, void* character, void* excluded, void* method) {
        auto pick = pickOrig<Hair>(home, character, excluded, method);
        if (pick || !character) return pick;
        // UpdateRandomData immediately calls GetCostumeHead on the chosen
        // outfit. If even the game's own retry was empty, use this idol's
        // built-in home outfit, never a preview or a different idol's outfit.
        try {
            auto& records = Records();
            {
                std::lock_guard lock(records.mutex);
                if (records.For(Hair).previews.empty()) return nullptr;
            }
            auto defaults = Call(character, "GetHomeCostumeSet");
            auto item = vm::Field<void*>(defaults, Hair ? "Item2" : "Item1");
            if (item) Log::InfoFmt("[Wardrobe] random %s empty, using character default", Hair ? "hair" : "outfit");
            return item;
        } catch (const std::exception& e) {
            Log::ErrorFmt("[Wardrobe] random default: %s", e.what());
            return nullptr;
        }
    }

    // C# emits both a projection and a predicate for each query. Only the
    // predicate captures characterId and costumeSetType. Resolve its declaration
    // by the enclosing method, not by compiler-generated numbering or an RVA.
    template<bool Hair> inline void InstallRandom(HookInstaller* installer) {
        const char* type = Hair ? "UserCostumeHeadCollection" : "UserCostumeCollection";
        const char* prefix = Hair ? "<GetCostumeHeadRandomCharacterList>b__" : "<GetCostumeRandomCharacterList>b__";
        try {
            auto owner = vm::Class("Assembly-CSharp.dll", "Campus.Common.User", type);
            int visibility = 16 | 32; // BindingFlags.Public | BindingFlags.NonPublic
            vm::GcRef hold;
            hold.Set(Call(vm::Type(owner), "GetNestedTypes", {&visibility}));
            auto nested = static_cast<vm::ArrayHeader*>(hold.Get());
            if (!nested) throw std::runtime_error("nested types missing");
            auto entries = reinterpret_cast<void**>(nested + 1);
            void* filter = nullptr;
            const char* target = nullptr;
            for (uintptr_t n = 0; n < nested->length; ++n) {
                auto klass = vm::Api<void*>("il2cpp_class_from_system_type", entries[n]);
                auto className = klass ? vm::Api<const char*>("il2cpp_class_get_name", klass) : nullptr;
                if (!className || !std::string_view(className).starts_with("<>c__DisplayClass")) continue;
                void* pos = nullptr;
                while (auto fn = vm::Api<void*>("il2cpp_class_get_methods", klass, &pos)) {
                    auto name = vm::Api<const char*>("il2cpp_method_get_name", fn);
                    if (!name || !std::string_view(name).starts_with(prefix) ||
                        vm::Api<uint32_t>("il2cpp_method_get_param_count", fn) != 1) continue;
                    if (filter) throw std::runtime_error("ambiguous random predicate");
                    filter = klass;
                    target = name;
                }
            }
            if (!filter) throw std::runtime_error("random predicate missing");
            auto home = vm::Class("Assembly-CSharp.dll", "Campus.Common.Data", "HomeCharacterData");
            if (!vm::InstallOne(installer, home, Hair ? "GetRandomCostumeHead" : "GetRandomCostume",
                                2, PickHome<Hair>, pickOrig<Hair>) ||
                !vm::InstallOne(installer, filter, target, 1, RandomCandidate<Hair>, predicateOrig<Hair>))
                throw std::runtime_error("random hook unavailable");
            filterReady[Hair] = true;
            Log::InfoFmt("[Wardrobe] owned-only random pool: %s", type);
        } catch (const std::exception& e) {
            Log::ErrorFmt("[Wardrobe] %s shared previews disabled: %s", type, e.what());
        }
    }

    // Random outfits send *excluded* IDs for multiple characters. Check
    // the local selection, without submitting or rewriting the request.
    inline Ownership RandomStatus(void* model) {
        auto rows = static_cast<vm::ArrayHeader*>(Call(model, "CreateRandomCharacterCostumes"));
        if (!rows) return Ownership::Unknown;
        vm::GcRef hold;
        hold.Set(rows);
        auto values = reinterpret_cast<void**>(rows + 1);
        for (uintptr_t n = 0; n < rows->length; ++n) {
            auto row = values[n];
            if (!row) continue;
            for (bool hair : {false, true}) {
                auto ids = Call(row, hair ? "get_ExcludeCostumeHeadIds" : "get_ExcludeCostumeIds");
                if (!ids) continue;
                auto getter = vm::Method(ex::UserManager(), hair ? "get_UserCostumeHeadList" : "get_UserCostumeList", 0);
                const int count = Unbox<int>(Call(ids, "get_Count"));
                for (int i = 0; i < count; ++i) {
                    auto id = static_cast<vm::String*>(Call(ids, "get_Item", {&i}));
                    if (!id) continue;
                    const auto status = Lookup(getter, id->ToString(), true, hair);
                    if (status != Ownership::Owned) return status;
                }
            }
        }
        return Ownership::Owned;
    }
    inline void OnRandomSave(void* self, void* method) {
        if (ProtectSave()) {
            try {
                auto status = RandomStatus(vm::Field<void*>(self, "_model"));
                if (status != Ownership::Owned) {
                    Notice(status == Ownership::Missing ? blocked : unavailable);
                    Log::InfoFmt("[Wardrobe] random save blocked before dispatch");
                    return;
                }
            } catch (const std::exception& e) {
                Log::ErrorFmt("[Wardrobe] random save stopped: %s", e.what());
                return;
            }
        }
        randomSave(self, method);
    }
    /// 열리지 않은 라이브에서 찍은 사진. 앨범에 저장하면 갖고 있지 않은 아이돌 카드와 의상의 이름이 서버로 간다.
    inline std::unordered_set<std::string>& PreviewShots() { static auto* shots = new std::unordered_set<std::string>; return *shots; }

    /// 앨범에 저장하면 사진 속 의상의 이름이 서버로 간다. 고른 사진에 미보유 의상이 있는지 본다.
    /// 라이브에서는 의상을 바꿀 수 있는 아이돌이 한 명뿐이다. 다른 아이돌의 의상은 게임이 정한 것이라 보지 않는다.
    inline Ownership PhotoStatus(void* model) {
        auto photos = Call(model, "get_SelectedItemModels");
        if (!photos) return Ownership::Owned;
        static auto bodies = vm::Method(ex::UserManager(), "get_UserCostumeList", 0);
        static auto heads = vm::Method(ex::UserManager(), "get_UserCostumeHeadList", 0);
        const auto main = static_cast<vm::String*>(Call(model, "GetMainCharacterId"));
        const std::string star = main ? main->ToString() : std::string{};
        const bool wardrobe = ProtectSave();
        auto result = Ownership::Owned;
        const int count = Unbox<int>(Call(photos, "get_Count"));
        for (int i = 0; i < count; ++i) {
            auto item = Call(photos, "get_Item", {&i});
            auto photo = item ? Call(item, "get_PhotoImage") : nullptr;
            auto guid = photo ? static_cast<vm::String*>(Call(photo, "get_Guid")) : nullptr;
            if (guid && PreviewShots().contains(guid->ToString())) return Ownership::Missing;
            if (!wardrobe) continue;
            auto idols = photo ? static_cast<vm::ArrayHeader*>(Call(photo, "get_Characters")) : nullptr;
            if (!idols) continue;
            const auto people = idols->length;
            for (uintptr_t n = 0; n < people; ++n) {
                auto idol = reinterpret_cast<void**>(idols + 1)[n];
                if (!idol) continue;
                auto text = [&](const char* name) {
                    auto value = vm::Field<vm::String*>(idol, name);
                    return value ? value->ToString() : std::string{};
                };
                if (people > 1 && !star.empty() && text("characterId") != star) continue;
                for (bool hair : {false, true}) {
                    const auto id = text(hair ? "costumeHeadId" : "costumeId");
                    if (id.empty()) continue;
                    const auto status = Lookup(hair ? heads : bodies, id, true, hair);
                    if (status == Ownership::Missing) return status;
                    if (status == Ownership::Unknown) result = status;
                }
            }
        }
        return result;
    }
    inline Unary photoSave{};
    inline void OnPhotoSave(void* self, void* method) {
        if (ProtectSave() || !PreviewShots().empty()) {
            try {
                auto model = vm::Field<void*>(self, "_model");
                const bool album = model && Unbox<int>(Call(Call(model, "get_SaveMode"), "get_Value")) == 0;
                const auto status = album ? PhotoStatus(model) : Ownership::Owned;
                if (status != Ownership::Owned) {
                    Notice(status == Ownership::Missing ? photoBlocked : unavailable);
                    Log::InfoFmt("[Wardrobe] album save blocked before dispatch");
                    return;
                }
            } catch (const std::exception& e) {
                Log::ErrorFmt("[Wardrobe] album save stopped: %s", e.what());
                return;
            }
        }
        photoSave(self, method);
    }
    inline void UpdateNotices(bool changed) {
        auto& state = Current();
        if (!state.view.ref.Get()) return;
        // Native builds can inline both Set*Name calls. Refresh from the same
        // model the game will save, only while the outfit screen is present.
        const auto now = std::chrono::steady_clock::now();
        if (!changed && (!Warnings() || now < state.nextRead)) return;
        state.nextRead = now + std::chrono::milliseconds(150);
        if (!vm::Alive(state.view.Get())) { state = Selection{}; return; }
        const auto choice = ReadSelection(state);
        if (changed || state.body.Get() != choice.body || state.hair.Get() != choice.hair) {
            if (state.body.Get() != choice.body) state.body.Set(choice.body);
            if (state.hair.Get() != choice.hair) state.hair.Set(choice.hair);
            ShowSelection(state);
        }
    }
    inline ex::SetView confirmOriginal{};
    inline void ConfirmName(void* view, void* costume, void* method) {
        confirmOriginal(view, costume, method);
        try { MarkName(view, "_costumeNameText", Warnings() && Missing(costume)); }
        catch (const std::exception& e) { Log::ErrorFmt("[Wardrobe] confirm: %s", e.what()); }
    }
    using Detail = void (*)(void*, void*, void*, int, void*);
    inline Detail detailOriginal{};
    inline void DetailName(void* view, void* costume, void* text, int count, void* method) {
        detailOriginal(view, costume, text, count, method);
        try { MarkName(view, "_costumeNameText", Warnings() && Missing(costume)); }
        catch (const std::exception& e) { Log::ErrorFmt("[Wardrobe] detail: %s", e.what()); }
    }

    struct Binding { Weak view, model; Kind kind; };
    inline std::unordered_set<void*>& Deferred() {
        static auto* pending = new std::unordered_set<void*>;
        return *pending;
    }
    inline auto& Bindings() {
        static auto* cells = new std::unordered_map<void*, Binding>;
        return *cells;
    }
    inline void Report(Kind kind, const std::exception& error) {
        static unsigned reported = 0;
        const unsigned bit = 1u << static_cast<unsigned>(kind);
        if (!(reported & bit)) Log::ErrorFmt("[CardList] cell %u: %s", static_cast<unsigned>(kind), error.what());
        reported |= bit;
    }
    inline void Bind(void* view, void* model, Kind kind) noexcept {
        if (!view) return;
        try {
            Render(view, model, kind);
        } catch (const std::exception& error) { Report(kind, error); }
        try {
            auto& cells = Bindings();
            if (!model) { cells.erase(view); return; }
            auto& binding = cells[view];
            binding.kind = kind;
            if (kind == Kind::Selector && Warnings()) Deferred().insert(view);
            if (binding.view.Get() != view) binding.view.Set(view);
            if (binding.model.Get() != model) binding.model.Set(model);
            static unsigned tick = 0;
            if (++tick % 128 == 0) {
                for (auto it = cells.begin(); it != cells.end();) {
                    auto live = it->second.view.Get();
                    if (!live || !vm::Alive(live)) it = cells.erase(it);
                    else ++it;
                }
            }
        } catch (const std::exception& error) {
            Bindings().erase(view);
            Report(kind, error);
        }
    }

    inline void FrameUpdate() {
        const int flags = (Config::exchangeCardBadges.load() ? 1 : 0) | (Warnings() ? 2 : 0);
        static int last = -1;
        static unsigned observed = 0;
        const auto current = revision.load();
        const bool refresh = flags != last || observed != current;
        if (!(flags & 2) && (last & 2)) {
            for (bool hair : {false, true}) {
                try { RestorePreviews(hair); }
                catch (const std::exception& e) { Log::ErrorFmt("[Wardrobe] preview cleanup: %s", e.what()); }
            }
        }
        last = flags;
        observed = current;
        try { UpdateNotices(refresh); }
        catch (const std::exception& e) { Log::ErrorFmt("[Wardrobe] refresh: %s", e.what()); }
        if (!refresh && Deferred().empty()) return;
        auto redraw = [](Binding& binding) {
            try {
                auto view = binding.view.Get();
                if (view && vm::Alive(view)) Render(view, binding.model.Get(), binding.kind);
            } catch (const std::exception& error) { Report(binding.kind, error); }
        };
        if (refresh) {
            for (auto& pair : Bindings()) redraw(pair.second);
        } else {
            for (auto view : Deferred()) {
                auto found = Bindings().find(view);
                if (found != Bindings().end()) redraw(found->second);
            }
        }
        Deferred().clear();
    }

    struct Cell { Kind kind; const char* name; const char* method = "SetView"; const char* ns = "Campus.OutGame"; };
    inline constexpr Cell cells[] = {
        {Kind::Item, "ItemListCellView"},
        {Kind::Item, "ItemSellListCellView"},
        {Kind::Piece, "ItemIdolPieceListCellView"},
        {Kind::SupportStock, "SupportCardGridListCellView"},
        {Kind::SupportConfirm, "SupportCardExchangeConfirmGridListCellView"},
        {Kind::Idol, "IdolCardGridListCellView"},
        {Kind::Idol, "IdolCardHorizontalListCellView"},
        {Kind::Skin, "IdolCardSkinGridSelectListCellView"},
        {Kind::Skin, "RosterIdolCardListCellView"},
        {Kind::Costume, "CostumeListCellThumbnailView", "OnSetView"},
        {Kind::RandomItem, "CostumeRandomSettingListThumbnailView", "OnSetView"},
        {Kind::Selector, "CostumeSelectCostumeListCellView", "SetView", "Campus.OutGame.Costume"},
        {Kind::Costume, "PhotographyCostumeSettingListCellView", "SetView", "Campus.Photography"},
        {Kind::Costume, "PictureBookLiveCostumeSelectCostumeGridListCellView", "OnSetView"},
    };
    template<size_t I> inline ex::SetView original = nullptr;
    template<size_t I> inline void OnBind(void* view, void* model, void* method) {
        original<I>(view, model, method);
        Bind(view, model, cells[I].kind);
    }
    template<size_t I> inline bool InstallCell(HookInstaller* installer) {
        const auto& spec = cells[I];
        try {
            auto klass = vm::Class("Assembly-CSharp.dll", spec.ns, spec.name);
            return vm::InstallOne(installer, klass, spec.method, 1, OnBind<I>, original<I>);
        } catch (const std::exception& error) {
            Log::ErrorFmt("[CardList] %s: %s", spec.name, error.what());
            return false;
        }
    }
    // Some native builds inline SetView. The presenter still sees every
    // pooled row. Avoid a second Bind when SetView already ran.
    inline ex::SetView presenterOriginal{};
    inline void OnItem(void* presenter, void* model, void* method) {
        presenterOriginal(presenter, model, method);
        if (!Warnings()) return;
        try {
            auto view = vm::Field<void*>(presenter, "_view");
            if (!view) return;
            if (auto it = Bindings().find(view); it != Bindings().end() &&
                Deferred().contains(view) && it->second.model.Get() == model) return;
            Bind(view, model, Kind::Selector);
        } catch (const std::exception& e) { Report(Kind::Selector, e); }
    }
    using SetCostume = void (*)(void*, void*, bool, void*);
    inline SetCostume originalCostume{};
    inline void OnCostume(void* view, void* costume, bool flag, void* method) {
        originalCostume(view, costume, flag, method);
        Bind(view, costume, Kind::DirectCostume);
    }
    template<size_t... I> inline int InstallCells(HookInstaller* installer, std::index_sequence<I...>) {
        int count = 0;
        ((count += InstallCell<I>(installer)), ...);
        return count;
    }
    inline void Install(HookInstaller* installer) {
        try {
            const auto& gc = vm::GcRuntime();
            if (!gc.create || !gc.target || !gc.release) vm::BindGcRuntime();
            InstallRandom<false>(installer);
            InstallRandom<true>(installer);
            bool dispatch = false;
            try {
                auto button = vm::Class("quaunity-ui.Runtime.dll", "Qua.UI", "ButtonBase");
                dispatch = vm::InstallOne(installer, button, "OnClickedHandler", 0, OnButtonDispatch, clickHandler);
                if (dispatch)
                    Log::InfoFmt("[Wardrobe] ButtonBase.OnClickedHandler installed");
                else Log::ErrorFmt("[Wardrobe] save protection unavailable");
            } catch (const std::exception& e) {
                Log::ErrorFmt("[Wardrobe] save protection unavailable: %s", e.what());
            }
            int count = InstallCells(installer, std::make_index_sequence<std::size(cells)>{});
            int attached = 0;
            auto attach = [&](const char* ns, const char* type, const char* name, int args, auto hook, auto& previous) {
                try {
                    auto klass = vm::Class("Assembly-CSharp.dll", ns, type);
                    if (vm::InstallOne(installer, klass, name, args, hook, previous)) { ++attached; return true; }
                    else Log::ErrorFmt("[Wardrobe] missing %s.%s", type, name);
                } catch (const std::exception& e) { Log::ErrorFmt("[Wardrobe] %s: %s", name, e.what()); }
                return false;
            };
            constexpr auto out = "Campus.OutGame";
            constexpr auto clothes = "Campus.OutGame.Costume";
            attach(clothes, "CostumeSelectCostumeListCellPresenter", "OnSetItemModel", 1, OnItem, presenterOriginal);
            attach(out, "CostumeSelectScreenView", "SetBodyName", 1, OnName<false>, nameOriginal<false>);
            attach(out, "CostumeSelectScreenView", "SetHeadName", 1, OnName<true>, nameOriginal<true>);
            const bool select = attach(out, "CostumeSelectScreenPresenter", "SetEvent", 0, ScreenEvents, setEvents);
            const bool leave = attach(out, "CostumeSelectScreenPresenter", "OnDestroy", 0, LeaveScreen, destroyScreen);
            const bool random = attach(out, "CostumeRandomSettingOverlayPresenter", "OnClickedExecuteButton", 0, OnRandomSave, randomSave);
            const bool photo = attach(out, "PhotographyPhotoSaveScreenPresenter", "OnClickedExecuteButton", 0, OnPhotoSave, photoSave);
            saveReady = dispatch && select && leave && random && photo && clickHandler && setEvents && destroyScreen && randomSave && photoSave;
            if (!saveReady) Log::ErrorFmt("[Wardrobe] previews disabled: incomplete save hooks");
            attach(clothes, "CostumeSelectConfirmSheetView", "SetCostume", 1, ConfirmName, confirmOriginal);
            attach(out, "CostumeDetailSheetView", "Set", 3, DetailName, detailOriginal);
            Log::InfoFmt("[Wardrobe] installed %d/9 outfit hooks", attached);
            auto legacy = vm::Class("Assembly-CSharp.dll", "Campus.OutGame.Costume", "CostumeListCellThumbnailView");
            count += vm::InstallOne(installer, legacy, "Set", 2, OnCostume, originalCostume);
            Log::InfoFmt("[CardList] installed %d/%d cell bindings", count, int(std::size(cells)) + 1);
        } catch (const std::exception& error) {
            Log::ErrorFmt("[CardList] binding unavailable: %s", error.what());
        }
    }
}

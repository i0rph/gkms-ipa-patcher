// gkms-local(GPL-3.0)에서 가져와 화면에 나오는 글을 한국어로 바꾸고 iOS에 맞게 고쳤다. (2026-12-30)
// Included by Hook.cpp after HomeVoiceSubtitle's shared IL2CPP/UI helpers.
#include "config/Config.hpp"
#include "ExchangeCardTypes.hpp"
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace GakumasLocal::ExchangePieceBadge {
    namespace vm = HomeVoiceSubtitle;
    using vm::Call;
    using vm::Invoke;
    using vm::Unbox;
    using SetView = void (*)(void*, void*, void*);
    inline SetView original{};
    inline constexpr char BadgeName[] = "GkmsIdolPieceStatus";
    inline constexpr char TypeName[] = "GkmsPCardType";

    struct TypeTag {
        std::string text;
        float width;
    };
    inline std::unordered_map<std::string, TypeTag> types;

    // 64 canvas units on a 216-unit thumbnail are ~40 pixels at the
    // reference window size. Allow two wide or three ASCII characters.
    inline float TypeWidth(std::string_view text) {
        int narrow = 0, wide = 0;
        for (unsigned char c : text) {
            if ((c & 0xc0) == 0x80) continue;
            if (c <= ' ' || c == '<' || c == '>' || c == 0x7f) return 0;
            if (c < 0x80) ++narrow;
            else ++wide;
            if (narrow > 3 || narrow + 2 * wide > 4) return 0;
        }
        if (!narrow && !wide) return 0;
        if (narrow + wide == 1) return 42.f;
        if (!wide && narrow == 2) return 52.f;
        return 64.f;
    }

    inline void LoadTypes(const std::filesystem::path& path) {
        types.clear();
        try {
            std::ifstream stream(path);
            const auto data = stream ? nlohmann::json::parse(stream)
                                     : nlohmann::json::parse(DefaultTypesJson);
            if (!data.is_object()) throw std::runtime_error("expected a card ID to label object");
            for (const auto& [id, value] : data.items()) {
                if (!id.starts_with("i_card-") || !value.is_string()) continue;
                const auto& text = value.get_ref<const std::string&>();
                if (auto width = TypeWidth(text)) types.emplace(id, TypeTag{text, width});
            }
            Log::InfoFmt("[ExchangePiece] loaded %d P card types", static_cast<int>(types.size()));
        } catch (const std::exception& error) {
            Log::ErrorFmt("[ExchangePiece] pCardTypes.json: %s", error.what());
        }
    }

    inline const TypeTag* FindType(const std::string& id) {
        auto it = types.find(id);
        return it == types.end() ? nullptr : &it->second;
    }

    inline std::string Id(void* object, const char* getter) {
        auto value = static_cast<vm::String*>(Call(object, getter));
        return value ? value->ToString() : std::string{};
    }

    // This index contains only Master IDs. Never retain a player's collection or ranks.
    using PieceMap = std::unordered_map<std::string, std::string>;
    inline PieceMap LoadCardIds(const char* masterGetter, const char* idGetter) {
        static auto manager = vm::Class("Assembly-CSharp.dll", "Campus.Common.Master", "MasterManager");
        auto getMaster = vm::Method(manager, masterGetter, 0);
        auto master = Invoke(getMaster, nullptr);
        if (!master) return {};
        int ascending = 0;
        auto rows = Call(master, "GetAllWithSortByKey", {&ascending});
        if (!rows) return {};
        PieceMap result;
        const int count = Unbox<int>(Call(rows, "get_Count"));
        for (int i = 0; i < count; ++i) {
            auto row = Call(rows, "get_Item", {&i});
            if (!row) continue;
            auto item = Id(row, idGetter);
            auto card = Id(row, "get_IdolCardId");
            if (item.empty() || card.empty()) continue;
            auto [it, inserted] = result.emplace(item, card);
            if (!inserted && it->second != card) it->second.clear();
        }
        return result;
    }

    enum class CardState { Owned, Missing, Maxed };

    struct CardStatus {
        const char* text = nullptr;
        CardState state = CardState::Owned;
        int nextCost = 0;
    };

    inline void* UserManager() {
        static auto manager = vm::Class("Assembly-CSharp.dll", "Campus.Common.User", "UserDataManager");
        return manager;
    }

    // The native count row already shows the player's balance. Only look up
    // the next rank's full cost, which varies by card and rank.
    inline int NextPieceCost(void* card, int nextRank) {
        static auto potential = vm::Overload(vm::Class("Assembly-CSharp.dll", "Campus.Common.Proto.Client.Master",
            "IdolCard"), "GetIdolCardPotential", {"Campus.Common.Proto.Client.Enums.IdolCardPotentialRank"});
        auto idol = Call(card, "GetIdolCard");
        if (!idol) return 0;
        auto next = Invoke(potential, idol, {&nextRank});
        return next ? Unbox<int>(Call(next, "get_ConsumptionPiece")) : 0;
    }

    // Read the current account at bind time. Both collections use the full card ID.
    inline CardStatus ResourceStatus(int resource, vm::String* rewardId, const TypeTag*& type) {
        constexpr int itemResource = 2, supportResource = 4, skinResource = 5;
        if (!rewardId || (resource != itemResource && resource != supportResource && resource != skinResource)) return {};
        const auto resourceId = rewardId->ToString();
        if (resourceId.empty()) return {};
        auto key = rewardId;

        // A direct P reward is keyed by skin. Alternate costumes share the
        // underlying card's category and retain their native ownership label.
        if (resource == skinResource) {
            if (types.empty()) return {};
            static PieceMap skins;
            if (skins.empty()) skins = LoadCardIds("get_IdolCardSkinMaster", "get_Id");
            if (auto it = skins.find(resourceId); it != skins.end()) type = FindType(it->second);
            return {};
        }

        // A support reward is already keyed by card ID.
        const bool support = resource == supportResource;
        if (!support) {
            static PieceMap pieces;
            if (pieces.empty()) pieces = LoadCardIds("get_IdolCardPieceMaster", "get_ItemId");
            const auto found = pieces.find(resourceId);
            if (found == pieces.end() || found->second.empty()) return {};
            type = FindType(found->second);
            key = vm::Text(found->second);
            if (!key) return {};
        }

        // Resolve the closed generic parent so runtime_invoke supplies its MethodInfo.
        void* cards;
        if (support) {
            static auto getSupports = vm::Method(UserManager(), "get_UserSupportCardList", 0);
            cards = Invoke(getSupports, nullptr);
        } else {
            static auto getIdols = vm::Method(UserManager(), "get_UserIdolCardList", 0);
            cards = Invoke(getIdols, nullptr);
        }
        if (!cards || Unbox<int>(Call(cards, "get_Count")) <= 0) return {};
        void* card = nullptr;
        if (!Unbox<bool>(Call(cards, "TryGetValue", {key, &card})))
            return {"미보유", CardState::Missing};
        if (!card) return {};
        // StockQuantity counts spare copies, independent of the support card's rank.
        const int rank = Unbox<int>(Call(card, support ? "get_LevelLimitRankInt" : "get_PotentialRankInt"));
        if (rank == 4) return {support ? "최대 돌파" : "최대 개화", CardState::Maxed};
        constexpr const char* flowers[] = {"0개화", "1개화", "2개화", "3개화"};
        constexpr const char* limits[] = {"0돌파", "1돌파", "2돌파", "3돌파"};
        auto& ranks = support ? limits : flowers;
        if (rank < 0 || rank >= static_cast<int>(std::size(ranks))) return {};
        CardStatus result{ranks[rank], CardState::Owned};
        if (!support) {
            try {
                result.nextCost = NextPieceCost(card, rank + 1);
            } catch (const std::exception& error) {
                // Keep showing a known rank even when the next cost is unavailable.
                static bool reported = false;
                if (!reported) Log::ErrorFmt("[ExchangePiece] next cost unavailable: %s", error.what());
                reported = true;
            }
        }
        return result;
    }

    inline CardStatus Status(void* model, const TypeTag*& type) {
        auto offer = model ? Call(model, "get_ExchangeItem") : nullptr;
        if (!offer) return {};
        const int kind = Unbox<int>(Call(offer, "get_ResourceType"));
        if (kind != 2 && kind != 4 && kind != 5) return {};
        return ResourceStatus(kind, static_cast<vm::String*>(Call(offer, "get_ResourceId")), type);
    }

    inline void* Child(void* object, void* type) {
        static auto get = vm::Overload(vm::Core("GameObject"), "GetComponentInChildren",
            {"System.Type", "System.Boolean"});
        bool inactive = true;
        return Invoke(get, object, {vm::Type(type), &inactive});
    }

    // The card's outer corner is nearly square. SoldOut uses thumb_mask_r24
    // with a vertical flip. Its raw sprite fits the lower left directly.
    inline void* CreateBadge(void* parent, void* view, void* textClass, void* imageClass, bool topRight) {
        static auto clone = vm::Overload(vm::Core("Object"), "Instantiate",
            {"UnityEngine.Object", "UnityEngine.Transform", "System.Boolean"});
        auto native = vm::Field<void*>(view, topRight ? "_obtainedLabel" : "_soldOutLabel");
        if (!native) return nullptr;
        auto source = Call(native, "get_gameObject");
        auto caption = Child(source, textClass);
        auto background = Child(source, imageClass);
        auto sprite = background ? Call(background, "get_sprite") : nullptr;
        if (!caption || !sprite) return nullptr;
        auto root = vm::NewObject(topRight ? TypeName : BadgeName, parent);
        try {
            bool no = false;
            Call(root, "SetActive", {&no});
            auto rect = Call(root, "get_transform");
            vm::V2 anchor{topRight ? 1.f : 0.f, 1.f};
            Call(rect, "set_anchorMin", {&anchor});
            Call(rect, "set_anchorMax", {&anchor});
            vm::V2 pivot = topRight ? anchor : vm::V2{0, 0};
            Call(rect, "set_pivot", {&pivot});

            int sliced = 1;
            auto image = vm::Add(root, imageClass);
            Call(image, "set_sprite", {sprite});
            Call(image, "set_type", {&sliced});
            // Reduce the inner radius to 16 units on our 40-unit-high badge.
            float cornerScale = topRight ? 1.f : 24.f / 16.f;
            Call(image, "set_pixelsPerUnitMultiplier", {&cornerScale});
            Call(image, "set_raycastTarget", {&no});

            auto label = Invoke(clone, nullptr, {caption, rect, &no});
            Call(label, "set_LocalizeKey", {vm::Text("")});
            Call(label, "set_raycastTarget", {&no});
            float minimum = 16.f;
            Call(label, "set_fontSizeMin", {&minimum});
            Call(label, "set_enableWordWrapping", {&no});
            int center = 514; // TMPro.TextAlignmentOptions.Center
            Call(label, "set_alignment", {&center});
            vm::Color white{1, 1, 1, 1};
            Call(label, "set_color", {&white});
            vm::Stretch(Call(label, "get_gameObject"), {topRight ? 10.f : 0.f, 0.f});
            return root;
        } catch (...) {
            vm::Destroy(root);
            throw;
        }
    }

    // ThumbnailQuantity is bottom-anchored and its background fills it. Only
    // trust the bound instance: recycled cells can retain other thumbnail types.
    inline float QuantityInset(void* thumbnail) {
        auto current = vm::Field<void*>(thumbnail, "_currentThumbnail");
        void* quantity = nullptr;
        if (current && (current == Call(thumbnail, "get_IdolCardPiece") ||
                        current == Call(thumbnail, "get_Item"))) {
            quantity = vm::Field<void*>(current, "_quantity");
        }
        // Support cards have no quantity label. Use the same cell's native
        // piece template, even if no piece has ever been displayed.
        if (!quantity) {
            auto piece = vm::Field<void*>(thumbnail, "_idolCardPiecePrefab");
            quantity = vm::Field<void*>(piece, "_quantity");
        }
        auto rect = Call(quantity, "get_transform");
        return Unbox<vm::V2>(Call(rect, "get_offsetMin")).y;
    }

    // In both exchange prefabs the native countdown is a sibling of the
    // thumbnail. Draw the tag just before it, even while the timer is hidden.
    inline void PlaceBelowTimer(void* parent, void* view, void* rect) {
        auto remain = vm::Field<void*>(view, "_remainTimeText");
        if (!remain) return;
        auto timer = Call(remain, "get_transform");
        if (Call(timer, "get_parent") != parent) return;
        int timerIndex = Unbox<int>(Call(timer, "GetSiblingIndex"));
        // Moving an already earlier sibling to timerIndex would swap them back.
        if (Unbox<int>(Call(rect, "GetSiblingIndex")) > timerIndex)
            Call(rect, "SetSiblingIndex", {&timerIndex});
    }

    inline void ShowType(void* parent, void* view, void* root, const TypeTag& tag, void* textClass, void* imageClass) {
        if (!root) root = CreateBadge(parent, view, textClass, imageClass, true);
        if (!root) return;
        auto rect = Call(root, "get_transform");
        vm::V2 size{tag.width, 40.f}, position{0, 0};
        Call(rect, "set_sizeDelta", {&size});
        Call(rect, "set_anchoredPosition", {&position});
        vm::Color ink{0.20f, 0.26f, 0.32f, 0.96f};
        Call(Child(root, imageClass), "set_color", {&ink});
        auto label = Child(root, textClass);
        float font = 26.f;
        bool yes = true;
        Call(label, "set_fontSizeMax", {&font});
        Call(label, "set_fontSize", {&font});
        Call(label, "set_enableAutoSizing", {&yes});
        Call(label, "set_text", {vm::Text(tag.text)});
        Call(root, "SetActive", {&yes});
        PlaceBelowTimer(parent, view, rect);
    }

    inline void Refresh(void* view, void* model) {
        auto thumbnail = vm::Field<void*>(view, "_thumbnail");
        if (!thumbnail) return;
        auto icon = Call(thumbnail, "get_transform");
        auto parent = Call(icon, "get_parent");
        auto root = vm::ChildObject(parent, BadgeName);
        bool hide = false, show = true;
        if (root) Call(root, "SetActive", {&hide});
        auto typeRoot = types.empty() ? nullptr : vm::ChildObject(parent, TypeName);
        if (typeRoot) Call(typeRoot, "SetActive", {&hide});
        const TypeTag* type = nullptr;
        const auto status = Status(model, type);
        if (!status.text && !type) return;

        static auto textClass = vm::Class("campus-submodule.Runtime.dll", "Campus.Common", "CampusText");
        static auto imageClass = vm::Ui("Image");
        if (type) {
            try {
                ShowType(parent, view, typeRoot, *type, textClass, imageClass);
            } catch (const std::exception& error) {
                static bool reported = false;
                if (!reported) Log::ErrorFmt("[ExchangePiece] card type unavailable: %s", error.what());
                reported = true;
            }
        }
        if (!status.text) return;

        // Keep the overlay above SoldOut, aligned with the native count's bottom.
        const auto iconSize = Unbox<vm::V2>(Call(icon, "get_sizeDelta"));
        vm::V2 position{0, QuantityInset(thumbnail) - iconSize.y};
        if (!root) root = CreateBadge(parent, view, textClass, imageClass, false);
        if (!root) return;
        auto label = Child(root, textClass);
        auto image = Child(root, imageClass);
        bool showCost = status.nextCost > 0;
        const float width = status.state == CardState::Owned ? (showCost ? 128.f : 80.f) : 120.f;
        vm::V2 size{width, 40.f};
        auto rect = Call(root, "get_transform");
        Call(rect, "set_sizeDelta", {&size});
        Call(rect, "set_anchoredPosition", {&position});
        float fontSize = showCost ? 28.f : 30.f;
        vm::Color color{0.f, 0.47f, 0.50f, 1.f};
        if (status.state == CardState::Missing) color = {1.f, 0.20f, 129.f / 255.f, 1.f};
        if (status.state == CardState::Maxed) color = {0.43f, 0.29f, 0.74f, 1.f};
        Call(image, "set_color", {&color});
        Call(label, "set_fontSizeMax", {&fontSize});
        Call(label, "set_fontSize", {&fontSize});
        Call(label, "set_enableAutoSizing", {&showCost});
        std::string caption = status.text;
        if (showCost) caption += "/" + std::to_string(status.nextCost);
        Call(label, "set_text", {vm::Text(caption)});
        Call(root, "SetActive", {&show});
    }

    inline void RefreshSafely(void* view, void* model, bool fromRow = false) {
        try {
            if (fromRow) {
                auto row = view;
                view = vm::Field<void*>(row, "_cellView");
                if (!vm::Alive(view)) return;
                model = Call(row, "GetItemModel");
                if (!model) return;
            }
            Refresh(view, model);
        } catch (const std::exception& error) {
            static bool reported = false;
            if (!reported) Log::ErrorFmt("[ExchangePiece] badge unavailable: %s", error.what());
            reported = true;
        }
    }

    // On enable, ask each grid/detail row for its current binding. On disable,
    // clear the common view directly, including inactive cells in the pool.
    inline void RefreshExisting(const char* className, bool enabled) {
        try {
            static auto find = vm::Overload(vm::Core("Object"), "FindObjectsOfType",
                {"System.Type", "System.Boolean"});
            auto klass = vm::Class("Assembly-CSharp.dll", "Campus.OutGame", className);
            bool includeInactive = true;
            auto array = static_cast<vm::ArrayHeader*>(Invoke(find, nullptr, {vm::Type(klass), &includeInactive}));
            if (!array) return;
            vm::GcRef keepAlive;
            keepAlive.Set(array);
            auto entries = reinterpret_cast<void**>(array + 1);
            for (uintptr_t i = 0; i < array->length; ++i) {
                if (vm::Alive(entries[i])) RefreshSafely(entries[i], nullptr, enabled);
            }
        } catch (const std::exception& error) {
            Log::ErrorFmt("[ExchangePiece] refresh failed: %s", error.what());
        }
    }

    // ImGui and Android publish the setting. Unity UI stays on the game thread.
    inline bool applied = true, pending = false;
    inline void FrameUpdate() {
        const bool enabled = Config::exchangeCardBadges.load();
        if (!original || (!pending && enabled == applied)) return;
        applied = enabled;
        pending = false;
        if (enabled) {
            RefreshExisting("ExchangeItemMixGridListNormalCellView", true);
            RefreshExisting("ExchangeItemMixGridListDetailCellView", true);
        } else {
            RefreshExisting("ExchangeItemMixGridListCommonCellView", false);
        }
    }

    inline void SetViewHook(void* view, void* model, void* method) {
        original(view, model, method);
        const bool enabled = Config::exchangeCardBadges.load();
        // The setting may flip twice between frames while a cell is recycled.
        if (enabled != applied) pending = true;
        if (!enabled) {
            if (pending) RefreshSafely(view, nullptr);
            return;
        }
        RefreshSafely(view, model);
    }

    inline void Install(HookInstaller* installer) {
        try {
            LoadTypes(std::filesystem::path(installer->localizationFilesDir) /
                "local-files" / "genericTrans" / "pCardTypes.json");
            const auto& gc = vm::GcRuntime();
            if (!gc.create || !gc.target || !gc.release) vm::BindGcRuntime();
            auto view = vm::Class("Assembly-CSharp.dll", "Campus.OutGame", "ExchangeItemMixGridListCommonCellView");
            if (vm::InstallOne(installer, view, "SetView", 1, SetViewHook, original))
                Log::InfoFmt("[ExchangePiece] exchange grid and list enabled (idol pieces + support cards)");
        } catch (const std::exception& error) {
            Log::ErrorFmt("[ExchangePiece] disabled: %s", error.what());
        }
    }
}

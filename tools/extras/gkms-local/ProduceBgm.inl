// gkms-local(GPL-3.0)에서 가져와 화면에 나오는 글을 한국어로 바꾸고 iOS에 맞게 고쳤다. (2026-12-30)
// Native Unity controls on the last produce preparation screen.
// Keep the player's music choice separate from the outfit, live and idol card.
#pragma once
// Included after HomeVoiceSubtitle.hpp in Hook.cpp, or after the offline test VM.
#include <vector>
#include <chrono>
#include <atomic>
#include "ProduceBgmRun.hpp"
#include <string_view>

namespace GakumasLocal::ProduceBgm {
    namespace vm = HomeVoiceSubtitle;
    using vm::Call;
    using vm::Unbox;
    using vm::GcRef;
    using vm::Rect;
    using vm::V2;
    using vm::V3;
    constexpr int Rows = 14;
    constexpr float Stride = 192.f;
    enum Category { Vocal = 1, Instrumental = 2 };
    enum Action { Open = Rows, Close, Default, None };
    enum class Phase { Closed, Preparing, Initializing, Opening, Active, Closing };

    struct Song {
        std::string title, asset, credit;
        bool unlocked;
        GcRef music;
    };
    struct Control {
        GcRef button, label;
    };
    struct Row : Control {
        GcRef rect, title, singer, cover, placeholder;
        int bound = -1;
    };
    struct Catalog {
        std::vector<Song> tracks;
        int available = 0;
        float offset = 0;
    };
    struct Page {
        GcRef page, tabButton, content, scroll;
        Row rows[Rows];
        int first = -1;
        float height = 1340;
    };
    struct Panel {
        GcRef root, gate, canvas, title, counter, tab, group, cancel, awaiter;
        Control close, reset;
        Page pages[2];
        Phase phase = Phase::Closed;
        std::chrono::steady_clock::time_point deadline{};
        int delay = 0;
    };
    struct Screen {
        GcRef view, presenter, root, selectedMusic, settings;
        Control entry;
        Panel panel;
        Catalog full, inst;
        Category category = Instrumental;
        Catalog& List() { return category == Vocal ? full : inst; }
        Page& Visible() { return panel.pages[category == Vocal ? 0 : 1]; }
        std::string choice;
        int delay = 0, pending = None, pendingTrack = -1;
    };
    inline Screen& Ui() { static auto state = new Screen; return *state; }
    // Message decoding may run off the main thread. Consume the successful
    // start on the UI thread even if the game reuses its preparation screen.
    inline std::atomic_bool committed{false};
    inline void ClearCommittedChoice() {
        if (!committed.exchange(false)) return;
        auto& ui = Ui();
        ui.choice.clear();
        ui.selectedMusic.Set();
        if (vm::Alive(ui.entry.label.Get()))
            Call(ui.entry.label.Get(), "set_text", {vm::Text("음악 선택")});
    }
    using Unary = void (*)(void*, void*);
    using MusicId = vm::String* (*)(void*, void*);
    using RefineId = vm::String* (*)(void*);
    inline Unary initOrig{}, enterOrig{}, currentOrig{};
    inline Unary clickOrig{};
    inline MusicId scheduleOrig{};
    inline RefineId refineOrig{};

    inline std::string Read(void* object, const char* getter) {
        auto s = static_cast<vm::String*>(Call(object, getter));
        return s ? s->ToString() : std::string{};
    }

    inline void Load(Screen& ui) {
        auto& catalog = ui.List();
        if (!catalog.tracks.empty()) return;
        static auto manager = vm::Class("Assembly-CSharp.dll", "Campus.Common.Master", "MasterManager");
        auto master = vm::Invoke(vm::Method(manager, "get_MusicMaster", 0), nullptr);
        GcRef list;
        list.Set(Call(master, "GetViewableMusics"));
        int count = Unbox<int>(Call(list.Get(), "get_Count"));
        std::vector<Song> songs;
        for (int i = 0; i < count; ++i) {
            auto item = Call(list.Get(), "get_Item", {&i});
            if (!item || Unbox<int>(Call(item, "get_Type")) != ui.category) continue;
            Song song;
            song.asset = Read(item, "get_GameVersionAssetId");
            if (song.asset.empty()) continue;
            song.title = Read(item, "GetDisplayTitle");
            if (song.title.empty()) song.title = Read(item, "get_Title");
            constexpr std::string_view suffix = " [Instrumental]";
            if (ui.category == Instrumental && song.title.ends_with(suffix))
                song.title.resize(song.title.size() - suffix.size());
            song.unlocked = Unbox<bool>(Call(item, "IsUnlocked"));
            song.music.Set(item);
            songs.emplace_back(std::move(song));
        }
        auto available = std::stable_partition(songs.begin(), songs.end(), [](const Song& s) { return s.unlocked; });
        catalog.available = static_cast<int>(available - songs.begin());
        Log::InfoFmt("[ProduceBgm] %s %d playable / %d visible",
            ui.category == Vocal ? "vocals" : "instrumentals", catalog.available, static_cast<int>(songs.size()));
        catalog.tracks = std::move(songs);
    }

    // Obtain credits only for visible rows, including alternate vocal versions.
    inline const std::string& Credit(Song& song, Category category) {
        if (!song.credit.empty()) return song.credit;
        try {
            if (category == Vocal) {
                auto tuple = Call(song.music.Get(), "GetSingersName");
                if (auto name = vm::Field<vm::String*>(tuple, "Item2")) song.credit = name->ToString();
            } else {
                auto composer = Read(song.music.Get(), "get_Composer");
                if (!composer.empty()) song.credit = "작곡  " + composer;
            }
        } catch (const std::exception&) {} // Credits are optional on older clients.
        if (song.credit.empty()) song.credit = category == Vocal ? "보컬" : "반주";
        return song.credit;
    }

    inline void Active(void* object, bool on) { Call(object, "SetActive", {&on}); }
    inline void Place(void* rect, V2 pos, V2 size) {
        V2 center{.5f, .5f};
        Call(rect, "set_anchorMin", {&center});
        Call(rect, "set_anchorMax", {&center});
        Call(rect, "set_pivot", {&center});
        Call(rect, "set_sizeDelta", {&size});
        Call(rect, "set_anchoredPosition", {&pos});
    }
    // Like Mod Runtime's ManagerScreen, build on an inactive copy of the
    // settings canvas. None of the original screen's presenters are cloned.
    constexpr auto App = "Assembly-CSharp.dll";
    constexpr auto Campus = "campus-submodule.Runtime.dll";
    inline void* Common(const char* name) { return vm::Class(Campus, "Campus.Common", name); }
    inline void* TabClass(const char* name) { return vm::Class(App, "Campus.Common.UI", name); }
    inline void* Object(void* component) { return Call(component, "get_gameObject"); }
    inline void* Transform(void* component) { return Call(component, "get_transform"); }
    inline void* Node(void* tr, const char* path) {
        auto child = Call(tr, "Find", {vm::Text(path)});
        if (!child) throw std::runtime_error(std::string("missing UI node: ") + path);
        return child;
    }
    inline void* Component(void* tr, void* klass) {
        static auto get = vm::TypeArgumentMethod(vm::Core("GameObject"), "GetComponent");
        auto result = vm::Invoke(get, Object(tr), {vm::Type(klass)});
        if (!result) throw std::runtime_error("native UI component missing");
        return result;
    }
    inline void* Clone(void* source, void* parent) {
        static auto clone = vm::Overload(vm::Core("Object"), "Instantiate",
            {"UnityEngine.Object", "UnityEngine.Transform", "System.Boolean"});
        bool world = false;
        auto result = vm::Invoke(clone, nullptr, {source, parent, &world});
        if (!result) throw std::runtime_error("native UI clone failed");
        return result;
    }
    inline void Discard(void* tr) {
        auto go = Object(tr);
        Active(go, false);
        vm::Destroy(go);
    }
    inline void Clear(void* tr) {
        for (int i = Unbox<int>(Call(tr, "get_childCount")); i > 0;) {
            --i;
            Discard(Call(tr, "GetChild", {&i}));
        }
    }
    inline void Layout(void* tr) {
        static auto layout = vm::Method(vm::Ui("LayoutRebuilder"), "ForceRebuildLayoutImmediate", 1);
        vm::Invoke(layout, nullptr, {tr});
    }
    inline void* Label(void* parent, const char* path) {
        auto label = Component(Node(parent, path), Common("CampusText"));
        Call(label, "set_LocalizeKey", {vm::Text("")});
        return label;
    }
    inline void Caption(GcRef& label, const std::string& text) {
        Call(label.Get(), "set_text", {vm::Text(text)});
    }
    inline void Fit(void* label, float min, float max) {
        bool yes = true, no = false;
        int ellipsis = 1;
        Call(label, "set_enableWordWrapping", {&no});
        Call(label, "set_overflowMode", {&ellipsis});
        Call(label, "set_fontSizeMin", {&min});
        Call(label, "set_fontSizeMax", {&max});
        Call(label, "set_enableAutoSizing", {&yes});
    }
    inline void AttachButton(Control& c, void* tr, const std::string& title) {
        c.button.Set(Component(tr, Common("CampusButtonBase")));
        c.label.Set(Label(tr, "ButtonRoot/Main/Text"));
        Fit(c.label.Get(), 22, 32);
        Caption(c.label, title);
        Active(Object(tr), true);
    }
    inline void* Settings(Screen& ui) {
        if (!vm::Alive(ui.settings.Get())) {
            auto load = vm::Overload(vm::Core("Resources"), "Load", {"System.String", "System.Type"});
            ui.settings.Set(vm::Invoke(load, nullptr,
                {vm::Text("prefabs/screen/settingtopscreen"), vm::Type(vm::Core("GameObject"))}));
        }
        return Node(Transform(ui.settings.Get()), "ScreenCanvas");
    }
    constexpr auto Sound = "ContentArea/CampusSimpleTab/TabPageGroup/Sound/CampusVerticalScrollView/Viewport/Content";
    inline void Entry(Screen& ui, V2 pos, V2 size) {
        auto source = Node(Node(Settings(ui), Sound), "DefaultButtonRoot/EllipseSubButton_Text");
        auto tr = Clone(source, Transform(ui.root.Get()));
        Place(tr, pos, size);
        AttachButton(ui.entry, tr, "음악 선택");
        Fit(ui.entry.label.Get(), size.y * .4f, size.y * .44f);
    }

    // Serialized tabs are a private List<T> or a T[] depending on client
    // version. Resolve the element layout before writing either reference.
    inline void* ClassOf(void* object) { return vm::Api<void*>("il2cpp_object_get_class", object); }
    inline void* FieldInfo(void* klass, const char* name) {
        for (; klass; klass = vm::Api<void*>("il2cpp_class_get_parent", klass))
            if (auto field = vm::Api<void*>("il2cpp_class_get_field_from_name", klass, name)) return field;
        throw std::runtime_error(std::string("missing tab field: ") + name);
    }
    inline size_t Offset(void* klass, const char* key) {
        return vm::Api<size_t>("il2cpp_field_get_offset", FieldInfo(klass, key));
    }
    inline void SetRef(void* owner, void** slot, void* value) {
        vm::Api<void>("il2cpp_gc_wbarrier_set_field", owner, slot, value);
    }
    inline void SetTabs(void* owner, void* original, const char* key, Page* pages) {
        void* items = vm::Field<void*>(owner, key);
        if (!items || owner == original) throw std::runtime_error("missing cloned tab collection");
        bool list = vm::Api<int>("il2cpp_class_get_rank", ClassOf(items)) == 0;
        if (list) {
            if (items == vm::Field<void*>(original, key)) throw std::runtime_error("shared prefab list");
            owner = items;
            key = "_items";
            items = vm::Field<void*>(owner, key);
        }
        if (!items || vm::Api<int>("il2cpp_class_get_rank", ClassOf(items)) != 1)
            throw std::runtime_error("unexpected tab array");
        auto element = vm::Api<void*>("il2cpp_class_get_element_class", ClassOf(items));
        uintptr_t count = pages ? 2 : 0;
        auto array = vm::Api<vm::ArrayHeader*>("il2cpp_array_new", element, count);
        if (!array || array->length != count) throw std::runtime_error("tab array allocation failed");
        GcRef keep; keep.Set(array);
        if (pages) {
            uint32_t align{};
            if (std::string_view(vm::Api<const char*>("il2cpp_class_get_name", element)) != "TabPageButtonPair" ||
                !vm::Api<bool>("il2cpp_class_is_valuetype", element) ||
                vm::Api<int>("il2cpp_class_value_size", element, &align) != 2 * sizeof(void*) ||
                Offset(element, "button") != Offset(element, "page") + sizeof(void*))
                throw std::runtime_error("unrecognized native tab pair");
            auto data = reinterpret_cast<void**>(array + 1);
            for (int i = 0; i < 2; ++i) {
                SetRef(array, data + 2 * i, pages[i].page.Get());
                SetRef(array, data + 2 * i + 1, pages[i].tabButton.Get());
            }
        }
        auto slot = reinterpret_cast<void**>(static_cast<char*>(owner) + Offset(ClassOf(owner), key));
        SetRef(owner, slot, array);
        if (list) {
            int n = static_cast<int>(count);
            vm::Api<void>("il2cpp_field_set_value", owner, FieldInfo(ClassOf(owner), "_size"), &n);
        }
    }
    inline vm::ArrayHeader* Instances(void* klass) {
        static auto find = vm::Overload(vm::Core("Resources"), "FindObjectsOfTypeAll", {"System.Type"});
        return static_cast<vm::ArrayHeader*>(vm::Invoke(find, nullptr, {vm::Type(klass)}));
    }
    inline void* CoverTemplate() {
        auto covers = Instances(TabClass("MusicThumbnailView"));
        if (covers) for (uintptr_t i = 0; i < covers->length; ++i) {
            auto item = reinterpret_cast<void**>(covers + 1)[i];
            if (vm::Alive(item) && !Call(Transform(item), "get_parent") &&
                !Unbox<bool>(Call(Object(item), "get_activeInHierarchy"))) return item;
        }
        return nullptr;
    }
    inline void BuildPage(Page& page, void* group, void* scrollSource, void* rowSource, void* cover) {
        auto go = vm::NewObject("ProduceMusicPage", group);
        vm::Stretch(go);
        page.page.Set(vm::Add(go, TabClass("CampusSimpleTabPage")));
        auto scroll = Clone(scrollSource, Transform(go));
        page.scroll.Set(Component(scroll, vm::Ui("ScrollRect")));
        auto content = Node(scroll, "Viewport/Content");
        page.content.Set(content);
        Clear(content);
        // Keep the native scroll, clipping, gesture handling and scrollbar.
        // Only the row positions are virtualized for the two long catalogs.
        bool no = false;
        Call(Component(content, vm::Ui("VerticalLayoutGroup")), "set_enabled", {&no});
        Call(Component(content, vm::Ui("ContentSizeFitter")), "set_enabled", {&no});
        V2 top{.5f, 1};
        for (auto setter : {"set_anchorMin", "set_anchorMax", "set_pivot"}) Call(content, setter, {&top});
        float sensitivity = 92;
        Call(page.scroll.Get(), "set_scrollSensitivity", {&sensitivity});
        for (auto& row : page.rows) {
            auto tr = Clone(rowSource, content);
            row.rect.Set(tr);
            Place(tr, {}, {984, Stride - 12});
            row.title.Set(Label(tr, "Layout/Title"));
            row.singer.Set(Label(tr, "Layout/Singer"));
            Fit(row.title.Get(), 27, 40);
            Fit(row.singer.Get(), 22, 30);
            AttachButton(row, Node(tr, "ChangeButton"), "선택");
            auto thumb = Node(tr, "ThumbnailRoot");
            Active(Object(Node(thumb, "MusicThumbnail")), false);
            row.placeholder.Set(Object(Node(thumb, "DefaultMusicThumbnail")));
            Active(row.placeholder.Get(), true);
            if (cover) {
                row.cover.Set(Clone(cover, thumb));
                vm::Stretch(Object(row.cover.Get()));
                Active(Object(row.cover.Get()), true);
            }
            Active(Object(tr), false);
        }
        Active(Object(scroll), true);
        Active(go, true);
    }
    inline void BuildPanel(Screen& ui) {
        auto& p = ui.panel;
        auto source = Settings(ui);
        auto sound = Node(source, Sound);
        auto section = Node(sound, "HomeBgmSetting");
        auto row = Node(section, "ContentBg");
        auto scroll = Node(source, "ContentArea/CampusSimpleTab/TabPageGroup/Preference/CampusVerticalScrollView");
        auto cancelClass = vm::Class("mscorlib.dll", "System.Threading", "CancellationTokenSource");
        p.cancel.Set(vm::Api<void*>("il2cpp_object_new", cancelClass));
        Call(p.cancel.Get(), ".ctor");
        p.root.Set(vm::NewObject("ProduceMusicPicker", Transform(ui.root.Get())));
        auto holder = Transform(p.root.Get());
        bool no = false;
        Call(holder, "SetParent", {nullptr, &no});
        p.gate.Set(vm::Add(p.root.Get(), vm::Class("UnityEngine.UIModule.dll", "UnityEngine", "CanvasGroup")));
        float alpha = 0;
        Call(p.gate.Get(), "set_alpha", {&alpha});
        Call(p.gate.Get(), "set_interactable", {&no});
        auto canvas = Clone(source, holder);
        p.canvas.Set(Component(canvas, Common("CampusCanvas")));
        auto area = Node(canvas, "ContentArea");
        Discard(Node(area, "NumberSelector"));
        p.title.Set(Component(Node(area, "OverlayTitle"), vm::Class(App, "Campus.Common", "OverlayTitleView")));
        auto subTitle = Clone(Node(section, "SubTitle"), area);
        V2 top{.5f, 1}, pos{0, -125}; // 제목과 목록 사이
        Call(subTitle, "set_anchorMin", {&top});
        Call(subTitle, "set_anchorMax", {&top});
        Call(subTitle, "set_anchoredPosition", {&pos});
        p.counter.Set(Label(subTitle, "Text"));
        Active(Object(subTitle), true);
        auto tab = Node(area, "CampusSimpleTab");
        auto pages = Node(tab, "TabPageGroup");
        auto group = Node(tab, "CampusSimpleTabButtonGroup");
        auto tabClass = TabClass("CampusSimpleTab");
        auto groupClass = TabClass("CampusSimpleTabButtonGroup");
        p.tab.Set(Component(tab, tabClass));
        p.group.Set(Component(group, groupClass));
        Clear(pages);
        auto& first = p.pages[0].tabButton;
        auto& last = p.pages[1].tabButton;
        first.Set(vm::Field<void*>(p.group.Get(), "_firstTabButton"));
        last.Set(vm::Field<void*>(p.group.Get(), "_lastTabButton"));
        if (!first.Get() || !last.Get() || first.Get() == last.Get()) throw std::runtime_error("invalid native tabs");
        static auto getButtons = vm::Overload(vm::Core("GameObject"), "GetComponentsInChildren",
            {"System.Type", "System.Boolean"});
        bool yes = true;
        GcRef buttons;
        buttons.Set(vm::Invoke(getButtons, Object(group), {vm::Type(TabClass("CampusSimpleTabButton")), &yes}));
        auto array = static_cast<vm::ArrayHeader*>(buttons.Get());
        int retained = 0;
        if (array) for (uintptr_t i = 0; i < array->length; ++i) {
            auto b = reinterpret_cast<void**>(array + 1)[i];
            if (b == first.Get() || b == last.Get()) { Active(Object(b), true); ++retained; }
            else Discard(Transform(b));
        }
        if (retained != 2) throw std::runtime_error("tab references not isolated");
        auto original = Node(source, "ContentArea/CampusSimpleTab");
        SetTabs(p.group.Get(), Component(Node(original, "CampusSimpleTabButtonGroup"), groupClass), "_middleTabButtons", nullptr);
        auto cover = CoverTemplate();
        for (auto& page : p.pages) BuildPage(page, pages, scroll, row, cover);
        SetTabs(p.tab.Get(), Component(original, tabClass), "_prepareTabs", p.pages);
        auto reset = Clone(Node(sound, "DefaultButtonRoot/EllipseSubButton_Text"), area);
        auto close = Clone(Node(row, "ChangeButton"), area);
        V2 bottom{.5f, 0};
        for (auto button : {reset, close}) {
            Place(button, {}, {320, 88});
            Call(button, "set_anchorMin", {&bottom});
            Call(button, "set_anchorMax", {&bottom});
            V2 at{button == reset ? -188.f : 188.f, 115};
            Call(button, "set_anchoredPosition", {&at});
        }
        AttachButton(p.reset, reset, "기본 음악");
        AttachButton(p.close, close, "닫기");
        p.phase = Phase::Preparing;
        p.delay = 2; // Let Unity remove discarded children before initializing.
    }
    inline void PlaceCanvas(Screen& ui) {
        auto& p = ui.panel;
        auto klass = Common("CampusCanvas");
        auto reference = Component(Call(Transform(ui.root.Get()), "get_parent"), klass);
        auto scenes = Instances(vm::Class(App, "Campus.OutGame", "OutGameScenePresenter"));
        if (scenes) for (uintptr_t i = 0; i < scenes->length; ++i) {
            auto scene = reinterpret_cast<void**>(scenes + 1)[i];
            if (!vm::Alive(scene) || !Unbox<bool>(Call(Object(scene), "get_activeInHierarchy"))) continue;
            auto footer = Call(scene, "get_FooterPresenter");
            if (!vm::Alive(footer)) continue;
            reference = Component(Node(Transform(footer), "Canvas"), klass);
            break;
        }
        int layer = Unbox<int>(Call(reference, "get_LayerId"));
        int order = Unbox<int>(Call(reference, "get_OrderInLayer")) + 1;
        Call(p.canvas.Get(), "set_LayerId", {&layer});
        Call(p.canvas.Get(), "set_OrderInLayer", {&order});
    }
    inline float Extent(const Catalog& list, const Page& page) {
        return (std::max)(page.height, static_cast<float>(list.tracks.size()) * Stride);
    }
    inline void BindRows(Screen& ui, float offset) {
        auto& list = ui.List();
        auto& page = ui.Visible();
        float height = Extent(list, page);
        list.offset = std::clamp(offset, 0.f, height - page.height);
        int first = (std::max)(0, int(list.offset / Stride) - 1);
        if (page.first == first) return;
        page.first = first;
        for (int i = first; i < first + Rows; ++i) {
            auto& row = page.rows[i % Rows];
            if (row.bound == i) continue;
            bool visible = i < static_cast<int>(list.tracks.size());
            row.bound = visible ? i : -1;
            Active(Object(row.rect.Get()), visible);
            if (!visible) continue;
            auto& song = list.tracks[i];
            bool chosen = song.music.Get() == ui.selectedMusic.Get();
            V2 pos{0, height * .5f - (i + .5f) * Stride};
            Call(row.rect.Get(), "set_anchoredPosition", {&pos});
            Caption(row.title, song.title);
            Caption(row.singer, Credit(song, ui.category));
            Caption(row.label, !song.unlocked ? "미해금" : chosen ? "사용 중" : "선택");
            bool disabled = !song.unlocked;
            Call(row.button.Get(), "SetDisabled", {&disabled});
            if (row.cover.Get()) {
                try {
                    bool no = false;
                    Call(row.cover.Get(), "Set", {song.music.Get()});
                    Call(row.cover.Get(), "SetGestureEnabled", {&no});
                    Active(row.placeholder.Get(), false);
                } catch (const std::exception&) {
                    Active(Object(row.cover.Get()), false);
                    Active(row.placeholder.Get(), true);
                    row.cover.Set();
                }
            }
        }
    }
    inline void Refresh(Screen& ui, bool focus) {
        Load(ui);
        auto& page = ui.Visible();
        auto& list = ui.List();
        Caption(ui.panel.counter, (ui.category == Vocal ? "보컬" : "반주") +
            (list.tracks.empty() ? std::string("    곡 없음") :
                "    선택 가능  " + std::to_string(list.available) + " / " + std::to_string(list.tracks.size())));
        if (focus && ui.selectedMusic.Get()) {
            for (int i = 0; i < static_cast<int>(list.tracks.size()); ++i)
                if (list.tracks[i].music.Get() == ui.selectedMusic.Get()) list.offset = (i - 3.f) * Stride;
        }
        Call(page.scroll.Get(), "StopMovement");
        auto viewport = Call(page.scroll.Get(), "get_viewport");
        float h = Unbox<Rect>(Call(viewport, "get_rect")).height;
        if (h > 0) page.height = h;
        V2 size{984, Extent(list, page)};
        Call(page.content.Get(), "set_sizeDelta", {&size});
        page.first = -1;
        for (auto& row : page.rows) row.bound = -1;
        BindRows(ui, list.offset);
        V2 pos{0, list.offset};
        Call(page.content.Get(), "set_anchoredPosition", {&pos});
    }

    // Boxed UniTask values require the unboxed payload as the instance.
    inline void* ValueCall(void* box, const char* method) {
        if (!box) throw std::runtime_error("missing tab task");
        return vm::Invoke(vm::Method(ClassOf(box), method, 0), vm::Api<void*>("il2cpp_object_unbox", box));
    }
    inline void BeginTabs(Screen& ui, Phase phase) {
        auto& p = ui.panel;
        auto token = Unbox<void*>(Call(p.cancel.Get(), "get_Token"));
        int index = ui.category == Vocal ? 0 : 1;
        GcRef task;
        task.Set(phase == Phase::Initializing ? Call(p.tab.Get(), "InitializeAsync", {&token}) :
            Call(p.tab.Get(), "OpenByIndexAsync", {&index, &token}));
        p.awaiter.Set(ValueCall(task.Get(), "GetAwaiter"));
        p.phase = phase;
        p.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    }
    inline void Fade(Panel& p, bool show) {
        static auto fade = vm::Method(vm::Class(App, "Campus.Common.Extensions", "CanvasGroupExtensions"),
            "DOFadeBlocking", 3);
        float alpha = show ? 1.f : 0.f, seconds = show ? .18f : .14f;
        Call(p.gate.Get(), "set_interactable", {&show});
        vm::Invoke(fade, nullptr, {p.gate.Get(), &alpha, &seconds});
    }
    inline void Reveal(Screen& ui) {
        auto& p = ui.panel;
        static auto title = vm::Overload(vm::Class(App, "Campus.Common", "OverlayTitleView"), "SetTitle", {"System.String"});
        vm::Invoke(title, p.title.Get(), {vm::Text("배경 음악 선택")});
        Layout(Transform(ui.Visible().page.Get()));
        Refresh(ui, true);
        bool yes = true;
        Call(p.gate.Get(), "set_blocksRaycasts", {&yes});
        Fade(p, true);
        Call(p.title.Get(), "PlayInAnimation");
        p.phase = Phase::Active;
        Log::InfoFmt("[ProduceBgm] native music screen ready, page=%d", int(ui.category));
    }
    inline void TickPanel(Screen& ui) {
        auto& p = ui.panel;
        switch (p.phase) {
        case Phase::Closed: return;
        case Phase::Closing:
            if (std::chrono::steady_clock::now() >= p.deadline) {
                Active(p.root.Get(), false);
                p.phase = Phase::Closed;
            }
            return;
        case Phase::Preparing:
            if (--p.delay > 0) return;
            Active(p.root.Get(), true);
            PlaceCanvas(ui);
            BeginTabs(ui, Phase::Initializing);
            return;
        case Phase::Initializing:
        case Phase::Opening: {
            if (!Unbox<bool>(ValueCall(p.awaiter.Get(), "get_IsCompleted"))) {
                if (std::chrono::steady_clock::now() > p.deadline) throw std::runtime_error("native tabs timed out");
                return;
            }
            ValueCall(p.awaiter.Get(), "GetResult");
            p.awaiter.Set();
            if (Unbox<int>(Call(p.tab.Get(), "get_TabCount")) != 2)
                throw std::runtime_error("unexpected music tab count");
            auto group = Transform(p.group.Get());
            Layout(group);
            float width = Unbox<Rect>(Call(group, "get_rect")).width / 2;
            for (int i = 0; i < 2; ++i) {
                auto button = p.pages[i].tabButton.Get();
                Call(button, "SetText", {vm::Text(i == 0 ? "보컬" : "반주")});
                Call(button, "SetForceWidth", {&width});
            }
            Layout(group);
            if (p.phase == Phase::Initializing) BeginTabs(ui, Phase::Opening);
            else Reveal(ui);
            return;
        }
        case Phase::Active: {
            int index = Unbox<int>(Call(p.tab.Get(), "get_CurrentIndex"));
            if (index != 0 && index != 1) return;
            auto category = index == 0 ? Vocal : Instrumental;
            if (ui.category != category) {
                ui.category = category;
                Refresh(ui, false);
            }
            BindRows(ui, Unbox<V2>(Call(ui.Visible().content.Get(), "get_anchoredPosition")).y);
            return;
        }
        }
    }
    inline void ShowPanel(Screen& ui) {
        auto& p = ui.panel;
        if (p.phase != Phase::Closed) return;
        if (!p.root.Get()) { BuildPanel(ui); return; }
        Active(p.root.Get(), true);
        PlaceCanvas(ui);
        Reveal(ui);
    }
    inline void ReleasePanel(Screen& ui) {
        auto& p = ui.panel;
        ui.pending = None;
        if (p.cancel.Get()) {
            try { Call(p.cancel.Get(), "Cancel"); Call(p.cancel.Get(), "Dispose"); }
            catch (const std::exception& e) { Log::ErrorFmt("[ProduceBgm] cancel: %s", e.what()); }
        }
        if (vm::Alive(p.root.Get())) { Active(p.root.Get(), false); vm::Destroy(p.root.Get()); }
        p = Panel{};
    }
    inline void Select(int action) {
        auto& ui = Ui();
        if (action == Open) { ShowPanel(ui); return; }
        if (ui.panel.phase != Phase::Active) return;
        if (action != Close) {
            Song* selected = nullptr;
            if (action != Default) {
                if (action < 0 || action >= Rows) return;
                int i = ui.Visible().rows[action].bound;
                auto& songs = ui.List().tracks;
                if (i < 0 || i >= static_cast<int>(songs.size())) return;
                selected = &songs[i];
                if (!selected->unlocked || !Unbox<bool>(Call(selected->music.Get(), "IsUnlocked"))) return;
            }
            ui.selectedMusic.Set(selected ? selected->music.Get() : nullptr);
            ui.choice = selected ? selected->asset : "";
            Call(ui.entry.label.Get(), "set_text", {vm::Text(selected ? selected->title : "음악 선택")});
            Log::InfoFmt("[ProduceBgm] selected %s", selected ? ui.choice.c_str() : "default");
            // The preparation window owns its preview. Do not write to the card
            // or trigger the game's live costume/music preference change event.
            if (auto p = ui.presenter.Get()) {
                if (selected) Call(p, "PlayMusic", {selected->music.Get()});
                else Call(p, "PlayCurrentMusic");
            }
        }
        Fade(ui.panel, false);
        ui.panel.phase = Phase::Closing;
        ui.panel.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(160);
    }

    // The screen component can live on an ordinary Transform. Resolve the
    // rendered thumbnail and its actual Canvas before measuring either one.
    inline void* RectOf(void* obj) {
        static auto rectClass = vm::Core("RectTransform");
        return vm::ChildComponent(obj, rectClass);
    }
    /// 게임 버튼 하나의 자리를 캔버스 좌표로 잰다.
    inline Rect Measure(void* component, void* parent) {
        if (!vm::Alive(component) || !parent) return {};
        auto obj = Call(component, "get_gameObject");
        if (!Unbox<bool>(Call(obj, "get_activeInHierarchy"))) return {};
        auto t = RectOf(obj);
        if (!vm::Alive(t)) return {};
        const Rect r = Unbox<Rect>(Call(t, "get_rect"));
        if (!r.Valid()) return {};
        auto point = [&](V3 local) {
            auto world = Unbox<V3>(Call(t, "TransformPoint", {&local}));
            return Unbox<V3>(Call(parent, "InverseTransformPoint", {&world}));
        };
        const auto a = point({r.x, r.y, 0}), b = point({r.Right(), r.Top(), 0});
        return {a.x, a.y, b.x - a.x, b.y - a.y};
    }
    inline Rect Strip(void* owner, void*& parent) {
        Rect result{};
        for (auto name : {"_produceBodyCostumeThumbnail", "_produceHeadCostumeThumbnail",
                          "_liveBodyCostumeThumbnail", "_liveHeadCostumeThumbnail",
                          "_trainingBodyCostumeThumbnail", "_trainingHeadCostumeThumbnail"}) {
            auto thumb = vm::Field<void*>(owner, name);
            if (!vm::Alive(thumb) || !Unbox<bool>(Call(Call(thumb, "get_gameObject"), "get_activeInHierarchy"))) continue;
            auto t = RectOf(Call(thumb, "get_gameObject"));
            if (!vm::Alive(t)) continue;
            Rect r = Unbox<Rect>(Call(t, "get_rect"));
            if (!r.Valid()) continue;
            if (!parent) {
                auto canvas = vm::RootCanvas(t);
                if (!vm::Alive(canvas)) continue;
                auto rect = RectOf(Call(canvas, "get_gameObject"));
                if (!vm::Alive(rect)) continue;
                parent = rect;
            }
            auto point = [&](V3 local) {
                auto world = Unbox<V3>(Call(t, "TransformPoint", {&local}));
                return Unbox<V3>(Call(parent, "InverseTransformPoint", {&world}));
            };
            auto a = point({r.x, r.y, 0}), b = point({r.Right(), r.Top(), 0});
            if (a.x >= b.x || a.y >= b.y) continue;
            if (!result.Valid()) result = {a.x, a.y, b.x - a.x, b.y - a.y};
            else {
                float right = (std::max)(b.x, result.Right()), top = (std::max)(b.y, result.Top());
                result.x = (std::min)(result.x, a.x);
                result.y = (std::min)(result.y, a.y);
                result.width = right - result.x;
                result.height = top - result.y;
            }
        }
        return result;
    }
    // iOS: 손가락으로 누르기 쉽게 크게 만들고, 활동력을 쓰는 시작 버튼에서 떨어뜨려 서포트 카드 위의 빈 곳에 둔다. 크기와 왼쪽 끝은 육성 정보 버튼과 같다.
    // 게임의 배치는 아래를 기준으로 하고 가운데 1080 안에 있어서 창 모양이 달라도 의상과의 간격이 같다.
    inline constexpr V2 Large{280, 88}, Small{204, 50};
    // 이 버튼의 그림은 육성 정보 버튼보다 위아래 여백이 4 크다. 그만큼 틀을 키워야 눈에 보이는 높이가 같다.
    inline constexpr float Padding = 4;
    inline V2 Beside(Rect area, Rect strip, Rect growth) {
        const V2 size = growth.Valid() ? V2{growth.width, growth.height} : Large;
        const float x = growth.Valid() ? growth.Center() - area.Center() : (Large.x - 1080) / 2 + 36;
        return {x, strip.Top() + 609 + size.y / 2 - area.y - area.height / 2};
    }
    /// HIF 본선은 서포트 카드 자리가 없다. 시작 버튼 왼쪽의 육성 정보 버튼과 대칭이 되는 오른쪽 빈 곳에 둔다.
    inline V2 Mirror(Rect area, Rect growth) {
        return {area.Center() - growth.Center(), growth.y + growth.height / 2 - area.y - area.height / 2};
    }
    // 자리를 잴 수 없으면 원래대로 의상 바로 아래에 둔다.
    inline V2 Position(Rect area, Rect strip, float scale) {
        const float w = Small.x * scale, h = Small.y * scale, gap = 6 * scale;
        // The boost items begin immediately to the right of the outfits.
        float x = strip.Center(), y = strip.y - gap - h / 2;
        if (y - h / 2 < area.y + gap) y = strip.Top() + gap + h / 2;
        x = std::clamp(x, area.x + gap + w / 2, area.Right() - gap - w / 2);
        y = std::clamp(y, area.y + gap + h / 2, area.Top() - gap - h / 2);
        return {x - area.Center(), y - area.y - area.height / 2};
    }

    /// 글자 크기도 육성 정보 버튼에 맞춘다. 읽지 못하면 버튼 높이에 맞춘 크기를 그대로 쓴다.
    inline void MatchLabel(Screen& ui, void* view) {
        try {
            auto label = vm::ChildComponent(Call(Call(view, "get_GrowthInfoButton"), "get_gameObject"), Common("CampusText"));
            if (!label) return;
            const float size = Unbox<float>(Call(label, "get_fontSize"));
            Log::InfoFmt("[ProduceBgm] label %.1f", size);
            if (size >= 16 && size <= 60) Fit(ui.entry.label.Get(), size * .8f, size);
        } catch (const std::exception& e) { Log::InfoFmt("[ProduceBgm] label: %s", e.what()); }
    }

    inline void Dispose() {
        auto& ui = Ui();
        ReleasePanel(ui);
        if (vm::Alive(ui.root.Get())) {
            Active(ui.root.Get(), false);
            vm::Destroy(ui.root.Get());
        }
        ui = Screen{};
    }
    inline void FrameUpdate() {
        auto& ui = Ui();
        auto view = ui.view.Get();
        if (!view) return;
        try {
            if (!vm::Alive(view)) { Dispose(); return; }
            ClearCommittedChoice();
            auto obj = Call(view, "get_gameObject");
            if (!Config::produceBgmPicker) {
                if (ui.panel.root.Get() || ui.pending != None) ReleasePanel(ui);
                if (ui.root.Get()) {
                    auto presenter = ui.presenter.Get();
                    bool resetPreview = !ui.choice.empty() && vm::Alive(presenter) &&
                        Unbox<bool>(Call(obj, "get_activeInHierarchy"));
                    Active(ui.root.Get(), false);
                    vm::Destroy(ui.root.Get());
                    ui.root.Set();
                    ui.entry = Control{};
                    ui.selectedMusic.Set();
                    ui.choice.clear();
                    if (resetPreview) Call(presenter, "PlayCurrentMusic");
                }
                ui.delay = 0;
                return;
            }
            if (!Unbox<bool>(Call(obj, "get_activeInHierarchy"))) {
                if (ui.panel.root.Get() || ui.pending != None) ReleasePanel(ui);
                if (vm::Alive(ui.root.Get())) Active(ui.root.Get(), false);
                ui.delay = 0;
                return;
            }
            try {
                auto action = std::exchange(ui.pending, int(None));
                if (action >= Rows && action != None) Select(action);
                else if (action >= 0 && action < Rows && ui.pendingTrack == ui.Visible().rows[action].bound)
                    Select(action);
                TickPanel(ui);
            } catch (const std::exception& e) {
                Log::ErrorFmt("[ProduceBgm] native panel: %s", e.what());
                ReleasePanel(ui);
            }
            if (ui.delay-- > 0) return;
            ui.delay = 15;
            void* parent = nullptr;
            auto strip = Strip(view, parent);
            const bool beside = strip.Valid();
            if (!beside)
                if (auto hif = Call(view, "get_HifFinalRoundView")) strip = Strip(hif, parent);
            const Rect growth = parent ? Measure(Call(view, "get_GrowthInfoButton"), parent) : Rect{};
            if (!parent || !strip.Valid()) {
                if (vm::Alive(ui.root.Get())) Active(ui.root.Get(), false);
                return;
            }
            auto area = Unbox<Rect>(Call(parent, "get_rect"));
            if (!area.Valid()) return;
            // 게임의 버튼은 창이 넓어도 커지지 않는다. 이 버튼만 키우면 시작 버튼을 가린다.
            const float scale = growth.Valid() ? 1.f : (std::min)({1.f, area.width / 1080.f, area.height / 1200.f});
            const bool large = beside || growth.Valid();
            V2 pos = beside ? Beside(area, strip, growth) : large ? Mirror(area, growth) : Position(area, strip, scale);
            V2 size = growth.Valid() ? V2{growth.width, growth.height} : large ? Large : Small;
            if (large) size.y += Padding;
            if (!ui.root.Get()) {
                ui.root.Set(vm::NewObject("GkmsProduceMusic", parent));
                vm::Stretch(ui.root.Get());
                Entry(ui, pos, size);
                MatchLabel(ui, view);
                Log::InfoFmt("[ProduceBgm] attached, canvas %.0fx%.0f, button (%.1f, %.1f) %.0fx%.0f",
                    area.width, area.height, pos.x, pos.y, size.x, size.y);
            }
            auto t = Call(ui.entry.button.Get(), "get_transform");
            V3 zoom{scale, scale, 1};
            Call(t, "set_localScale", {&zoom});
            Call(t, "set_sizeDelta", {&size});
            Call(t, "set_anchoredPosition", {&pos});
            Active(ui.root.Get(), true);
        } catch (const std::exception& e) {
            Log::ErrorFmt("[ProduceBgm] layout: %s", e.what());
            Dispose();
        }
    }
    inline void ClickHook(void* self, void* method) {
        // Let the native button run its gesture, press animation, callback
        // and SE. Never dispatch a second click or synthesize a sound.
        clickOrig(self, method);
        auto& ui = Ui();
        if (!self || !Config::produceBgmPicker || !ui.root.Get() || ui.pending != None) return;
        if (self == ui.entry.button.Get()) { ui.pending = Open; return; }
        auto& p = ui.panel;
        if (p.phase != Phase::Active) return;
        if (self == p.close.button.Get()) ui.pending = Close;
        else if (self == p.reset.button.Get()) ui.pending = Default;
        else for (int i = 0; i < Rows; ++i) {
            auto& row = ui.Visible().rows[i];
            if (self != row.button.Get() || row.bound < 0) continue;
            ui.pendingTrack = row.bound;
            ui.pending = i;
            break;
        }
    }
    inline void Init(void* self, void* method) {
        initOrig(self, method);
        try {
            Dispose();
            committed.store(false);
            Runs().Prepare({});
            Ui().view.Set(self);
            Ui().delay = 2;
        } catch (const std::exception& e) { Log::ErrorFmt("[ProduceBgm] init: %s", e.what()); }
    }
    inline void Current(void* self, void* method) {
        auto& ui = Ui();
        try {
            ClearCommittedChoice();
            if (Config::produceBgmPicker && vm::Alive(ui.view.Get()) && Unbox<bool>(Call(Call(ui.view.Get(), "get_gameObject"), "get_activeInHierarchy"))) {
                ui.presenter.Set(self);
                if (auto music = ui.selectedMusic.Get()) {
                    Call(self, "PlayMusic", {music});
                    return;
                }
            }
        } catch (const std::exception& e) { Log::ErrorFmt("[ProduceBgm] preview: %s", e.what()); }
        currentOrig(self, method);
    }
    inline void Enter(void* self, void* method) {
        enterOrig(self, method);
        Runs().Prepare(!Config::produceBgmPicker || committed.load() ? std::string{} : Ui().choice);
    }

    // The localization hook already receives these decoded objects. Read only
    // the run identity, without recording messages or modifying game data.
    inline void RunEvent(void* message, std::string_view type) {
        try {
            auto id = [&](const char* field) {
                auto s = vm::Field<vm::String*>(message, field);
                return s ? s->ToString() : std::string{};
            };
            if (type == "ProduceStartResponse") {
                auto run = id("produceUuid_"), device = id("deviceProduceUuid_");
                if (run.empty() && device.empty()) return;
                Runs().Started(std::move(run), std::move(device));
                committed.store(true);
            } else if (type == "ProduceCheckProgressResponse")
                Runs().Checked(id("produceUuid_"), id("deviceProduceUuid_"));
            else if (type == "ProduceRestartResponse")
                Runs().Resumed(id("deviceProduceUuid_"));
            else if (type == "ProduceRetireResponse" || type == "ProduceResultResponse")
                Runs().Finished();
            else if (type == "AuthLoginResponse") Runs().Login();
        } catch (const std::exception& e) {
            Log::ErrorFmt("[ProduceBgm] run event: %s", e.what());
        }
    }
    inline vm::String* Replace(vm::String* original) {
        if (!Config::produceBgmPicker || !original) return original;
        try {
            if (original->ToString().empty()) return original;
            static auto local = vm::Class(App, "Campus.InGame.Produce", "ProduceLocalSaveData");
            static auto run = vm::Method(local, "get_ProduceUuid", 0);
            static auto device = vm::Method(local, "get_DeviceProduceUuid", 0);
            auto read = [](void* getter) {
                auto s = static_cast<vm::String*>(vm::Invoke(getter, nullptr));
                return s ? s->ToString() : std::string{};
            };
            auto asset = Runs().ForRun(read(run), read(device));
            if (!asset.empty()) if (auto result = vm::Text(asset)) return result;
        } catch (const std::exception& e) {
            Log::ErrorFmt("[ProduceBgm] using original track: %s", e.what());
        }
        return original;
    }
    inline vm::String* Schedule(void* self, void* method) { return Replace(scheduleOrig(self, method)); }
    inline vm::String* Refine(void* method) { return Replace(refineOrig(method)); }

    inline void Install(HookInstaller* installer) {
        try {
            constexpr auto assembly = "Assembly-CSharp.dll";
            constexpr auto ns = "Campus.OutGame";
            vm::BindGcRuntime();
            if (!vm::InstallOne(installer, Common("CampusButtonBase"), "OnClicked", 0, ClickHook, clickOrig))
                throw std::runtime_error("button dispatcher unavailable");
            // Resolve the closed generic through a real schedule screen. The open
            // generic has no callable address. Keep exam/story overrides intact.
            auto parent = vm::Class(assembly, "Campus.InGame.Schedule", "SchedulePresentScreenPresenter");
            while (parent) {
                auto type = static_cast<Il2cppUtils::Il2CppClassHead*>(parent);
                if (std::string_view(type->name) == "InGameScreenPresenterBase`2" &&
                    std::string_view(type->namespaze) == "Campus.InGame") break;
                parent = vm::Api<void*>("il2cpp_class_get_parent", parent);
            }
            if (!parent || !vm::InstallOne(installer, parent, "get_BgmId", 0, Schedule, scheduleOrig))
                throw std::runtime_error("schedule music unavailable");
            auto refine = vm::Class(assembly, "Campus.InGame.Refine", "RefineBgmUtility");
            bool extra = vm::InstallOne(installer, refine, "GetInGameBgmId", 0, Refine, refineOrig);
            if (!vm::InstallOne(installer, vm::Class(assembly, ns, "ProduceStartScreenPresenter"),
                    "SaveLastPlayedProduceGroup", 0, Enter, enterOrig))
                throw std::runtime_error("selection controls unavailable");
            bool preview = vm::InstallOne(installer, vm::Class(assembly, ns, "ProducePrepareWindowPresenter"),
                "PlayCurrentMusic", 0, Current, currentOrig);
            if (vm::InstallOne(installer, vm::Class(assembly, ns, "ProduceStartScreenView"), "Initialize", 0, Init, initOrig))
                Log::InfoFmt("[ProduceBgm] enabled (preview %d, refine %d)", int(preview), int(extra));
        } catch (const std::exception& e) { Log::ErrorFmt("[ProduceBgm] disabled: %s", e.what()); }
    }
}

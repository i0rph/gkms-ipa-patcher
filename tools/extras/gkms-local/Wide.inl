// 가로로 긴 화면에서 옆으로 넘기는 목록을 채우고, 세로 화면에서 라이브 준비 화면의 곡 카드를 줄인다.
// gkms-local(GPL-3.0)의 HorizontalLists.inl과 SceneLayout.inl에서 해당 부분을 iOS의 호출 방식에 맞춰 옮긴 것. (2026-12-30)
#pragma once

namespace GakumasLocal::Wide {
    namespace vm = HomeVoiceSubtitle;
    using IntFn = int (*)(void*, void*);
    using VoidFn = void (*)(void*, void*);
    struct Box { float x, y, width, height; };

    inline int ScreenSide(const char* name) {
        auto method = vm::Method(vm::Core("Screen"), name, 0);
        return reinterpret_cast<int (*)(void*)>(*static_cast<void**>(method))(method);
    }
    inline float Aspect() {
        static float widest = [] { CGSize s = UIScreen.mainScreen.bounds.size; return float(MAX(s.width, s.height) / MIN(s.width, s.height)); }();
        const float w = ScreenSide("get_width"), h = ScreenSide("get_height");
        // 창 크기를 바꿀 수 있는 기기에서는 나중에 넓힐 것까지 생각해 화면 전체를 기준으로 한다.
        const bool resizable = UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad || NSProcessInfo.processInfo.isiOSAppOnMac;
        return resizable ? MAX(widest, w / h) : w / h;
    }

    /// 목록은 처음 만들 때 한 번만 화면에 보일 만큼 칸을 만들어 두고 돌려 쓴다. 넓은 화면을 채울 만큼 늘린다.
    inline int Capacity(int original, float width, float aspect, float size, float space, float margins) {
        const float step = size + space, wide = 1920.f * aspect;
        if (original < 1 || !(width > 0) || !(step > 0) || !(size > 0) || !std::isfinite(aspect) || wide <= width) return original;
        const float count = std::ceil((wide + margins - space) / step);
        return std::isfinite(count) && count > original && count <= 48.f ? static_cast<int>(count) : original;
    }
    /// P 아이돌 육성과 셀렉션 메모리의 카드 줄은 가리개를 꺼 두어 목록 밖까지 카드가 보인다. 그런데 칸은 목록의 너비(넓은 창에서도 1536까지)만큼만 채워서,
    /// 끝 쪽으로 넘기면 오른쪽이, 고른 카드로 돌아오면 왼쪽이 빈다. 창의 양 끝까지 채우도록 앞뒤의 여유(margin)를 모자란 만큼 늘린다.
    /// 원래 여유는 앞뒤가 부호만 반대(-120, 120)라서 둘을 더하면 0이다. 그래서 지금까지 늘린 양은 둘의 평균이고, 창 크기가 바뀌면 그 차이만큼만 고친다.
    inline bool Spills(std::string_view name) { return name == "IdolCardHorizontalListView" || name == "SelectionMemoryHorizontalListView"; }
    inline constexpr float kSafe = 0.976f; // 화면의 내용은 안전 영역에 맞춰 이만큼 줄어들 수 있다
    inline float SpillRoom(float width, float aspect) {
        const float room = (1920.f * aspect / kSafe - width) / 2;
        return width > 0 && aspect > 0.8f && std::isfinite(room) && room > 0 ? room : 0; // 세로 화면은 목록이 이미 화면만큼 넓다
    }
    inline void SetField(void* object, const char* name, float value) {
        for (auto klass = *static_cast<void**>(object); klass; klass = vm::Api<void*>("il2cpp_class_get_parent", klass))
            if (auto field = vm::Api<void*>("il2cpp_class_get_field_from_name", klass, name)) return vm::Api<void>("il2cpp_field_set_value", object, field, &value);
    }
    /// 가로로 긴 창에서는 화면 전체로 넓혔을 때를 기준으로 삼는다. 그러면 목록의 너비가 바뀔 때만 다시 맞추면 된다.
    inline void Spill(void* view, float width) {
        const float start = vm::Field<float>(view, "_marginStart"), end = vm::Field<float>(view, "_marginEnd");
        const float now = float(ScreenSide("get_width")) / float(MAX(1, ScreenSide("get_height")));
        const float change = (now > 0.78f ? SpillRoom(width, Aspect()) : 0) - (start + end) / 2;
        if (std::fabs(change) < 0.5f) return;
        SetField(view, "_marginStart", start + change);
        SetField(view, "_marginEnd", end + change);
    }
    inline void Respill(void* scroll) {
        auto changed = vm::Field<void*>(scroll, "onRectChanged");
        auto presenter = changed ? vm::Field<void*>(changed, "m_target") : nullptr;
        auto view = presenter && vm::Has(presenter, "_view") ? vm::Field<void*>(presenter, "_view") : nullptr;
        if (!view || !Spills(Il2cppUtils::get_class_from_instance(view)->name) || vm::Field<void*>(view, "_scrollView") != scroll) return;
        Spill(view, vm::Unbox<float>(vm::Call(view, "GetViewportSize")));
    }
    /// 보이는 칸이 만들어 둔 칸보다 많으면 한쪽이 비므로, 양 끝에 걸치는 칸까지 넉넉하게 만든다.
    inline int SpillCapacity(int original, float width, float aspect, float size, float space) {
        const float step = size + space, wide = MAX(width, 1920.f * aspect / kSafe);
        if (original < 1 || !(width > 0) || !(step > 0) || !std::isfinite(aspect) || aspect <= 0.8f) return original;
        const float count = std::ceil((wide + size) / step) + 1;
        return std::isfinite(count) && count > original && count <= 48.f ? static_cast<int>(count) : original;
    }
    inline IntFn capacityOrig{};
    inline int Reserve(void* view, void* method) {
        const int original = capacityOrig(view, method);
        try {
            if (original <= 0 || vm::Field<int>(view, "_directionType") != 0) return original;
            const std::string_view name = Il2cppUtils::get_class_from_instance(view)->name;
            const bool known = name == "CharacterStandingSelectListView" || name == "CostumeSelectCostumeListView" || name == "ShopTopHeadingListView";
            if (!known && name.find("Grid") != name.npos) return original;
            const float width = vm::Unbox<float>(vm::Call(view, "GetViewportSize"));
            if (Spills(name)) { Spill(view, width); return SpillCapacity(original, width, Aspect(), vm::Field<float>(view, "_cellSize"), vm::Field<float>(view, "_space")); }
            if (!known && width < 900.f) return original; // 화면 너비를 다 쓰는 목록만
            return Capacity(original, width, Aspect(), vm::Field<float>(view, "_cellSize"), vm::Field<float>(view, "_space"),
                vm::Field<float>(view, "_marginStart") + vm::Field<float>(view, "_marginEnd"));
        } catch (const std::exception& e) { Log::ErrorFmt("[Wide] list: %s", e.what()); }
        return original;
    }

    /// 창 크기가 바뀌면 가운데에 두던 항목이 옆으로 밀린다. 고른 것으로 치지 않고 자리만 되돌린다.
    inline void Recenter(void* scroll, float before) {
        const float now = vm::Field<Box>(scroll, "_previousRect").width;
        if (!(before > 0) || !(now > 0) || std::fabs(now - before) <= 0.5f || vm::Field<bool>(scroll, "<IsDragging>k__BackingField")) return;
        auto changed = vm::Field<void*>(scroll, "onRectChanged");
        auto presenter = changed ? vm::Field<void*>(changed, "m_target") : nullptr;
        if (!presenter || !vm::Has(presenter, "_snapToCell")) return;
        auto snap = vm::Field<void*>(presenter, "_snapToCell");
        if (!snap || !vm::Field<bool>(snap, "_isInfinite") || vm::Field<bool>(snap, "<IsSnapping>k__BackingField")) return;
        auto view = vm::Field<void*>(snap, "_listView");
        if (!view || vm::Field<void*>(view, "_scrollView") != scroll || vm::Field<int>(view, "_directionType") != 0) return;
        auto items = vm::Field<void*>(presenter, "_itemModels"), points = vm::Field<void*>(view, "_cellPoints");
        if (!items || !points || vm::Field<int>(items, "_size") <= 0 || vm::Field<int>(points, "_size") <= 0) return;
        int index = vm::Field<int>(snap, "<SnappedIndex>k__BackingField"), alignment = vm::Field<int>(snap, "_fixPositionType");
        if (alignment < 0 || alignment > 2) return;
        vm::Call(view, "MoveScrollToFixPosition", {&alignment, &index});
    }
    inline VoidFn resizeOrig{};
    inline void Resize(void* scroll, void* method) {
        static bool moving = false;
        float before = 0;
        try { before = vm::Field<Box>(scroll, "_previousRect").width; } catch (const std::exception&) {}
        try { Respill(scroll); } catch (const std::exception& e) { Log::ErrorFmt("[Wide] spill: %s", e.what()); }
        resizeOrig(scroll, method);
        if (moving || !(before > 0)) return;
        moving = true;
        try { Recenter(scroll, before); } catch (const std::exception& e) { Log::ErrorFmt("[Wide] recenter: %s", e.what()); }
        moving = false;
    }

    // MARK: 라이브 준비 화면

    struct Task { void* source; int64_t token; };
    using ShowFn = Task (*)(void*, void*, void*, void*);
    inline ShowFn showOrig{};
    inline vm::GcRef loading;
    inline vm::V3 loadingScale{};
    inline bool fitted = false;

    /// 가로로 만든 곡 카드가 화면보다 넓으면 그만큼 줄인다. 넓은 화면으로 돌아오면 원래대로 둔다.
    inline void Fit() {
        auto view = loading.Get();
        if (!view) return;
        if (!vm::Alive(view) || !vm::Unbox<bool>(vm::Call(view, "get_isActiveAndEnabled"))) { loading.Set(); fitted = false; return; }
        auto root = vm::Field<void*>(view, "_liveInfoRootTransform");
        if (!vm::Alive(root)) return;
        auto parent = vm::Call(root, "get_parent");
        if (!vm::Alive(parent)) return;
        const auto scale = vm::Unbox<vm::V3>(vm::Call(root, "get_localScale"));
        if (!fitted) loadingScale = scale;
        const float room = vm::Unbox<Box>(vm::Call(parent, "get_rect")).width, card = vm::Unbox<Box>(vm::Call(root, "get_rect")).width * loadingScale.x;
        if (!(room > 0) || !(card > 0)) return;
        const float factor = MIN(1.f, room / card);
        vm::V3 next{loadingScale.x * factor, loadingScale.y * factor, loadingScale.z};
        if (next.x != scale.x || next.y != scale.y) vm::Call(root, "set_localScale", {&next});
        fitted = factor < 1.f;
    }
    inline Task Show(void* self, void* parameter, void* token, void* method) {
        auto task = showOrig(self, parameter, token, method);
        fitted = false;
        loading.Set(self);
        return task;
    }
    inline void FrameUpdate() {
        try { Fit(); } catch (const std::exception& e) { loading.Set(); Log::ErrorFmt("[Wide] live card: %s", e.what()); }
    }

    inline void Install(HookInstaller* installer) {
        auto hook = [&](const char* image, const char* ns, const char* cls, const char* name, int count, auto replacement, auto& original) {
            try { vm::InstallOne(installer, vm::Class(image, ns, cls), name, count, replacement, original); }
            catch (const std::exception& e) { Log::ErrorFmt("[Wide] %s: %s", name, e.what()); }
        };
        hook("quaunity-ui.Runtime.dll", "Qua.UI", "ListViewBase", "GetReusableCellCount", 0, Reserve, capacityOrig);
        hook("quaunity-ui.Runtime.dll", "Qua.UI", "QuaScrollRect", "OnRectTransformDimensionsChange", 0, Resize, resizeOrig);
        hook("Assembly-CSharp.dll", "Campus.InGame", "LiveLoading", "OnShowAsync", 2, Show, showOrig);
    }
}

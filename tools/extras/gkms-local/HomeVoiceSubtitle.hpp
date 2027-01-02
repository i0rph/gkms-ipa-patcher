// gkms-local(GPL-3.0)에서 가져와 필드가 있는지 확인하는 함수(Has)를 더하고 자막 파일을 읽는 폴더를 바꿨다. (2026-12-30)
#pragma once

#include "Il2cppUtils.hpp"
#include "Plugin.h"
#include "VoiceSubtitle.hpp"
#include "VoiceBubbleLayout.hpp"
#include "HomeVoiceBubblePng.hpp"
#include "config/Config.hpp"
#include "Log.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <utility>
#ifndef GKMS_WINDOWS
#include <unistd.h>
#endif

// Shared DMM/Android implementation: managed calls use runtime_invoke so value types never
// depend on ARM64 / Windows x64 structure-return conventions.
namespace GakumasLocal::HomeVoiceSubtitle {
    using String = UnityResolve::UnityType::String;
    struct V2 { float x, y; };
    struct V3 { float x, y, z; };
    struct Color { float r, g, b, a; };
    namespace Layout = VoiceSubtitle::Layout;
    using Rect = Layout::Rect;
    struct ArrayHeader { void* klass; void* monitor; void* bounds; uintptr_t length; };

    inline HookInstaller*& RuntimeInstaller() { static HookInstaller* installer = nullptr; return installer; }
    inline unsigned long CurrentThreadId() {
#ifdef GKMS_WINDOWS
        return static_cast<unsigned long>(GetCurrentThreadId());
#else
        return static_cast<unsigned long>(gettid());
#endif
    }

    inline void* Export(const char* name) {
        static std::mutex mutex;
        static std::unordered_map<std::string, void*> exports;
        std::lock_guard lock(mutex);
        auto found = exports.find(name);
        if (found != exports.end()) return found->second;
        auto installer = RuntimeInstaller();
        if (!installer) throw std::runtime_error("home voice runtime installer not bound");
        auto address = reinterpret_cast<void*>(installer->LookupSymbol(name));
        if (!address) throw std::runtime_error(std::string("IL2CPP export missing: ") + name);
        return exports.emplace(name, address).first->second;
    }

    template<class Return, class... Args> inline Return Api(const char* name, Args... args) {
        // Release the address-cache lock before calling into IL2CPP. Its managed
        // callbacks may reenter native hooks or request another IL2CPP export.
        auto function = reinterpret_cast<Return (*)(Args...)>(Export(name));
        return function(args...);
    }

    // The Unity 6 DMM and Android integration use pointer-sized GC handles. A uint32_t
    // truncates the native handle address before get_target/free dereference it.
    using GcHandle = uintptr_t;
    struct GcFunctions {
        GcHandle (*create)(void*, bool) = nullptr;
        void* (*target)(GcHandle) = nullptr;
        void (*release)(GcHandle) = nullptr;
    };
    inline GcFunctions& GcRuntime() { static GcFunctions functions; return functions; }
    inline void BindGcRuntime() {
        auto& functions = GcRuntime();
        functions.create = reinterpret_cast<decltype(functions.create)>(Export("il2cpp_gchandle_new"));
        functions.target = reinterpret_cast<decltype(functions.target)>(Export("il2cpp_gchandle_get_target"));
        functions.release = reinterpret_cast<decltype(functions.release)>(Export("il2cpp_gchandle_free"));
    }

    class GcRef {
        GcHandle handle = 0;
    public:
        GcRef() = default;
        GcRef(const GcRef&) = delete;
        GcRef& operator=(const GcRef&) = delete;
        GcRef(GcRef&& other) noexcept : handle(std::exchange(other.handle, 0)) {}
        GcRef& operator=(GcRef&& other) noexcept {
            std::swap(handle, other.handle); return *this;
        }
        ~GcRef() { Set(); }
        void* Get() const {
            return handle ? GcRuntime().target(handle) : nullptr;
        }
        void Set(void* object = nullptr) {
            if (object && handle && Get() == object) return;
            // Acquire the replacement before releasing the old reference.
            const GcHandle next = object ? GcRuntime().create(object, false) : 0;
            if (handle) GcRuntime().release(handle);
            handle = next;
        }
    };

    inline void* Class(const char* assembly, const char* ns, const char* name) {
        auto domain = Api<void*>("il2cpp_domain_get");
        auto targetAssembly = Api<void*>("il2cpp_domain_assembly_open", domain, assembly);
        if (!targetAssembly) throw std::runtime_error(std::string("assembly missing: ") + assembly);
        auto image = Api<void*>("il2cpp_assembly_get_image", targetAssembly);
        auto klass = Api<void*>("il2cpp_class_from_name", image, ns, name);
        if (!klass) throw std::runtime_error(std::string("class missing: ") + ns + "." + name);
        return klass;
    }

    inline void* Method(void* klass, const char* name, int count) {
        for (auto current = klass; current; current = Api<void*>("il2cpp_class_get_parent", current)) {
            if (auto method = Api<void*>("il2cpp_class_get_method_from_name", current, name, count))
                return method;
        }
        throw std::runtime_error(std::string("method missing: ") + name + "/" + std::to_string(count));
    }

    inline void* TypeArgumentMethod(void* klass, const char* name) {
        void* iterator = nullptr;
        while (auto method = Api<void*>("il2cpp_class_get_methods", klass, &iterator)) {
            if (std::string_view(Api<const char*>("il2cpp_method_get_name", method)) != name ||
                Api<uint32_t>("il2cpp_method_get_param_count", method) != 1) continue;
            auto parameter = Api<void*>("il2cpp_method_get_param", method, uint32_t(0));
            auto typeName = Api<char*>("il2cpp_type_get_name", parameter);
            const bool matches = typeName && std::string_view(typeName) == "System.Type";
            if (typeName) Api<void>("il2cpp_free", typeName);
            if (matches) return method;
        }
        throw std::runtime_error(std::string("method missing: ") + name + "(System.Type)");
    }

    inline void* Overload(void* klass, const char* name, std::initializer_list<const char*> types) {
        for (auto current = klass; current; current = Api<void*>("il2cpp_class_get_parent", current)) {
            void* iterator = nullptr;
            while (auto method = Api<void*>("il2cpp_class_get_methods", current, &iterator)) {
                if (std::string_view(Api<const char*>("il2cpp_method_get_name", method)) != name ||
                    Api<uint32_t>("il2cpp_method_get_param_count", method) != types.size() ||
                    Api<bool>("il2cpp_method_is_generic", method)) continue;
                bool matches = true; uint32_t index = 0;
                for (auto expected : types) {
                    auto parameter = Api<void*>("il2cpp_method_get_param", method, index++);
                    auto typeName = Api<char*>("il2cpp_type_get_name", parameter);
                    matches = matches && typeName && std::string_view(typeName) == expected;
                    if (typeName) Api<void>("il2cpp_free", typeName);
                }
                if (matches) return method;
            }
        }
        throw std::runtime_error(std::string("overload missing: ") + name);
    }

    inline void* Invoke(void* method, void* object, std::initializer_list<void*> parameters = {}) {
        void* exception = nullptr;
        auto result = Api<void*>("il2cpp_runtime_invoke", method, object,
            parameters.size() ? const_cast<void**>(parameters.begin()) : nullptr, &exception);
        if (exception) {
            auto klass = *static_cast<Il2cppUtils::Il2CppClassHead**>(exception);
            throw std::runtime_error(std::string("managed exception: ") + klass->namespaze + "." + klass->name);
        }
        return result;
    }

    // Only used by the main-thread UI tick. Hook callbacks use pre-resolved methods.
    inline void* Call(void* object, const char* name, std::initializer_list<void*> parameters = {}) {
        if (!object) throw std::runtime_error(std::string("null object: ") + name);
        auto klass = *static_cast<void**>(object);
        static std::map<std::tuple<void*, std::string, size_t>, void*> methods;
        auto key = std::make_tuple(klass, std::string(name), parameters.size());
        auto found = methods.find(key);
        if (found == methods.end()) found = methods.emplace(key, Method(klass, name, static_cast<int>(parameters.size()))).first;
        return Invoke(found->second, object, parameters);
    }

    template<class T> inline T Unbox(void* object) {
        if (!object) throw std::runtime_error("null boxed result");
        return *Api<T*>("il2cpp_object_unbox", object);
    }

    template<class T> inline T Field(void* object, const char* name) {
        if (!object) return T{};
        for (auto klass = *static_cast<void**>(object); klass; klass = Api<void*>("il2cpp_class_get_parent", klass)) {
            if (auto field = Api<void*>("il2cpp_class_get_field_from_name", klass, name)) {
                T value{};
                Api<void>("il2cpp_field_get_value", object, field, &value);
                return value;
            }
        }
        throw std::runtime_error(std::string("field missing: ") + name);
    }

    inline bool Has(void* object, const char* name) {
        for (auto klass = *static_cast<void**>(object); klass; klass = Api<void*>("il2cpp_class_get_parent", klass))
            if (Api<void*>("il2cpp_class_get_field_from_name", klass, name)) return true;
        return false;
    }

    inline void* Type(void* klass) {
        return Api<void*>("il2cpp_type_get_object", Api<void*>("il2cpp_class_get_type", klass));
    }
    inline String* Text(const std::string& value) {
        return Api<String*>("il2cpp_string_new", value.c_str());
    }
    inline void* Core(const char* name) { return Class("UnityEngine.CoreModule.dll", "UnityEngine", name); }
    inline void* Ui(const char* name) { return Class("UnityEngine.UI.dll", "UnityEngine.UI", name); }
    inline bool Alive(void* object) {
        if (!object) return false;
        static auto method = Method(Core("Object"), "IsNativeObjectAlive", 1);
        using IsAlive = bool (*)(void*, void*);
        return reinterpret_cast<IsAlive>(*static_cast<void**>(method))(object, method);
    }
    inline void Destroy(void* object) {
        if (Alive(object)) Invoke(Method(Core("Object"), "Destroy", 1), nullptr, {object});
    }

    // Internal slots, independent of the numeric HomePageType enum in DMM.
    inline constexpr int HomeSlot = 2;
    inline int PageSlot(std::string_view name) {
        if (name == "HomeStoryPageView" || name == "HomeStoryActor") return 0;
        if (name == "HomeIdolPageView" || name == "HomeIdolActor") return 1;
        if (name == "HomePageView" || name == "HomeTopActor") return HomeSlot;
        if (name == "HomePvpPageView" || name == "HomeContestActor") return 3;
        return -1;
    }
    inline int PageOf(void* object) {
        return object ? PageSlot(Api<const char*>("il2cpp_class_get_name", *static_cast<void**>(object))) : -1;
    }
    inline float RebaseY(Rect parent, Rect content, float y) {
        return content.y + (y - parent.y) * content.height / parent.height;
    }
    inline float ButtonTop(Rect parent, Rect button, V2 anchorMin, V2 anchorMax, V2 pivot, V2 position) {
        const float anchorY = anchorMin.y + (anchorMax.y - anchorMin.y) * pivot.y;
        return parent.y + parent.height * anchorY + position.y + button.y + button.height;
    }
    inline float TextBubbleWidth(float textWidth, float horizontalPadding, float minimum, float maximum) {
        return std::clamp(std::ceil(textWidth + horizontalPadding), minimum, maximum);
    }
    inline Rect DialogueBox(float left, float levelBottom, float switcherTop, float width,
        float textHeight, float fontSize, float verticalPadding) {
        const float height = std::ceil((std::max)(fontSize, textHeight) + verticalPadding);
        return {left, (levelBottom + switcherTop - height) * 0.5f, width, height};
    }

    // The bubble can be parented and positioned by any scene adapter.
    struct Bubble {
        GcRef glassImage, glassBlur;
        int glassChecks = 0;
        void CheckGlass();
        float minBubbleWidth = 424, bubbleWidth = 520;
        float currentBubbleWidth = 424;
        float fontSize = 32, textHeight = 0;
        V2 textPadding{40, 40};
        GcRef nativeTemplate, root, label, bubble, opacity;
        float lastOpacity = -1.f;
        Rect positionedBox{};
        V2 positionedOrigin{};
        bool hasPosition = false;
        std::string caption;
        float measuredWidth = 0;

        void SetCaption(const std::string& text) {
            caption = text;
            measuredWidth = 0;
        }

        void SetVisible(bool visible) {
            if (Alive(root.Get())) Call(root.Get(), "SetActive", {&visible});
        }

        void Release() {
            SetVisible(false);
            Destroy(root.Get());
            root.Set(); label.Set(); bubble.Set(); opacity.Set();
            glassImage.Set(); glassBlur.Set(); glassChecks = 0;
            lastOpacity = -1.f;
            hasPosition = false;
            caption.clear();
            measuredWidth = 0;
        }

        void SetMessage(const std::string& subtitle) {
            SetVisible(true);
            bool isUser = false;
            Call(bubble.Get(), "SetMessage", {Text(subtitle), &isUser});
            Call(Field<void*>(bubble.Get(), "_messageText"), "CompleteAnimation");
        }
    };

    struct HomeScene final : VoiceSubtitle::Scene, Bubble {
        bool buildDeferred = false;
        bool shown = false;
        int page = HomeSlot;
        float leftOffset = 40;
        std::array<GcRef, 4> views, actors;
        GcRef levelTransform, switcherTransform, headerCanvas, contentCanvas;
        GcRef headerFade;
        std::chrono::steady_clock::time_point nextLayoutLookup{};
        void* getActor = nullptr;
        void* getCurrentPage = nullptr;

        bool Enabled() const override { return Layout::Enabled(Layout::Page::Home); }
        bool Accepts(std::string_view, void* actor) const override {
            return !actor || actors[page].Get() == actor;
        }
        bool Prepare() override;
        float FollowFade() override;
        bool Display(const std::string& subtitle) override;
        void Reposition() override;
        void Hide() override { SetVisible(false); }
        void ReleaseLayout() {
            Release();
            levelTransform.Set(); switcherTransform.Set(); headerFade.Set();
            headerCanvas.Set(); contentCanvas.Set();
            nextLayoutLookup = {};
        }
    };

    // Keep native state alive until process exit; avoid Unity calls from DLL CRT teardown.
    inline HomeScene& Data() { static auto scene = new HomeScene; return *scene; }
    inline VoiceSubtitle::Playback<GcRef>& Playback() {
        static auto playback = new VoiceSubtitle::Playback<GcRef>;
        return *playback;
    }
    inline void* isEndOrStop = nullptr;
    inline std::atomic<bool> listening{false};

    enum class EventKind { ViewReady, ActorReady, PageShown, PageHidden, ScreenDestroyed, UiHidden, UiRestored,
                           Played, Stopped, DialogueStarted, DialogueStopped, ScheduleTapped };
    struct Event {
        EventKind kind;
        GcRef object, actor;
        std::chrono::steady_clock::time_point time = std::chrono::steady_clock::now();
        std::string cue;
        int page;
        explicit Event(EventKind value, void* instance = nullptr, void* boundActor = nullptr, std::string id = {}, int slot = -1)
            : kind(value), cue(std::move(id)), page(slot) { object.Set(instance); actor.Set(boundActor); }
    };
    struct Mailbox {
        std::mutex mutex;
        std::deque<Event> events;
        std::atomic<bool> queued{false};
        std::atomic<unsigned long> mainThread{0};
    };
    inline Mailbox& Inbox() { static auto mailbox = new Mailbox; return *mailbox; }
    inline void Post(Event event) {
        if (!listening.load(std::memory_order_acquire)) return;
        auto& mailbox = Inbox();
        // Only native event moves under this lock. No IL2CPP, Unity or logs.
        std::lock_guard lock(mailbox.mutex); mailbox.events.emplace_back(std::move(event));
        mailbox.queued.store(true, std::memory_order_release);
    }
    inline std::deque<Event> TakeEvents() {
        std::deque<Event> events; auto& mailbox = Inbox();
        { std::lock_guard lock(mailbox.mutex); events.swap(mailbox.events); mailbox.queued.store(false, std::memory_order_release); }
        return events;
    }
    inline thread_local bool inTick = false;

    inline void NativeDialogue(void* owner, bool started) {
        if (owner && listening.load(std::memory_order_acquire))
            Post(Event(started ? EventKind::DialogueStarted : EventKind::DialogueStopped, owner));
    }

    inline float HomeScene::FollowFade() {
        if (!Alive(root.Get()) || !Alive(opacity.Get()) || !Alive(headerFade.Get())) return -1;
        float alpha = Unbox<float>(Call(headerFade.Get(), "get_alpha"));
        alpha = std::isfinite(alpha) ? std::clamp(alpha, 0.0f, 1.0f) : 0.0f;
        if (alpha != lastOpacity) {
            Call(opacity.Get(), "set_alpha", {&alpha});
            lastOpacity = alpha;
        }
        return alpha;
    }

    inline void* NewObject(const char* name, void* parent) {
        auto objectClass = Core("GameObject");
        auto array = Api<ArrayHeader*>("il2cpp_array_new", Class("mscorlib.dll", "System", "Type"), uintptr_t(1));
        GcRef arrayRef; arrayRef.Set(array);
        auto slot = reinterpret_cast<void**>(array + 1);
        Api<void>("il2cpp_gc_wbarrier_set_field", array, slot, Type(Core("RectTransform")));
        auto object = Api<void*>("il2cpp_object_new", objectClass);
        GcRef objectRef; objectRef.Set(object);
        try {
            Invoke(Method(objectClass, ".ctor", 2), object, {Text(name), array});
            bool active = false, worldPositionStays = false;
            Call(object, "SetActive", {&active});
            auto transform = Call(object, "get_transform");
            Call(transform, "SetParent", {parent, &worldPositionStays});
            V3 scale{1, 1, 1}; Call(transform, "set_localScale", {&scale});
            auto parentObject = Call(parent, "get_gameObject");
            int layer = Unbox<int>(Call(parentObject, "get_layer"));
            Call(object, "set_layer", {&layer});
        } catch (...) { objectRef.Set(); arrayRef.Set(); throw; }
        objectRef.Set(); arrayRef.Set();
        return object;
    }

    inline void* Add(void* object, void* klass) {
        // AddComponent(string) also has one parameter; match System.Type explicitly.
        static auto method = TypeArgumentMethod(Core("GameObject"), "AddComponent");
        return Invoke(method, object, {Type(klass)});
    }
    inline void Stretch(void* object, V2 inset = {0, 0}) {
        auto transform = Call(object, "get_transform");
        V2 zero{0, 0}, one{1, 1}, center{0.5f, 0.5f}, delta{-inset.x, -inset.y}; V3 scale{1, 1, 1};
        Call(transform, "set_anchorMin", {&zero}); Call(transform, "set_anchorMax", {&one});
        Call(transform, "set_pivot", {&center}); Call(transform, "set_sizeDelta", {&delta});
        Call(transform, "set_anchoredPosition", {&zero}); Call(transform, "set_localScale", {&scale});
    }
    inline void* ChildObject(void* transform, const char* path) {
        auto child = Call(transform, "Find", {Text(path)});
        return Alive(child) ? Call(child, "get_gameObject") : nullptr;
    }
    inline void* ChildComponent(void* object, void* klass) {
        bool includeInactive = true;
        return Invoke(Overload(Core("GameObject"), "GetComponentInChildren", {"System.Type", "System.Boolean"}),
            object, {Type(klass), &includeInactive});
    }
    inline void* MakeBubbleSprite(void* texture, void* original) {
        struct Bounds { float x, y, width, height; };
        struct Insets { float left, bottom, right, top; };
        auto source = Unbox<Bounds>(Call(original, "get_rect"));
        float w = float(Unbox<int>(Call(texture, "get_width")));
        float h = float(Unbox<int>(Call(texture, "get_height")));
        if (w <= 0 || h <= 0 || source.width <= 0 || source.height <= 0) return nullptr;
        Bounds rect{0, 0, w, h};
        V2 pivot{0.5f, 0.5f};
        auto border = Unbox<Insets>(Call(original, "get_border"));
        float sx = w / source.width, sy = h / source.height;
        border.left *= sx; border.right *= sx;
        border.bottom *= sy; border.top *= sy;
        float ppu = Unbox<float>(Call(original, "get_pixelsPerUnit")) * (std::min)(sx, sy);
        unsigned extrude = 0;
        int mesh = 0;
        static auto create = Overload(Core("Sprite"), "Create", {
            "UnityEngine.Texture2D", "UnityEngine.Rect", "UnityEngine.Vector2", "System.Single",
            "System.UInt32", "UnityEngine.SpriteMeshType", "UnityEngine.Vector4"});
        return Invoke(create, nullptr, {texture, &rect, &pivot, &ppu, &extrude, &mesh, &border});
    }

    template<size_t N>
    inline void LoadBubbleTexture(GcRef& texture, const unsigned char (&png)[N]) {
        auto bytes = Api<ArrayHeader*>("il2cpp_array_new", Class("mscorlib.dll", "System", "Byte"), uintptr_t(N));
        if (!bytes) throw std::runtime_error("Bubble PNG allocation failed");
        GcRef keepBytes;
        keepBytes.Set(bytes);
        std::copy_n(png, N, reinterpret_cast<unsigned char*>(bytes + 1));
        auto klass = Core("Texture2D");
        texture.Set(Api<void*>("il2cpp_object_new", klass));
        int width = 2, height = 2;
        Invoke(Overload(klass, ".ctor", {"System.Int32", "System.Int32"}), texture.Get(), {&width, &height});
        auto conversion = Class("UnityEngine.ImageConversionModule.dll", "UnityEngine", "ImageConversion");
        auto load = Overload(conversion, "LoadImage", {"UnityEngine.Texture2D", "System.Byte[]", "System.Boolean"});
        bool markNonReadable = false;
        if (!Unbox<bool>(Invoke(load, nullptr, {texture.Get(), bytes, &markNonReadable})))
            throw std::runtime_error("Embedded bubble PNG decode failed");
    }

    inline bool SelectBubbleSprites(void*& background, void*& frame) {
        try {
            struct Pair { GcRef bg, edge; };
            static auto cache = new Pair;
            if (!Alive(cache->bg.Get()) || !Alive(cache->edge.Get())) {
                GcRef a, b;
                LoadBubbleTexture(a, HomeVoiceBubblePng::Background);
                LoadBubbleTexture(b, HomeVoiceBubblePng::Frame);
                Pair next;
                next.bg.Set(MakeBubbleSprite(a.Get(), background));
                next.edge.Set(MakeBubbleSprite(b.Get(), frame));
                if (!Alive(next.bg.Get()) || !Alive(next.edge.Get()))
                    throw std::runtime_error("Sprite creation failed");
                *cache = std::move(next);
            }
            background = cache->bg.Get();
            frame = cache->edge.Get();
            return true;
        } catch (const std::exception&) {
            return false;
        }
    }

    inline std::string GlassName(void* object) {
        if (!Alive(object)) return "<none>";
        auto name = static_cast<String*>(Call(object, "get_name"));
        return name ? name->ToString() : "<unnamed>";
    }

    inline void GlassFallback(void* image, void* blur) {
        bool off = false;
        if (Alive(blur)) Call(blur, "set_enabled", {&off});
        // The original Image is now only a mask. Hide it without hiding its PNG children.
        Color clear{1, 1, 1, 0};
        Call(image, "set_color", {&clear});
    }

    inline void Bubble::CheckGlass() {
        // The root starts at alpha zero. Wait for visible canvas updates before
        // checking the native component's registration and rendered material.
        if (!glassChecks || lastOpacity == 0.f) return;
        auto image = glassImage.Get(), blur = glassBlur.Get();
        try {
            if (!Alive(image)) { glassChecks = 0; return; }
            if (!Alive(blur)) { glassChecks = 0; GlassFallback(image, nullptr); return; }
            if (!Unbox<bool>(Call(image, "get_isActiveAndEnabled"))) return;
            if (--glassChecks) return;
            bool enabled = Unbox<bool>(Call(blur, "get_isActiveAndEnabled"));
            bool registered = true;
            try { registered = Field<bool>(blur, "_isBlurEnabled"); }
            catch (const std::exception&) { /* Check the rendered shader below. */ }
            auto material = Call(image, "get_materialForRendering");
            auto shader = Alive(material) ? Call(material, "get_shader") : nullptr;
            auto shaderName = GlassName(shader);
            if (!enabled || !registered || !Alive(shader) || shaderName == "UI/Default") {
                GlassFallback(image, blur);
                return;
            }
        } catch (const std::exception&) {
            glassChecks = 0;
            try { if (Alive(image)) GlassFallback(image, blur); } catch (...) {}
        }
    }
    inline void RoundedBackground(Bubble& state, void* animationTransform) {
        // DMM's ResourceManager maps "commonatlas" to CommonAtlas. SpriteAtlas
        // belongs to CoreModule in this build, as verified in its metadata.
        auto atlas = Invoke(Overload(Core("Resources"), "Load", {"System.String", "System.Type"}), nullptr,
            {Text("commonatlas"), Type(Class("UnityEngine.CoreModule.dll", "UnityEngine.U2D", "SpriteAtlas"))});
        if (!Alive(atlas)) throw std::runtime_error("native CommonAtlas resource missing");
        GcRef atlasRef; atlasRef.Set(atlas);
        auto background = Call(atlas, "GetSprite", {Text("bg_round_r32_64px")});
        if (!Alive(background)) throw std::runtime_error("native rounded dialogue background missing");
        GcRef backgroundRef; backgroundRef.Set(background);
        auto frame = Call(atlas, "GetSprite", {Text("frame_round_r32_b4_64px")});
        if (!Alive(frame)) throw std::runtime_error("native rounded dialogue frame missing");
        GcRef frameRef; frameRef.Set(frame);
        auto backgroundObject = ChildObject(animationTransform, "Message Background/Vertical/Message Image");
        if (!Alive(backgroundObject)) throw std::runtime_error("native dialogue background object missing");
        auto frameObject = ChildObject(Call(backgroundObject, "get_transform"), "frame");
        if (!Alive(frameObject)) throw std::runtime_error("native dialogue frame object missing");
        auto backgroundImage = ChildComponent(backgroundObject, Ui("Image"));
        auto frameImage = ChildComponent(frameObject, Ui("Image"));
        if (!Alive(backgroundImage) || !Alive(frameImage)) throw std::runtime_error("native dialogue background/frame Image missing");
        // Only the cloned ADV background may retain its original blur material.
        bool disabled = false;
        for (const char* effectName : {"LinearGradientGlass", "LinearGradient"}) {
            auto effect = ChildComponent(backgroundObject, Class("campus-submodule.Runtime.dll", "Campus.Common", effectName));
            if (Alive(effect)) Call(effect, "set_enabled", {&disabled});
        }
        auto material = Invoke(Method(Ui("Graphic"), "get_defaultGraphicMaterial", 0), nullptr);
        if (!Alive(material)) throw std::runtime_error("default native UI material missing");
        Color white{1, 1, 1, 1};
        Call(frameImage, "set_material", {material});
        Call(frameImage, "set_color", {&white});
        Call(backgroundImage, "set_color", {&white});
        bool custom = SelectBubbleSprites(background, frame);
        void* blur = nullptr;
        void* overlay = nullptr;
        try {
            auto klass = Class("campus-submodule.Runtime.dll", "Campus.Common", "BackgroundBlur");
            blur = Invoke(TypeArgumentMethod(Core("GameObject"), "GetComponent"), backgroundObject, {Type(klass)});
            if (custom && Alive(blur)) {
                bool on = true;
                Call(blur, "set_enabled", {&disabled});
                // Leave the native rounded mask on the ADV Image. Draw the PNG
                // in a separate first child, before the existing frame.
                overlay = NewObject("HomeVoiceGlassPNG", Call(backgroundObject, "get_transform"));
                Stretch(overlay);
                Call(Call(overlay, "get_transform"), "SetAsFirstSibling");
                auto png = Add(overlay, Ui("Image"));
                Call(png, "set_raycastTarget", {&disabled});
                Call(png, "set_material", {material});
                Call(png, "set_color", {&white});
                Call(png, "set_sprite", {background});
                int slice = 1, neutral = 0;
                Call(png, "set_type", {&slice});
                float zero = 0.f;
                Call(blur, "set_Brightness", {&neutral});
                Call(blur, "set_SourceOpacity", {&zero});
                Call(blur, "set_MixWhiteAmout", {&zero});
                // UIBase BACKGROUND_BLUR weights _BlurTex by smoothstep(0, softness, alpha).
                // Configure only this clone before OnEnable builds its rendering material.
                auto field = Api<void*>("il2cpp_class_get_field_from_name",
                    *static_cast<void**>(blur), "_alphaSoftness");
                if (!field) throw std::runtime_error("BackgroundBlur softness unavailable");
                float softness = 1.f;
                Api<void>("il2cpp_field_set_value", blur, field, &softness);
                if (Field<float>(blur, "_alphaSoftness") != softness)
                    throw std::runtime_error("BackgroundBlur softness write failed");
                // Inverse smoothstep(0.35) for the opaque center of the rounded mask.
                Color mask{1, 1, 1, 0.3986103f};
                Call(backgroundImage, "set_color", {&mask});
                Call(blur, "set_enabled", {&on});
                Call(overlay, "SetActive", {&on});
                state.glassImage.Set(backgroundImage);
                state.glassBlur.Set(blur);
                background = backgroundRef.Get();
                state.glassChecks = 4;
            } else {
                if (Alive(blur)) Call(blur, "set_enabled", {&disabled});
                Call(backgroundImage, "set_material", {material});
            }
        } catch (const std::exception&) {
            if (overlay) Destroy(overlay);
            if (Alive(blur)) Call(blur, "set_enabled", {&disabled});
            Call(backgroundImage, "set_color", {&white});
            Call(backgroundImage, "set_material", {material});
        }
        int sliced = 1; // UnityEngine.UI.Image.Type.Sliced; retain native borders.
        Call(backgroundImage, "set_overrideSprite", {nullptr});
        Call(backgroundImage, "set_sprite", {background});
        Call(backgroundImage, "set_type", {&sliced});
        Call(frameImage, "set_overrideSprite", {nullptr});
        Call(frameImage, "set_sprite", {frame});
        Call(frameImage, "set_type", {&sliced});
    }
    inline void* ContentParent(void* home) {
        // HomePage / Pages / UIContentArea. This shared parent receives the
        // game's safe-area/aspect adaptation, without the Pages animations.
        for (auto transform = Call(home, "get_transform"); transform; transform = Call(transform, "get_parent")) {
            auto name = static_cast<String*>(Call(transform, "get_name"));
            if (name && name->ToString() == "UIContentArea") return transform;
        }
        throw std::runtime_error("HomeTopScreen UIContentArea not found");
    }
    inline void* RootCanvas(void* transform) {
        static auto canvasClass = Class("UnityEngine.UIModule.dll", "UnityEngine", "Canvas");
        static auto getComponent = TypeArgumentMethod(Core("GameObject"), "GetComponent");
        for (auto current = transform; Alive(current); current = Call(current, "get_parent")) {
            auto canvas = Invoke(getComponent, Call(current, "get_gameObject"), {Type(canvasClass)});
            if (Alive(canvas)) return Call(canvas, "get_rootCanvas");
        }
        return nullptr;
    }
    inline void* FindLevelTransform() {
        // Search scene components, not prefab assets. OutGameHeader has its own
        // canvas; do not assume its world coordinates match ScreenCanvas.
        static auto find = Overload(Core("Object"), "FindObjectsOfType", {"System.Type", "System.Boolean"});
        static auto levelClass = Class("Assembly-CSharp.dll", "Campus.Common", "ProduceLevelButtonView");
        bool includeInactive = false;
        auto array = static_cast<ArrayHeader*>(Invoke(find, nullptr, {Type(levelClass), &includeInactive}));
        if (!array) return nullptr;
        GcRef arrayRef; arrayRef.Set(array);
        auto entries = reinterpret_cast<void**>(array + 1);
        for (uintptr_t i = 0; i < array->length; ++i) {
            if (!Alive(entries[i])) continue;
            auto transform = Call(entries[i], "get_transform");
            for (auto current = transform; Alive(current); current = Call(current, "get_parent")) {
                auto name = static_cast<String*>(Call(current, "get_name"));
                if (name && name->ToString().find("OutGameHeader") != std::string::npos) return transform;
            }
        }
        return nullptr;
    }
    inline bool BindLayout(HomeScene& state, void* parent, void* home) {
        if (Alive(state.levelTransform.Get()) && Alive(state.switcherTransform.Get()) &&
            Alive(state.headerCanvas.Get()) && Alive(state.contentCanvas.Get()) && Alive(state.headerFade.Get())) return true;
        auto now = std::chrono::steady_clock::now();
        if (now < state.nextLayoutLookup) return false;
        state.nextLayoutLookup = now + std::chrono::milliseconds(250);
        auto switcher = ChildObject(Call(home, "get_transform"), "PageRoot/ContentRoot/LeftRoot/CharacterSwitcherRoot");
        auto level = FindLevelTransform();
        if (!Alive(level) || !Alive(switcher)) return false;
        auto headerCanvas = RootCanvas(level), contentCanvas = RootCanvas(parent);
        if (!Alive(headerCanvas) || !Alive(contentCanvas)) return false;
        // All four tabs share OutGameHeaderView.ToggleContent's native fade.
        // Bind its actual serialized CanvasGroup, not the PLv button's own group.
        static auto headerClass = Class("Assembly-CSharp.dll", "Campus.OutGame", "OutGameHeaderView");
        static auto getComponent = TypeArgumentMethod(Core("GameObject"), "GetComponent");
        void* headerFade = nullptr;
        for (auto current = level; Alive(current); current = Call(current, "get_parent")) {
            auto header = Invoke(getComponent, Call(current, "get_gameObject"), {Type(headerClass)});
            if (Alive(header)) { headerFade = Field<void*>(header, "_contentFade"); break; }
        }
        if (!Alive(headerFade)) return false;
        state.levelTransform.Set(level); state.switcherTransform.Set(Call(switcher, "get_transform"));
        state.headerCanvas.Set(headerCanvas); state.contentCanvas.Set(contentCanvas);
        state.headerFade.Set(headerFade);
        return true;
    }
    inline bool CanvasCamera(void* canvas, void*& camera) {
        camera = nullptr;
        if (Unbox<int>(Call(canvas, "get_renderMode")) == 0) return true;
        camera = Call(canvas, "get_worldCamera");
        return Alive(camera);
    }
    inline bool ScreenToContent(void* contentCanvas, void* parent, V2 screen, V2& local) {
        void* targetCamera = nullptr;
        if (!CanvasCamera(contentCanvas, targetCamera)) return false;
        static auto utility = Class("UnityEngine.UIModule.dll", "UnityEngine", "RectTransformUtility");
        static auto toLocal = Method(utility, "ScreenPointToLocalPointInRectangle", 4);
        return Unbox<bool>(Invoke(toLocal, nullptr, {parent, &screen, targetCamera, &local}));
    }
    inline bool CanvasPoint(void* sourceCanvas, void* contentCanvas, void* source, V3 point, void* parent, V2& local) {
        void* sourceCamera = nullptr;
        if (!CanvasCamera(sourceCanvas, sourceCamera)) return false;
        auto world = Unbox<V3>(Call(source, "TransformPoint", {&point}));
        static auto utility = Class("UnityEngine.UIModule.dll", "UnityEngine", "RectTransformUtility");
        static auto toScreen = Method(utility, "WorldToScreenPoint", 2);
        auto screen = Unbox<V2>(Invoke(toScreen, nullptr, {sourceCamera, &world}));
        return ScreenToContent(contentCanvas, parent, screen, local);
    }
    inline bool PlaceBubble(Bubble& state, void* transform, Rect content, Rect box) {
        if (!content.Valid() || !box.Valid() || box.width > content.width || box.height > content.height) return false;
        box.x = std::clamp(box.x, content.x, content.Right() - box.width);
        box.y = std::clamp(box.y, content.y, content.Top() - box.height);
        if (state.hasPosition && content.x == state.positionedOrigin.x && content.y == state.positionedOrigin.y &&
            std::abs(box.x - state.positionedBox.x) < 0.01f &&
            std::abs(box.y - state.positionedBox.y) < 0.01f && box.width == state.positionedBox.width &&
            box.height == state.positionedBox.height) return true;
        V2 anchor{0, 0}, pivot{0, 0.5f}, size{box.width, box.height};
        V2 position{box.x - content.x, box.y + box.height * 0.5f - content.y};
        Call(transform, "set_anchorMin", {&anchor}); Call(transform, "set_anchorMax", {&anchor});
        Call(transform, "set_pivot", {&pivot}); Call(transform, "set_sizeDelta", {&size});
        Call(transform, "set_anchoredPosition", {&position});
        state.positionedBox = box; state.positionedOrigin = {content.x, content.y}; state.hasPosition = true;
        return true;
    }
    inline bool MeasureSubtitle(Bubble& state, float available) {
        if (!std::isfinite(available) || available <= state.textPadding.x) return false;
        const float limit = (std::min)(available, state.bubbleWidth);
        if (state.measuredWidth == limit) return true;
        const auto& subtitle = state.caption;
        float unlimited = std::numeric_limits<float>::infinity();
        // Natural width uses the longest explicit line, measured in the game's
        // actual font. Mixed full/half-width text is not estimated by character count.
        auto natural = Unbox<V2>(Call(state.label.Get(), "GetPreferredValues", {Text(subtitle), &unlimited, &unlimited}));
        if (!std::isfinite(natural.x) || natural.x < 0) throw std::runtime_error("invalid preferred subtitle width");
        state.currentBubbleWidth = TextBubbleWidth(natural.x, state.textPadding.x, (std::min)(state.minBubbleWidth, limit), limit);
        float width = state.currentBubbleWidth - state.textPadding.x;
        if (width <= 0) throw std::runtime_error("subtitle padding exceeds its available width");
        float height = std::numeric_limits<float>::infinity();
        // Measure height again at the final body width, preserving explicit
        // newlines and automatically wrapping when the maximum width is reached.
        auto preferred = Unbox<V2>(Call(state.label.Get(), "GetPreferredValues", {Text(subtitle), &width, &height}));
        if (!std::isfinite(preferred.y) || preferred.y < 0) throw std::runtime_error("invalid preferred subtitle height");
        state.textHeight = preferred.y;
        state.measuredWidth = limit;
        return true;
    }
    inline bool HeaderPoint(HomeScene& state, void* source, V3 point, void* parent, V2& local) {
        return CanvasPoint(state.headerCanvas.Get(), state.contentCanvas.Get(), source, point, parent, local);
    }
    inline bool PositionBubble(HomeScene& state) {
        auto transform = Call(state.root.Get(), "get_transform");
        auto parent = Call(transform, "get_parent");
        auto home = state.views[HomeSlot].Get();
        if (!Alive(home) || !BindLayout(state, parent, home)) return false;
        auto content = Unbox<Rect>(Call(parent, "get_rect"));
        auto level = state.levelTransform.Get(), switcher = state.switcherTransform.Get();
        auto switcherParent = Unbox<Rect>(Call(Call(switcher, "get_parent"), "get_rect"));
        auto levelRect = Unbox<Rect>(Call(level, "get_rect"));
        auto headerRoot = Call(level, "get_parent");
        auto headerRect = Unbox<Rect>(Call(headerRoot, "get_rect"));
        auto switcherRect = Unbox<Rect>(Call(switcher, "get_rect"));
        if (content.width <= 0 || content.height <= 0 || switcherParent.height <= 0 ||
            headerRect.width <= 0 || levelRect.height <= 0 || switcherRect.height <= 0) return false;
        V2 levelBottom{}, headerLeft{};
        if (!HeaderPoint(state, level, {levelRect.x, levelRect.y, 0}, parent, levelBottom) ||
            !HeaderPoint(state, headerRoot, {headerRect.x + state.leftOffset, headerRect.y + headerRect.height, 0}, parent, headerLeft))
            return false;
        auto anchorMin = Unbox<V2>(Call(switcher, "get_anchorMin"));
        auto anchorMax = Unbox<V2>(Call(switcher, "get_anchorMax"));
        auto switcherPivot = Unbox<V2>(Call(switcher, "get_pivot"));
        auto switcherPosition = Unbox<V2>(Call(switcher, "get_anchoredPosition"));
        // Verified HomePage/PageRoot/ContentRoot/LeftRoot all fill the adapted
        // content rect. Read the button's own layout and rebase its parent rect,
        // excluding ancestor slide/scale animations even while Home is hidden.
        const float switcherTop = RebaseY(switcherParent, content,
            ButtonTop(switcherParent, switcherRect, anchorMin, anchorMax, switcherPivot, switcherPosition));
        if (!MeasureSubtitle(state, content.Right() - headerLeft.x)) return false;
        auto box = DialogueBox(headerLeft.x, levelBottom.y, switcherTop, state.currentBubbleWidth,
            state.textHeight, state.fontSize, state.textPadding.y);
        return PlaceBubble(state, transform, content, box);
    }

    inline void DiscoverTemplate(Bubble& state) {
        if (Alive(state.nativeTemplate.Get())) return;
        // DMM ResourceManager maps "verticaladv" to VerticalAdv. Its presenter
        // references a VerticalADVEngine prefab containing MessageContainer.
        // Loading these assets does not instantiate or start the story engine.
        auto resources = Core("Resources");
        auto prefab = Invoke(Overload(resources, "Load", {"System.String", "System.Type"}), nullptr,
            {Text("verticaladv"), Type(Core("GameObject"))});
        if (!Alive(prefab)) throw std::runtime_error("native verticaladv resource missing");
        GcRef prefabRef; prefabRef.Set(prefab);
        auto presenter = ChildComponent(prefab, Class("Assembly-CSharp.dll", "Campus.Common", "VerticalAdvPresenter"));
        if (!Alive(presenter)) throw std::runtime_error("native VerticalAdvPresenter missing");
        auto engine = Field<void*>(presenter, "_enginePrefab");
        if (!Alive(engine)) throw std::runtime_error("native VerticalADVEngine prefab missing");
        auto candidate = ChildComponent(Call(engine, "get_gameObject"), Class("ADV.Runtime.dll", "Campus.ADV", "MessageContainer"));
        if (!Alive(candidate)) throw std::runtime_error("native dialogue MessageContainer missing, including inactive children");
        state.nativeTemplate.Set(candidate);
    }

    inline void BuildBubble(Bubble& state, void* parent) {
        DiscoverTemplate(state);
        auto source = Call(state.nativeTemplate.Get(), "get_gameObject");
        if (!Alive(source)) throw std::runtime_error("native dialogue display tree missing");
        auto root = NewObject("HomeVoiceSubtitleRoot", parent); state.root.Set(root);
        auto rootTransform = Call(root, "get_transform"); Call(rootTransform, "SetAsLastSibling");
        bool yes = true, no = false;
        auto layoutElement = Add(root, Ui("LayoutElement")); Call(layoutElement, "set_ignoreLayout", {&yes});
        auto group = Add(root, Class("UnityEngine.UIModule.dll", "UnityEngine", "CanvasGroup"));
        state.opacity.Set(group);
        Call(group, "set_blocksRaycasts", {&no}); Call(group, "set_interactable", {&no});
        // Let the original dialogue's TMP/Ruby Awake finish before adjusting text.
        float opacity = 0; Call(group, "set_alpha", {&opacity}); Call(root, "SetActive", {&yes});
        // Copy only the native MessageContainer and its display children.
        // The ADV engine and presenter remain uninstantiated prefab assets.
        auto instantiate = Overload(Core("Object"), "Instantiate", {"UnityEngine.Object", "UnityEngine.Transform", "System.Boolean"});
        auto bubble = Invoke(instantiate, nullptr, {source, rootTransform, &no});
        Call(bubble, "set_name", {Text("HomeVoiceNativeDialogueBubble")});
        auto dialogue = ChildComponent(bubble, *static_cast<void**>(state.nativeTemplate.Get()));
        if (!Alive(dialogue)) throw std::runtime_error("cloned dialogue MessageContainer missing");
        state.bubble.Set(dialogue); Call(dialogue, "Show");
        auto bubbleTransform = Call(bubble, "get_transform");
        auto message = Field<void*>(dialogue, "_messageText");
        if (!Alive(message)) throw std::runtime_error("cloned dialogue MessageText missing");
        auto label = Call(message, "get_TargetTMP");
        if (!Alive(label)) throw std::runtime_error("native dialogue body TMP missing");
        state.label.Set(label);
        // Retain the story dialogue's font and text colour. The rounded native
        // background/frame use a plain white UI material. No arrow is added.
        Call(label, "set_enableAutoSizing", {&no}); Call(label, "set_fontSize", {&state.fontSize});
        Call(label, "set_enableWordWrapping", {&yes}); int overflow = 0; Call(label, "set_overflowMode", {&overflow});
        Call(label, "set_richText", {&no}); Call(label, "set_raycastTarget", {&no});
        // DMM TMPro.TextAlignmentOptions.Left = 513: horizontal Left, vertical Middle.
        int leftMiddle = 513; Call(label, "set_alignment", {&leftMiddle});
        Stretch(bubble);
        auto animationRoot = ChildObject(bubbleTransform, "Animation Root");
        if (!Alive(animationRoot)) throw std::runtime_error("native dialogue Animation Root missing");
        Stretch(animationRoot);
        auto animationTransform = Call(animationRoot, "get_transform");
        for (const char* path : {"Message Background", "Message Background/Vertical", "Message Background/Vertical/Message Image"}) {
            auto child = ChildObject(animationTransform, path);
            if (!Alive(child)) throw std::runtime_error(std::string("native dialogue display child missing: ") + path);
            Stretch(child);
        }
        RoundedBackground(state, animationTransform);
        for (const char* path : {"Speaker Image", "Name Container", "Message Background/Vertical/Break Icon Container"}) {
            auto child = ChildObject(animationTransform, path); if (Alive(child)) Call(child, "SetActive", {&no});
        }
        Stretch(Call(label, "get_gameObject"), state.textPadding);
        auto groups = static_cast<ArrayHeader*>(Invoke(Overload(Core("GameObject"), "GetComponentsInChildren", {"System.Type", "System.Boolean"}),
            bubble, {Type(Class("UnityEngine.UIModule.dll", "UnityEngine", "CanvasGroup")), &yes}));
        if (!groups || groups->length > 32) throw std::runtime_error("invalid native canvas group array");
        auto entries = reinterpret_cast<void**>(groups + 1); float visible = 1;
        for (uintptr_t i = 0; i < groups->length; ++i) {
            Call(entries[i], "set_alpha", {&visible}); Call(entries[i], "set_interactable", {&no}); Call(entries[i], "set_blocksRaycasts", {&no});
        }
        Call(bubble, "SetActive", {&yes});
        state.textHeight = 0; state.currentBubbleWidth = state.minBubbleWidth;
        Call(root, "SetActive", {&no}); opacity = 1; Call(group, "set_alpha", {&opacity});
    }

    inline bool HomeScene::Prepare() {
        if (std::chrono::steady_clock::now() < nextLayoutLookup) return false;
        auto home = views[HomeSlot].Get();
        if (!Alive(views[page].Get()) || !Alive(actors[page].Get()) || !Alive(home)) return false;
        if (buildDeferred) { buildDeferred = false; return false; }
        auto parent = ContentParent(home);
        if (!BindLayout(*this, parent, home)) return false;
        BuildBubble(*this, parent);
        return true;
    }

    inline bool HomeScene::Display(const std::string& subtitle) {
        SetCaption(subtitle);
        if (!PositionBubble(*this)) return false;
        SetMessage(subtitle);
        return true;
    }

    inline void HomeScene::Reposition() { PositionBubble(*this); }

#include "VoiceScreens.inl"

    inline void ApplyEvents(HomeScene& state, std::deque<Event> events) {
        auto& playback = Playback();
        for (auto& event : events) {
            switch (event.kind) {
            case EventKind::ViewReady: {
                const int page = event.page < 0 ? HomeSlot : event.page;
                if (page >= 4) break;
                if (state.views[page].Get() != event.object.Get()) {
                    if (page == state.page || page == HomeSlot) {
                        playback.Interrupt(state);
                        state.ReleaseLayout();
                        state.rebuild = state.buildDeferred = true; state.uiFailed = false;
                    }
                    state.views[page] = std::move(event.object);
                }
                if (!state.root.Get()) state.rebuild = state.buildDeferred = true;
                break;
            }
            case EventKind::ActorReady: {
                if (event.page < 0 || event.page >= 4) break;
                auto& actor = state.actors[event.page];
                if (event.page == state.page && actor.Get() != event.object.Get()) playback.Interrupt(state);
                actor = std::move(event.object); state.buildDeferred = true;
                break;
            }
            case EventKind::PageShown: {
                const int page = event.page < 0 ? HomeSlot : event.page;
                if (page >= 4) break;
                if (state.page != page) {
                    playback.Interrupt(state);
                    state.ReleaseLayout();
                    state.page = page; state.rebuild = true; state.uiFailed = false;
                }
                state.buildDeferred = true;
                state.shown = true;
                playback.Enter(state);
                break;
            }
            case EventKind::PageHidden:
                // An outgoing tab can finish its animation after the new tab shows.
                if (event.page >= 0 && event.page != state.page) break;
                if (event.page < 0) state.uiHidden = false;
                state.shown = false;
                playback.Leave(state);
                break;
            case EventKind::ScreenDestroyed:
                state.shown = false;
                playback.Leave(state);
                state.ReleaseLayout();
                for (auto& view : state.views) view.Set();
                for (auto& actor : state.actors) actor.Set();
                state.nativeTemplate.Set();
                state.rebuild = state.uiHidden = state.uiFailed = false;
                break;
            case EventKind::UiHidden:
            case EventKind::UiRestored:
                playback.SetHidden(state, event.kind == EventKind::UiHidden);
                break;
            case EventKind::DialogueStarted:
            case EventKind::DialogueStopped:
                scheduleTap = {};
                playback.NativeDialogue(event.object.Get(), event.kind == EventKind::DialogueStarted);
                break;
            case EventKind::ScheduleTapped:
                if (Layout::Enabled(Page::Schedule)) scheduleTap.Arm(event.object.Get(), event.time);
                else scheduleTap = {};
                break;
            case EventKind::Played:
                PlayOnScreen(state, event);
                break;
            case EventKind::Stopped:
                playback.Stop(event.object.Get());
                break;
            }
        }
    }

    inline void Tick() {
        if (!listening.load(std::memory_order_acquire) || inTick || Inbox().mainThread != CurrentThreadId()) return;
        if (scheduleTap.screen && !Layout::Enabled(Page::Schedule)) scheduleTap = {};
        auto& playback = Playback();
        const bool queued = Inbox().queued.load(std::memory_order_acquire);
        if (!queued && !playback.NeedsTick() &&
            (Extra().page == Page::Other || Clock::now() < Extra().nextCheck)) return;
        // Loading can pump a nested PlayerLoop. Drain the mailbox outside its lock.
        inTick = true;
        struct ExitTick { ~ExitTick() { inTick = false; } } exitTick;
        static std::chrono::steady_clock::time_point nextTick{};
        auto now = std::chrono::steady_clock::now();
        if (now < nextTick) return;
        nextTick = now + std::chrono::milliseconds(16);
        try {
            if (queued) ApplyEvents(Data(), TakeEvents());
            const bool resizing = RefreshScreen(now);
            playback.Tick(now, queued || resizing, [](void* player) {
                return !Alive(player) || Unbox<bool>(Invoke(isEndOrStop, player));
            });
            if (playback.IsActive(Data())) Data().CheckGlass();
            else if (playback.IsActive(Extra())) Extra().CheckGlass();
        } catch (const std::exception& error) {
            Log::ErrorFmt("[VoiceSubtitle] UI error: %s", error.what());
            playback.Fail();
        }
    }

    // CampusQualityManager.Update also runs on screens without a 3D actor.
    // Share the same throttle and reentrancy guard with actor LateUpdate.
    inline void FrameUpdate() {
        if (!listening.load(std::memory_order_acquire)) return;
        if (!Inbox().mainThread.load(std::memory_order_relaxed)) Inbox().mainThread = CurrentThreadId();
        Tick();
    }

    using VoidFn = void (*)(void*, void*);
    using ToggleFn = void (*)(void*, bool, int, void*);
    using FreeLookFn = void (*)(void*, bool, void*);
    using PlayWithFn = void (*)(void*, void*, bool, void*);
    using PlayedFn = void (*)(void*, String*, void*);
    inline VoidFn viewInitializeOrig{}, actorLoadOrig{}, topActorLoadOrig{}, screenDestroyOrig{}, screenInactiveOrig{};
    inline VoidFn scheduleTapOrig{};
    inline VoidFn visitStartOrig{}, visitEndOrig{};
    inline ToggleFn pageToggleOrig{};
    inline FreeLookFn freeLookOrig{};
    inline VoidFn playOrig{}, stopOrig{}, resetOrig{};
    inline PlayWithFn playWithOrig{};
    inline PlayedFn playedOrig{};

    inline void ScheduleTapHook(void* self, void* method) {
        if (listening.load(std::memory_order_acquire)) Post(Event(EventKind::ScheduleTapped, self));
        scheduleTapOrig(self, method);
    }
    inline void ViewInitializeHook(void* self, void* method) {
        viewInitializeOrig(self, method);
        const int page = PageOf(self); if (page < 0) return;
        Inbox().mainThread = CurrentThreadId(); Post(Event(EventKind::ViewReady, self, nullptr, {}, page));
    }
    inline void PageToggleHook(void* self, bool shown, int direction, void* method) {
        pageToggleOrig(self, shown, direction, method);
        const int page = PageOf(self);
        if (page >= 0) {
            if (shown) Post(Event(EventKind::ViewReady, self, nullptr, {}, page));
            Post(Event(shown ? EventKind::PageShown : EventKind::PageHidden, nullptr, nullptr, {}, page));
        } else if (shown) Post(Event(EventKind::PageHidden));
    }
    inline void CaptureVisit(void* self, const char* phase) {
        try {
            // Returning from Present/Idol detail may leave _isShow unchanged and
            // never fire OnToggle. Rebind the current page on every screen visit.
            auto presenter = Invoke(Data().getCurrentPage, self);
            auto view = Field<void*>(presenter, "_view"); const int page = PageOf(view);
            if (page >= 0) {
                Inbox().mainThread = CurrentThreadId();
                Post(Event(EventKind::ViewReady, view, nullptr, {}, page));
                Post(Event(EventKind::PageShown, nullptr, nullptr, {}, page));
            } else Post(Event(EventKind::PageHidden));
        } catch (const std::exception& error) { Log::ErrorFmt("[HomeVoice] screen visit error phase=%s: %s", phase, error.what()); }
    }
    inline void VisitStartHook(void* self, void* method) { visitStartOrig(self, method); CaptureVisit(self, "start"); }
    inline void VisitEndHook(void* self, void* method) {
        visitEndOrig(self, method);
        // OnScreenVisitEnd completes entry. HomePagePresenter uses it to show
        // navigation hints; it does not mean the user has left HomeTopScreen.
        CaptureVisit(self, "end");
    }
    inline void LeavePage(bool destroy) {
        Post(Event(destroy ? EventKind::ScreenDestroyed : EventKind::PageHidden));
    }
    inline void ScreenInactiveHook(void* self, void* method) { LeavePage(false); screenInactiveOrig(self, method); }
    inline void ScreenDestroyHook(void* self, void* method) { LeavePage(true); screenDestroyOrig(self, method); }
    inline void FreeLookHook(void* self, bool enabled, void* method) {
        // Post before the original so any synchronous voice callback observes
        // the mode change. Unity UI work remains on the normal PlayerLoop tick.
        Post(Event(enabled ? EventKind::UiHidden : EventKind::UiRestored));
        freeLookOrig(self, enabled, method);
    }
    inline void CaptureActor(void* self) {
        try {
            const int page = PageOf(self); if (page < 0) return;
            auto& state = Data(); auto actor = Invoke(state.getActor, self);
            Post(Event(EventKind::ActorReady, actor, nullptr, {}, page));
        } catch (const std::exception& error) { Log::ErrorFmt("[HomeVoice] actor error: %s", error.what()); }
    }
    inline void ActorLoadHook(void* self, void* method) { actorLoadOrig(self, method); CaptureActor(self); }
    inline void TopActorLoadHook(void* self, void* method) { topActorLoadOrig(self, method); CaptureActor(self); }
    inline void PlayWithHook(void* self, void* actor, bool lipSync, void* method) {
        VoiceSubtitle::PlayScope scope(self, actor);
        playWithOrig(self, actor, lipSync, method);
    }
    inline void PlayHook(void* self, void* method) {
        VoiceSubtitle::PlayScope scope(self);
        playOrig(self, method);
    }
    inline void PlayedHook(void* self, String* cueName, void* method) {
        const auto context = VoiceSubtitle::playing;
        if (context.player && cueName && listening.load(std::memory_order_acquire) && Config::bubbleSubtitles.load()) {
            auto cue = cueName->ToString();
            if (VoiceSubtitle::IsVoice(cue)) {
                Post(Event(EventKind::Played, context.player, context.actor, std::move(cue)));
            }
        }
        playedOrig(self, cueName, method);
    }
    inline void RequestStop(void* player) {
        if (player && listening.load(std::memory_order_acquire)) Post(Event(EventKind::Stopped, player));
    }
    inline void StopHook(void* self, void* method) { RequestStop(self); stopOrig(self, method); }
    inline void ResetHook(void* self, void* method) { RequestStop(self); resetOrig(self, method); }

    template<class Fn> inline bool InstallOne(HookInstaller* installer, void* klass, const char* name, int count, Fn hook, Fn& original) {
        try {
            auto method = Method(klass, name, count); auto address = *static_cast<void**>(method);
            if (!address) throw std::runtime_error("method pointer is null");
            auto status = installer->InstallHook(address, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(&original));
#ifdef GKMS_WINDOWS
            if (status) throw std::runtime_error(std::string("MinHook: ") + MH_StatusToString(static_cast<MH_STATUS>(reinterpret_cast<uintptr_t>(status))));
            const auto enabled = MH_EnableHook(address);
            if (enabled != MH_OK && enabled != MH_ERROR_ENABLED)
                throw std::runtime_error(std::string("enable MinHook: ") + MH_StatusToString(enabled));
#else
            if (!status) {
                auto message = shadowhook_to_errmsg(shadowhook_get_errno());
                throw std::runtime_error(std::string("ShadowHook: ") + (message ? message : "unknown hook error"));
            }
#endif
            return true;
        } catch (const std::exception& error) { Log::ErrorFmt("[HomeVoice] hook failed %s: %s", name, error.what()); return false; }
    }

    inline void Install(HookInstaller* installer) {
        RuntimeInstaller() = installer;
        auto& state = Data();
        try {
            auto path = std::filesystem::path(installer->localizationFilesDir) / "local-files" / "genericTrans" /
                "lyrics" / "home_voice_subtitles.json";
            std::ifstream stream(path);
            if (stream) {
                auto config = nlohmann::json::parse(stream);
                if (!config.value("enabled", true)) return;
                Playback().catalog.Load(config);
                state.fontSize = config.value("fontSize", 32.0f);
                if (config.contains("textPadding")) {
                    const auto& padding = config.at("textPadding");
                    state.textPadding = {padding.at(0).get<float>(), padding.at(1).get<float>()};
                }
                if (!std::isfinite(state.fontSize) || state.fontSize <= 0 ||
                    !std::isfinite(state.textPadding.x) || !std::isfinite(state.textPadding.y) || state.textPadding.x < 0 || state.textPadding.y < 0)
                    throw std::runtime_error("invalid subtitle fontSize/textPadding");
                // Old screenRect values are ignored: placement now follows
                // native adapted UI rather than full-screen ratios.
                state.leftOffset = config.value("leftOffset", 40.0f);
                state.bubbleWidth = config.value("bubbleWidth", 520.0f); // Maximum outer width.
                // Older configs may specify a fixed width below the new default minimum.
                state.minBubbleWidth = config.value("minBubbleWidth", (std::min)(424.0f, state.bubbleWidth));
                if (!std::isfinite(state.leftOffset) || !std::isfinite(state.minBubbleWidth) || !std::isfinite(state.bubbleWidth) ||
                    state.minBubbleWidth <= state.textPadding.x || state.minBubbleWidth > state.bubbleWidth)
                    throw std::runtime_error("invalid subtitle leftOffset/minBubbleWidth/bubbleWidth");
            }
            BindGcRuntime();
            auto actorBase = Class("Assembly-CSharp.dll", "Campus.OutGame", "HomeActorBase");
            auto player = Class("campus-submodule.Runtime.dll", "Campus.Common.Sound", "CampusSoundPlayer");
            state.getActor = Method(actorBase, "get_Actor", 0); isEndOrStop = Method(player, "IsEndOrStop", 0);
            auto pageGroup = Class("Assembly-CSharp.dll", "Campus.OutGame", "HomePageGroupPresenter");
            state.getCurrentPage = Method(pageGroup, "GetCurrentPage", 0);
            auto viewBase = Class("Assembly-CSharp.dll", "Campus.OutGame", "HomePageViewBase");
            InstallOne(installer, viewBase, "Initialize", 0, ViewInitializeHook, viewInitializeOrig);
            InstallOne(installer, viewBase, "OnToggle", 2, PageToggleHook, pageToggleOrig);
            InstallOne(installer, pageGroup, "OnScreenVisitStart", 0, VisitStartHook, visitStartOrig);
            InstallOne(installer, pageGroup, "OnScreenVisitEnd", 0, VisitEndHook, visitEndOrig);
            InstallOne(installer, actorBase, "OnLoadEnd", 0, ActorLoadHook, actorLoadOrig);
            InstallOne(installer, Class("Assembly-CSharp.dll", "Campus.OutGame", "HomeTopActor"), "OnLoadEnd", 0, TopActorLoadHook, topActorLoadOrig);
            auto screen = Class("Assembly-CSharp.dll", "Campus.OutGame", "HomeTopScreenPresenter");
            InstallOne(installer, screen, "OnDestroy", 0, ScreenDestroyHook, screenDestroyOrig);
            InstallOne(installer, screen, "OnOpenOutInactive", 0, ScreenInactiveHook, screenInactiveOrig);
            InstallOne(installer, Class("Assembly-CSharp.dll", "Campus.OutGame", "Home3DManager"), "SetFreeLookEnable", 1, FreeLookHook, freeLookOrig);
            InstallOne(installer, player, "PlayWith", 2, PlayWithHook, playWithOrig);
            InstallOne(installer, player, "Play", 0, PlayHook, playOrig);
            InstallOne(installer, player, "Stop", 0, StopHook, stopOrig);
            InstallOne(installer, player, "ResetState", 0, ResetHook, resetOrig);
            InstallOne(installer, Class("campus-submodule.Runtime.dll", "Campus.Common", "CampusSoundManager"), "OnSoundPlayed", 1, PlayedHook, playedOrig);
            // TOPS has a similarly named handler for step selection only.
            // A missing optional tap hook must not disable the other pages.
            try {
                auto schedule = Class("Assembly-CSharp.dll", "Campus.InGame.Schedule", "ScheduleScreenPresenter");
                InstallOne(installer, schedule, "OnTapClearSchedule", 0, ScheduleTapHook, scheduleTapOrig);
            } catch (const std::exception& error) {
                Log::ErrorFmt("[VoiceSubtitle] schedule tap unavailable: %s", error.what());
            }
            listening.store(true, std::memory_order_release);
        } catch (const std::exception& error) { Log::ErrorFmt("[HomeVoice] initialization error: %s", error.what()); }
    }
}

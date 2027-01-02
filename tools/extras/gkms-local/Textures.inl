// 이미지 교체. Documents/gakumas-localify/texture2d 아래에 게임 이미지와 이름이 같은 PNG가 있으면 화면에 그릴 때 그것으로 바꾼다(만화 포함).
// gkms-local(GPL-3.0)의 HookTexture.cpp에서 화면에 쓰이는 길 하나만 옮긴 것. PNG가 하나도 없으면 후킹하지 않는다. (2026-12-30)
#pragma once

namespace GakumasLocal::Textures {
    namespace vm = HomeVoiceSubtitle;
    struct Image { std::filesystem::path path; vm::GcRef texture; bool failed = false; };
    inline std::unordered_map<std::string, Image> images;

    inline std::string Key(std::string name) {
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(tolower(c)); });
        // 여러 그림을 모은 이미지의 이름은 sactx-번호-크기-압축 방식-이름-해시다. 압축 방식과 해시는 기기마다 달라서 뺀다.
        if (!name.starts_with("sactx-")) return name;
        std::vector<std::string> parts;
        for (size_t at = 0, end; at <= name.size(); at = end + 1) { end = MIN(name.find('-', at), name.size()); parts.push_back(name.substr(at, end - at)); }
        if (parts.size() < 5) return name;
        if (parts.back().size() == 8 && parts.back().find_first_not_of("0123456789abcdef") == std::string::npos) parts.pop_back();
        std::string key = parts[0] + "-" + parts[1] + "-" + parts[2];
        for (size_t i = 4; i < parts.size(); i++) key += "-" + parts[i];
        return key;
    }

    inline void* Load(Image& image) {
        if (auto ready = image.texture.Get(); ready && vm::Alive(ready)) return ready;
        if (image.failed) return nullptr;
        image.failed = true;
        static auto klass = vm::Core("Texture2D");
        static auto load = vm::Overload(vm::Class("UnityEngine.ImageConversionModule.dll", "UnityEngine", "ImageConversion"), "LoadImage", {"UnityEngine.Texture2D", "System.Byte[]"});
        NSData* file = [NSData dataWithContentsOfFile:@(image.path.c_str())];
        if (!file.length) return nullptr;
        auto bytes = vm::Api<vm::ArrayHeader*>("il2cpp_array_new", vm::Class("mscorlib.dll", "System", "Byte"), uintptr_t(file.length));
        vm::GcRef keep; keep.Set(bytes);
        memcpy(bytes + 1, file.bytes, file.length);
        auto texture = vm::Api<void*>("il2cpp_object_new", klass);
        image.texture.Set(texture);
        int side = 2, keepLoaded = 32; // HideFlags.DontUnloadUnusedAsset
        vm::Invoke(vm::Method(klass, ".ctor", 2), texture, {&side, &side});
        if (!vm::Unbox<bool>(vm::Invoke(load, nullptr, {texture, bytes}))) { image.texture.Set(); Log::ErrorFmt("[Textures] unreadable: %s", image.path.filename().c_str()); return nullptr; }
        vm::Call(texture, "set_hideFlags", {&keepLoaded});
        Log::InfoFmt("[Textures] %s", image.path.filename().c_str());
        image.failed = false;
        return texture;
    }

    using SetFn = void (*)(void*, void*, void*);
    inline SetFn setOrig{};
    inline void Set(void* renderer, void* texture, void* method) {
        try {
            if (vm::Alive(texture)) if (auto name = static_cast<vm::String*>(vm::Call(texture, "get_name")))
                if (auto found = images.find(Key(name->ToString())); found != images.end())
                    if (auto mine = Load(found->second)) texture = mine;
        } catch (const std::exception& e) { Log::ErrorFmt("[Textures] %s", e.what()); }
        setOrig(renderer, texture, method);
    }

    inline void Install(HookInstaller* installer) {
        std::error_code ec;
        for (std::filesystem::recursive_directory_iterator at(Local::GetBasePath() / "texture2d", ec), end; !ec && at != end; at.increment(ec))
            if (Key(at->path().extension()) == ".png") images[Key(at->path().stem())].path = at->path();
        if (images.empty()) return;
        vm::InstallOne(installer, vm::Class("UnityEngine.UIModule.dll", "UnityEngine", "CanvasRenderer"), "SetTexture", 1, Set, setOrig);
        Log::InfoFmt("[Textures] %zu images", images.size());
    }
}

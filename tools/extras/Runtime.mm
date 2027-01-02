// 게임 안 il2cpp 함수를 찾아 저장소 코드에 이어 주고, 패처가 심어 둔 자리(js/hooks.js의 표)에 후킹을 건다.
#include "Runtime.h"
#include "Il2cppUtils.hpp"
#include <atomic>
#include <map>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mutex>
#include <os/log.h>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <unordered_map>
#import <Foundation/Foundation.h>

namespace {
    const mach_header_64* gUnity;
    intptr_t gSlide;
    std::unordered_map<std::string, void*> gExports;
    struct Site { void* original; void** slot; };
    std::unordered_map<uintptr_t, Site> gSites;

    using FieldInfo = Il2cppUtils::FieldInfo;
    using Type = Il2cppUtils::Il2CppType;
    template<class R, class... A> R Api(const char* name, A... args) { return UnityResolve::Invoke<R>(name, args...); }

    // MARK: 공개된 목록에 없는 함수. 같은 일을 구조체를 읽거나 다른 함수로 한다.

    constexpr int kValueType = 0x11, kArray = 0x14, kGenericInst = 0x15, kSzArray = 0x1d;
    int gInstanceSize; // Il2CppClass 안에서 인스턴스 크기가 있는 자리

    const Type* TypeOf(void* klass) { return Api<const Type*>("il2cpp_class_get_type", klass); }
    bool Named(void* klass, const char* name) {
        auto head = static_cast<Il2cppUtils::Il2CppClassHead*>(klass);
        return head && !strcmp(head->name, name) && !strcmp(head->namespaze, "System");
    }
    void* ObjectClass(void* object) { return *static_cast<void**>(object); }
    size_t FieldOffset(FieldInfo* field) { return field->offset; }
    bool IsValueType(void* klass) {
        auto parent = Api<void*>("il2cpp_class_get_parent", klass);
        return Named(parent, "Enum") || (Named(parent, "ValueType") && !Named(klass, "Enum"));
    }
    int32_t ValueSize(void* klass, uint32_t* align) {
        if (align) *align = 1;
        return static_cast<int32_t>(*reinterpret_cast<uint32_t*>(static_cast<char*>(klass) + gInstanceSize) - 0x10);
    }
    int Rank(void* klass) {
        auto type = TypeOf(klass);
        return type->type == kSzArray ? 1 : type->type == kArray ? *(static_cast<uint8_t*>(type->data) + 8) : 0;
    }
    void* ElementClass(void* klass) { return *reinterpret_cast<void**>(static_cast<char*>(klass) + 0x40); }
    void SetField(void* object, FieldInfo* field, void* value) {
        auto target = static_cast<char*>(object) + field->offset;
        auto klass = Api<void*>("il2cpp_class_from_type", field->type);
        if (IsValueType(klass)) memcpy(target, value, ValueSize(klass, nullptr));
        else Api<void>("il2cpp_gc_wbarrier_set_field", object, reinterpret_cast<void**>(target), value);
    }

    /// 크기를 아는 타입 여럿이 모두 맞는 자리만 믿는다.
    bool FindInstanceSize() {
        auto image = Api<void*>("il2cpp_assembly_get_image", Api<void*>("il2cpp_domain_assembly_open", Api<void*>("il2cpp_domain_get"), "mscorlib.dll"));
        const std::pair<const char*, uint32_t> known[] = {{"Int32", 0x14}, {"Int64", 0x18}, {"Decimal", 0x20}, {"Byte", 0x11}, {"Object", 0x10}, {"Guid", 0x20}, {"Int16", 0x12}};
        for (int at = 0x80; at < 0x180; at += 4) {
            bool all = true;
            for (auto [name, size] : known) {
                auto klass = Api<char*>("il2cpp_class_from_name", image, "System", name);
                if (!klass || *reinterpret_cast<uint32_t*>(klass + at) != size) { all = false; break; }
            }
            if (all) { gInstanceSize = at; return true; }
        }
        return false;
    }

    // MARK: 준비

    const mach_header_64* FindUnity() {
        for (uint32_t i = 0; i < _dyld_image_count(); i++) {
            auto name = _dyld_get_image_name(i);
            auto slash = name ? strrchr(name, '/') : nullptr;
            if (!slash || strcmp(slash, "/UnityFramework")) continue;
            gSlide = _dyld_get_image_vmaddr_slide(i);
            return reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(i));
        }
        return nullptr;
    }

    /// 표에 적힌 자리들. 어댑터와 GKMacFix의 표도 읽어 이미 걸린 후킹 앞에 이어 붙일 수 있게 한다.
    bool ReadSites() {
        unsigned long size = 0;
        auto data = reinterpret_cast<char*>(getsegmentdata(gUnity, "__GK_DATA", &size));
        if (!data || size < 0x8000) return false;
        const int extras = strcmp(data + 0x5000, "GKEXT1") ? 0x4000 : 0x5000; // 전에 만든 IPA에는 0x4000에 있다
        if (strcmp(data + extras, "GKEXT1")) return false;
        auto add = [](uint64_t* row) {
            if (row[2]) gSites.emplace(row[0] + gSlide, Site{reinterpret_cast<void*>(row[1] + gSlide), reinterpret_cast<void**>(row[2] + gSlide)});
        };
        for (uint32_t i = 0, n = *reinterpret_cast<uint32_t*>(data + 0xc); i < n; i++) add(reinterpret_cast<uint64_t*>(data + 0x10 + i * 24));
        for (int at : {0x3000, extras})
            for (uint32_t i = 0, n = *reinterpret_cast<uint32_t*>(data + at + 8); i < n; i++) add(reinterpret_cast<uint64_t*>(data + at + 0x18 + i * 32));
        return true;
    }

    /// 다른 게임 버전의 목록을 쓰면 엉뚱한 곳을 부르게 되므로, 모든 주소가 함수의 시작인지 확인한다.
    bool AreFunctions(std::vector<uint64_t> wanted) {
        auto command = reinterpret_cast<const char*>(gUnity + 1);
        const linkedit_data_command* starts = nullptr;
        const segment_command_64* linkedit = nullptr;
        for (uint32_t i = 0; i < gUnity->ncmds; i++) {
            auto c = reinterpret_cast<const load_command*>(command);
            if (c->cmd == LC_FUNCTION_STARTS) starts = reinterpret_cast<const linkedit_data_command*>(c);
            if (c->cmd == LC_SEGMENT_64 && !strcmp(reinterpret_cast<const segment_command_64*>(c)->segname, SEG_LINKEDIT)) linkedit = reinterpret_cast<const segment_command_64*>(c);
            command += c->cmdsize;
        }
        if (!starts || !linkedit) return false;
        std::sort(wanted.begin(), wanted.end());
        auto p = reinterpret_cast<const uint8_t*>(linkedit->vmaddr + gSlide + starts->dataoff - linkedit->fileoff), end = p + starts->datasize;
        size_t next = 0;
        for (uint64_t at = 0; p < end && *p && next < wanted.size();) {
            uint64_t delta = 0;
            for (int shift = 0; p < end; shift += 7) { delta |= uint64_t(*p & 0x7f) << shift; if (!(*p++ & 0x80)) break; }
            at += delta;
            while (next < wanted.size() && wanted[next] == at) next++;
            if (next < wanted.size() && wanted[next] < at) return false;
        }
        return next == wanted.size();
    }

    bool ReadMap() {
        NSString* path = [NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"gakumas-localify/il2cpp_map.json"];
        NSData* file = [NSData dataWithContentsOfFile:path];
        NSDictionary* map = file ? [NSJSONSerialization JSONObjectWithData:file options:0 error:nil] : nil;
        if (![map isKindOfClass:NSDictionary.class]) return false;
        std::vector<uint64_t> all;
        std::unordered_map<std::string, void*> exports;
        for (NSString* name in map) {
            NSString* value = map[name];
            if (![name isKindOfClass:NSString.class] || ![value isKindOfClass:NSString.class]) return false;
            auto address = strtoull(value.UTF8String, nullptr, 16);
            if ([name containsString:@"+"]) continue; // 다른 함수의 변형
            all.push_back(address);
            exports[name.UTF8String] = reinterpret_cast<void*>(address + gSlide);
        }
        for (auto name : {"il2cpp_runtime_invoke", "il2cpp_gchandle_new", "il2cpp_class_get_type", "il2cpp_class_from_type", "il2cpp_gc_wbarrier_set_field", "il2cpp_array_new", "il2cpp_class_from_name"})
            if (!exports.count(name)) return false;
        if (!AreFunctions(all)) return false;
        gExports = std::move(exports);
        gExports["il2cpp_object_get_class"] = reinterpret_cast<void*>(ObjectClass);
        gExports["il2cpp_field_get_offset"] = reinterpret_cast<void*>(FieldOffset);
        gExports["il2cpp_class_is_valuetype"] = reinterpret_cast<void*>(IsValueType);
        gExports["il2cpp_class_value_size"] = reinterpret_cast<void*>(ValueSize);
        gExports["il2cpp_class_get_rank"] = reinterpret_cast<void*>(Rank);
        gExports["il2cpp_class_get_element_class"] = reinterpret_cast<void*>(ElementClass);
        gExports["il2cpp_field_set_value"] = reinterpret_cast<void*>(SetField);
        return true;
    }
}

bool RuntimeHasSites() {
    if (!gUnity) gUnity = FindUnity();
    return gUnity && (!gSites.empty() || ReadSites());
}

/// 한글패치가 이 게임 버전의 목록을 받기 전이면 false. 받은 뒤에 다시 부르면 된다.
bool RuntimeReady() { return RuntimeHasSites() && (!gExports.empty() || (ReadMap() && FindInstanceSize())); }

static int gHooked;
int RuntimeHooked() { return gHooked; }

void* UnityResolve::Export(const char* name) {
    auto found = gExports.find(name);
    if (found == gExports.end()) throw std::runtime_error(std::string("IL2CPP function missing: ") + name);
    return found->second;
}

std::string UnityResolve::UnityType::String::ToString() const {
    NSString* text = [[NSString alloc] initWithBytesNoCopy:const_cast<char16_t*>(chars) length:size_t(length) * 2 encoding:NSUTF16LittleEndianStringEncoding freeWhenDone:NO];
    return text.UTF8String ?: "";
}
UnityResolve::UnityType::String* UnityResolve::UnityType::String::New(const std::string& text) { return Invoke<String*>("il2cpp_string_new", text.c_str()); }

void* HookInstaller::LookupSymbol(const char* name) {
    auto found = gExports.find(name);
    return found == gExports.end() ? nullptr : found->second;
}

void* HookInstaller::InstallHook(void* address, void* hook, void** original) {
    auto site = gSites.find(reinterpret_cast<uintptr_t>(address));
    if (site == gSites.end()) return nullptr;
    auto slot = reinterpret_cast<std::atomic<void*>*>(site->second.slot);
    void* before = slot->load();
    *original = before ? before : site->second.original;
    slot->store(hook);
    gHooked++;
    return address;
}

namespace Il2cppUtils {
    void* GetClass(const char* assembly, const char* ns, const char* name) {
        auto opened = UnityResolve::Invoke<void*>("il2cpp_domain_assembly_open", UnityResolve::Invoke<void*>("il2cpp_domain_get"), assembly);
        return opened ? UnityResolve::Invoke<void*>("il2cpp_class_from_name", UnityResolve::Invoke<void*>("il2cpp_assembly_get_image", opened), ns, name) : nullptr;
    }
    MethodInfo* il2cpp_class_get_method_from_name(void* klass, const char* name, int count) {
        auto method = klass ? UnityResolve::Invoke<MethodInfo*>("il2cpp_class_get_method_from_name", klass, name, count) : nullptr;
        return method && method->methodPointer ? method : nullptr;
    }
    MethodInfo* GetMethod(const char* assembly, const char* ns, const char* cls, const char* name, int count) {
        return il2cpp_class_get_method_from_name(GetClass(assembly, ns, cls), name, count);
    }
    MethodInfo* Tools::CSListEditor::Get(const char* name, int count) {
        static std::map<std::pair<void*, std::string>, MethodInfo*> found;
        auto& method = found[{klass, name}];
        if (!method) method = il2cpp_class_get_method_from_name(klass, name, count);
        if (!method) throw std::runtime_error(std::string("list method missing: ") + name);
        return method;
    }
}

namespace GakumasLocal {
    std::filesystem::path Local::GetBasePath() { return [NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"gakumas-localify"].UTF8String; }
    static void Write(const char* fmt, va_list args) {
        char text[1024];
        vsnprintf(text, sizeof text, fmt, args);
        const std::string line = std::string("[GKExtras] ") + text;
        static auto log = reinterpret_cast<void (*)(const char*)>(dlsym(RTLD_DEFAULT, "GKMacFixLog")); // 로그 파일에도 남긴다(tools/macfix/log.h)
        if (log) log(line.c_str()); else os_log(OS_LOG_DEFAULT, "%{public}s", line.c_str());
    }
    void Log::InfoFmt(const char* fmt, ...) { va_list a; va_start(a, fmt); Write(fmt, a); va_end(a); }
    void Log::ErrorFmt(const char* fmt, ...) { va_list a; va_start(a, fmt); Write(fmt, a); va_end(a); }
    void Log::DebugFmt(const char*, ...) {}
}

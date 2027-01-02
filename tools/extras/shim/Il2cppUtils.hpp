#pragma once
// 저장소의 Il2cppUtils와 UnityResolve 가운데 옮겨 온 코드가 쓰는 것만 같은 이름으로 다시 만든 것.
#include "Log.h"
#include "Plugin.h"
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace UnityResolve {
    void* Export(const char* name); // 없으면 std::runtime_error
    template<class Return, class... Args> inline Return Invoke(const char* name, Args... args) {
        return reinterpret_cast<Return (*)(Args...)>(Export(name))(args...);
    }
    namespace UnityType {
        struct String {
            void* klass; void* monitor; int32_t length; char16_t chars[1];
            std::string ToString() const;
            static String* New(const std::string& text);
        };
        template<class T> struct Array {
            void* klass; void* monitor; void* bounds; uintptr_t max_length; T items[1];
            T& At(uintptr_t i) { return items[i]; }
            T* GetData() { return items; }
        };
        template<class T> struct List {
            void* klass; void* monitor; Array<T>* items; int32_t size, version;
            Array<T>* ToArray() { return items; }
        };
    }
}

namespace Il2cppUtils {
    struct Il2CppClassHead { const void* image; void* gc_desc; const char* name; const char* namespaze; };
    struct Il2CppType { void* data; unsigned attrs : 16, type : 8, num_mods : 5, byref : 1, pinned : 1, valuetype : 1; };
    struct FieldInfo { const char* name; const Il2CppType* type; void* parent; int32_t offset; uint32_t token; };
    struct MethodInfo {
        void* methodPointer; void* virtualMethodPointer; void* invoker_method; const char* name; Il2CppClassHead* klass;
        template<class Return, class... Args> Return Invoke(Args... args) {
            return reinterpret_cast<Return (*)(Args..., void*)>(methodPointer)(args..., this);
        }
    };
    /// 이름과 파라미터 수로 찾는다. 없으면 NULL.
    void* GetClass(const char* assembly, const char* ns, const char* name);
    MethodInfo* GetMethod(const char* assembly, const char* ns, const char* cls, const char* name, int count);
    MethodInfo* il2cpp_class_get_method_from_name(void* klass, const char* name, int count);
    inline Il2CppClassHead* get_class_from_instance(const void* object) { return *static_cast<Il2CppClassHead* const*>(object); }

    template<class T> std::vector<T> ListSnapshot(UnityResolve::UnityType::List<T>* list) {
        auto array = list ? list->ToArray() : nullptr;
        if (!array || list->size <= 0 || static_cast<uintptr_t>(list->size) > array->max_length) return {};
        return std::vector<T>(array->items, array->items + list->size);
    }

    namespace Tools {
        class CSListEditor {
        public:
            explicit CSListEditor(void* list) : list(list), klass(get_class_from_instance(list)) {}
            int get_Count() { return Get("get_Count", 0)->Invoke<int>(list); }
            void* get_Item(int i) { return Get("get_Item", 1)->Invoke<void*>(list, i); }
            void Add(void* value) { Get("Add", 1)->Invoke<void>(list, value); }
            struct Iterator {
                CSListEditor* editor; int index;
                void* operator*() const { return editor->get_Item(index); }
                Iterator& operator++() { ++index; return *this; }
                bool operator!=(const Iterator& other) const { return index != other.index; }
            };
            Iterator begin() { return {this, 0}; }
            Iterator end() { return {this, get_Count()}; }
        private:
            void* list; Il2CppClassHead* klass;
            MethodInfo* Get(const char* name, int count);
        };
    }
}

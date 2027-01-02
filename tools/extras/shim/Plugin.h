#pragma once
// 저장소의 HookInstaller 자리. iOS에서는 패처가 미리 심어 둔 자리에 함수 주소를 넣는 것으로 대신한다(Runtime.mm).
#include <filesystem>
#include <string>

struct HookInstaller {
    std::string localizationFilesDir;
    void* LookupSymbol(const char* name);
    /// 심어 둔 자리가 없으면 NULL
    void* InstallHook(void* address, void* hook, void** original);
};
inline int shadowhook_get_errno() { return 0; }
inline const char* shadowhook_to_errmsg(int) { return "no planted hook for this function"; }
inline int gettid() { return 0; } // 기록용. 여기서는 모두 메인 스레드에서 부른다
namespace GakumasLocal::Local { std::filesystem::path GetBasePath(); } // Documents/gakumas-localify

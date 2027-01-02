#pragma once
namespace GakumasLocal::Log {
    void InfoFmt(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
    void ErrorFmt(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
    void DebugFmt(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
}

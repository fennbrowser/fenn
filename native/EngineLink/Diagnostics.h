#pragma once
#include <windows.h>
#include <shlobj.h>
#include <cstring>
#include <string>
#include "shell_core.h"
#pragma comment(lib, "shell32.lib")

// Local-only diagnostics shared by the engine link, the pane and the shell process:
// the always-on event recorder (ShellCore) and the directory captures and dumps go
// to.
namespace FennDiagnostics {
// Fixed ASCII labels and numbers only; never page text, URLs or titles.
inline void Note(const char* label, uint64_t a = 0, uint64_t b = 0) noexcept {
    shell_recorder_note(reinterpret_cast<const uint8_t*>(label), label ? strlen(label) : 0, GetCurrentThreadId(), a, b);
}
inline bool WriteRecorder(const std::wstring& path, const char* reason) noexcept {
    return shell_recorder_write(reinterpret_cast<const uint16_t*>(path.c_str()), path.size(),
                                reinterpret_cast<const uint8_t*>(reason),
                                reason ? strlen(reason) : 0) == SHELL_STATUS_OK;
}
// %LOCALAPPDATA%\Fenn\Diagnostics\<child>, created. A packaged process may be redirected
// to its package's LocalCache (AppData virtualization); Firefox in the same package sees
// the same directory.
inline std::wstring Root(const wchar_t* child) noexcept {
    try {
        PWSTR base{};
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &base))) return {};
        std::wstring path = base;
        CoTaskMemFree(base);
        for (const wchar_t* part : {L"Fenn", L"Diagnostics", child}) {
            path += L'\\';
            path += part;
            if (!CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return {};
        }
        return path;
    } catch (...) {
        return {};
    }
}
// yyyyMMdd-HHmmss-<pid>-<serial>: sortable, unique per process, and valid as a
// Firefox product-menu id segment.
inline std::wstring Stamp() {
    static LONG serial = 0;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t text[64]{};
    swprintf_s(text, L"%04u%02u%02u-%02u%02u%02u-%lu-%ld", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
               now.wSecond, GetCurrentProcessId(), InterlockedIncrement(&serial));
    return text;
}
}  // namespace FennDiagnostics

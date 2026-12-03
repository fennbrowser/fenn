#pragma once
#include <windows.h>
#include <dbghelp.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>
#include "../EngineLink/Diagnostics.h"
#pragma comment(lib, "dbghelp.lib")

// Local crash and hang dumps for the shell process, which has no crash reporter.
// Each dump has a recorder file beside it. XAML and WinRT fail-fasts bypass the
// unhandled-exception filter; Windows Error Reporting's LocalDumps (owner-enabled,
// scripts/Enable-FennCrashDumps.ps1) covers those and Gecko's processes.
namespace CrashCapture {
inline constexpr UINT Heartbeat = WM_APP + 940;
inline constexpr ULONGLONG HangMs = 10000;
inline constexpr size_t KeptDumps = 10;
inline std::atomic<ULONGLONG> lastBeat{0};
inline std::atomic<bool> stopping{false};
inline std::thread watchdog;
inline std::wstring directory;
inline int hangDumps = 0;

// Excludes time asleep, so resuming the machine is not a hang.
inline ULONGLONG AwakeMs() noexcept {
    ULONGLONG units{};
    QueryUnbiasedInterruptTime(&units);
    return units / 10000;
}

// Keeps every data segment of fenn-shell.exe (the recorder ring among them) but
// none of the much larger XAML and system modules'.
inline BOOL CALLBACK KeepOwnData(PVOID, const PMINIDUMP_CALLBACK_INPUT input, PMINIDUMP_CALLBACK_OUTPUT output) {
    if (input && output && input->CallbackType == ModuleCallback &&
        input->Module.BaseOfImage != reinterpret_cast<ULONG64>(GetModuleHandleW(nullptr)))
        output->ModuleWriteFlags &= ~ModuleWriteDataSeg;
    return TRUE;
}
inline void Prune() noexcept {
    try {
        std::vector<std::wstring> dumps;
        WIN32_FIND_DATAW found{};
        HANDLE search = FindFirstFileW((directory + L"\\shell-*.dmp").c_str(), &found);
        if (search == INVALID_HANDLE_VALUE) return;
        do dumps.emplace_back(found.cFileName);
        while (FindNextFileW(search, &found));
        FindClose(search);
        if (dumps.size() <= KeptDumps) return;
        // Names start with a sortable local time stamp.
        std::sort(dumps.begin(), dumps.end(),
                  [](auto const& a, auto const& b) { return a.substr(a.find(L'-', 6)) < b.substr(b.find(L'-', 6)); });
        for (size_t i = 0; i + KeptDumps < dumps.size(); ++i) {
            const auto stem = directory + L"\\" + dumps[i].substr(0, dumps[i].size() - 4);
            DeleteFileW((stem + L".dmp").c_str());
            DeleteFileW((stem + L".jsonl").c_str());
        }
    } catch (...) {}
}
// Writes shell-<kind>-<stamp>.dmp, then the recorder. `exception` and `thread`
// describe the faulting thread for a crash and are null/0 for a hang.
inline bool Write(const char* kind, EXCEPTION_POINTERS* exception, DWORD thread) noexcept {
    if (directory.empty()) return false;
    wchar_t wideKind[16]{};
    MultiByteToWideChar(CP_ACP, 0, kind, -1, wideKind, 16);
    std::wstring stem;
    try {
        stem = directory + L"\\shell-" + wideKind + L"-" + FennDiagnostics::Stamp();
    } catch (...) {
        return false;
    }
    HANDLE file =
        CreateFileW((stem + L".dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    MINIDUMP_EXCEPTION_INFORMATION information{thread, exception, FALSE};
    MINIDUMP_CALLBACK_INFORMATION callback{KeepOwnData, nullptr};
    const auto type = MINIDUMP_TYPE(MiniDumpWithDataSegs | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules |
                                    MiniDumpWithHandleData | MiniDumpWithProcessThreadData);
    const bool ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type,
                                      exception ? &information : nullptr, nullptr, &callback) != FALSE;
    CloseHandle(file);
    FennDiagnostics::WriteRecorder(stem + L".jsonl", kind);
    return ok;
}
inline LONG WINAPI Unhandled(EXCEPTION_POINTERS* exception) {
    static std::atomic<bool> entered{false};
    if (!entered.exchange(true)) {
        FennDiagnostics::Note("crash",
                              exception && exception->ExceptionRecord ? exception->ExceptionRecord->ExceptionCode : 0);
        Write("crash", exception, GetCurrentThreadId());
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
inline bool Enabled() {
    wchar_t value[8]{};
    const auto length = GetEnvironmentVariableW(L"FENN_DIAGNOSTIC_DUMPS", value, 8);
#ifdef FENN_SHELL_TESTING
    // Fault fixtures stall the UI thread on purpose; tests opt in.
    return length && !wcscmp(value, L"1");
#else
    return !(length && !wcscmp(value, L"0"));
#endif
}
// Called on the UI thread with the dispatcher window, which answers Heartbeat
// by calling Beat().
inline void Start(HWND dispatcher) {
    if (!Enabled()) return;
    directory = FennDiagnostics::Root(L"dumps");
    if (directory.empty()) return;
    Prune();
    SetUnhandledExceptionFilter(Unhandled);
    lastBeat = AwakeMs();
    watchdog = std::thread([dispatcher] {
        bool hung = false;
        ULONGLONG hungSince = 0;
        while (!stopping) {
            Sleep(1000);
            PostMessageW(dispatcher, Heartbeat, 0, 0);
            const ULONGLONG now = AwakeMs(), beat = lastBeat;
            if (!hung && now - beat > HangMs) {
                hung = true;
                hungSince = beat;
                FennDiagnostics::Note("hang", now - beat);
                // One dump per hang, a few per process: a stuck thread must not fill the disk.
                if (hangDumps++ < 3) {
                    Write("hang", nullptr, 0);
                    Prune();
                }
            } else if (hung && AwakeMs() - lastBeat < 2000) {
                hung = false;
                FennDiagnostics::Note("hang-recovered", lastBeat - hungSince);
            }
        }
    });
}
inline void Beat() noexcept {
    lastBeat = AwakeMs();
}
inline void Stop() {
    stopping = true;
    if (watchdog.joinable()) watchdog.join();
}
}  // namespace CrashCapture

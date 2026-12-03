#pragma once
#include <windows.h>
#include <wincodec.h>
#include <string>
#include <vector>
#include "../EngineLink/Diagnostics.h"
#pragma comment(lib, "windowscodecs.lib")

// The native half of a bug capture: what only the shell can see at the moment the
// owner pressed the shortcut. Firefox adds firefox.json to the same directory when
// it is responsive. Fixed labels, numbers and window classes only; the screenshot
// is skipped for private windows.
namespace NativeBugCapture {
struct Request {
    HWND window{};
    DWORD enginePid{};
    bool privateWindow{};
    const char* source = "unknown";
};

inline bool WriteFile(const std::wstring& path, const std::string& bytes) noexcept {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written{};
    const bool ok = ::WriteFile(file, bytes.data(), DWORD(bytes.size()), &written, nullptr) && written == bytes.size();
    CloseHandle(file);
    return ok;
}
inline std::string Escape(const wchar_t* text) {
    std::string out;
    for (; text && *text; ++text) {
        const wchar_t c = *text;
        if (c == L'"' || c == L'\\') {
            out += '\\';
            out += char(c);
        } else if (c >= 0x20 && c < 0x7f)
            out += char(c);
        else {
            char escaped[8];
            sprintf_s(escaped, "\\u%04x", unsigned(c));
            out += escaped;
        }
    }
    return out;
}
inline std::string Handle(HWND window) {
    char text[24];
    sprintf_s(text, "\"0x%llx\"", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(window)));
    return text;
}
inline std::string Rect(const RECT& r) {
    char text[96];
    sprintf_s(text, "[%ld,%ld,%ld,%ld]", r.left, r.top, r.right, r.bottom);
    return text;
}
// Every window of this process and the engine, top-level in z-order (topmost
// first) with this process's descendants. Titles are omitted: Gecko's carry
// page titles.
inline std::string DescribeWindow(HWND window, int z, int depth) {
    DWORD pid{};
    const DWORD tid = GetWindowThreadProcessId(window, &pid);
    wchar_t role[128]{};
    GetClassNameW(window, role, 128);
    RECT bounds{};
    GetWindowRect(window, &bounds);
    const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE), extended = GetWindowLongPtrW(window, GWL_EXSTYLE);
    const auto privacy = reinterpret_cast<uintptr_t>(GetPropW(window, L"Fenn.RecoveryPrivacy"));
    char text[512];
    sprintf_s(text,
              "{\"hwnd\":%s,\"z\":%d,\"depth\":%d,\"pid\":%lu,\"tid\":%lu,\"visible\":%s,\"minimized\":%s,"
              "\"enabled\":%s,\"style\":%lld,\"exStyle\":%lld,\"topmost\":%s,\"noActivate\":%s,\"owner\":%s,"
              "\"parent\":%s,\"privacy\":%llu,\"rect\":%s,",
              Handle(window).c_str(), z, depth, pid, tid, IsWindowVisible(window) ? "true" : "false",
              IsIconic(window) ? "true" : "false", IsWindowEnabled(window) ? "true" : "false",
              static_cast<long long>(style), static_cast<long long>(extended),
              (extended & WS_EX_TOPMOST) ? "true" : "false", (extended & WS_EX_NOACTIVATE) ? "true" : "false",
              Handle(GetWindow(window, GW_OWNER)).c_str(), Handle(GetAncestor(window, GA_PARENT)).c_str(),
              static_cast<unsigned long long>(privacy), Rect(bounds).c_str());
    return std::string(text) + "\"class\":\"" + Escape(role) + "\"}";
}
inline std::string Windows(DWORD enginePid) {
    struct Walk {
        DWORD self, engine;
        int z;
        std::string out;
    } walk{GetCurrentProcessId(), enginePid, 0, {}};
    EnumWindows(
        [](HWND window, LPARAM context) -> BOOL {
            auto& w = *reinterpret_cast<Walk*>(context);
            DWORD pid{};
            GetWindowThreadProcessId(window, &pid);
            const int z = w.z++;
            if (pid != w.self && pid != w.engine) return TRUE;
            if (!w.out.empty()) w.out += ",\n";
            w.out += DescribeWindow(window, z, 0);
            if (pid != w.self) return TRUE;
            struct Children {
                HWND root;
                std::string* out;
            } children{window, &w.out};
            EnumChildWindows(
                window,
                [](HWND child, LPARAM context) -> BOOL {
                    auto& c = *reinterpret_cast<Children*>(context);
                    int depth = 0;
                    for (HWND up = child; up && up != c.root; up = GetAncestor(up, GA_PARENT)) ++depth;
                    *c.out += ",\n" + DescribeWindow(child, -1, depth);
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&children));
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&walk));
    return "[\n" + walk.out + "\n]";
}
inline std::string ThreadFocus(DWORD thread) {
    GUITHREADINFO info{sizeof(info)};
    if (!GetGUIThreadInfo(thread, &info)) return "null";
    return "{\"thread\":" + std::to_string(thread) + ",\"active\":" + Handle(info.hwndActive) +
           ",\"focus\":" + Handle(info.hwndFocus) + ",\"capture\":" + Handle(info.hwndCapture) +
           ",\"menuOwner\":" + Handle(info.hwndMenuOwner) + ",\"moveSize\":" + Handle(info.hwndMoveSize) +
           ",\"caret\":" + Handle(info.hwndCaret) + ",\"flags\":" + std::to_string(info.flags) + "}";
}
// PW_RENDERFULLCONTENT reads the DWM-composed window, including XAML's
// composition content and Gecko's compositor child.
inline bool Screenshot(HWND window, const std::wstring& path) noexcept {
    RECT bounds{};
    if (!window || !GetWindowRect(window, &bounds) || IsIconic(window)) return false;
    const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) return false;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits{};
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bitmap) {
        HGDIOBJ old = SelectObject(memory, bitmap);
        ok = PrintWindow(window, memory, 2 /* PW_RENDERFULLCONTENT */) != FALSE;
        SelectObject(memory, old);
        if (ok) {
            auto* pixels = static_cast<uint8_t*>(bits);
            for (size_t i = 3; i < size_t(width) * height * 4; i += 4) pixels[i] = 0xff;
            winrt::com_ptr<IWICImagingFactory> factory;
            winrt::com_ptr<IWICStream> stream;
            winrt::com_ptr<IWICBitmapEncoder> encoder;
            winrt::com_ptr<IWICBitmapFrameEncode> frame;
            WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
            ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                            IID_PPV_ARGS(factory.put()))) &&
                 SUCCEEDED(factory->CreateStream(stream.put())) &&
                 SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
                 SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) &&
                 SUCCEEDED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) &&
                 SUCCEEDED(encoder->CreateNewFrame(frame.put(), nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
                 SUCCEEDED(frame->SetSize(UINT(width), UINT(height))) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
                 format == GUID_WICPixelFormat32bppBGRA &&
                 SUCCEEDED(frame->WritePixels(UINT(height), UINT(width) * 4, UINT(width) * height * 4,
                                              static_cast<BYTE*>(bits))) &&
                 SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
        }
        DeleteObject(bitmap);
    }
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return ok;
}
// Writes recorder.jsonl, windows.json, screenshot.png (non-private only) and,
// last, native.json, whose presence marks the native half complete. Returns the
// capture id, or empty when the directory could not be made.
inline std::wstring Capture(const Request& request) noexcept {
    try {
        const auto id = FennDiagnostics::Stamp();
        const auto root = FennDiagnostics::Root(L"captures");
        if (root.empty()) return {};
        const auto directory = root + L"\\" + id;
        if (!CreateDirectoryW(directory.c_str(), nullptr)) return {};
        FennDiagnostics::Note("bug-capture", reinterpret_cast<uintptr_t>(request.window), request.privateWindow);
        const bool recorder = FennDiagnostics::WriteRecorder(directory + L"\\recorder.jsonl", "bug-capture");
        const bool windows = WriteFile(directory + L"\\windows.json", Windows(request.enginePid));
        const bool privateWindow = request.privateWindow ||
                                   reinterpret_cast<uintptr_t>(GetPropW(request.window, L"Fenn.RecoveryPrivacy")) == 2;
        const bool screenshot = !privateWindow && Screenshot(request.window, directory + L"\\screenshot.png");
        const HWND foreground = GetForegroundWindow();
        const std::string native =
            "{\"version\":1,\"id\":\"" + Escape(id.c_str()) + "\",\"source\":\"" +
            Escape(std::wstring(request.source, request.source + strlen(request.source)).c_str()) +
            "\",\"pid\":" + std::to_string(GetCurrentProcessId()) +
            ",\"enginePid\":" + std::to_string(request.enginePid) +
            ",\"shellCoreAbi\":" + std::to_string(shell_core_abi_version()) +
            ",\"tickMs\":" + std::to_string(GetTickCount64()) + ",\"window\":" + Handle(request.window) +
            ",\"privateWindow\":" + (privateWindow ? "true" : "false") + ",\"foreground\":" + Handle(foreground) +
            ",\"foregroundFocus\":" + ThreadFocus(GetWindowThreadProcessId(foreground, nullptr)) +
            ",\"callerFocus\":" + ThreadFocus(GetCurrentThreadId()) +
            ",\"recorded\":" + std::to_string(shell_recorder_recorded()) +
            ",\"files\":{\"recorder\":" + (recorder ? "true" : "false") +
            ",\"windows\":" + (windows ? "true" : "false") + ",\"screenshot\":" + (screenshot ? "true" : "false") +
            "}}\n";
        WriteFile(directory + L"\\native.json", native);
        return id;
    } catch (...) {
        return {};
    }
}
}  // namespace NativeBugCapture

#include "app_state.h"
#include "ui/settings.h"

// The interface path names the physical monitor and its connector, unlike \\.\DISPLAYn.
static std::wstring MonitorIdentity(const wchar_t* gdi) {
    std::wstring first;
    DISPLAY_DEVICEW monitor{};
    monitor.cb = sizeof(monitor);
    for (DWORD i = 0; EnumDisplayDevicesW(gdi, i, &monitor, EDD_GET_DEVICE_INTERFACE_NAME); ++i) {
        if (*monitor.DeviceID && (monitor.StateFlags & DISPLAY_DEVICE_ACTIVE))
            return monitor.DeviceID;
        if (first.empty())
            first = monitor.DeviceID;
    }
    return first.empty() ? gdi : first; // Remote or virtual displays may have no identity.
}
std::vector<Screen> Screens() {
    std::vector<Screen> result;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            if (GetMonitorInfoW(monitor, &info))
                reinterpret_cast<std::vector<Screen>*>(data)->push_back(
                    {MonitorIdentity(info.szDevice), info.szDevice, info.rcMonitor,
                     (info.dwFlags & MONITORINFOF_PRIMARY) != 0, monitor});
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&result));
    // Primary first, then left to right: "Écran 1" stays the same screen after a renumbering.
    std::sort(result.begin(), result.end(), [](const Screen& a, const Screen& b) {
        if (a.primary != b.primary)
            return a.primary;
        return a.rect.left != b.rect.left ? a.rect.left < b.rect.left : a.rect.top < b.rect.top;
    });
    return result;
}
BOOL CALLBACK FindWorker(HWND top, LPARAM output) {
    if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) {
        HWND worker = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
        if (worker) {
            *reinterpret_cast<HWND*>(output) = worker;
            return FALSE;
        }
    }
    return TRUE;
}
RECT DesktopRect() {
    if (!state->monitorDevice.empty()) {
        for (const auto& screen : Screens())
            if (screen.device == state->monitorDevice) {
                state->active = true;
                return screen.rect;
            }
        state->active = false;
        return {0, 0, 1, 1};
    }
    if (state->options.span) {
        LONG x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
        return {x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    }
    POINT origin{};
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &info);
    return info.rcMonitor;
}
void AttachDesktop() {
    HWND progman = FindWindowW(L"Progman", nullptr), host = nullptr;
    if (!progman)
        throw Failure{HRESULT_FROM_WIN32(ERROR_NOT_FOUND), L"Explorer / Progman absent"};
    DWORD_PTR result = 0;
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_ABORTIFHUNG, 1000, &result);
    HWND icons = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    HWND background = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
    bool raised =
        icons && background && (GetWindowLongPtrW(progman, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP);
    if (raised)
        host = progman;
    else
        EnumWindows(FindWorker, reinterpret_cast<LPARAM>(&host));
    if (!host)
        host = progman;
    SetLastError(0);
    HWND previous = SetParent(state->window, host);
    if (!previous && GetLastError())
        throw Failure{HRESULT_FROM_WIN32(GetLastError()), L"SetParent WorkerW"};
    state->host = host;
    RECT r = DesktopRect();
    POINT p{r.left, r.top};
    MapWindowPoints(HWND_DESKTOP, host, &p, 1);
    Check(SetWindowPos(state->window, raised ? icons : HWND_BOTTOM, p.x, p.y, r.right - r.left,
                       r.bottom - r.top,
                       SWP_NOACTIVATE |
                           (state->active && (!V0Build || !state->options.video.empty()) ? SWP_SHOWWINDOW
                                                                                         : SWP_HIDEWINDOW))
              ? S_OK
              : HRESULT_FROM_WIN32(GetLastError()),
          L"Position du fond vidéo");
    wchar_t diagnostic[240]{};
    swprintf_s(diagnostic, L"Desktop attach: raised=%u hwnd=%p host=%p icons=%p background=%p size=%ldx%ld",
               raised, state->window, host, icons, background, r.right - r.left, r.bottom - r.top);
    Log(diagnostic);
}
bool Fullscreen() {
    HWND foreground = GetForegroundWindow();
    if (!foreground || foreground == state->window || foreground == state->host ||
        foreground == FindWindowW(L"Progman", nullptr))
        return false;
    wchar_t name[64]{};
    GetClassNameW(foreground, name, 64);
    if (wcscmp(name, L"WorkerW") == 0 || wcscmp(name, L"Shell_TrayWnd") == 0)
        return false;
    DWORD cloaked = 0;
    DwmGetWindowAttribute(foreground, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked || IsIconic(foreground))
        return false;
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(foreground, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) &&
        !GetWindowRect(foreground, &r))
        return false;
    MONITORINFO m{sizeof(m)};
    if (!GetMonitorInfoW(MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST), &m))
        return false;
    if (state->monitorDevice.empty() && !state->options.span && !(m.dwFlags & MONITORINFOF_PRIMARY))
        return false;
    if (!state->monitorDevice.empty()) {
        HMONITOR under = MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST);
        auto screens = Screens();
        if (std::none_of(screens.begin(), screens.end(), [&](const Screen& s) {
                return s.monitor == under && s.device == state->monitorDevice;
            }))
            return false;
    }
    return r.left <= m.rcMonitor.left + 1 && r.top <= m.rcMonitor.top + 1 &&
           r.right >= m.rcMonitor.right - 1 && r.bottom >= m.rcMonitor.bottom - 1;
}
// Windows that hide what is behind them. Translucent and click-through overlays do not.
bool Opaque(HWND window) {
    if (!IsWindowVisible(window) || IsIconic(window))
        return false;
    LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (style & WS_EX_TRANSPARENT)
        return false;
    if (style & WS_EX_LAYERED) {
        BYTE alpha = 0;
        DWORD flags = 0;
        if (!GetLayeredWindowAttributes(window, nullptr, &alpha, &flags) || (flags & LWA_COLORKEY) ||
            ((flags & LWA_ALPHA) && alpha != 255))
            return false;
    }
    DWORD cloaked = 0;
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked)
        return false;
    wchar_t name[64]{};
    GetClassNameW(window, name, 64);
    return wcscmp(name, L"Progman") != 0 && wcscmp(name, L"WorkerW") != 0;
}
// True when opaque windows above `below` (nullptr: all windows) hide nearly all of `areas`.
bool Hidden(const std::vector<RECT>& areas, HWND below) {
    struct Walk {
        HRGN left = CreateRectRgn(0, 0, 0, 0), piece = CreateRectRgn(0, 0, 0, 0);
        HWND below;
        explicit Walk(HWND window) : below(window) {}
        ~Walk() {
            DeleteObject(left);
            DeleteObject(piece);
        }
        double Area() const {
            DWORD bytes = GetRegionData(left, 0, nullptr);
            std::vector<DWORD> storage(bytes / sizeof(DWORD) + 1);
            auto* data = reinterpret_cast<RGNDATA*>(storage.data());
            if (!bytes || !GetRegionData(left, bytes, data))
                return 0;
            auto* rects = reinterpret_cast<const RECT*>(data->Buffer);
            double area = 0;
            for (DWORD i = 0; i < data->rdh.nCount; ++i)
                area += double(rects[i].right - rects[i].left) * (rects[i].bottom - rects[i].top);
            return area;
        }
    } walk(below);
    if (!walk.left || !walk.piece)
        return false;
    for (const RECT& r : areas) {
        SetRectRgn(walk.piece, r.left, r.top, r.right, r.bottom);
        CombineRgn(walk.left, walk.left, walk.piece, RGN_OR);
    }
    double total = walk.Area();
    if (total <= 0)
        return false;
    // EnumWindows goes from the top of the z-order to the bottom.
    EnumWindows(
        [](HWND window, LPARAM data) -> BOOL {
            auto& w = *reinterpret_cast<Walk*>(data);
            if (window == w.below)
                return FALSE;
            RECT r{};
            if (Opaque(window) &&
                SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) {
                SetRectRgn(w.piece, r.left, r.top, r.right, r.bottom);
                if (CombineRgn(w.left, w.left, w.piece, RGN_DIFF) == NULLREGION)
                    return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&walk));
    return walk.Area() < total * 0.005; // Ignore hairline gaps between snapped windows.
}
bool Covered() {
    // The taskbar is ignored: only the work area has to be hidden.
    std::vector<RECT> areas;
    for (const auto& screen : Screens()) {
        bool mine = state->monitorDevice.empty() ? state->options.span || screen.primary
                                                 : screen.device == state->monitorDevice;
        MONITORINFO info{sizeof(info)};
        if (mine && GetMonitorInfoW(MonitorFromRect(&screen.rect, MONITOR_DEFAULTTONEAREST), &info))
            areas.push_back(info.rcWork);
    }
    if (areas.empty() || !Hidden(areas, nullptr))
        return false;
    if constexpr (V0Build) {
        // The settings window shows live previews of these same decoded frames.
        HWND settings = SettingsWindow();
        RECT r{};
        if (settings && IsWindowVisible(settings) && !IsIconic(settings) && GetWindowRect(settings, &r) &&
            !Hidden({r}, settings))
            return false;
    }
    return true;
}
void UpdatePause() {
    SYSTEM_POWER_STATUS power{};
    bool onBattery = state->root->options.battery && GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
    const wchar_t* reason = L"";
    bool paused = true;
    if (!state->active || state->root->locked || state->root->sleeping)
        ;
    else if (state->root->manualPause)
        reason = L" : à votre demande";
    else if (onBattery)
        reason = L" : sur batterie";
    else if (Fullscreen())
        reason = L" : plein écran";
    else if (Covered())
        reason = L" : fond caché";
    else
        paused = false;
    if constexpr (V0Build)
        if (HWND window = SettingsWindow(); window && (state->pause != paused || wcscmp(state->pauseReason, reason)))
            InvalidateRect(window, nullptr, FALSE);
    state->pauseReason = reason;
    if (state->pause.exchange(paused) != paused)
        SetEvent(state->wake.value);
}
void CreateTargetWindow(State& target) {
    State* previous = state;
    state = &target;
    if (!target.wake.value)
        target.wake.value = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!target.wake.value) {
        state = previous;
        throw Failure{HRESULT_FROM_WIN32(GetLastError()), L"Événement écran"};
    }
    target.window =
        CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, ClassName, L"PlumeWallpaper", WS_POPUP, 0, 0, 1,
                        1, nullptr, nullptr, GetModuleHandleW(nullptr), &target);
    if (!target.window) {
        state = previous;
        throw Failure{HRESULT_FROM_WIN32(GetLastError()), L"Fenêtre écran"};
    }
    SetWindowLongPtrW(target.window, GWL_STYLE, WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
    try {
        AttachDesktop();
        UpdatePause();
    } catch (...) {
        state = previous;
        throw;
    }
    state = previous;
}

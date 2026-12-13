#include "settings_state.h"
#include "../video/bounded_mp4.h"
#include "version.h"

namespace v0 {
HWND panel = nullptr;
UINT dpi = 96;
std::wstring progressDetail;
std::vector<Screen> displays;
std::wstring message = L"Astuce : glissez une vidéo sur un écran pour l’y mettre.";
State* Target(const std::wstring& device) {
    if (application->monitorDevice == device)
        return application;
    for (auto& child : application->children)
        if (child->monitorDevice == device)
            return child.get();
    return nullptr;
}
void Stop(State& t) {
    t.stop = true;
    SetEvent(t.wake.value);
    if (t.playback.joinable())
        t.playback.join();
    t.stop = false;
}
void Assign(const std::wstring& device, const std::wstring& video, const std::wstring& source) {
    BoundedMp4 validate(video, 4);
    State* t = Target(device);
    if (!t) {
        auto child = std::make_unique<State>();
        child->root = application;
        child->options = application->options;
        child->options.video.clear();
        child->options.source.clear();
        child->monitorDevice = device;
        t = child.get();
        application->children.push_back(std::move(child));
        CreateTargetWindow(*t);
    }
    Stop(*t);
    t->previousVideo = t->options.video;
    t->previousSource = t->options.source;
    t->options.video = video;
    t->options.source = source;
    State* prior = state;
    state = t;
    AttachDesktop();
    state = prior;
    StartTarget(*t);
    SaveScreens();
    RefreshSettings();
}
void Error(Failure f) {
    wchar_t text[600]{};
    swprintf_s(text, L"%s\nErreur 0x%08X", f.operation, static_cast<unsigned>(f.hr));
    if (!application->testMode)
        MessageBoxW(panel, text, L"Plume", MB_OK | MB_ICONERROR);
    message = text;
}
namespace {
void RemoveVideo(size_t i) {
    if (i >= displays.size() || importing)
        return;
    if (auto t = Target(displays[i].device)) {
        Stop(*t);
        t->options.video.clear();
        t->options.source.clear();
        t->previousVideo.clear();
        ShowWindow(t->window, SW_HIDE);
        SaveScreens();
        message = L"Vidéo retirée de l’écran " + std::to_wstring(i + 1) + L".";
    }
}
void ShowMoreMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Actualiser les écrans");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 2, L"Quitter Plume (arrêter les fonds animés)");
    POINT p{};
    GetCursorPos(&p);
    int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_TOPALIGN, p.x, p.y, 0, panel, nullptr);
    DestroyMenu(menu);
    if (chosen == 1) {
        RefreshSettings(true);
        message = L"Écrans actualisés.";
    } else if (chosen == 2) {
        PostMessageW(application->window, WM_CLOSE, 0, 0);
    }
}
void Run(const Hit& h) {
    switch (h.action) {
    case Action::Pause:
        application->manualPause = !application->manualPause;
        ForTargets(UpdatePause);
        break;
    case Action::More:
        ShowMoreMenu();
        break;
    case Action::Choose:
        if (size_t(h.index) < displays.size())
            ChooseV0Screen(displays[size_t(h.index)]);
        break;
    case Action::Remove:
        RemoveVideo(size_t(h.index));
        break;
    case Action::Cancel:
        CancelImport();
        break;
    case Action::Fill: {
        bool fill = h.index == 1;
        if (fill == application->options.fill)
            break;
        ForTargets([&] {
            Stop(*state);
            state->options.fill = fill;
            StartTarget(*state);
        });
        SaveScreens();
        break;
    }
    case Action::ImportRate:
        application->options.importFps = h.index == 1 ? 30 : 0;
        Save(application->options);
        break;
    default:
        break;
    }
}
void SetHover(Action a, int index) {
    if (a != hoverAction || index != hoverIndex) {
        hoverAction = a;
        hoverIndex = index;
        InvalidateRect(panel, nullptr, FALSE);
    }
}
} // namespace

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    try {
        switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            PaintPanel();
            return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
            const Hit* h = HitAt(PanelPoint(l));
            if (h && h->enabled)
                SetHover(h->action, h->index);
            else
                SetHover(Action::None, 0);
            return 0;
        }
        case WM_MOUSELEAVE:
            SetHover(Action::None, 0);
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT) {
                POINT p{};
                GetCursorPos(&p);
                ScreenToClient(hwnd, &p);
                const Hit* h = HitAt(PanelPoint(MAKELPARAM(p.x, p.y)));
                SetCursor(LoadCursorW(nullptr, h && h->enabled ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_LBUTTONUP:
            if (const Hit* h = HitAt(PanelPoint(l)); h && h->enabled) {
                Hit copy = *h; // les zones sont recalculées au prochain dessin
                Run(copy);
                RefreshSettings();
            }
            return 0;
        case WM_KEYDOWN:
            if (w == VK_ESCAPE)
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(w);
            wchar_t file[32768]{};
            POINT p{};
            DragQueryPoint(drop, &p);
            bool got = DragQueryFileW(drop, 0, file, 32768) > 0;
            DragFinish(drop);
            auto point = PanelPoint(MAKELPARAM(p.x, p.y));
            for (size_t i = 0; got && i < cards.size() && i < displays.size(); ++i)
                if (point.x >= cards[i].bounds.left && point.x < cards[i].bounds.right &&
                    point.y >= cards[i].bounds.top && point.y < cards[i].bounds.bottom) {
                    if (importing)
                        message = L"Une préparation est déjà en cours : attendez qu’elle se termine.";
                    else
                        ImportVideo(file, displays[i].device);
                }
            RefreshSettings();
            return 0;
        }
        case WM_SETTINGCHANGE:
            if (l && wcscmp(reinterpret_cast<const wchar_t*>(l), L"ImmersiveColorSet") == 0) {
                ApplyTheme();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_DPICHANGED: {
            dpi = HIWORD(w);
            DiscardGraphics();
            auto r = reinterpret_cast<RECT*>(l);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            BuildCards();
            return 0;
        }
        case WM_CLOSE:
            ReleasePreviews();
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            ReleasePreviews();
            cards.clear();
            hits.clear();
            hoverAction = Action::None;
            DiscardGraphics();
            panel = nullptr;
            return 0;
        }
    } catch (Failure f) {
        Error(f);
        RefreshSettings();
        return 0;
    } catch (...) {
        Error({E_FAIL, L"Préparation ou affectation impossible"});
        RefreshSettings();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}
} // namespace v0
void RefreshSettings(bool rebuild) {
    using namespace v0;
    if (!panel)
        return;
    if (rebuild) {
        displays = Screens();
        BuildCards();
    }
    BindPreviews();
    InvalidateRect(panel, nullptr, FALSE);
}
void OpenSettings() {
    using namespace v0;
    if (panel) {
        ShowWindow(panel, SW_SHOWNORMAL);
        SetForegroundWindow(panel);
        return;
    }
    ApplyTheme();
    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Plume.Settings";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(IDI_PLUME));
    RegisterClassW(&wc);
    panel = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, L"Plume",
                            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, 640, 480, nullptr, nullptr, wc.hInstance, nullptr);
    dpi = GetDpiForWindow(panel);
    ApplyTheme(); // barre de titre sombre si besoin, maintenant que la fenêtre existe
    RefreshSettings(true);
    // Centrée sur l'écran principal.
    RECT r{};
    GetWindowRect(panel, &r);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    SetWindowPos(panel, nullptr, (mi.rcWork.left + mi.rcWork.right - (r.right - r.left)) / 2,
                 (mi.rcWork.top + mi.rcWork.bottom - (r.bottom - r.top)) / 2, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(panel, application->uiSmokeTest ? SW_HIDE : SW_SHOW);
    if (!application->uiSmokeTest)
        SetForegroundWindow(panel);
    if (application->uiSmokeTest) {
        Check(cards.size() == Screens().size() ? S_OK : E_FAIL, L"UI : cartes des écrans");
        Log(L"UI smoke : cartes des écrans créées");
    }
}
void ChooseV0Screen(const Screen& screen) {
    if (v0::importing)
        return;
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = v0::panel;
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.lpstrFilter = L"Vidéos\0*.mp4;*.mov;*.mkv;*.avi;*.webm;*.m4v;*.wmv\0Tous les fichiers\0*.*\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&dialog))
        v0::ImportVideo(file, screen.device);
}
void TickSettings() {
    using namespace v0;
    if (application->openSettingsRequest.value &&
        WaitForSingleObject(application->openSettingsRequest.value, 0) == WAIT_OBJECT_0)
        OpenSettings();
    UpdateImportProgress();
    PollImport();
}
void HandleV0Error(State& target) {
    v0::Stop(target);
    auto failed = target.error;
    target.options.video = std::move(target.previousVideo);
    target.options.source = std::move(target.previousSource);
    target.previousVideo.clear();
    target.previousSource.clear();
    target.error = {S_OK, L""};
    if (target.options.video.empty())
        ShowWindow(target.window, SW_HIDE);
    else
        StartTarget(target);
    SaveScreens();
    OpenSettings();
    v0::Error(failed);
    RefreshSettings();
}
void CleanupV0() {
    v0::ShutdownImport();
    if (v0::panel)
        DestroyWindow(v0::panel);
}

HWND SettingsWindow() {
    return v0::panel;
}
void PrepareScreen(const std::wstring& source, const std::wstring& device) {
    v0::ImportVideo(source, device);
}
void ShowSettingsError(Failure failure) {
    v0::Error(failure);
}

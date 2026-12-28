#include "settings_state.h"
#include "../video/bounded_mp4.h"
#include "version.h"
#include "library.h"
#include "update.h"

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
namespace {
State& EnsureTarget(const std::wstring& device) {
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
    return *t;
}
void Play(State& t, const std::wstring& video, const std::wstring& source) {
    Stop(t);
    t.keepSaved = false;
    t.previousVideo = t.options.video;
    t.previousSource = t.options.source;
    t.options.video = video;
    t.options.source = source;
    State* prior = state;
    state = &t;
    AttachDesktop(); // Affiche la fenêtre, ou la cache s'il n'y a plus de vidéo.
    state = prior;
    StartTarget(t);
}
} // namespace
void Assign(const std::wstring& device, const std::wstring& video, const std::wstring& source) {
    BoundedMp4 validate(video, 4);
    Play(EnsureTarget(device), video, source);
    SaveScreens();
    RefreshSettings();
}
void SwapScreens(size_t first, size_t second) {
    if (importing || first >= displays.size() || second >= displays.size() || first == second)
        return;
    State &a = EnsureTarget(displays[first].device), &b = EnsureTarget(displays[second].device);
    Options before = a.options;
    Play(a, b.options.video, b.options.source);
    Play(b, before.video, before.source);
    SaveScreens();
    message = L"Vidéos des écrans " + std::to_wstring(first + 1) + L" et " + std::to_wstring(second + 1) +
              L" échangées.";
    RefreshSettings(true); // Aperçus recréés : un écran sans vidéo ne garde pas la dernière image de l'autre.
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
        t->keepSaved = false;
        ShowWindow(t->window, SW_HIDE);
        SaveScreens();
        RefreshSettings(true); // Aperçu recréé : il ne garde pas la dernière image.
        message = L"Vidéo retirée de l’écran " + std::to_wstring(i + 1) + L".";
    }
}
// Deux écrans : échange direct. Au-delà, on choisit la paire.
void ChooseSwap() {
    if (displays.size() == 2) {
        SwapScreens(0, 1);
        return;
    }
    HMENU menu = CreatePopupMenu();
    std::vector<std::pair<size_t, size_t>> pairs;
    for (size_t i = 0; i < displays.size(); ++i)
        for (size_t j = i + 1; j < displays.size(); ++j) {
            pairs.emplace_back(i, j);
            AppendMenuW(menu, MF_STRING, pairs.size(),
                        (L"Écran " + std::to_wstring(i + 1) + L" ⇄ écran " + std::to_wstring(j + 1)).c_str());
        }
    POINT p{};
    GetCursorPos(&p);
    size_t chosen = size_t(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_TOPALIGN, p.x, p.y, 0, panel, nullptr));
    DestroyMenu(menu);
    if (chosen && chosen <= pairs.size())
        SwapScreens(pairs[chosen - 1].first, pairs[chosen - 1].second);
}
void UsePrepared(size_t item, size_t screen) {
    if (importing || item >= prepared.size() || screen >= displays.size())
        return;
    auto chosen = prepared[item];
    if (chosen.On(displays[screen].device))
        return;
    Assign(displays[screen].device, chosen.path, chosen.source);
    message = L"« " + chosen.Name() + L" » appliquée à l’écran " + std::to_wstring(screen + 1) + L".";
}
void RemovePrepared(size_t i) {
    if (importing || i >= prepared.size())
        return;
    auto item = prepared[i];
    if (item.InUse()) {
        message = L"« " + item.Name() + L" » est utilisée par un écran : mettez-y une autre vidéo avant de la supprimer.";
        return;
    }
    bool original = !item.source.empty() && GetFileAttributesW(item.source.c_str()) != INVALID_FILE_ATTRIBUTES;
    std::wstring text = L"Supprimer définitivement la copie préparée de « " + item.Name() + L" » ?\n\n" +
                        (original ? L"Le fichier d’origine est conservé : vous pourrez la préparer à nouveau."
                                  : L"Attention : le fichier d’origine est introuvable. Vous ne pourrez pas la préparer "
                                    L"à nouveau.");
    if (MessageBoxW(panel, text.c_str(), L"Plume", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES ||
        item.InUse())
        return;
    UINT64 freed = 0;
    try {
        freed = DeletePrepared(item);
    } catch (Failure) {
        RefreshLibrary();
        throw;
    }
    RefreshLibrary();
    message = L"« " + item.Name() + L" » supprimée : " + std::to_wstring((freed + 524288) / 1048576) + L" Mo libérés.";
}
constexpr update::Product Product{L"Plume", L"Plume", PLUME_VERSION};
void SearchUpdate() {
    if (!importing && update::Check(panel, Product)) {
        update::InstallOnExit();
        PostMessageW(application->window, WM_CLOSE, 0, 0);
    }
}
void ShowMoreMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Actualiser les écrans");
    update::AddToMenu(menu, 3, 4, Product, !importing);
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
    } else if (chosen == 3) {
        SearchUpdate();
    } else if (chosen == 4) {
        update::SetDaily(Product, !update::Daily(Product));
    }
}
void Run(const Hit& h) {
    switch (h.action) {
    case Action::Pause:
        application->manualPause = !application->manualPause;
        ForTargets(UpdatePause);
        break;
    case Action::Update:
        SearchUpdate();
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
    case Action::Swap:
        ChooseSwap();
        break;
    case Action::UsePrepared:
        UsePrepared(size_t(h.index / MaxScreens), size_t(h.index % MaxScreens));
        break;
    case Action::DeletePrepared:
        RemovePrepared(size_t(h.index));
        break;
    case Action::LibraryPage:
        TurnLibraryPage(h.index);
        break;
    case Action::Battery:
        application->options.battery = h.index == 1;
        Save(application->options);
        ForTargets(UpdatePause);
        message = application->options.battery ? L"Les fonds se mettront en pause sur batterie."
                                              : L"Les fonds continueront sur batterie, qui se videra plus vite.";
        break;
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
        case WM_MOUSEWHEEL:
            TurnLibraryPage(GET_WHEEL_DELTA_WPARAM(w) < 0 ? 1 : -1);
            return 0;
        case ThumbnailMessage:
            InvalidateRect(hwnd, nullptr, FALSE);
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
            ReleaseThumbnails();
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
void WatchUpdates() {
    update::Watch(application->window, NewVersionMessage, v0::Product);
}
void ShowNewVersion() {
    if (v0::panel)
        InvalidateRect(v0::panel, nullptr, FALSE);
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
    RefreshLibrary();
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
    // Sans choix précédent à rétablir, l'échec peut être passager (pilote pas encore prêt) : on n'oublie rien.
    target.keepSaved = target.previousVideo.empty();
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

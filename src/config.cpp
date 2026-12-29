#include "app_state.h"
#include "ui/settings.h"

void SaveScreens() {
    const auto& ini = application->options.ini;
    if (application->monitorDevice.empty() &&
        !WritePrivateProfileStringW(L"screens", nullptr, nullptr, ini.c_str()))
        throw Failure{E_FAIL, L"Sauvegarde écrans"};
    auto write = [&](State& target) {
        if (target.keepSaved && target.options.video.empty())
            return;
        if constexpr (V0Build)
            if (!target.monitorDevice.empty())
                WritePrivateProfileStringW(L"sources", target.monitorDevice.c_str(),
                                           target.options.source.c_str(), ini.c_str());
        if (!target.monitorDevice.empty() &&
            !WritePrivateProfileStringW(L"screens", target.monitorDevice.c_str(),
                                        target.options.video.c_str(), ini.c_str()))
            throw Failure{E_FAIL, L"Sauvegarde vidéo par écran"};
    };
    write(*application);
    for (auto& child : application->children)
        write(*child);
    Save(application->options);
}
static bool HasSetting(const wchar_t* section, const std::wstring& key) {
    wchar_t value[16]{};
    GetPrivateProfileStringW(section, key.c_str(), L"<unset>", value, 16, application->options.ini.c_str());
    return wcscmp(value, L"<unset>") != 0;
}
std::wstring ReadSetting(const wchar_t* section, const std::wstring& key) {
    std::vector<wchar_t> value(32768);
    GetPrivateProfileStringW(section, key.c_str(), L"", value.data(), DWORD(value.size()),
                             application->options.ini.c_str());
    return value.data();
}
// Attach saved videos to the stable monitor identity. Older versions used \\.\DISPLAYn as key;
// a monitor moved to another connector keeps its video when its model leaves no doubt.
void AdoptScreenKeys(const std::vector<Screen>& screens) {
    const auto& ini = application->options.ini;
    auto connected = [&](const std::wstring& key) {
        return std::any_of(screens.begin(), screens.end(), [&](const Screen& s) { return s.device == key; });
    };
    auto model = [](const std::wstring& id) { // "\\?\DISPLAY#CND4DA2#"
        auto start = id.find(L'#');
        auto end = start == std::wstring::npos ? start : id.find(L'#', start + 1);
        return end == std::wstring::npos ? std::wstring() : id.substr(0, end + 1);
    };
    for (const auto& screen : screens) {
        if (HasSetting(L"screens", screen.device))
            continue;
        std::wstring old;
        if (HasSetting(L"screens", screen.gdi))
            old = screen.gdi;
        else if (auto wanted = model(screen.device); !wanted.empty()) {
            std::vector<wchar_t> keys(32768);
            GetPrivateProfileStringW(L"screens", nullptr, L"", keys.data(), DWORD(keys.size()), ini.c_str());
            int matches = 0;
            for (const wchar_t* key = keys.data(); *key; key += wcslen(key) + 1)
                if (_wcsnicmp(key, wanted.c_str(), wanted.size()) == 0 && !connected(key)) {
                    old = key;
                    ++matches;
                }
            if (matches != 1)
                continue;
        }
        if (old.empty())
            continue;
        for (const wchar_t* section : {L"screens", L"sources"}) {
            auto value = ReadSetting(section, old);
            if (WritePrivateProfileStringW(section, screen.device.c_str(), value.c_str(), ini.c_str()))
                WritePrivateProfileStringW(section, old.c_str(), nullptr, ini.c_str());
        }
    }
}
// A screen switched on after Plume gets its saved video back.
void RestoreScreens() {
    auto screens = Screens();
    AdoptScreenKeys(screens);
    for (const auto& screen : screens) {
        bool known = application->monitorDevice.empty() || application->monitorDevice == screen.device;
        for (auto& child : application->children)
            known = known || child->monitorDevice == screen.device;
        if (known)
            continue;
        auto video = ReadSetting(L"screens", screen.device);
        if (video.empty() || GetFileAttributesW(video.c_str()) == INVALID_FILE_ATTRIBUTES)
            continue;
        auto child = std::make_unique<State>();
        child->root = application;
        child->options = application->options;
        child->options.span = false;
        child->options.video = video;
        child->options.source = ReadSetting(L"sources", screen.device);
        child->monitorDevice = screen.device;
        CreateTargetWindow(*child);
        application->children.push_back(std::move(child));
        StartTarget(*application->children.back());
    }
}
void ChooseScreen(const Screen& screen) {
    if constexpr (V0Build) {
        ChooseV0Screen(screen);
        return;
    }
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.lpstrTitle = L"Choisir la vidéo de cet écran";
    dialog.lpstrFilter = L"Vidéos\0*.mp4;*.mov;*.m4v;*.wmv;*.avi;*.mkv\0Tous les fichiers\0*.*\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog))
        return;
    if (application->monitorDevice.empty()) {
        application->options.span = false;
        for (const auto& item : Screens())
            if (item.primary)
                application->monitorDevice = item.device;
        State* previous = state;
        state = application;
        AttachDesktop();
        state = previous;
    }
    State* target = application->monitorDevice == screen.device ? application : nullptr;
    for (auto& child : application->children)
        if (child->monitorDevice == screen.device)
            target = child.get();
    if (!target) {
        auto child = std::make_unique<State>();
        child->root = application;
        child->options = application->options;
        child->options.span = false;
        child->monitorDevice = screen.device;
        child->options.video = file;
        target = child.get();
        application->children.push_back(std::move(child));
        CreateTargetWindow(*target);
    } else {
        target->stop = true;
        SetEvent(target->wake.value);
        if (target->playback.joinable())
            target->playback.join();
        target->options.video = file;
    }
    StartTarget(*target);
    SaveScreens();
}

std::wstring ConfigPath() {
    wchar_t base[32768]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, 32768);
    if (!n || n >= 32768)
        throw Failure{E_FAIL, L"LOCALAPPDATA"};
    std::wstring dir = std::wstring(base) + (V0Build ? L"\\PlumeWallpaperV0" : L"\\PlumeWallpaper");
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        throw Failure{HRESULT_FROM_WIN32(GetLastError()), L"Créer dossier configuration"};
    std::wstring path = dir + L"\\settings.ini";
    CreateUnicodeIni(path);
    return path;
}
// Without a UTF-16 header, WritePrivateProfileString would lose characters outside the ANSI code page.
void CreateUnicodeIni(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        WORD bom = 0xFEFF;
        DWORD written = 0;
        WriteFile(file, &bom, sizeof(bom), &written, nullptr);
        CloseHandle(file);
    }
}
void Save(const Options& o) {
    if constexpr (V0Build)
        WritePrivateProfileStringW(L"wallpaper", L"importFps", o.importFps ? L"30" : L"0", o.ini.c_str());
    if (!WritePrivateProfileStringW(L"wallpaper", L"video", o.video.c_str(), o.ini.c_str()) ||
        !WritePrivateProfileStringW(L"wallpaper", L"scaling", o.fill ? L"fill" : L"fit", o.ini.c_str()) ||
        !WritePrivateProfileStringW(L"wallpaper", L"monitors", o.span ? L"span" : L"primary",
                                    o.ini.c_str()) ||
        !WritePrivateProfileStringW(L"wallpaper", L"battery", o.battery ? L"1" : L"0", o.ini.c_str()) ||
        !WritePrivateProfileStringW(L"wallpaper", L"compat", o.compat ? L"1" : L"0", o.ini.c_str()))
        throw Failure{HRESULT_FROM_WIN32(GetLastError()), L"Sauvegarder INI"};
}
// La pause choisie par l'utilisateur est gardée au prochain démarrage.
void TogglePause() {
    application->manualPause = !application->manualPause;
    if (!application->testMode &&
        !WritePrivateProfileStringW(L"wallpaper", L"paused", application->manualPause ? L"1" : L"0",
                                    application->options.ini.c_str()))
        Log(L"Pause non enregistrée dans l'INI");
    ForTargets(UpdatePause);
}
// Before 1.1.0 the Run entry had no argument, so the settings window opened at every sign-in.
// Only an entry that starts this very executable is rewritten; a disabled autostart stays disabled.
void UpgradeAutoStart() {
    wchar_t path[32768]{}, value[32768]{};
    DWORD bytes = sizeof(value);
    GetModuleFileNameW(nullptr, path, 32768);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"PlumeWallpaperV0",
                     RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS &&
        _wcsicmp(value, (L"\"" + std::wstring(path) + L"\"").c_str()) == 0)
        AutoStart(true);
}
void AutoStart(bool enable) {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                                     0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS)
        throw Failure{HRESULT_FROM_WIN32(status), L"Registre autostart"};
    if (enable) {
        wchar_t path[32768]{};
        GetModuleFileNameW(nullptr, path, 32768);
        std::wstring command = L"\"" + std::wstring(path) + (V0Build ? L"\" --background" : L"\"");
        status = RegSetValueExW(key, V0Build ? L"PlumeWallpaperV0" : L"PlumeWallpaper", 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(command.c_str()),
                                DWORD((command.size() + 1) * sizeof(wchar_t)));
    } else {
        status = RegDeleteValueW(key, V0Build ? L"PlumeWallpaperV0" : L"PlumeWallpaper");
        if (status == ERROR_FILE_NOT_FOUND)
            status = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    Check(HRESULT_FROM_WIN32(status), L"Modifier autostart");
}

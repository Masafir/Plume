#pragma once
#include "platform.h"
#include "resources/resource.h"
#ifdef PLUME_V0
constexpr bool V0Build = true;
constexpr wchar_t ClassName[] = L"PlumeWallpaper.V0.Window";
#else
constexpr bool V0Build = false;
constexpr wchar_t ClassName[] = L"PlumeWallpaper.Window";
#endif
constexpr UINT TrayMessage = WM_APP + 1, ErrorMessage = WM_APP + 2, NewVersionMessage = WM_APP + 3;
constexpr DWORD VideoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr DWORD AllStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
struct Handle {
    HANDLE value = nullptr;
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};
struct Options {
    std::wstring video, ini, source;
    bool fill = true, span = false, battery = true, compat = false;
    UINT importFps = 30;
};
struct SharedGpu {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    std::recursive_mutex renderMutex;
    SharedGpu();
};
struct Screen {
    std::wstring device; // Stable monitor identity: used for settings and State::monitorDevice.
    std::wstring gdi;    // \\.\DISPLAYn: Windows may renumber it at any boot. Display and arguments only.
    RECT rect{};
    bool primary = false;
    HMONITOR monitor = nullptr;
};
struct PreviewSurface {
    HWND window = nullptr;
    UINT width = 0, height = 0;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11VideoProcessorOutputView> output;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator;
    bool failed = false;
    UINT64 nextFrame = 0;
};
struct State {
    HWND window = nullptr, host = nullptr;
    Options options;
    std::atomic<bool> stop{false}, pause{false};
    std::atomic<UINT64> size{0};
    Handle wake;
    std::thread playback;
    bool locked = false, sleeping = false, manualPause = false;
    const wchar_t* pauseReason = L""; // affichée dans la fenêtre ; lue et écrite par le fil de l'interface
    UINT taskbarMessage = 0;
    Failure error{S_OK, L""}; // Published by PostMessage, read after joining thread.
    State* root = this;
    std::wstring monitorDevice;
    std::atomic<bool> active{true};
    std::vector<std::unique_ptr<State>> children;
    std::shared_ptr<SharedGpu> gpu;
    std::mutex gpuMutex;
    std::mutex logMutex;
    FILE* report = nullptr;
    std::atomic<UINT64> frames{0}, samples{0};
    std::atomic<UINT64> previewFrames{0};
    std::mutex previewMutex;
    PreviewSurface preview;
    UINT64 deadline = 0;
    SIZE_T peakWorkingSet = 0, peakPrivateBytes = 0;
    bool testMode = false;
    UINT64 startedTick = GetTickCount64();
    UINT_PTR timer = 0;
    bool auditMemory = false;
    bool auditNoRender = false;
    UINT decoderSamples = 0;
    bool flushLoop = false;
    bool bounded = V0Build;
    bool boundedLowLatency = V0Build;
    bool uiSmokeTest = false;
    bool showSettings = false;
    bool background = false; // started with the Windows session: no settings window
    std::wstring importTest;
    std::wstring importScreen;
    std::wstring forceEncoder; // tests : limite la préparation à un encodeur (« NVIDIA », « AMD », « Intel », « processeur »)
    Handle openSettingsRequest;
    std::wstring previousVideo, previousSource;
    bool keepSaved = false; // saved video unreadable for now: do not erase it from the settings
    UINT64 nextAudit = 0;
    UINT64 nextDiagnostics = 0;
};

// One State per monitor. The root additionally owns application configuration and shared GPU.
// Only the UI thread edits options/children; stop and join playback before changing a target.
extern thread_local State* state;
extern State* application;
std::vector<Screen> Screens();
void Log(const wchar_t* text);
void Audit(const wchar_t* stage, bool detail = false);
void Playback();
void StartTarget(State& target);
void CreateTargetWindow(State& target);
void AttachDesktop();
void UpdatePause();
void StopAll();
void Tick();
void Tray(bool remove = false);
LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
std::wstring ConfigPath();
void Save(const Options&);
void SaveScreens();
void TogglePause();
void AdoptScreenKeys(const std::vector<Screen>& screens);
std::wstring ReadSetting(const wchar_t* section, const std::wstring& key);
void CreateUnicodeIni(const std::wstring& path);
void RestoreScreens();
void CheckDisplays();
void ChooseScreen(const Screen&);
void AutoStart(bool enable);
void UpgradeAutoStart();
int RunApplication(HINSTANCE instance);

template <class F> void ForTargets(F fn) {
    State* previous = state;
    state = application;
    fn();
    for (auto& child : application->children) {
        state = child.get();
        fn();
    }
    state = previous;
}

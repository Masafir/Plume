#pragma once
#include "settings.h"
namespace v0 {
// Une façon de préparer la vidéo : encodeur matériel d'une carte graphique, ou processeur en dernier recours.
struct Encoder {
    std::wstring label;  // « la carte NVIDIA », « le processeur »…
    std::wstring decode; // options avant -i
    std::wstring encode; // options de l'encodeur H.264
};
struct Import {
    HANDLE process = nullptr, job = nullptr;
    std::wstring source, output, log, device;
    std::wstring progressFile;
    UINT fps = 0; // cadence demandée au lancement ; 0 = cadence d'origine
    std::vector<Encoder> chain; // essayés dans l'ordre jusqu'au premier succès
    size_t step = 0;
    UINT64 started = GetTickCount64();
    bool cancelled = false;
    double durationSeconds = 0;
    int lastPercent = 0;
    void Release() {
        if (job)
            CloseHandle(job);
        if (process)
            CloseHandle(process);
        job = process = nullptr;
    }
    ~Import() {
        Release();
    }
};
extern std::unique_ptr<Import> importing;
void UpdateImportProgress();
void ImportVideo(const std::wstring& source, const std::wstring& device);
void PollImport();
void CancelImport();
void ShutdownImport();
} // namespace v0

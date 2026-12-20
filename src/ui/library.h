#pragma once
#include "settings_state.h"
// Bibliothèque des vidéos déjà préparées (dossier cache), avec leur origine et une vignette.
namespace v0 {
constexpr int MaxScreens = 16;
constexpr UINT ThumbnailMessage = WM_APP + 10;
struct Prepared {
    std::wstring path, source;
    UINT fps = 0;                     // 30, ou 0 pour la cadence d'origine
    UINT64 size = 0, modified = 0;    // empreinte de la source ; 0 = inconnue, jamais réutilisée d'office
    UINT64 created = 0;
    std::vector<std::wstring> copies; // préparations identiques faites par les anciennes versions
    std::wstring Name() const;
    bool On(const std::wstring& device) const;
    bool InUse() const; // affichée, ou enregistrée pour un écran actuellement éteint
};
struct Pixels {
    UINT width = 0, height = 0;
    std::vector<BYTE> data; // BGRA
};
extern std::vector<Prepared> prepared; // une entrée par vidéo et cadence, la plus récente d'abord
void RefreshLibrary();
void RegisterPrepared(const std::wstring& output, const std::wstring& source, UINT fps);
std::wstring FindPrepared(const std::wstring& source, UINT fps); // vide si rien de réutilisable
bool GetThumbnail(const std::wstring& path, Pixels& pixels);     // sinon, demandée en arrière-plan
void ReleaseThumbnails();
UINT64 DeletePrepared(const Prepared& item); // octets libérés ; l'original n'est jamais touché
void TurnLibraryPage(int step);
} // namespace v0

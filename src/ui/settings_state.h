#pragma once
#include "settings.h"
#include "gpu_import.h"
#include <d2d1.h>
#include <dwrite.h>
#include <windowsx.h>
namespace v0 {
// Actions de l'interface, dessinée en Direct2D (pas de contrôles Win32 : seuls les aperçus sont des fenêtres).
enum class Action {
    None,
    Pause,        // pause / reprise de tous les écrans
    More,         // menu ⋯
    Update,       // installer la nouvelle version
    Choose,       // index = écran
    Remove,       // index = écran
    Cancel,       // annuler la préparation
    Fill,         // index 1 = remplir l'écran, 0 = vidéo entière
    Swap,         // échanger les vidéos de deux écrans
    UsePrepared,  // index = vidéo préparée × MaxScreens + écran
    DeletePrepared, // index = vidéo préparée
    LibraryPage,  // index = -1 page précédente, 1 page suivante
    Battery,      // index 1 = pause sur batterie, 0 = continuer
    ImportRate,   // index 1 = 30 images/s, 0 = cadence d'origine
};
struct Hit {
    D2D1_RECT_F rect{};
    Action action = Action::None;
    int index = 0;
    bool enabled = true;
};
struct Card {
    std::wstring device;
    HWND window = nullptr; // aperçu vidéo (rendu par le lecteur)
    D2D1_RECT_F bounds{};  // carte entière, en DIP
    D2D1_RECT_F preview{}; // zone de l'aperçu, en DIP
};
struct Theme {
    D2D1_COLOR_F bg, surface, hover, border, ink, muted, faint, accent, accentHover, accentInk, accentSoft, success,
        previewBg;
};

extern HWND panel;
extern UINT dpi;
extern std::vector<Screen> displays;
extern std::vector<Card> cards;
extern std::wstring message;
extern std::wstring progressDetail; // « 42 % · ≈ 12 s restantes » sur la carte en préparation
extern bool dark;
extern Theme theme;
State* Target(const std::wstring& device);
void Stop(State& target);
void Assign(const std::wstring& device, const std::wstring& video, const std::wstring& source);
void Error(Failure failure);
void ReleasePreviews();
void BindPreviews();
void BuildCards();
void PaintPanel();
void ApplyTheme();
void DiscardGraphics();
const Hit* HitAt(D2D1_POINT_2F p);
extern std::vector<Hit> hits;
extern Action hoverAction; // bouton survolé
extern int hoverIndex;
D2D1_POINT_2F PanelPoint(LPARAM l);
} // namespace v0

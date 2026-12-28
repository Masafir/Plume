#pragma once
#include <windows.h>

#include <string>

// Mises à jour : une question par jour à GitHub, que l'on peut désactiver ; rien n'est téléchargé sans un clic.
// Ce fichier est le même dans toutes les applications Masafir.
namespace update {

struct Product {
    const wchar_t* name;    // affiché
    const wchar_t* repo;    // dépôt GitHub et préfixe des fichiers publiés
    const wchar_t* version; // « 1.2.0 »
};

// Surveille en arrière-plan ; `message` est envoyé à `window` quand Available peut avoir changé.
void Watch(HWND window, UINT message, const Product& product);
std::wstring Available(); // la nouvelle version connue, ou vide
bool Daily(const Product& product);
void SetDaily(const Product& product, bool on);
// Les deux lignes communes à tous les menus.
void AddToMenu(HMENU menu, UINT check, UINT daily, const Product& product, bool enabled = true);

// Interroge GitHub et, si l'utilisateur le veut, télécharge et vérifie l'installateur.
// Vrai : il est prêt ; appeler InstallOnExit puis fermer l'application.
bool Check(HWND owner, const Product& product);
void InstallOnExit();
// Dernière chose à faire avant de quitter : lance l'installateur s'il a été demandé.
void LaunchInstaller();

} // namespace update

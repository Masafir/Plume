#pragma once
#include <windows.h>

// Recherche de mise à jour, à la demande seulement : rien ne part sur le réseau sans un clic.
// Ce fichier est le même dans toutes les applications Masafir.
namespace update {

struct Product {
    const wchar_t* name;    // affiché
    const wchar_t* repo;    // dépôt GitHub et préfixe des fichiers publiés
    const wchar_t* version; // « 1.2.0 »
};

// Interroge GitHub et, si l'utilisateur le veut, télécharge et vérifie l'installateur.
// Vrai : il est prêt ; appeler InstallOnExit puis fermer l'application.
bool Check(HWND owner, const Product& product);
void InstallOnExit();
// Dernière chose à faire avant de quitter : lance l'installateur s'il a été demandé.
void LaunchInstaller();

} // namespace update

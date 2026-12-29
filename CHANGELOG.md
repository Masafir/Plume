# Changelog

## 1.3.2 — 29 décembre 2026

### Ajouté
- La pause que vous mettez vous-même est gardée au prochain démarrage, jusqu’à ce que vous cliquiez sur « Reprendre ».
- La carte de l’écran l’indique : « En pause : à votre demande ».

## 1.3.1 — 28 décembre 2026

### Ajouté
- **Sur un portable, vous choisissez** si les fonds se mettent en pause ou continuent sur batterie, directement dans la fenêtre.
- La carte de chaque écran indique la raison de la pause : sur batterie, plein écran ou fond caché.

### Corrigé
- La première image s’affiche même si Plume démarre en pause. Avant, l’écran restait vide sur un portable débranché.
- Si le fichier préparé par la carte graphique n’est pas lisible, Plume recommence avec le processeur.

### Modifié
- Icône au trait plus fin.

## 1.3.0 — 28 décembre 2026

### Ajouté
- **Plume prévient quand une nouvelle version existe** : un bouton « Mise à jour » apparaît en haut de la fenêtre. Plume demande le numéro de la dernière version à GitHub une fois par jour, sans rien envoyer sur vous. Cela se désactive dans le menu ⋯.

## 1.2.0 — 28 décembre 2026

### Ajouté
- **Rechercher une mise à jour**, dans le menu ⋯ : Plume demande la dernière version à GitHub, vérifie l’empreinte du fichier téléchargé, l’installe si vous le voulez, puis se rouvre. Rien n’est vérifié sans un clic.
- Nouvelle icône.

## 1.1.0 — 20 décembre 2026

### Corrigé
- **Les fonds ne s’échangent plus entre les écrans.** Chaque vidéo est liée à l’identifiant du moniteur, et non plus au numéro `DISPLAYn` que Windows peut redistribuer. Les réglages existants sont repris au premier lancement.
- **Une vidéo déjà préparée n’est plus convertie à nouveau** : la copie existante est réutilisée si le fichier d’origine et la cadence choisie n’ont pas changé, même s’il a été renommé ou déplacé.
- **Une vidéo momentanément illisible garde sa place** : un disque absent ou un pilote pas encore prêt au démarrage n’efface plus l’affectation de l’écran.
- La fenêtre de Plume ne s’ouvre plus à chaque ouverture de session ; elle reste accessible depuis l’icône de notification.
- L’aperçu d’un écran se vide bien après « Retirer ».
- Un écran allumé ou rebranché après le lancement de Plume retrouve sa vidéo.

### Ajouté
- **Vidéos préparées** : la liste des vidéos du cache, avec vignettes. Un clic sur « Écran 1 » ou « Écran 2 » applique la vidéo sans conversion ; la corbeille supprime une copie devenue inutile, après confirmation.
- **Échanger** : inverse les vidéos de deux écrans.

## 1.0.1 — 19 décembre 2026

### Corrigé
- **Plume ne sollicite plus la carte graphique pour un fond que vous ne voyez pas.** La vidéo d’un écran se met en pause dès que des fenêtres cachent entièrement son fond. Auparavant, seule une application active en plein écran déclenchait la pause : derrière une fenêtre maximisée, ou un jeu ayant perdu le focus, le décodage continuait.

### Détails
- Chaque écran est géré séparément : couvrir l’un n’arrête pas la vidéo de l’autre.
- La lecture reprend en une seconde environ quand le fond redevient visible.
- Les fenêtres translucides ne déclenchent pas la pause, et un aperçu visible dans l’interface de Plume reste animé.

## 1.0.0 — 13 décembre 2026

Première version stable.

- Préparation des vidéos sur NVIDIA (NVENC), AMD (AMF) et Intel (Quick Sync), avec repli automatique sur le processeur.
- Nouvelle interface claire ou sombre : une carte par écran avec aperçu animé, état et boutons.
- Glisser-déposer d’une vidéo sur la carte d’un écran.
- Progression de la préparation affichée sur la carte, avec un bouton Annuler.

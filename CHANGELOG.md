# Changelog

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

<div align="center">

<img src="assets/plume.png" alt="Plume icon" width="128" />

# Plume

**A little motion on your desktop.**

Video wallpapers for Windows, one video per screen, with a native player designed to go easy on resources.

<a href="https://github.com/Masafir/Plume/releases/latest/download/Plume-1.3.2-Setup.exe"><img src="https://img.shields.io/badge/Download-Plume%201.3.2%20for%20Windows-2D68DC?style=for-the-badge&logo=windows&logoColor=white" alt="Download Plume 1.3.2 for Windows" height="44" /></a>

<sub>Windows 11 x64 · installs without administrator rights · <a href="https://github.com/Masafir/Plume/releases/latest">other files</a></sub>

<sub>The interface is in French for now.</sub>

![Version](https://img.shields.io/badge/version-1.3.2-648cff)
![Windows](https://img.shields.io/badge/Windows-11%20x64-0078D4)
![C++](https://img.shields.io/badge/C%2B%2B-20-00599C)
![License](https://img.shields.io/badge/license-MIT-38a169)

</div>

---

## Why Plume?

Plume started from a simple idea: enjoy an animated wallpaper without bundling a browser or a big framework. The project uses C++ and the Windows video components to play local files behind the desktop icons.

The priority is to lower memory use and stay unobtrusive. Optimization continues, based on real measurements.

## What you can do

- **A different video on each screen**, from a light or dark interface with animated previews; drag a video onto a screen to put it there.
- **Prepared videos one click away**: pick an already converted video and its screen, or swap the videos of two screens, without preparing them again.
- **Looped playback**, filling the screen or showing the whole picture.
- **Video preparation on the graphics card** (NVIDIA, AMD or Intel), with automatic fallback to the processor, progress and estimated time left.
- **Imports capped at 30 fps by default**, or keep the original frame rate if you prefer.
- **Automatic pause** in full screen, when windows completely cover the wallpaper, when the PC is locked and during sleep. On a laptop, you choose whether Plume pauses on battery (the default) or keeps running.
- **Runs in the background**: closing the interface leaves the wallpapers running.
- **Start at sign-in**, optional.

Original videos are left untouched. If preparation is needed, Plume creates a local copy; FFmpeg closes when that step is done.

## Install and get started

1. Download **[Plume-1.3.2-Setup.exe](https://github.com/Masafir/Plume/releases/latest/download/Plume-1.3.2-Setup.exe)** (or another version from the [releases page](https://github.com/Masafir/Plume/releases)).
2. Run the setup and choose your shortcuts. It installs for your user account, without administrator rights.
3. If offered, install **FFmpeg** to prepare your videos. This option needs an Internet connection.
4. Open **Plume**, then click **Choisir une vidéo** (choose a video) on a screen's card, or drag a file onto it. Repeat for the other screens.

While a video is being prepared, the previous one keeps playing. A long 4K video can take several minutes: the bar shows the actual progress.

**Day to day:** close the interface to leave Plume running; use the notification icon to reopen it, pause or quit.

> The setup is not signed: Windows may show an unknown publisher warning. Download it from this project's releases. The [installation guide](docs/INSTALLATION.md) (in French) covers the Windows warnings, the portable version and uninstalling.

## Requirements

| Item | Requirement |
| :--- | :--- |
| System | 64-bit Windows 11, Explorer desktop and Media Foundation |
| Video playback | D3D11-compatible GPU with H.264 hardware decoding |
| Video preparation | FFmpeg; NVIDIA (NVENC), AMD (AMF) or Intel (Quick Sync) card, otherwise the processor |
| Storage | Free space for the prepared video copies |

Plume has been tested on an **NVIDIA RTX 2070 SUPER**. On AMD and Intel, preparation uses their hardware encoder; if it fails, Plume switches to the processor by itself. Windows N requires the Media Feature Pack.

The player needs no additional .NET, Electron or Visual C++ runtime. Videos that are already compatible can be played without FFmpeg.

## What about performance?

The player uses **Media Foundation and D3D11**. Decoded frames stay in GPU textures; video processing handles conversion and scaling without bringing the pixels back to CPU memory. Previews reuse the wallpaper frames that are already decoded.

This reduces the player's work, but the Windows components and the driver also have a memory cost. **The goal of less than 50 MB of RAM has not been reached yet.** Tests with two 4K videos at 30 fps showed about **120–160 MB**, depending on the session, on the development machine. These figures do not guarantee what it will use on another setup.

The next step is to cut resource use further, based on measurements and real tests. The project does not promise zero consumption or universal compatibility.

## Privacy and current limitations

Your videos stay on your computer. Plume collects no telemetry and does not need the Internet during playback. Only the optional FFmpeg installation and updates use the network. Once a day, Plume asks GitHub for the number of the latest version. If there is a new one, a **“Mise à jour”** (update) button appears at the top of the window: one click downloads it, checks its SHA-256 and installs it. Nothing about you is sent. To turn the daily check off, untick **“Vérifier les mises à jour une fois par jour”** in the ⋯ menu.

The validated video profile is **progressive SDR H.264**. HDR and some unusual formats remain limited. Multi-GPU setups, screen changes, DPI and resuming from sleep still need testing on other machines. The cache of prepared copies is not cleaned automatically; delete unneeded copies from the interface.

## A problem or an idea?

[Open an issue](https://github.com/Masafir/Plume/issues) with your Plume version, Windows version, GPU, number of screens and the steps to reproduce the problem. For a video issue, include the resolution, codec and frame rate if you know them.

Logs are in `%LOCALAPPDATA%\PlumeWallpaperV0`. Read them before sharing: they may contain personal paths.

## For developers

The project is written in **C++20 / Win32**, with CMake and MSVC. The player, rendering, desktop handling and interface are separate in the sources.

To build it, install Visual Studio Build Tools 2022 with the C++ x64 tools, CMake and the Windows SDK **10.0.28000** or later, then run:

```powershell
.\build.ps1
```

The version with the interface is written to `dist\V0\PlumeV0.exe`. To produce the setup and archives (requires Inno Setup 6): `.\tools\build-release.ps1`.

The detailed documentation is in French:

| Documentation | Contents |
| :--- | :--- |
| [Installation and use](docs/INSTALLATION.md) | Installation, settings and troubleshooting |
| [Development](DEVELOPMENT.md) | Code organization and useful commands |
| [Architecture](ARCHITECTURE.md) | Technical choices and video pipeline |
| [Memory measurements](MEMORY-AUDIT.md) | Analysis method and results |
| [Changelog](CHANGELOG.md) | What's new and fixed in each version |
| [Distribution](docs/DISTRIBUTION.md) | Building the setup and publishing |
| [Security review](docs/SECURITY-REVIEW.md) | What was checked and the limits of the review |

## License

Plume is an open project under the [MIT license](LICENSE), created by **Masafir**. You may use, modify and redistribute the code as long as you keep the license notices. FFmpeg and the other components keep their own licenses: see the [third-party notices](THIRD-PARTY-NOTICES.md).

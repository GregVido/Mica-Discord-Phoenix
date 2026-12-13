<div align="center">
  <img src="assets/logo-animated.gif" width="124" alt="Animated orange Phoenix flame">

  <h1>Mica Discord Phoenix</h1>

  <p>Windows 11 backdrops and a custom surface palette for Discord Phoenix.</p>

  <a href="https://github.com/GregVido/Mica-Discord-Phoenix/releases/latest"><strong>Download for Windows</strong></a>
  · <a href="#quick-start">Quick start</a>
  · <a href="#updates">Updates</a>

  <p><a href="https://github.com/GregVido/Mica-Discord-Phoenix/actions/workflows/release.yml"><img src="https://github.com/GregVido/Mica-Discord-Phoenix/actions/workflows/release.yml/badge.svg" alt="Windows build and release status"></a></p>
</div>

![Animated comparison of Acrylic, Mica and Mica Alt on Discord Phoenix. The wallpaper around the window remains visible.](assets/backdrops-animated.gif)

<details>
  <summary>See the WinUI settings</summary>
  <p align="center"><img src="assets/app-preview.jpg" width="720" alt="Mica Discord Phoenix settings with backdrop choices, HDR protection, palette presets, and individual surface controls"></p>
</details>

## Make it yours

- Pick **Acrylic**, **Mica**, **Mica Alt**, or **Solid** in the WinUI 3 app.
- Start with **Graphite**, **Ember**, **Glacier**, or **High contrast**. Set a color and opacity for each of the nine surfaces, including chat, the server rail, sidebars and composer.
- Adjust a color, opacity or translucent backdrop and see the change in the current Discord window. **Save profile** keeps your edits for the next launch.
- Use **Automatic** HDR protection to keep text readable. On HDR it applies your colors with opaque surfaces. **Allow translucency on HDR** is experimental.

## Quick start

1. Install **Mica-Discord-Phoenix-Setup-x64.exe** from [GitHub Releases](https://github.com/GregVido/Mica-Discord-Phoenix/releases/latest). It includes the native renderer and the WinUI runtime.
2. Use **Windows 11 x64 (22H2 or later)** and the native Discord Phoenix client in the default dark theme. The native renderer needs no WinDbg, CDB or Python installation.
3. Quit Discord from the notification area. Open **Mica Discord Phoenix Settings**, choose your look, and select **Save and open Discord**.
4. Open Discord from **Discord with Mica** next time. In **Launch & updates**, you can add a desktop shortcut, use the standard Discord Start menu shortcut, or start themed Discord at Windows sign-in.

The app applies your profile while Phoenix runs and keeps its installed files intact. Direct launches, including `discord://` links, can bypass the Mica shortcuts. If you enable Mica's sign-in option, turn off Discord's own sign-in launch to avoid duplicate launches.

## Discord compatibility

Each launch selects the most recent installed Phoenix version and checks its native rendering layout. Compatible builds can keep their colors and backdrops when a Discord update moves the renderer inside the executable. Mica has been tested with **Phoenix 2.0.101321 x64**. If Discord changes the renderer substantially, Mica uses the verified capabilities that remain. With **Window effects only**, a Windows backdrop can be set while Discord's own panels may stay opaque. Private renderer changes may need a Mica update.

## Updates

The app checks GitHub Releases when settings open. To install a newer version, open **Launch & updates**, quit any Mica-managed Discord session, and select **Download and install**. The app verifies the installer against GitHub's published SHA-256 digest before opening it. Your profile and eligible Mica shortcuts carry over.

## Troubleshooting

| What you see | What to check |
| --- | --- |
| **HDR protection active** | Your palette is applied to opaque surfaces. Use an SDR display for the transparent backdrop. |
| **Discord is already running** | Quit it from the notification area and reopen it through the Mica shortcut. |
| **Window effects only** | The newest installed build has a different renderer layout. Check for a Mica update. |
| **Renderer stopped** | Select **Open profile and launch log folder** in **Launch & updates**. The files are in `%LOCALAPPDATA%\Mica Discord Phoenix`. |

## Build and release

Use a Visual Studio 2026 Developer PowerShell with **Desktop development with C++** and a current Windows 11 SDK.

```powershell
msbuild .\app\MicaDiscordPhoenix.vcxproj /restore /p:Configuration=Release /p:Platform=x64
```

Open `app\bin\x64\Release\MicaDiscordPhoenix.exe`. Keep the output directory together. To make an installer locally, install Inno Setup 6 and run `.\scripts\package_app.ps1`.

The [Windows release workflow](.github/workflows/release.yml) can build the installer on demand. To publish a release, update `app/Version.h` and push the matching `vMAJOR.MINOR.PATCH` tag. The workflow builds the app and attaches the installer and checksum to the release.

Mica Discord Phoenix is an independent appearance tool for Discord Phoenix.

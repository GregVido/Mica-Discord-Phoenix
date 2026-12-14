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
- Turn on **Keep backdrop visible in the background** in **Appearance** to keep the selected material visible while working in another app. **Save profile** keeps this preference for your next Discord launch.
- Start with **Graphite**, **Ember**, **Glacier**, or **High contrast**. Set a color and opacity for each of the nine surfaces, including chat, the server rail, sidebars and composer.
- Adjust a color, opacity or translucent backdrop while Discord is in the background. The active Discord window redraws automatically. **Save profile** keeps your edits for the next launch.
- Use **Automatic** HDR protection to keep text readable. On HDR it applies your colors with opaque surfaces. **Allow translucency on HDR** is experimental.

## Quick start

1. Install **Mica-Discord-Phoenix-Setup-x64.exe** from [GitHub Releases](https://github.com/GregVido/Mica-Discord-Phoenix/releases/latest). It includes the native renderer and the WinUI runtime.
2. Use **Windows 11 x64 (22H2 or later)** and the native Discord Phoenix client in the default dark theme. The native renderer needs no WinDbg, CDB or Python installation.
3. Open **Mica Discord Phoenix Settings**. Under **Launch & updates**, choose your **Channel**. The app lists Discord, Canary, PTB, and Development and shows what is installed for the selected channel.
4. Quit Discord from the notification area, choose your look, and select **Save and open Discord**.
5. Turn on **Apply effects when Discord opens normally** to use Discord's own executable or shortcut. The monitor starts immediately and runs again whenever you sign in to Windows. You can also launch from **Discord with Mica** or have Mica open themed Discord at sign-in.

The monitor follows the selected channel, including when a Discord update changes its version folder. Mica applies the profile in memory and keeps Discord's installed files intact. If Discord already had a window when Mica connected, restart it with the monitor running or use **Save and open Discord** after quitting Discord to initialize the native backdrop. If you enable Mica's option to open Discord at sign-in, turn off Discord's own sign-in launch to avoid duplicate launches.

## Discord compatibility

Mica checks the rendering layout of the installed Discord build. Compatible builds can keep their colors and backdrops when a Discord update moves the renderer inside the executable. Acrylic and the native palette have been tested with **Discord Phoenix 2.0.101321 x64**. A read-only check of **Canary 2.0.101582** found a different renderer layout. Classic clients and incompatible Phoenix builds use **Window effects only**, where Discord's panels may stay opaque. Private renderer changes may need a Mica update.

## Updates

The app checks GitHub Releases when settings open. To install a newer version, open **Launch & updates**, quit any Mica-managed Discord session, and select **Download and install**. The app verifies the installer against GitHub's published SHA-256 digest before opening it. Your profile and eligible Mica shortcuts carry over.

## Troubleshooting

| What you see | What to check |
| --- | --- |
| **HDR protection active** | Your palette is applied to opaque surfaces. Use an SDR display for the transparent backdrop. |
| **Discord colors are visible but the backdrop is opaque** | Quit Discord completely and reopen it with the monitor enabled or from **Discord with Mica**. |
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

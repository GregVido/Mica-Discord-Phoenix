<div align="center">
  <img src="assets/logo-animated.gif" width="124" alt="Animated orange Phoenix flame">

  <h1>Mica Discord Phoenix</h1>

  <p>Give Discord Phoenix a Windows 11 backdrop. Tune its colors live and share your favorite themes.</p>

  <a href="https://github.com/GregVido/Mica-Discord-Phoenix/releases/latest"><strong>Download for Windows</strong></a>
  · <a href="#quick-start">Quick start</a>
  · <a href="#theme-gallery">Theme gallery</a>
  · <a href="#updates">Updates</a>

  <p><a href="https://github.com/GregVido/Mica-Discord-Phoenix/actions/workflows/release.yml"><img src="https://github.com/GregVido/Mica-Discord-Phoenix/actions/workflows/release.yml/badge.svg" alt="Windows build and release status"></a></p>
</div>

![Acrylic, Mica and Mica Alt on Windows 11. A sliding comparison shows how each backdrop changes the same Discord window with the Ember theme.](assets/ember-backdrops-5dd4ebab.gif)

<p align="center">
  Compare full-size screenshots &nbsp;·&nbsp;
  <a href="assets/preview-acrylic.jpg">Acrylic</a> &nbsp;·&nbsp;
  <a href="assets/preview-mica.jpg">Mica</a> &nbsp;·&nbsp;
  <a href="assets/preview-mica-alt.jpg">Mica Alt</a>
</p>

<details>
  <summary>See the theme editor</summary>
  <p align="center">
    <a href="assets/theme-editor-9c8466b2.jpg"><img src="assets/theme-editor-9c8466b2.jpg" width="900" alt="The Colors tab of the theme editor with the theme library, surface list and Discord accent color and opacity controls"></a>
  </p>
</details>

## Theme gallery

**Ember** is the default for new profiles. Updating the app keeps your saved look. Choose a preset under **Themes → Colors** to preview it in Discord.

All four screenshots use Acrylic on the same desktop. Select an image to see it at full size.

<table>
  <tr>
    <td width="50%" align="center">
      <a href="assets/preview-acrylic.jpg"><img src="assets/preview-acrylic.jpg" alt="Ember with warm plum panels and an orange Home flame"></a><br>
      <strong>Ember</strong> · Default
    </td>
    <td width="50%" align="center">
      <a href="assets/theme-graphite.jpg"><img src="assets/theme-graphite.jpg" alt="Graphite with charcoal panels and a silver-blue Home flame"></a><br>
      <strong>Graphite</strong>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <a href="assets/theme-glacier.jpg"><img src="assets/theme-glacier.jpg" alt="Glacier with translucent navy panels and a bright blue Home flame"></a><br>
      <strong>Glacier</strong>
    </td>
    <td width="50%" align="center">
      <a href="assets/theme-high-contrast.jpg"><img src="assets/theme-high-contrast.jpg" alt="High contrast with nearly opaque dark panels and a yellow Home flame"></a><br>
      <strong>High contrast</strong>
    </td>
  </tr>
</table>

## Make it yours

- Pick **Acrylic**, **Mica**, **Mica Alt**, or **Solid** in the WinUI 3 app.
- To keep the material visible while working in another app, turn on **Keep backdrop visible in the background** under **Themes → Backdrop**.
- Open **Themes → Colors** and choose a surface from the list. The large preview shows the fill at full strength. The smaller checkerboard shows how the surface opacity affects it.
- Choose **Solid**, **Linear** or **Radial** for any of the ten background surfaces. Set **Color A** and **Color B**, or swap them with the arrow button. Linear gradients run from A to B at an angle of 0–360° (0° points up, 90° points right). Radial gradients start at A in the center and reach B at the edges.
- **Discord accent** and **Shadows** have their own single-color controls. **Reset palette** restores Ember's colors and animated Home flame and clears surface blur.
- Adjust a color, opacity or translucent backdrop while Discord is in the background. Managed clients redraw automatically. **Apply to Discord** saves your current look for future launches.
- **Keep chat text readable** adds contrast behind messages and usernames as you lower **Main content** opacity. For a frosted profile, start with **Profile card background** at 45% opacity and 20 px of blur.
- In **Themes → Window & icon → Window frame**, choose a system, custom-color, or hidden border and set the corner style. Windows keeps maximized and snapped windows square.
- Use **Automatic** HDR protection to keep text readable. On HDR it applies your colors with opaque surfaces. **Allow transparency on HDR** is experimental.

## Quick start

1. Install **Mica-Discord-Phoenix-Setup-x64.exe** from [GitHub Releases](https://github.com/GregVido/Mica-Discord-Phoenix/releases/latest). It includes the native renderer and the WinUI runtime.
2. Use **Windows 11 x64 (22H2 or later)** and the native Discord Phoenix client in the default dark theme. The native renderer needs no WinDbg, CDB or Python installation.
3. Open **Mica Discord Phoenix Settings** and go to **Installations**. Select **Install effects** for a detected client. Discord, Canary, PTB, and Development can be configured individually when installed on the PC.
4. Mica closes the selected client if it is running, starts the monitor, and opens Discord through its official launcher. The status shows when effects are active. On Stable the app uses %LOCALAPPDATA%\Discord\Discord.exe when present.
5. In **Themes**, select a saved theme to use it now and whenever Discord starts, including at Windows sign-in. Use **Apply to Discord** to keep a custom look. To undo the integration for one client, choose **Remove effects** on its installation card.

The monitor follows updates to registered clients. Effects are applied in memory, and each client keeps its original executable and files. If Mica attaches to a window late, use **Restart with effects** to initialize its native backdrop. **Settings** includes optional Windows sign-in and shortcut controls.

Mica follows your Windows display language by default. Choose **Settings → Language** or **Paramètres → Langue** to switch between English and French. Mica remembers your choice. When the Windows display language is set to another language, Mica uses English.

For a registered client, switching from Electron back to Phoenix in Discord’s settings reapplies the saved look automatically. You can close the Mica settings window during the switch. If Phoenix opens before the monitor can apply the full look, Mica waits for Discord to finish starting and reopens it once with the saved profile.

## Theme library

- Under **Themes → Colors**, use **Discord accent** to recolor blue buttons, banners and highlights in Phoenix. Buttons darken on hover. The slider scales the original opacity, so highlights stay subtler than buttons. The reset arrow restores Discord blue (`#5865F2`) at 100%. Older themes keep the original blue. Text, links and images keep their own colors.
- In **Themes → Colors**, each surface has its own **Blur** slider from 0 to 40 px. It softens the background under that area while keeping text and controls sharp. You can save, export and import the strengths. Older themes start at 0 px. The effect is easiest to see through translucent surfaces over a detailed background image.
- For messages visible through a profile, turn on **Blur Discord content behind profiles** and bring Discord to the foreground before opening the card. Mica holds a reduced view of the Discord window in memory and freezes the blurred view behind the open card. Reopen the profile if it was already open or the window was resized. When Windows capture is unavailable, only the underlying background is blurred.
- Window capture is optional and off by default. Windows may show its capture border. Only the active managed Discord window is sampled, with no recording, upload or desktop capture. Close the card to discard its frozen view. Turn the option off, set profile blur to zero or close the editor to stop sampling. Permission is never saved in a theme or restored at startup.
- Under **Shadows**, pick a color for the fades above the message box and account panel, at the edge of the chat title and below the search field in Discord settings. Scroll down in the settings sidebar to see the search shadow, then adjust its color and opacity in Mica while the panel stays open. At 0% the shadow disappears. The Windows desktop shadow is unchanged.
- **New theme** saves the current editor under a name. Choosing a theme in **Theme library** makes it the startup theme for all managed clients. Use **Save changes** to update that theme after adjusting its preview. **Rename** keeps it selected. **Delete** returns to the last custom settings.
- **Export** writes the displayed theme to a JSON file, including the gradient type, both colors and the angle for each surface. Older themes open with solid colors. **Import** adds a shared theme or an older Mica profile to your library. If a name already exists, the imported theme gets a numbered suffix.
- **Themes → Window & icon → Discord Home icon** lets you keep the original logo, use the built-in animated flame, or pick an image. On supported Phoenix builds, the flame, photos and GIFs are drawn directly in the server rail. They follow Home as you resize the window or receive new messages. If Discord temporarily draws an incomplete button, Mica retries when the window is idle. Ambiguous tiles and unread avatars keep their original images.
- **Animated flame** uses the app’s flame animation in your theme color. The flame and custom GIFs pause extra redraws during server hover, menu navigation and window drags. They resume automatically when idle. Covering Home, minimizing Discord or turning off Windows animations also pauses the extra redraws.
- **Context menus and tooltips** use Color A from Cards and controls and keep Discord’s original opacity and fade. Mica darkens bright tooltip colors to keep white labels readable. Keyboard shortcuts retain their original styling. If you preview a theme while a menu or tooltip is open, the preview finishes updating when it closes.
- **Custom Home icons** support PNG, JPG, BMP and animated GIF files up to 2 MB. Transparent edges show the rail underneath. The image is included in theme exports. Still images need no animation timer.
- **Themes → Backdrop → Background image** accepts JPG, PNG, BMP and animated GIF files up to 16 MB. Adjust opacity, blur and zoom live in Discord. The image fills the window at 100% zoom. Zoom in to move the crop horizontally or vertically. At 50% the crop is centered on that axis. GIFs loop and pause when Discord is minimized. Solid mode and opaque HDR protection hide the image.
- Mica keeps a local copy of each selected background. Theme exports include the original file and its metadata, so remove private images before sharing a theme.
- **Apply to Discord** saves an edited look as your custom settings without overwriting a named theme. Choose **Current editor** to return to those settings. Unsaved slider and color previews stay temporary.

## Discord compatibility

Mica checks the build Discord actually launches, even when the updater has already staged a different version. It rechecks replaced executables and retries incomplete downloads at launch. The native palette and Acrylic have been tested on **Discord Phoenix Stable 2.0.101321 and 2.0.101652 x64** and **Development 2.0.101686 x64**.

Discord can change its renderer between releases. If Mica cannot verify the animation layout, it keeps Discord’s Home icon and tooltip animation. Classic clients and unrecognized renderers use **Window effects only**, where Discord’s panels may stay opaque. These modes never place a separate icon window over Discord.

## Updates

The app checks GitHub Releases when it opens. To install a newer version, open **Settings**, quit any Mica-managed Discord sessions, and select **Download and install**. The app verifies the installer against GitHub's published SHA-256 digest before opening it. Your themes, active profile, and client registrations carry over.

## Troubleshooting

| What you see | What to check |
| --- | --- |
| **HDR protection active** | Your palette is applied to opaque surfaces. Use an SDR display for the transparent backdrop. |
| **Discord colors are visible but the backdrop is opaque** | Select **Restart with effects** for that client in **Installations**. |
| **Open · Electron** | Discord started its classic client even though Phoenix is installed. Restart with effects to request Phoenix through the official launcher. Mica gives Phoenix time to finish starting before a configuration change closes it. |
| **Window effects only** | Mica could not verify the running client’s renderer. Check for a Mica update. |
| **Effects are inactive** | Select **Open theme files and launch logs** in **Settings** to review the last launch. |

## Build and release

Use a Visual Studio 2026 Developer PowerShell with **Desktop development with C++** and a current Windows 11 SDK.

```powershell
msbuild .\app\MicaDiscordPhoenix.vcxproj /restore /p:Configuration=Release /p:Platform=x64
```

Open `app\bin\x64\Release\MicaDiscordPhoenix.exe`. Keep the output directory together. To make an installer locally, install Inno Setup 6 and run `.\scripts\package_app.ps1`.

The [Windows release workflow](.github/workflows/release.yml) can build the installer on demand. To publish a release, update `app/Version.h` and push the matching `vMAJOR.MINOR.PATCH` tag. The workflow builds the app and attaches the installer and checksum to the release.

Mica Discord Phoenix is an independent appearance tool for Discord Phoenix.

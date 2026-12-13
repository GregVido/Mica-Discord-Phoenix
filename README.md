<p align="center">
  <img src="assets/logo-animated.gif" alt="Animated amber flame logo" width="144">
</p>

# Mica Discord Phoenix

Windows 11 backdrops and adjustable surface colors for the native Discord Phoenix client. The mod targets Phoenix **2.0.101321 x64** on the supported DirectComposition build. Use Discord's default dark appearance.

## Backdrop previews

![Discord Phoenix with an Acrylic backdrop and the desktop visible around the window](assets/preview-acrylic.jpg)

**Acrylic** in the demo group. The capture shows the wallpaper around the window so you can compare it with the backdrop inside Phoenix. The server and direct-message lists are blurred.

| Mica | Mica Alt |
| --- | --- |
| ![Mica in Phoenix](assets/preview-mica.jpg) | ![Mica Alt in Phoenix](assets/preview-mica-alt.jpg) |

## What you can customize

- **Acrylic** reveals what is behind Discord with a blur. **Mica** and **Mica Alt** use the Windows wallpaper. **Solid** uses opaque rendering.
- Set a color and an opacity from 0 to 100 for the window base, title bar and header, server rail, channel and DM list, main content, member and profile sidebar, message composer, account and voice panel, and cards and controls.
- **Palette preset** offers **Graphite**, **Ember**, **Glacier**, and **High contrast**. Choose **Custom** to return to your individual settings. Presets leave the chosen backdrop and HDR policy in effect.
- **HDR text protection** defaults to **Automatic**. On a display reporting HDR, Phoenix uses its opaque rendering so the text stays readable. **Always use solid rendering** applies that policy on every display. **Allow translucency on HDR** retains the backdrop and is experimental. The default palette uses darker, more opaque surfaces for contrast.

The mod edits background shapes, and Discord still chooses the colors of text, links, avatars and attachments. Opacity is per surface. Where layers overlap, their opacity combines. The renderer exposes geometry and colors, so area rules are tuned for this build and some views, including custom themes and pop-outs, may keep Discord's own styling.

## Install locally in Windhawk

1. In Windhawk, choose **Create a new mod** and paste all of [the mod source](mods/mica-discord-phoenix.wh.cpp).
2. Select **Compile mod**, enable it, then fully quit and restart the native Phoenix client. If the Discord shortcut opens the Electron client, launch the matching Phoenix executable directly.
3. Open the mod's **Settings** tab to select a backdrop and set the colors and opacity. On Windhawk 1.7.3, enter the numbers and `#RRGGBB` colors in its standard fields. Windhawk 2.0 can show sliders and color pickers.

If Phoenix starts on HDR with Automatic protection, restart it on SDR to activate translucency there. Restart Phoenix after disabling the mod to restore the normal renderer. Updates to Discord or Windows may change the graphics layout, in which case the mod's build checks keep it from loading.

## If the mod has no visible effect

1. Confirm that Discord is running from a `phoenix-2.0.101321` folder. A path containing `app-1.0.*` belongs to the classic Electron client. The Windows shortcut starts the updater, which chooses the client according to Discord's active distribution. Use **Discord Settings → Phoenix** to switch if Discord offers the option. You can also open the verified native version directly from PowerShell.

   ```powershell
   & "$env:LOCALAPPDATA\Discord\phoenix-2.0.101321\Discord.exe"
   ```

2. On an HDR display, **Automatic** deliberately keeps Phoenix opaque. To test translucency, choose **Allow translucency on HDR** under **HDR text protection**, choose **Acrylic**, and save. Fully quit the native Phoenix instance and re-open it after saving. Closing its window may leave it running in the notification area.
3. If the result is still opaque, enable the mod's logging in Windhawk and open the log output. An unsupported-build message indicates that the renderer or DirectComposition build needs a compatibility update. [Windhawk troubleshooting guide](https://github.com/ramensoftware/windhawk/wiki/Troubleshooting)

The Windows backdrop APIs are documented. The code that makes Phoenix's own backgrounds translucent reads private GPUI structures and is specific to the tested builds. A newer Phoenix release needs its layout verified before it can be added to the mod.

## Preview and export a palette

The companion panel is optional. It requires Python 3.11 or later with Tkinter and the x64 `cdb.exe` bundled with WinDbg or the Windows SDK.

```powershell
python .\scripts\launch_phoenix_mica.py
```

Pick a backdrop with the radio buttons. Load a palette preset or use the swatches and sliders to tune each surface. **Start preview** opens Phoenix. **Apply** changes the palette on the next rendered frame and switches between the three translucent materials while the preview is running. Stop and restart to change the Solid or HDR policy. **Save profile** stores your settings in `local-profile.json`. **Export Windhawk mod** writes a single `.wh.cpp` file with your settings as its defaults. Windhawk may retain previously saved settings when recompiling a mod with the same ID.

Close other Phoenix instances before previewing. Use either the Windhawk mod or the debugger preview for a given process. The preview has debugger overhead. The Windhawk mod is the normal installation path. The preview's Automatic policy checks the primary display before launch. The mod checks the actual Phoenix window's monitor.

To run a preview from PowerShell without the editor, pass a backdrop explicitly.

```powershell
python .\scripts\launch_phoenix_mica.py --backdrop acrylic
python .\scripts\launch_phoenix_mica.py --backdrop acrylic --hdr experimental
```

## Publish to the Windhawk catalog

1. Test the mod through a normal Windhawk installation, including switching materials, changing settings, and restarting after disable. Test SDR and HDR separately. Read the [submission checklist](https://github.com/ramensoftware/windhawk-mods/wiki/Submission-checklist) and search the catalog for overlapping mods.
2. Fork [ramensoftware/windhawk-mods](https://github.com/ramensoftware/windhawk-mods) and create a branch. Add only `mods/mica-discord-phoenix.wh.cpp`. Keep the companion scripts, README and artwork in your project repository. The catalog page uses the readme embedded in the `.wh.cpp` file.
3. Add `@author` and `@github` to the metadata. The `@github` URL must match the GitHub account that opens the PR. Choose a license before submission. The catalog uses MIT when `@license` is absent.
4. Open a PR against `main`, keep its template, and complete the **Mod authorship** section. Run `/ai-review` on the PR, address the feedback, and comment `/ready-for-reviewer` when it is ready for human review. See the [submission and update process](https://github.com/ramensoftware/windhawk-mods/wiki).

The installed Windhawk renderer loads mod images from supported HTTPS hosts such as raw GitHub. Once the three redacted previews are available at a public raw GitHub URL, generate the source for Windhawk with their URLs in the **Backdrop previews** section. Pass the directory URL that ends at `assets` and an output path.

```powershell
python .\scripts\embed_windhawk_previews.py "https://raw.githubusercontent.com/OWNER/REPOSITORY/main/assets" .\for-windhawk\mica-discord-phoenix.wh.cpp
```

## Assets

The project uses an original orange flame over a glass tile. [logo.png](assets/logo.png) is the static asset, and [logo-animated.gif](assets/logo-animated.gif) loops with flickering embers. Rebuild them with `python .\scripts\build_logo.py` and Pillow.

Mica Discord Phoenix is an independent appearance mod.

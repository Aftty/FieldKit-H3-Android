# FieldKit H3

FieldKit H3 is an unofficial Android launcher for **HITMAN World of Assassination**. It runs the ARM64 macOS Steam edition locally on your phone. A modified [Machlator](https://github.com/K1rAQu/Machlator) runtime translates Metal graphics calls to Vulkan, so you can play without streaming from a PC.

[**Download v2.2.0 APK**](https://github.com/Aftty/FieldKit-H3-Android/releases/download/v2.2.0/FieldKit-H3-2.2.0-build220004.apk) · [SHA-256](https://github.com/Aftty/FieldKit-H3-Android/releases/download/v2.2.0/FieldKit-H3-2.2.0-build220004.apk.sha256) · [Latest release](https://github.com/Aftty/FieldKit-H3-Android/releases/latest) · [Build from source](BUILD.md) · [Licenses](THIRD_PARTY_NOTICES.md)

**v2.2.0 · Build 220004** uses the same package and signing certificate as the previous public releases. Install the APK over your existing app. GitHub’s automatic source archives reflect the public repository at the tag. They do not include the full source for build 220004.

## Getting started

You need a compatible ARM64 device running Android 12 or later with Vulkan and a Steam account that owns the game. The game files take about **75.5 GiB**. Game files and GPU drivers are separate downloads.

1. Install the APK. The `.sha256` file is optional and lets you verify the download.
2. Open **Steam**, sign in and download the Steam client when prompted.
3. Select **Check download size → Install over Wi-Fi**. If you already have the macOS game on your device, go to **Play → Choose game folder** and select `Hitman WOA.app`. Grant file access when prompted.
4. Open **Graphics**, choose a preset, then return to **Play** to start the game.

## Graphics

Start with **Balanced**. You can change the resolution and frame limit independently. FieldKit saves your choices automatically and applies them the next time you launch the game.

| Preset | Starting resolution | FPS limit |
| --- | --- | --- |
| Battery saver | 960 × 540 | 30 |
| Balanced | 1280 × 720 | 30 |
| Performance | 1280 × 720 | 60 |
| Quality | 1920 × 1080 | 30 |

Actual frame rates vary by device, scene and temperature. **Status** shows rendering and output FPS separately. Output FPS includes generated frames when frame generation is active.

## Diagnostics

Open **Status → Automatic diagnostics** to run a **Quick diagnostic**, a **Detailed GPU diagnostic** or a **Full automatic comparison**. You can copy the results or save a full report as a TXT file.

For comparisons, load the same saved scene and keep the camera in the same position. Some GPU options switch while the game runs. Others require a restart. Exclude intervals affected by shader compilation or thermal limits.

<details>
<summary>How to read a GPU report</summary>

- **Queue time** — In `gpu_queue`, `screen_ms` is the upper bound on time spent waiting for a screen image. It also includes GPU work, so subtracting it from `busy_ms` can underestimate rendering time.
- **Render passes** — In `gpu_joins`, `ready` counts possible merges and `joined` counts actual merges. Both are per-frame averages.

</details>

## Controls and language

- **Camera** — Swipe on the right to aim. Drag farther to keep turning and lift your finger to stop.
- **Touch controls** — Hold **B** for 0.55 seconds to keep it pressed, then tap again to release. Customize the layout in **Controls → Edit buttons** or use a gamepad.
- **Language** — Choose English, Korean or Automatic in **Settings**. For Korean game text, import your own compatible pack under **Settings → Korean game patch**, then set the in-game language to English.

## Contributors

- [**Aftty**](https://github.com/Aftty) — Project lead, Android device testing and releases.
- **ChatGPT (OpenAI Codex)** — AI assistance with the Android launcher, touch controls, graphics settings, frame pacing, memory management and automated tests.
- **Claude (Anthropic)** — AI assistance with the Metal-to-Vulkan runtime, GPU timing, synchronization and render pass analysis.

Thanks to **K1rAQu and the Machlator contributors** for the original runtime.

# FieldKit H3

FieldKit H3 is an unofficial Android launcher for **HITMAN World of Assassination**. It runs the ARM64 macOS Steam edition locally on your phone. A modified [Machlator](https://github.com/K1rAQu/Machlator) runtime translates Metal graphics calls to Vulkan, so you can play without streaming from a PC.

[**Download the latest APK**](https://github.com/Aftty/FieldKit-H3-Android/releases/latest) · [Build from source](BUILD.md) · [Licenses](THIRD_PARTY_NOTICES.md)

## Getting started

You need a compatible ARM64 device running Android 12 or later with Vulkan and a Steam account that owns the game. The game files take about **75.5 GiB**. Game files and GPU drivers are separate downloads.

1. Install the APK. If you already use FieldKit H3, install the update over your existing app.
2. Open **Steam**, sign in and download the Steam client when prompted.
3. Select **Check download size → Install over Wi-Fi**. If you already have the macOS game on your device, go to **Play → Choose game folder** and select `Hitman WOA.app`. Grant file access when prompted.
4. Open **Graphics**, choose a preset, then return to **Play** to start the game.

## Graphics

Start with **Balanced**. You can change the resolution and frame limit independently. FieldKit saves your choices automatically and applies them the next time you launch the game.

| Preset | Starting resolution | FPS limit |
| --- | --- | --- |
| Battery saver | 960 × 540 | 30 |
| Balanced | 1280 × 720 | 30 |
| Long play | 1280 × 720 | 45 |
| Performance | 1280 × 720 | 60 |
| Quality | 1920 × 1080 | 30 |

Long play keeps thermal protection enabled. Frame pacing at 45 FPS depends on your display. Actual frame rates vary by device, scene and temperature. **Status** shows rendered and displayed FPS separately and lets you copy up to 90 seconds of GPU measurements.

<details>
<summary>How to read a GPU report</summary>

In **Graphics**, choose **Apply baseline A** to measure normal play. For a breakdown by render pass, repeat the same scene with **D · Measure GPU pass times**. Timing adds overhead, so use the baseline run for FPS comparisons. Open **Status → Copy GPU counters** after each run.

- **Queue time** — In `gpu_queue`, `screen_ms` is the upper bound on time spent waiting for a screen image. It also includes GPU work, so subtracting it from `busy_ms` can underestimate rendering time.
- **Render passes** — In `gpu_joins`, `ready` counts possible merges and `joined` counts actual merges. Both are per-frame averages.
- **Compute dispatches** — Choose **Compute dispatch details** or **Time each dispatch** for a short diagnostic run. Timing each dispatch adds overhead. Compare relative times only. A partially verified image list can have missing entries.

</details>

## Controls and language

- **Pause menu** — On the default touch layout, press **Esc** on the screen or keyboard. Move with the D-pad or left stick, select with **A** and go back with **B**. Tap **Pad** to restore the touch controls if they don’t switch back automatically.
- **Camera** — Swipe on the right to aim. Drag farther to keep turning and lift your finger to stop.
- **Touch controls** — Hold **B** for 0.55 seconds to keep it pressed, then tap again to release. Customize the layout in **Controls → Edit buttons** or use a gamepad.
- **Language** — Choose English, Korean or Automatic in **Settings**. For Korean game text, import your own compatible pack under **Settings → Korean game patch**, then set the in-game language to English.

## Contributors

- [**Aftty**](https://github.com/Aftty) — Project lead, Android device testing and releases.
- **ChatGPT (OpenAI Codex)** — AI assistance with the Android launcher, touch controls, graphics settings, frame pacing, memory management and automated tests.
- **Claude (Anthropic)** — AI assistance with the Metal-to-Vulkan runtime, GPU timing, synchronization and render pass analysis.

Thanks to **K1rAQu and the Machlator contributors** for the original runtime.

# FrameGenAndroid

![Android 10+](https://img.shields.io/badge/Android-10%2B-3DDC84?logo=android&logoColor=white)
![ABI arm64-v8a](https://img.shields.io/badge/ABI-arm64--v8a-0091BD)
![OpenGL ES 2.0+](https://img.shields.io/badge/OpenGL%20ES-2.0%2B-5586A4?logo=opengl&logoColor=white)
![Root required](https://img.shields.io/badge/Root-required-C0392B)
[![License AGPL-3.0-or-later](https://img.shields.io/badge/License-AGPL--3.0--or--later-2C3E50)](LICENSE)

FrameGenAndroid adds real-time frame interpolation to games on rooted Android devices. It captures a running game, estimates the motion between consecutive frames on the GPU, and presents generated frames between them at up to 185 FPS. The game itself is not modified.

The default target is the global release of **Zenless Zone Zero** (`com.HoYoverse.Nap`). Other installed apps with a launcher activity are supported experimentally.

## Features

- **High refresh rate output:** Generates frames for any refresh rate the display supports, up to 185 FPS. Frame pacing also covers output rates that do not divide evenly into the refresh rate.
- **Automatic input detection:** Measures the game's frame rate and adapts when it changes during play.
- **Camera and object motion:** Tracks both separately and selects between the captured frames where moving objects cover or reveal the background.
- **NPU acceleration:** Moves the camera motion search to a supported NPU, with an automatic fallback to the GPU.
- **Native-resolution capture:** Follows the game's own rendering resolution on Android 14 and later.
- **Performance HUD:** Shows frame rates, frame times, and GPU, CPU, memory, battery, and NPU readings in a scalable overlay.

## Requirements

| Component | Requirement |
| --- | --- |
| Android | 10 or later. Android 10–13 also requires support for secondary displays. |
| Processor | 64-bit ARM (`arm64-v8a`) |
| Graphics | OpenGL ES 2.0. OpenGL ES 3.0 and 3.1 enable additional optimizations. |
| Root | Required for capture, presentation, and hardware sensors |
| NPU | Optional. Uses an Android NNAPI accelerator or the Qualcomm HTP delegate. |

## Installation

1. Build the APK as described in [Building](#building).
2. Install `app/build/outputs/apk/debug/app-debug.apk` on the device.
3. Grant root access when FrameGenAndroid requests it.

## Usage

1. Open FrameGenAndroid. To select another app, tap **Change** and search by name or package.
2. Choose an output rate and a capture resolution.
3. Tap **Launch with frame generation**.

The game's own frame rate limit stays in effect, and generation starts once the input rate has settled.

| Android version | Session behavior |
| --- | --- |
| 14 and later | The game runs in the foreground, and the output appears in a touch-transparent layer above it. Leaving the game pauses generation, and returning resumes it. **End session** in the launcher or the notification stops the session. |
| 10–13 | FrameGenAndroid hosts the game on a secondary display and forwards touch input. The Back action opens a menu with the current frame rates and **End session**. |

### Settings

Settings are saved and reused for later sessions.

| Setting | Options | Default | Description |
| --- | --- | --- | --- |
| Output rate | Max, or a supported refresh rate | Max | **Max** uses the refresh rate that is active one second after launch. A fixed rate requests the matching display mode and remains the output limit if the display runs faster. |
| Capture resolution | Native, 960 px, 1280 px, Adaptive | Native | **Native** follows the game's rendering resolution on Android 14 and later, and the display resolution on earlier versions. **960 px** and **1280 px** limit the long edge to reduce GPU work. **Adaptive** applies the 960 px limit when the output rate can reach 120 Hz, and the 1280 px limit otherwise. |
| NPU acceleration | On, Off | On | Available when the launcher detects a supported NPU. Changes apply to the running session. |
| Overlay scale | Off, 50–200% | 100% | Sets the size of the performance HUD. |

### Performance HUD

| Row | Readings |
| --- | --- |
| `GPU` | Temperature, load, clock, and power |
| `GPU RAM` | Shared memory in use by the GPU |
| `CPU` | Temperature, load, and power |
| `RAM` | Memory in use, DRAM temperature, and transfer rate or clock |
| `PMIC` / `VRM` | Regulator temperature |
| `BATT` | Battery power and charging state |
| `NPU` | Frame pairs per second that used NPU results, or `GPU only` when the GPU performs the search. On supported Qualcomm devices, `HMX` and `HVX` show the device-wide load of the matrix and vector engines. |
| `GLES2` | Output frame rate, frame time, and input frame rate (`IN`) |
| `Frametime` | Graph of recent frame times |

Available readings depend on the sensors that the device exposes. GPU readings support Qualcomm Adreno GPUs and, through GED or the Mali driver, MediaTek devices. Missing values appear as `--` or are omitted.

## How It Works

```mermaid
flowchart LR
    game[Game] --> capture[Capture]
    capture --> rate[Input rate detection]
    rate --> motion[Motion estimation]
    motion --> blend[Interpolation]
    blend --> output[Paced output]
    capture -.-> npu[NPU camera search]
    npu -.-> motion
```

1. **Capture:** On Android 14 and later, a root process mirrors the window tree to a virtual display, which keeps the generated output out of the capture. On earlier versions, the game renders directly to the virtual display that hosts it.
2. **Input rate detection:** Captured frames pass through unchanged until their rate has settled. The measured rate then selects the frame timing and the motion search. When the game already reaches the output rate, its frames are presented directly.
3. **Motion estimation:** OpenGL ES shaders estimate camera and object motion once for each pair of frames, at a limited analysis resolution. Large captures are analyzed at half size, while displayed colors always come from the full-size frames.
4. **Interpolation:** For each output timestamp, both captured frames are sampled along the estimated motion. Differences in luminance and chroma determine which frame supplies each pixel at moving edges.
5. **Paced output:** Generated and captured frames are scheduled against the display's refresh cycle, with a buffer that absorbs irregular input.

### Motion Search

| Input rate | Camera motion | Analysis resolution |
| --- | --- | --- |
| Above 36 FPS | Block matching on the NPU, or an exhaustive search on the GPU | Up to 960 px |
| 36 FPS or below | Projective transform fitted to tracked features. The preceding frame helps to separate moving objects from newly revealed background. | Up to 1280 px, or 960 px for larger captures |

On OpenGL ES 3.0 and 3.1, additional paths evaluate motion candidates in compute shaders, skip regions without motion, and reuse results for stationary content across generated frames.

### NPU Acceleration

The NPU worker runs in a separate process. For each block in a reduced copy of a frame pair, the model in `motion.tflite` scores 81 displacements around the result of a coarse CPU search. The GPU then checks the best candidates against the captured frames instead of scanning all 5,329 displacements.

If a result arrives late or no supported NPU is available, the GPU performs the full scan. The display thread never waits for the NPU.

### Capture Resolution

Many games render below the display resolution. On Android 14 and later, FrameGenAndroid reads the size of the game's layers from the system compositor and captures at the smallest size that preserves every rendered pixel, with a long edge of at least 960 px. The compositor scales the output to the display. The capture size follows later changes to the game's rendering resolution.

## Limitations

- Interpolation typically buffers about two game frames, which increases latency.
- Support for apps other than Zenless Zone Zero is experimental.
- NPU acceleration applies to input rates above 36 FPS.
- On Android 10–13, the capture does not follow the game's rendering resolution.

## Building

The project uses the AIDE layout with Android Gradle Plugin 3.5.0, Java 7 source compatibility, and `ndk-build` for the native code. It can be opened in AIDE or built from Termux on a rooted device.

### Termux

The build script requires Python 3, Java 11 or later with `keytool`, `apksigner`, and the SDK and NDK that are bundled with AIDE.

```sh
pkg install git python openjdk-21 apksigner
git clone https://github.com/NikkaGames/FrameGenAndroid.git
cd FrameGenAndroid
python3 build.py
```

Run `build.py` from a root shell, because the AIDE toolchain is stored in the private data of the app. `AIDE_SDK` and `ANDROID_NDK_HOME` must be set if AIDE is installed under a package name other than `com.aide.clone`.

The first build downloads the pinned ECJ and R8 compilers, verifies their checksums, and creates a local debug signing key. The signed APK is written to `app/build/outputs/apk/debug/app-debug.apk`.

| Environment variable | Purpose | Default |
| --- | --- | --- |
| `AIDE_SDK` | Directory that contains `aapt` and `android.jar` | SDK bundled with AIDE |
| `ANDROID_NDK_HOME` | Directory that contains `ndk-build` | NDK bundled with AIDE |
| `ECJ_JAR`, `R8_JAR` | Local copies of the pinned compilers | Downloaded to the cache |
| `XDG_CACHE_HOME` | Parent directory of the compiler cache and the signing key | `~/.cache` |

### NPU Model

`model.py` generates `app/src/main/assets/motion.tflite`. The model must be regenerated after a change to the image, block, or search size in `app/src/main/jni/match.h`:

```sh
python3 model.py
```

## Project Structure

```text
app/src/main/
├── assets/     GLSL shaders, NPU model, and HUD font
├── java/       Launcher, session control, and root processes
├── jni/        Renderer, frame pacing, HUD, and NPU worker
└── res/        Icons, animations, and theme
build.py        Termux build script
model.py        NPU model generator
```

| Source | Responsibility |
| --- | --- |
| `GameHost.java` | Session on Android 14 and later: window mirroring, capture, and output layer |
| `GamePlay.java`, `RootSide.java` | Session on Android 10–13: hosted game display and input forwarding |
| `GameSize.java` | Detection of the game's rendering resolution |
| `player.cpp` | Render thread and display synchronization |
| `cadence.h`, `timing.h` | Input rate detection and frame pacing |
| `gpu.cpp` | Motion estimation and interpolation passes |
| `hints.cpp`, `infer.cpp` | Communication with the NPU worker, and the worker itself |
| `hud.cpp`, `meter.cpp` | Performance HUD and hardware sensors |

## Third-Party Components

The HUD font is derived from [Barlow](https://github.com/jpt/barlow), which is licensed under the [SIL Open Font License 1.1](app/src/main/assets/Barlow-OFL.txt).

## License

Copyright © 2026–2027 Nika Okromtchedlishvili <okromtchedlishvilinika@gmail.com>

FrameGenAndroid is free software, licensed under the [GNU Affero General Public License](LICENSE) as published by the Free Software Foundation, either version 3 or, at your option, any later version. The HUD font remains under its own license, as noted above.

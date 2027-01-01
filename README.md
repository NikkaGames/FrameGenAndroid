# FrameGenAndroid

FrameGenAndroid adds GPU frame interpolation to games on rooted Android phones. The default target is the global release of **Zenless Zone Zero** (`com.HoYoverse.Nap`). An experimental app picker supports other installed apps with a launcher activity.

## Compatibility

| | Supported configuration |
| --- | --- |
| Device | Rooted ARM64 Android phone with OpenGL ES 2.0 |
| Android 14 and later | The selected app runs in the foreground. A touch-transparent compositor layer presents the output. |
| Android 10–13 | Requires secondary-display support. The app hosts the game display and forwards touch input. |
| Game input | Automatic detection from incoming frames, including changes during play |
| Output | Device display modes, up to 185 FPS |

## Usage

1. Open FrameGenAndroid. To use another app, tap **Change** and search by name or package.
2. Choose an output rate and capture resolution, then tap **Launch with frame generation** and grant root access.
3. Set the game's own FPS limit as usual. The renderer adapts when the incoming rate settles. **End session** stops the renderer.

**Max · Display** reads the active refresh rate one second after the target app opens. A fixed output rate requests the corresponding display mode. If the panel stays at a higher rate, FrameGenAndroid keeps the selected cap and distributes frames across physical scans.

**Native** is the default capture resolution. On Android 14 and later, it follows the resolution the selected app renders at, up to the active display dimensions. Earlier versions always capture at the display dimensions. **960 px** and **1280 px** cap the capture's long edge to reduce GPU work. **Adaptive** selects one of those caps for the output rate. The launcher remembers the target app, output rate, resolution and HUD scale. On Android 14 and later, leaving the selected app pauses generation and returning resumes it.

**NPU acceleration** is enabled by default. The launcher checks the motion model on the accelerator, displays its hardware and reported driver or delegate version, and disables the switch when the check fails. Changes apply to the running renderer and are saved for later sessions.

The scalable HUD shows output FPS, detected input FPS (`IN`), frame time and available hardware sensors. The NPU row shows how many frame pairs per second used accelerator results. It reads **GPU only** at 36 FPS input or below, where the renderer tracks the camera without the NPU. On Qualcomm devices with accessible sysmon counters, `HMX` and `HVX` show device-wide matrix and vector engine utilization. `BATT` reports power at the battery with its charging or discharging state. It uses reported pack power or calculates watts from gauge voltage and current. Memory and regulator temperatures have separate rows.

On MediaTek devices such as the Xiaomi 13T, the HUD reads GPU load and frequency from GED or the Mali driver, and shared GPU memory from Mali's allocated page count. Temperatures come from the hottest sensor in each reported CPU, GPU, DRAM-channel or regulator group. The RAM row uses MT/s when the memory controller reports a DDR transfer rate and MHz when a clock is available.

## Renderer

A C++ render thread acquires frames from an Android `SurfaceTexture`. During automatic detection the renderer displays real frames. Once the capture cadence settles, it selects the timing and motion search for the measured input rate. At or above the selected output rate, the renderer presents real captures directly. For interpolation, OpenGL ES shaders estimate camera and object motion once per pair and use luminance and chroma to select between the real captures at moving edges. At input rates above 36 FPS, motion analysis runs at up to 960 px on the long edge. Large captures reuse the pair’s midpoint motion field and sample the original captures at each display timestamp.

When the capture is more than 1.2 times as large as the motion grid, the motion searches read a half-size copy of each frame. This reduces GPU memory traffic and filters out detail finer than the motion grid. Displayed colors still come from the full-size captures.

On Android 14 and later, FrameGenAndroid regularly checks how large the selected app’s layers are on the capture display. After two matching readings it reopens the capture at the smallest size that keeps all of their pixels, with a long edge of at least 960 px. If the app later needs more pixels, the capture grows again, and each later reduction waits longer. When a game renders below the display resolution, the compositor no longer enlarges each capture on the GPU, the renderer processes only the pixels the game drew, and the display scales the output to the panel.

At 36 FPS or below, the renderer fits a projective camera transform from tracked features. It also uses the preceding capture to distinguish moving foreground objects from newly visible scenery. Captures with a long edge of up to 1280 px retain direct shading. Larger captures use a 960 px motion grid. On GPUs with vertex texture sampling, coherent camera pans reuse a midpoint field with quarter-pixel displacements and source weights. During independently moving foreground animations, the renderer recalculates visibility at each output timestamp. Presentation keeps the capture’s full pixel dimensions. Interpolation typically buffers about two game frames.

On compatible OpenGL ES 3.1 GPUs, compute shaders evaluate motion candidates in parallel. They accelerate foreground tracking at low input rates and regional motion searches at higher input rates. During camera movement, each workgroup also scores candidate displacements and samples narrow moving edges for four fine-grid cells. Ambiguous displacement scores and nearly stationary camera regions use the fragment shader's original displacement search. The fragment-shader path also supports devices without compute shaders.

Above 36 FPS input, FrameGenAndroid uses a hardware NPU for the camera motion search when Android exposes a compatible NNAPI accelerator or Qualcomm HTP delegate. The NPU scores 81 displacements for each block in a small copy of the game frame. A quick CPU search centers that range first, and identical copies skip inference. The GPU then checks the best few against the captured frames instead of scanning more than 5,000 displacements. If a result misses its frame pair or the accelerator is unavailable, OpenGL ES performs the full scan. The display thread never waits for inference.

At low input rates, compatible OpenGL ES 3 GPUs can reuse stationary-edge decisions across outputs when the display and capture dimensions match and the output rate is at least three times the input rate. Pixels near a decision threshold use the original edge calculation.

Above 36 FPS input, OpenGL ES 3 GPUs can skip midpoint guide calculations in large captures wherever the surrounding motion vectors are all zero. The guide stores motion in quarter-pixel steps. Output pixels without motion finish after a single guide lookup.

For large captures with a mostly stationary background, the renderer can mark motion-guide cells that use the same fixed-position blend. One filtered lookup identifies matching neighbors. The renderer switches guide formats between frame pairs as the scene changes.

## Build

The project uses the AIDE layout, Android Gradle Plugin 3.5.0, Java 7 source compatibility, and `ndk-build` for the ARM64 library. Open the project in AIDE or run the Termux build from the repository root.

```sh
python3 build.py
```

The Termux build requires rooted access to the AIDE toolchain, Python 3, Java 11 or later, `keytool`, and `apksigner`. It uses up to two CPU cores, downloads checksum-verified ECJ and D8 jars on the first build, and signs the APK with a local debug key.

`python3 model.py` rewrites the NPU model in `app/src/main/assets/motion.tflite`. Run it after changing the image, block or window size in `match.h`.

| Build setting | Default |
| --- | --- |
| `AIDE_SDK` | `/data/user/0/com.aide.clone/no_backup/.aide` |
| `ANDROID_NDK_HOME` | `/data/user/0/com.aide.clone/no_backup/ndksupport-1710240003/android-ndk-aide` |
| APK output | `app/build/outputs/apk/debug/app-debug.apk` |

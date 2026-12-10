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

**Native** is the default capture resolution and keeps the active display dimensions. **960 px** and **1280 px** cap the capture's long edge to reduce GPU work. **Adaptive** selects one of those caps for the output rate. The launcher remembers the target app, output rate, resolution and HUD scale. On Android 14 and later, leaving the selected app pauses generation and returning resumes it.

The scalable HUD shows output FPS, detected input FPS (`IN`), frame time and available hardware sensors. `BATT` reports power at the battery with its charging or discharging state. It uses reported pack power or calculates watts from gauge voltage and current. Memory and regulator temperatures have separate rows.

## Renderer

A C++ render thread acquires frames from an Android `SurfaceTexture`. During automatic detection the renderer displays real frames. Once the capture cadence settles, it selects the timing and motion search for the measured input rate. At or above the selected output rate, the renderer presents real captures directly. For interpolation, OpenGL ES shaders estimate camera and object motion once per pair and use luminance and chroma to select between the real captures at moving edges. Above 36 FPS, the motion search uses up to 960 px on the long edge. For large captures, the renderer resolves foreground motion and source weights once at the midpoint of each pair. Each output frame follows that field to its own timestamp and samples the full-resolution captures. This reduces GPU work during camera turns at high refresh rates.

At input rates of 36 FPS or lower, the renderer tracks textured features across each pair of captures and fits a projective transform for camera turns. It checks that transform against the source pixels so a weapon, character or screen-fixed control can follow its own motion. The motion search uses a grid up to 1280 px on the long edge. Color sampling and presentation use the selected resolution, including Native. During weapon switches and other foreground animations, the renderer compares the two captures with the preceding frame to estimate which surface was visible at each position. At high Native resolutions it computes motion choices on a smaller grid and samples the original captures at display resolution. Regions without a reliable source match use the composed colour from the grid. Real frames are copied directly. Interpolation typically buffers about two game frames.

## Build

The project uses the AIDE layout, Android Gradle Plugin 3.5.0, Java 7 source compatibility, and `ndk-build` for the ARM64 library. Open the project in AIDE or run the Termux build from the repository root.

```sh
python3 build.py
```

The Termux build requires rooted access to the AIDE toolchain, Python 3, Java 11 or later, `keytool`, and `apksigner`. It uses up to two CPU cores, downloads checksum-verified ECJ and D8 jars on the first build, and signs the APK with a local debug key.

| Build setting | Default |
| --- | --- |
| `AIDE_SDK` | `/data/user/0/com.aide.clone/no_backup/.aide` |
| `ANDROID_NDK_HOME` | `/data/user/0/com.aide.clone/no_backup/ndksupport-1710240003/android-ndk-aide` |
| APK output | `app/build/outputs/apk/debug/app-debug.apk` |

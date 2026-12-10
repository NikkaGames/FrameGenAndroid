# FrameGenAndroid

Real-time frame interpolation for the global Android release of **Zenless Zone Zero** (`com.HoYoverse.Nap`). FrameGenAndroid captures the game's rendered frames, estimates motion on the GPU, and presents intermediate frames at the selected display rate.

## Compatibility

| | Supported configuration |
| --- | --- |
| Device | Rooted ARM64 Android phone with OpenGL ES 2.0 |
| Android 14 and later | ZZZ runs in the foreground. A touch-transparent compositor layer presents the output. |
| Android 10–13 | Requires secondary-display support. The app hosts the game display and forwards touch input. |
| Game input | 30 or 60 FPS |
| Output | Device display modes, up to 185 FPS |

## Usage

1. Install the APK and set the frame-rate limit in ZZZ's graphics settings.
2. Open FrameGenAndroid and select the same game FPS. Choose an output rate and capture resolution.
3. Tap **Launch with frame generation** and grant root access. **End session** in the notification stops the renderer.

The default configuration is 60 FPS input, a 960 px capture long edge, and **Max (display refresh rate)**. Max reads the active panel mode one second after the game opens. A fixed selection requests the corresponding display mode. If the panel stays at a higher rate, the renderer keeps the selected output cap and schedules frames across the available scans.

The launcher saves the game FPS, output rate, resolution, and performance overlay scale. On Android 14 and later, returning to the game resumes frame generation.

## Renderer

A C++ render thread acquires frames from an Android `SurfaceTexture`. OpenGL ES shaders estimate camera and object motion once per pair. Both input modes use luminance and chroma to select between the two real captures at moving edges. During rapid turns at 60 FPS, the renderer checks a reduced-resolution motion field for foreground objects moving more slowly than the scenery. All generated frames from that pair share the result.

At 30 FPS, a wider motion search spans the longer interval between captures. The renderer uses the preceding capture to help identify newly exposed scenery and checks the foreground estimate against both current source images. It copies real frames directly. Interpolation typically buffers about two game frames.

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

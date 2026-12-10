# Interp

Interp adds frame generation to the global Android edition of Zenless Zone Zero (`com.HoYoverse.Nap`) on rooted ARM64 phones. It captures the game's displayed images, estimates motion between them, and presents intermediate frames at up to 185 FPS. The extra frames introduce buffering, typically around two game frames. Available refresh rates and sustained performance depend on the phone.

## Play

1. Install the APK and set ZZZ's own frame-rate limit to 30 or 60 FPS.
2. Open Interp, select the matching game FPS, and choose an output rate and capture resolution. The initial settings are 60 FPS, **Max (display refresh rate)**, and a 960 px long edge.
3. Tap **Launch with frame generation** and grant root access. Max reads the active display mode one second after ZZZ opens. A fixed rate requests that panel mode and caps the generated output if Android keeps a faster mode.
4. Adjust **Performance overlay scale** in Interp to resize or hide the HUD. The launcher remembers these settings.

On Android 14 and later, ZZZ stays in the foreground and receives touch input directly. Interp pauses when you leave the game and resumes when you return. **End session** in Interp or its notification stops frame generation. Android 10–13 use a secondary game display where the device supports it.

## Renderer

The C++ render thread captures game frames through a SurfaceTexture, runs motion estimation and interpolation in OpenGL ES shaders, and schedules output with Android's display clock. The shaders track camera motion and local features independently. Real frames use a direct texture copy. Fast turns and newly exposed scenery can still be difficult to reconstruct from captured images.

## Build

Open the project in AIDE, or build it in rooted Termux with Python 3, Java 11 or later, `keytool`, and `apksigner` available on the path.

```sh
python3 build.py
```

The build uses Java 7 source compatibility, Gradle plugin 3.5.0, and an ARM64 native library built with `ndk-build`. The Termux script uses at most two CPU cores, caches checksum-verified ECJ and D8 jars, and signs the APK with a local debug key. The output is `app/build/outputs/apk/debug/app-debug.apk`.

The default AIDE SDK is `/data/user/0/com.aide.clone/no_backup/.aide`. The default NDK is `/data/user/0/com.aide.clone/no_backup/ndksupport-1710240003/android-ndk-aide`. Set `AIDE_SDK` and `ANDROID_NDK_HOME` to use other installations.

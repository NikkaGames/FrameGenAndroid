"""Build the AIDE project from a rooted Termux shell."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import urllib.request
import zipfile


def tool_jar(name, url, digest, override):
    path = Path(os.environ.get(override, cache / name))
    if not path.is_file():
        if override in os.environ:
            raise FileNotFoundError(path)
        with tempfile.NamedTemporaryFile(dir=cache) as tmp:
            with urllib.request.urlopen(url, timeout=60) as reply:
                shutil.copyfileobj(reply, tmp)
            tmp.flush()
            if checksum(Path(tmp.name)) != digest:
                raise ValueError("Download checksum mismatch for " + name)
            shutil.copyfile(tmp.name, path)
    if checksum(path) != digest:
        raise ValueError("Unexpected tool version at " + str(path))
    return path


def checksum(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(*args):
    subprocess.run([str(arg) for arg in args], check=True, cwd=project)


os.sched_setaffinity(0, sorted(os.sched_getaffinity(0))[:2])
project = Path(__file__).resolve().parent
src = project / "app/src/main"
build = project / "app/build"
build.mkdir(parents=True, exist_ok=True)
cache = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "interp-build"
cache.mkdir(mode=0o700, parents=True, exist_ok=True)
aide = Path("/data/user/0/com.aide.clone/no_backup")
sdk = Path(os.environ.get("AIDE_SDK", aide / ".aide"))
ndk = Path(os.environ.get("ANDROID_NDK_HOME", aide / "ndksupport-1710240003/android-ndk-aide"))
android = sdk / "android.jar"
ecj = tool_jar("ecj-3.33.0.jar", "https://repo.maven.apache.org/maven2/org/eclipse/jdt/"
               "ecj/3.33.0/ecj-3.33.0.jar",
               "f7686c4960cf70c2ebc5c500a73a8cfc04541b730c18f1c5c21329889b137f45", "ECJ_JAR")
r8 = tool_jar("r8-8.7.18.jar", "https://dl.google.com/dl/android/maven2/com/android/tools/"
              "r8/8.7.18/r8-8.7.18.jar",
              "58366f77067207c39a17d469de7b05701d2877212a9c55201bcb0af43e59e903", "R8_JAR")
java = ["java", "-XX:ActiveProcessorCount=2"]
run(ndk / "ndk-build", "-j2", "NDK_PROJECT_PATH=" + str(src),
    "APP_BUILD_SCRIPT=" + str(src / "jni/Android.mk"), "NDK_APPLICATION_MK=" + str(src / "jni/Application.mk"),
    "NDK_OUT=" + str(build / "native/obj"), "NDK_LIBS_OUT=" + str(build / "native/lib"))

with tempfile.TemporaryDirectory(dir=build) as directory:
    work = Path(directory)
    apk = work / "unsigned.apk"
    run(sdk / "aapt", "package", "-f", "-M", src / "AndroidManifest.xml", "-I", android, "-S",
        src / "res", "-A", src / "assets", "--version-code", "45", "--version-name", "0.45", "-J", work, "-F", apk)
    classes = work / "classes"
    classes.mkdir()
    run(*java, "-jar", ecj, "-1.7", "-proc:none", "-encoding", "UTF-8", "-bootclasspath", android,
        "-d", classes, *sorted((src / "java").rglob("*.java")), *work.rglob("R.java"))
    jar = work / "app.jar"
    with zipfile.ZipFile(jar, "w") as archive:
        for path in classes.rglob("*.class"):
            archive.write(path, path.relative_to(classes))
    run(*java, "-cp", r8, "com.android.tools.r8.D8", "--thread-count", "2", "--min-api", "29",
        "--lib", android, "--output", work, jar)
    with zipfile.ZipFile(apk, "a", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.write(work / "classes.dex", "classes.dex")
        libs = Path("lib/arm64-v8a")
        for source, name in (("libinterp.so", "libinterp.so"), ("motion", "libmotion.so")):
            archive.write(build / "native" / libs / source, str(libs / name))
    key = cache / "debug.jks"
    if not key.exists():
        run("keytool", "-genkeypair", "-keystore", key, "-storepass", "android", "-keypass",
            "android", "-alias", "androiddebugkey", "-keyalg", "RSA", "-keysize", "2048",
            "-validity", "10000", "-dname", "CN=Interp Debug")
        key.chmod(0o600)
    signed = work / "signed.apk"
    run("apksigner", "sign", "--ks", key, "--ks-key-alias", "androiddebugkey", "--ks-pass",
        "pass:android", "--out", signed, apk)
    run("apksigner", "verify", "--verbose", signed)
    out = build / "outputs/apk/debug/app-debug.apk"
    out.parent.mkdir(parents=True, exist_ok=True)
    signed.replace(out)
    print(out)

# Building the launcher

This is for changing the port. To play, use the APK from Releases.

The scripts run on Windows in Git Bash. They expect these downloads in `work/`, which is never committed:

| Download | Unpacked in |
|---|---|
| [Android NDK r27c](https://developer.android.com/ndk/downloads) | `work/tools/ndk/android-ndk-r27c` |
| JDK 17 | `work/tools/jdk/<its folder>` |
| Android build-tools 34 | `work/tools/build-tools/android-14` |
| Android platform 34 | `work/tools/platform/android-34` |
| [Zig 0.17.1](https://ziglang.org/download/) for aarch64-linux | `work/dl/zig_arm/x/<its folder>` |
| [Python 3.14.11](https://www.python.org/downloads/android/) for Android, aarch64 | `work/dl/python_arm/x` |
| [Capstone 5.0.9](https://pypi.org/project/capstone/) source package | `work/dl/capstone_src/x/<its folder>` |
| Unity Android Support 6000.0.72f1 | `work/unity`, with `tools/unity/unpack_support.py` |

Then, with Python 3.12 or newer that has the packages `capstone` and `pefile`:

```
python tools/recomp/make_tools.py work/device_tools
VERSION=0.2 bash tools/recomp/build_launcher.sh
```

The result is `work/conv/launcher.apk`. Make a signing key with `keytool` first and pass it as `KEYSTORE` and `KEYPASS`. `DEBUG=1` makes an app whose files `adb` can look at.

## Working on the game code
Building on a PC is faster than on the device:

```
bash tools/recomp/build_all_arm.sh <python> <game folder> <folder in work/>
bash tools/recomp/translate_sound.sh <python> <game folder> sound1
bash tools/recomp/build_game.sh <folder in work/> <game folder>
```

This makes an app that holds game code and data. **Never share it**, and never commit anything from `work/`.

## Releasing
Every release needs `recompa.json` from the root of the repository beside the APK, under that exact name. The [Recompa](https://recompa.app/sdk/) catalog reads it. It takes the latest release, so don't mark one as a pre-release if players should get it. Name the APK `cairn-android-<version>.apk`, raise `versionCode` in `android/launcher/AndroidManifest.xml`, and add the version to `CHANGELOG.md`. Sign every release with the same key.

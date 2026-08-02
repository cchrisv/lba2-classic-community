# LBA2 Classic Community — Android

How to build, package, and run LBA2 Classic Community on Android
(arm64-v8a and armeabi-v7a). The build and packaging scripts live under
`scripts/dev/` and `scripts/packaging/`.

## Quick start

Minimum Android version: **7.0 (API 24)**. The APK targets API 24 (required by SDL3) and is tested on API 24–36.

You need:

1.  **Android NDK** r28 or later (recommended: r28.2.13676358) — required for 16 KB memory-page support on arm64 (see [16 KB page support](#16-kb-page-support)).
2.  **SDL3** built for your target ABI(s).
3.  **Ninja** build system.
4.  Retail **game data** (HQR files) — you must provide these.

### 1. Build SDL3 for Android

```bash
# arm64-v8a: clones SDL (release-3.2.16) to out/android/SDL3, installs to
# out/android/sdl3-install, and applies the 16 KB-page linker flags.
bash scripts/dev/build-sdl3-android.sh
```

The source tree it leaves under `out/android/SDL3` is also the
`--sdl3-java-src` the bundler needs for the SDLActivity Java sources. For
`armeabi-v7a`, configure SDL3 by hand with `-DANDROID_ABI=armeabi-v7a`
(the script targets arm64-v8a).

### 2. Build LBA2

```bash
# From the repo root, point SDL3_ANDROID_DIR at the install from step 1
export ANDROID_NDK=$HOME/Android/Sdk/ndk/28.2.13676358
export SDL3_ANDROID_DIR=$PWD/out/android/sdl3-install
bash scripts/dev/build-android.sh                    # arm64-v8a (default)
bash scripts/dev/build-android.sh --abi armeabi-v7a  # 32-bit
```

### 3. Install on device

The build script produces `out/build/android_arm64/SOURCES/liblba2cc.so`
(or `armeabi-v7a` for 32-bit builds). To package into an APK, use the
bundler script:

```bash
bash scripts/packaging/bundle-android.sh \
    --lib out/build/android_arm64/SOURCES/liblba2cc.so \
    --version "$(cat out/build/android_arm64/VERSION.txt)" \
    --arch arm64-v8a \
    --build-dir out/build/android_arm64 \
    --sdk-root $ANDROID_HOME \
    --sdl3-java-src out/android/SDL3 \
    --sdl3-lib $SDL3_ANDROID_DIR/lib/libSDL3.so \
    --cxx-shared-lib $ANDROID_NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so \
    --output-dir dist

# Install
adb install -r dist/lba2cc-*-android-arm64-v8a.apk
```

`--sdl3-lib` is required — without it `libSDL3.so` is omitted from the APK
and the app fails to load. `--cxx-shared-lib` points the bundler at the
NDK's `libc++_shared.so`; CI passes both explicitly.

### Signing key

By default the bundler signs with the machine-local Android debug keystore,
generating it if absent. That is fine for throwaway installs, but the key is
per-machine and unbacked-up — and Android refuses to upgrade an installed app
with an APK signed by a different key, so switching machines (or losing
`~/.android/debug.keystore`) forces an uninstall, taking app-private saves with
it.

For anything you intend to keep installed, sign with a stable key you own:

```bash
# Once. Keep this file backed up OUTSIDE the repo.
keytool -genkeypair -v -keystore ~/keys/lba2cc-release.jks -alias lba2cc \
    -keyalg RSA -keysize 4096 -validity 10000

# Every build. Passwords come from the environment, never the command line,
# so they stay out of shell history and CI logs.
export LBA2_KEYSTORE_PASS='...'          # LBA2_KEY_PASS too, if the key
                                          # password differs from the store's
bash scripts/packaging/bundle-android.sh ... \
    --keystore ~/keys/lba2cc-release.jks --keystore-alias lba2cc
```

Pair a stable key with a monotonically increasing `versionCode` so each build
installs over the previous one and keeps its data. Verify what a built APK is
signed with:

```bash
apksigner verify --print-certs dist/lba2cc-*.apk
```

## 16 KB page support

Android 15+ runs 64-bit apps on 16 KB memory pages on some devices. A
native library whose `LOAD` segments are 4 KB-aligned fails to load there
(`... program alignment (4096) cannot be smaller than system page size
(16384)`). The arm64-v8a build is 16 KB-safe:

- **NDK r28** ships `libc++_shared.so` 16 KB-aligned and defaults the
  linker `max-page-size` to 16384. r26 cannot be fixed by flags alone —
  its prebuilt STL is 4 KB-aligned.
- `-Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384`, set in the
  `android_common` preset and the build scripts, keep `liblba2cc.so` and
  `libSDL3.so` aligned even on r27.
- The APK stores the `.so` uncompressed and 16 KB-zipaligned with
  `extractNativeLibs="false"`, so the loader maps them straight from the
  APK.
- `scripts/dev/check-16k-align.sh <apk>` verifies all of the above; CI
  runs it on every arm64 build.

Backward-compatible: `max-page-size` sets a *maximum*, so a 4 KB-page
kernel loads the libraries normally. **armeabi-v7a is unaffected** — 16 KB
pages are a 64-bit concern; 32-bit ARM (older devices, all current
Android TV) is always 4 KB.

## Game data on Android

Place your retail LBA2 `.HQR` files on the device with ADB. **Recommended:
`/sdcard/lba2cc/`** — the game probes it ahead of the other external roots and
it survives an uninstall/reinstall:

```bash
adb push lba2.hqr /sdcard/lba2cc/
adb push ress.hqr /sdcard/lba2cc/
# ...and the rest of your retail HQR set
```

`/sdcard/lba2cc/` is general external storage, so on **Android 11+ (API 30+)**
the app needs **All Files Access** (`MANAGE_EXTERNAL_STORAGE`). The game checks
for it on launch and opens the system Settings page if it is missing — grant it
and relaunch. You can also pre-grant it:

```bash
adb shell appops set org.lbalab.lba2cc MANAGE_EXTERNAL_STORAGE allow
```

The **app-specific** dir `/sdcard/Android/data/org.lbalab.lba2cc/files/` needs
no permission, but on stricter API 30+ / TV images files `adb push`ed there can
be invisible to the app's own view, so prefer `/sdcard/lba2cc/`.

`ResolveGameDataDir` (`SOURCES/RES_DISCOVERY.CPP`) scans, in order:

1. `--game-dir` / `--data-dir` CLI flag
2. `LBA2_GAME_DIR` environment variable
3. Persisted last-used directory (from a previous picker session)
4. SDL base path and its `data/` / `game/` subdirs
5. Current running directory
6. App-specific external-files dir (Android; no permission) — `/sdcard/Android/data/<pkg>/files/`
7. **`/sdcard/lba2cc/`** and `/storage/emulated/0/lba2cc/`, then `/sdcard/` and `/storage/emulated/0/`
8. Parent-directory walk
9. Folder picker fallback (if compiled with debug tools)

## Key mapping (touch overlay)

The on-screen virtual gamepad uses the following layout:

```
+--(ESC)---------(HIDE)---------(MEN)(CAM)-+
|                                           |
|                                           |
|                                           |
|                                           |
|      (U)               (MD) (ACT) (USE)   |
|   (L) (D) (R)          (THR) (INV) (W)    |
+-------------------------------------------+
```

- **ESC** — Escape (quit/back)
- **HIDE** — Show or hide the overlay (persistent pill when hidden)
- **MEN** — Menu (F10 / in-game menu)
- **CAM** — Camera toggle (Backspace)
- **D-pad** — U/D/L/R → Arrow keys (movement)
- **MD** — Mode (Ctrl / behaviour mode)
- **ACT** — Action (Space / jump/interact)
- **USE** — Use/confirm (Enter)
- **THR** — Throw (Alt)
- **INV** — Inventory (Shift)
- **W** — Action (always-on action key, "W" for walk/run)

The layout is defined in `SOURCES/TOUCH_INPUT.CPP` and can be customised
by editing the `kButtons[]` table (normalised 0..1 coordinates).

## Scripted runs (harness bridge)

Debuggable builds accept the CLI control-harness flags (see [CONTROL.md](CONTROL.md))
through launch-intent extras, so scripted routes, perftrace captures, and
acceptance tests run over plain adb — on the emulator or a device — with no
keyboard attached:

```bash
# One line, single-quote tokens (spaces/semicolons inside --exec need no escaping):
adb shell am start -n org.lbalab.lba2cc/.LBA2Activity \
    --es lba2cc.argline "'--exec' 'perftrace autodump /sdcard/lba2cc/bench/run.txt; input seq 0:up:600' '--tick' '700'"

# Or exact argv as a string-array extra (commas separate; escape literal commas as \,):
adb shell am start -n org.lbalab.lba2cc/.LBA2Activity --esa lba2cc.args "--tick,600"
```

`LBA2Activity` (packaging/android/java/…) overrides SDLActivity's
`getArguments()`; the engine sees ordinary argv, same as desktop. Results land
wherever the command wrote them (use `/sdcard/lba2cc/…` so `adb pull` can
fetch them). **Release (non-debuggable) builds ignore the extras**, so shipping
APKs cannot have arguments injected by other apps.
**Gamepad auto-hide.** The overlay follows gamepad presence: connecting a pad
(or booting a handheld with built-in controls) hides it, and the last
disconnect brings it back. Tapping **HIDE** is a deliberate choice and pins the
overlay's state for the rest of the session, overriding the heuristic. Android
TV is unaffected — the overlay is already disabled there at init.

## Limitations

- **Software renderer**: The game uses a software 8-bit→ARGB pipeline.
  Performance on modern ARM64 devices is acceptable at 640x480.
  On older 32-bit ARM (armeabi-v7a) devices, expect lower framerates.
- **CD audio**: CD-ROM music tracks are not available. Use the digital
  sample backend (`SOUND_BACKEND=sdl`).
- **Text input**: Console commands still require a hardware keyboard. Save-game
  naming no longer does — without a physical keyboard (touch, gamepad, or
  Android TV) the save menu auto-generates a name from the date and the current
  island instead of prompting.
- **Save/resume**: Android lifecycle pause/resume is handled by SDL3
  (window focus events). Surface re-creation is managed by the existing
  SDL3 infrastructure. Backgrounding (`SDL_EVENT_WILL_ENTER_BACKGROUND`) and
  imminent termination (`SDL_EVENT_TERMINATING`) additionally raise a deferred
  autosave request. The save runs at the first moment the engine is in a steady
  state -- attempted immediately when the event arrives (so a modal menu or
  dialogue, which pumps events without returning to the main loop, is still
  covered) and retried each main-loop iteration otherwise. The target is always
  the **Resume slot** (`current.lba`, never a player's named slot). The
  steady-state test requires a game in progress with saving enabled, a loaded
  scene, no cinematic, no cube change or load in flight, and the same hero
  eligibility the player-facing save uses (alive, visible, outside the phantom
  cube and the ending) so a death animation cannot become your Resume point.
  Harness runs are excluded via the engine's implicit-save switch. Android guarantees no callback before a
  kill, so this is best-effort insurance, not a promise. `SDL_EVENT_LOW_MEMORY`
  deliberately does **not** save (the process is being asked to shrink); it is
  logged only. See `SOURCES/LIFECYCLE_SAVE.CPP`.
- **Game data**: You must provide your own retail LBA2 data files.
- **Android TV**: Touch overlay is automatically disabled when a TV device
  is detected (`android.software.leanback` feature). Use a gamepad or
  remote control instead.

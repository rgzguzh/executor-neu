# Among Us Mod Menu — Android (arm64-v8a)

A native mod menu for Among Us **2026.12.1 (versionCode 7794)**. It injects one
small library into the game's split APK and draws a touch overlay inside the
game's own GL context. No separate app, no rooted device, no virtual space
container.

The whole thing is built against the APK you supplied: types and members are
resolved from that build's `global-metadata.dat`, and the injection point is
`libmain.so`, whose dependency list was read out of the APK. See
[`offsets/amongus-2026.12.1-7794.md`](offsets/amongus-2026.12.1-7794.md) for
the dump report.

---

## What it does

| Section | Feature | How it works |
| --- | --- | --- |
| Movement | Player speed, 1.0×–5.0× | Hooks `PlayerPhysics.get_SpeedMod`, which feeds both the movement vector and `TrueSpeed` |
| Movement | No-clip | Disables the local `Collider2D`; restores it on toggle off and on round exit |
| Vision | Light radius 1×–10× | Hooks `ShipStatus.CalculateLightRadius` |
| Kill | No kill cooldown | Calls `PlayerControl.SetKillTimer(0)` each frame |
| Kill | Kill nearest / kill all / kill a named player | Calls `PlayerControl.MurderPlayer`, bypassing the distance gate in `CheckMurder` |
| Role | Become impostor (local) | `RoleManager.SetRole(local, Impostor)` |
| Tasks | Complete all tasks | `PlayerControl.CompleteTask(index)` per task |
| Match | Vent (nearest), report nearest body, force start | `Vent.Use`, `PlayerControl.ReportClosest`, `AmongUsClient.StartGame` |
| Info | Live player list with role, alive/dead, per-player kill/teleport | Reads `NetworkedPlayerInfo.RoleType` / `IsDead` |

The menu is a draggable ImGui panel plus a round `MOD` button in the top-left
corner. While it is open the game receives zero touches (`Input.get_touchCount`
is gated) and the player's speed is forced to zero, so the HUD can't be tapped
by accident and the character doesn't wander off.

### What the server decides

Among Us validates kills, vents and role changes server-side. In a lobby where
you are host — or any private lobby running the same build — the actions above
land. In a public lobby the client-side effects appear locally and the server
may reject the authoritative part. That's a property of the game's netcode, not
of this menu; the buttons do exactly what they say on the client.

---

## Build

Requirements:

* Android NDK **r27c** or newer (`ANDROID_NDK_HOME`)
* CMake 3.22+, a C++17 compiler that ships with the NDK
* Python 3.10+ with `lief` (`pip install lief`)
* Android build-tools 35 (`zipalign`, `apksigner`) and a JDK for `apksigner`
* Network access on the first configure, to fetch ImGui v1.91.8

```bash
export ANDROID_NDK_HOME=/path/to/android-ndk-r27c
pip install lief

./scripts/make_keystore.sh
./scripts/build_native.sh
./scripts/build_all.sh \
    --apkm  /path/to/com.innersloth.spacemafia_2026.12.1-7794_*.apkm \
    --build-tools /path/to/android-sdk/build-tools/35.0.0 \
    --out   build/amongus-modmenu-2026.12.1.apkm
```

`build_all.sh` runs the native build, patches the bundle, page-aligns every
split to 16 KB, signs all three APKs with one key, and verifies each signature.

To build ImGui from a local checkout instead of fetching it:

```bash
MODMENU_IMGUI_DIR=/path/to/imgui ./scripts/build_native.sh
```

## Two output formats

**Single APK — easiest to install.** `scripts/make_universal_apk.py` folds the
three splits into one ~812 MB APK, the same merge `bundletool build-apks
--mode=universal` performs for this bundle. The asset pack declares
`dist:fusing include="true"`, so fusing is the supported path; the manifest's
`requiredSplitTypes`, `splitTypes` and `com.android.vending.splits.required`
are dropped so the APK installs standalone.

```bash
./scripts/make_universal_apk.py \
    --apkm /path/to/stock.apkm \
    --so build/native/libmodmenu.so \
    --apktool /path/to/apktool_2.11.1.jar \
    --ks keys/modmenu.jks \
    --build-tools /path/to/build-tools/35.0.0 \
    --out build/amongus-modmenu-universal.apk
```

The script refuses to ship unless every asset from the stock base and asset
pack hashes identically in the output, the resource count matches the stock
base exactly, `libmain.so` carries the `libmodmenu.so` dependency, and
`apksigner verify` passes.

**Split bundle — closest to the stock layout.** One `DT_NEEDED` entry and one
new library in the arm64 split; base and asset pack keep their bytes and only
pick up a new signature.

## Install

Single APK:

```bash
adb uninstall com.innersloth.spacemafia   # signature differs from the store build
adb install -r amongus-modmenu-universal.apk
```

Bundle form:

```bash
adb install-multiple base.apk split_config.arm64_v8a.apk split_UnityDataAssetPack.apk
```

or open the `.apkm` with SAI / App Manager. Because the game is now signed with
the local key, the store version must be removed first; its data is not
migrated, and Play Store updates will not apply over it.

## Uninstall / revert

Uninstall the patched app and reinstall the store version. Nothing outside the
app's own directory is touched.

---

## Design

```
System.loadLibrary("main")
  └─ libmain.so  ── DT_NEEDED libmodmenu.so   ← patched by scripts/patch_apk.py
       └─ libil2cpp.so
```

* **No offsets in the code.** `libil2cpp.so` keeps 241 exported `il2cpp_*`
  symbols, so the mod resolves `il2cpp_class_from_name`,
  `il2cpp_class_get_method_from_name`, `il2cpp_field_get_offset` and friends at
  runtime. Only the *names* are version-specific, and they're documented.
* **No dex patching, no assets replaced.** One `DT_NEEDED` entry and one new
  `.so` in the arm64 split.
* **Three hooks, one trampoline each.**
  `HudManager.Update` is the main-thread frame anchor; `get_SpeedMod` and
  `CalculateLightRadius` are the two gameplay getters. `eglSwapBuffers` renders
  the overlay on the GL thread.
* **Threading.** The game tick runs on Unity's main thread; the overlay runs on
  the GL thread. They meet at a mutex-guarded state snapshot, an atomic settings
  block, and a touch queue. No game object is touched from the GL thread.
* **Input.** The menu reads real touches through the `Input.get_touchCount`
  trampoline and feeds ImGui, while the game is told there are no touches. Touch
  coordinates are flipped from Unity's bottom-left origin to ImGui's top-left.

### Layout

```
native/
  include/         headers: il2cpp_api, game, hooks, overlay, settings, util
  src/
    entry.cpp      constructor, bootstrap thread, runtime polling
    il2cpp_api.*   dynamic resolution of the IL2CPP API
    game.*         type resolution, feature tick, queued actions
    hooks.*        eglSwapBuffers / Update / SpeedMod / LightRadius / touch gate
    overlay.*      ImGui context, style, menu, touch translation
    util.*         field access, managed strings, List<T>/T[] walking
  third_party/and64inlinehook/   MIT, vendored unchanged
scripts/
  build_native.sh  cmake + NDK build
  patch_apk.py     DT_NEEDED patch, repack, zipalign -P 16, apksigner
  dump_il2cpp.sh   reproduces the metadata dump this build targets
  make_keystore.sh local signing key
  build_all.sh     end-to-end
```

## Verified on this build

* `libmodmenu.so` links clean with NDK r27c: 0 exported symbols, `PT_LOAD`
  aligned to `0x4000`, `DT_NEEDED` limited to `libandroid/log/EGL/GLESv3/m/dl/c`,
  no `libc++_shared` dependency (static libc++, symbols hidden so it can't
  interpose on the game's copy)
* `libmain.so` gains exactly one entry — `libmodmenu.so`, ahead of `liblog.so` —
  and the rewritten ELF re-validates: `.text` in an `r-x` segment, `.dynamic` in
  an `rw` segment, SONAME intact, all 20 relocations landing on writable pages
* the manifest reports `extractNativeLibs=1`, so the patcher keeps the original
  `.so` compression and skips page-aligning; the installer extracts the
  libraries. A bundle with `extractNativeLibs=false` gets stored, 16 KB-aligned
  entries instead. The final bundle is 792.8 MB against the stock 791.4 MB —
  the added library is the only size difference
* all three splits pass `apksigner verify` and carry the same certificate
  (SHA-256 `fb18fba7…978a2d`)
* the merged single APK: 1097 entries, 498 assets byte-identical to the stock
  base and asset pack, 1856 resources (identical count to stock), launchable
  activity `com.innersloth.spacemafia.EosUnityPlayerActivity` intact, 65
  components after dropping the `splits.required` meta-data from stock's 66

Not verified: runtime behaviour on a device. No device or emulator was
available in this environment, so the hook installation paths, the overlay
render and every gameplay action are unexercised. The first run path is:
`adb logcat -s modmenu` prints `modmenu loader started`, then `resolved Among Us
types`, then `modmenu attached` if the hooks land, or a specific failure line
(`missing symbol …`, `game types never became resolvable`, `frame hook failed`).

## If a future update breaks it

Re-run `scripts/dump_il2cpp.sh` against the new APK. It prints the metadata
version, `CodeRegistration` / `MetadataRegistration`, and writes a `dump.cs`
containing class members and RVAs. Then check the names in
`native/src/game.cpp` `Resolve()` against it. Integrate a new version by
changing those strings and the `offsets/` report; nothing else in the code is
version-bound.

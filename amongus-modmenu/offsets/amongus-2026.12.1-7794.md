# Dump report — Among Us 2026.12.1 (versionCode 7794, arm64-v8a)

Everything below was read out of the APK supplied for this build, not from
memory or another version. Reproduce with `scripts/dump_il2cpp.sh`.

| Item | Value |
| --- | --- |
| Package | `com.innersloth.spacemafia` |
| Version | 2026.12.1 (7794) |
| ABIs in bundle | `arm64-v8a` only |
| Metadata version | 31 |
| `global-metadata.dat` | 14,348,732 bytes, in `base.apk` → `assets/bin/Data/Managed/Metadata/` |
| `libil2cpp.so` | 70,969,120 bytes |
| `CodeRegistration` | `0x3E74A20` |
| `MetadataRegistration` | `0x3FB1148` |
| ELF `PT_LOAD` alignment | `0x4000` (16 KB pages) |
| Exported IL2CPP API symbols | 241 |

`libil2cpp.so` is stripped but keeps its dynamic symbol table, so the whole
embedding API (`il2cpp_domain_get`, `il2cpp_class_from_name`,
`il2cpp_runtime_invoke`, `il2cpp_field_static_get_value`, …) resolves with
`dlsym`. No function offsets are hardcoded anywhere in the mod: classes and
members are looked up by name, and field offsets come from
`il2cpp_field_get_offset` at runtime.

## Load order

```
System.loadLibrary("main")
  └─ libmain.so            (JNI_OnLoad; dlopens libil2cpp.so)
       ├─ DT_NEEDED libmodmenu.so   ← added by this project
       └─ libil2cpp.so
libunity.so  (DT_NEEDED: libmain, libandroid, liblog, libz, libEGL, libmediandk, libm, libdl, libc)
```

`libunity.so` has no dependency on `libil2cpp.so`, and `libmain.so` is 6.7 KB
with exactly six dynamic symbols. Adding the `DT_NEEDED` entry to `libmain.so`
therefore runs the mod constructor before Unity initialises il2cpp, which is why
the runtime is polled for rather than assumed present.

## Types used

### `PlayerControl` (Assembly-CSharp)

| Member | Kind | Offset |
| --- | --- | --- |
| `LocalPlayer` | static field | `0x0` |
| `AllPlayerControls` | static field `List<PlayerControl>` | `0x8` |
| `PlayerId` | `byte` | `0x35` |
| `inVent` | `bool` | `0x60` |
| `Collider` | `Collider2D` | `0xC8` |
| `MyPhysics` | `PlayerPhysics` | `0xD0` |
| `NetTransform` | `CustomNetworkTransform` | `0xD8` |
| `myTasks` | `List<PlayerTask>` | `0xF8` |
| `Data` | property → `NetworkedPlayerInfo` | via `get_Data` |
| `MurderPlayer(PlayerControl, MurderResultFlags)` | method | RVA `0x1E2FF1C` |
| `CompleteTask(uint)` | method | RVA `0x1E2C664` |
| `SetKillTimer(float)` | method | RVA `0x1E2811C` |
| `ReportClosest()` | method | RVA `0x1E2ABFC` |

### `PlayerPhysics`

| Member | Kind | Offset |
| --- | --- | --- |
| `Speed` | `float` | `0x50` |
| `body` | `Rigidbody2D` | `0x60` |
| `get_SpeedMod()` | method | RVA `0x1E3B87C` |

`get_TrueSpeed()` is `Speed * SpeedMod`, and `SetNormalizedVelocity(direction)`
multiplies `direction` by `Speed * SpeedMod()` before writing the body velocity:

```
1E3B864  ldr  s8, [x0, #0x50]      ; Speed
1E3B868  bl   0x1E3B87C            ; SpeedMod()
1E3B870  fmul s0, s8, s0
...
1E32440  ldr  s10, [x0, #0x50]     ; inside SetNormalizedVelocity
1E3244C  bl   0x1E3B87C
1E32454  fmul s0, s10, s0
1E32458  fmul s1, s8, s0           ; y
1E3245C  fmul s0, s9, s0           ; x
```

That is why the speed modifier is hooked at `get_SpeedMod` rather than by
poking velocities each frame: one return value drives both movement and the
`TrueSpeed` clamp, and walls still collide normally.

### `ShipStatus`

| Member | Kind | Offset |
| --- | --- | --- |
| `Instance` | static field | `0x0` |
| `Type` | `MapType` enum | `0x1AC` |
| `MaxLightRadius` | `float` | `0x48` |
| `AllVents` | property → `Vent[]` | getter RVA `0x1EA6B34` |
| `CalculateLightRadius(NetworkedPlayerInfo)` | virtual method | RVA `0x1EAA9C48` |

### `NetworkedPlayerInfo`

| Member | Kind | Offset |
| --- | --- | --- |
| `PlayerId` | `byte` | `0x35` |
| `RoleType` | `RoleTypes` (`ushort`) | `0x50` |
| `Role` | `RoleBehaviour` | `0x68` |
| `Tasks` | `List<TaskInfo>` | `0x70` |
| `IsDead` | `bool` | `0x78` |
| `PlayerName` | property | `get_PlayerName` |

### Others

| Type | Member | Value |
| --- | --- | --- |
| `HudManager` | `Update()` | RVA `0x1D6AE6C` — main-thread frame anchor |
| `HudManager` | `PlayerCam` / `KillButton` / `Chat` | `0x28` / `0x40` / `0xA0` |
| `CustomNetworkTransform` | `lastPosition` `Vector2`, `SnapTo(Vector2)` | `0x64`, RVA `0x1D947D0` |
| `PlayerTask` | `Index` (`int`) | `0x20` |
| `Vent` | `Id`, `Use()` | `0x20`, RVA `0x1EAAEDBC` |
| `RoleManager` | `SetRole(PlayerControl, RoleTypes)` | RVA `0x1E719C8` |
| `AmongUsClient` | `Instance`, `StartGame()`, `get_AmHost()` | `0x0`, RVA `0x1DAFD28`, RVA `0x1F6E694` |
| `DestroyableSingleton<T>` | `_instance` static | `0x0`, `get_Instance` in base |
| `UnityEngine.Touch` | `m_Position`, `m_Phase`, `m_FingerId` | `0x4`, `0x24`, `0x0` |
| `RoleTypes.Impostor` | enum value | `1` |
| `MurderResultFlags.Succeeded` | enum value | `1` |

`RoleTypes` in this build: Crewmate 0, Impostor 1, Scientist 2, Engineer 3,
GuardianAngel 4, Shapeshifter 5, CrewmateGhost 6, ImpostorGhost 7, Noisemaker 8,
Phantom 9, Tracker 10, Detective 12, Viper 18, Judge 19, SpiritGuide 21.

`ShipStatus.MapType`: Skeld 0, MIRA 1, Polus 2, Airship 3, Fungle 4.

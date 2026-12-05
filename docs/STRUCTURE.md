# Structure

Where things are in this repository and where to change what. Ports are built against ReXGlue SDK
0.12 (`kit.json` of each port names the SDK packages).

## Tree

| Path | What it holds |
|---|---|
| `games/<port>/` | One port: `kit.json` (SDK packages, build target `game`, manifest), `launcher.json`, `tools/` (build and play scripts), `project/` (CMake project, codegen manifest `port_manifest.toml` and its TOML includes, `src/`). |
| `games/<port>/project/src/` | The port's own code: `main.cpp` (same in every port), `port_app.h` (the SDK app: settings, modules, drivers), hooks of game functions, the port's menu and theme. |
| `shared/src/` | Code used by several ports (listed below). Ports add these files to their CMake source list by `${PORTS_SHARED}/src/...`. |
| `shared/src/native/` | The Direct3D 9-style renderer used by ports that draw through hooks of the game's Direct3D calls (`d3d_hooks.cpp`, `renderer.cpp`, `shader_translator.cpp`, `texture_loader.cpp`, `native_audio.cpp`), and their SDK 0.12 pieces: `native_systems.h` (graphics driver `native_d3d::GraphicsDriver` with the vblank/GPU-callback interrupt thread, the XMA register block `native_d3d::AudioRegisters`, and the executable exports `PortNativeGraphics` / `PortNativeAudio` that game code in a DLL module uses), `xma_context.h` (XMA context layout and packet helpers, private in SDK 0.12), `null_indirect_call.h` (skips null indirect calls of a module; appended to its precompiled header). |
| `shared/src/native_gpu/` | The command-buffer renderer used by ports that run the game's own Direct3D library and translate its packets (`gpu_hooks.cpp`, `renderer.cpp`, `textures.cpp`, `xenos_hlsl.cpp`), plus the SDK 0.12 graphics driver (`gpu_driver.h`) and app (`native_port_app.h`). |
| `shared/src/native_audio/` | XMA decoding on the host (`xma_engine.cpp`, FFmpeg), the audio render-driver replacement (`audio_system.cpp`, SDL3 output) and the hooks of the kernel's XMA and XAudio exports (`audio_exports.cpp`). |
| `shared/src/platform/` | Win32 and POSIX helpers: window handle of the SDK's UI (`native_host_window.h`), shader compiler, Win32 shims for Linux and macOS. |
| `shared/port_input/` | Controller and keyboard input shared with the other recompilers. |
| `tools/` | Repository tools: `settings_check.py` (checks every launcher setting with the game running), kit and CI scripts. |
| `third_party/` | Vendored sources (port_input, CI helpers, the launcher). |

## Shared files that every port on SDK 0.12 needs

| File | Owns | Change here when |
|---|---|---|
| `shared/src/sdk_export.h` | `pcsdk::SdkExport(name)` / `pcsdk::CallSdk(name, ctx, base)`: call the SDK's own body of a kernel or XAM export (`__imp__<name>` exported by rexkernel) from a hook of the same export. A `REX_IMPORT` of a hooked name resolves to the hook itself and recurses. | A hook needs to call through to the SDK. |
| `shared/src/io_compat.cpp/.h` | Hooks of `NtReadFile` / `NtReadFileScatter`: a failed asynchronous read (end of file) fills the I/O status block, queues the APC, signals the event and returns `STATUS_PENDING`, as SDK 0.10 and the console did. `pcsdk::SetReadObserver` lets a port see every read (one observer). | Streaming code waits on a read that failed; a port needs to look at read data. |
| `shared/src/pc_settings.cpp` | The PC settings menu (F1), its INI file, volume, vibration (`ApplyVibration`), frame limit. | A launcher or menu option is added. |
| `shared/src/pc_font.cpp`, `lzx_mspack.h` | The menu font decoded from the game's own archive; LZX through libmspack (static library from the SDK 0.10.1 package). | Font loading. |
| `shared/src/xxh_compat.h` | `XXH3_64bits` over `rex::HashXXH3` (SDK 0.12 has no xxhash target). | — |
| `shared/src/script_input.h` | The scripted input driver for tests (`<PORT>_INPUT` file); with a script loaded, `native_port_app.h` sets `hid.shared_pads` so the scripted pad plays as the signed-in user 0. | Test input. |
| `shared/src/native_gpu/native_port_app.h` | The title app of every port: drivers module (graphics `native`, input `script`), PC settings, `game` folder. A port's `port_app.h` defines `PORT_SCRIPT_INPUT_ENV`, and optionally `PORT_GRAPHICS_DRIVER` (another driver type, such as `native_d3d::GraphicsDriver`) and `PORT_REGISTER_SETTINGS`, before including it. | Startup settings shared by all ports. |

## SDK 0.12 rules learned in the migration

- **Guest pointers.** Use `rex::memory::GuestPtr(base, address)` or add
  `rex::memory::detail::PhysicalHostOffset(address)`; never add a fixed `0x1000` for addresses from
  `0xE0000000` up. SDK 0.12 on Windows maps that view without an offset in code (only hosts with pages
  above 4 KB add it). A fixed offset moves every access to the physical view by 4 KB (symptom: GPU
  callbacks written into a block the game never sees, movies that stop).
- **Kernel exports.** Hook with `REX_HOOK_RAW(__imp__<Name>)` and call the SDK through `pcsdk::CallSdk`.
- **Graphics interrupts.** Only threads started with `IGuestInterrupts::StartHostThread` may call
  `RaiseGraphicsInterrupt`; the user data is what the game passed to `VdSetGraphicsInterruptCallback`.
- **Settings.** Options are `rex::SettingOwner` + `REX_SETTING`, registered in the app's `OnConfigure`;
  the command line takes dotted names (`--hid.mnk_mode=true`, `--<scope>.<option>`).
- **Removed SDK pieces.** fmt (`std::format`), xxhash (`rex::HashXXH3`), LZX and the bundled FFmpeg
  libraries (static FFmpeg and libmspack come from the SDK 0.10.1 package, `kit.json` `ffmpeg_libs`).
- **MMIO.** The GPU (0x7FC80000) and APU (0x7FEA0000) register blocks go to one recipient each through
  `rex::ppc::AttachMMIO`; the SDK's own XMA decoder attaches the APU block at startup, and a port's later
  attach takes it over (`AddVirtualMappedRange` is gone).
- **Write watch.** The renderer caches watch CPU writes to guest physical pages through
  `rex::IPhysicalWriteWatch` (`AddWriteListener`, `WatchPhysicalWrites`), handed to the graphics driver's
  `AttachTitle`.
- **Host threads.** A host thread that calls into the title (mixer callbacks, interrupts) is started with
  `IGuestInterrupts::StartHostThread` and calls with `rex::ppc::HostToGuestCall`.
- **DLL modules.** `[[modules]]` entries build as shared libraries named `port_<file stem with dots as
  underscores>` (a module `game.xex.dll` builds as `port_game_xex`); hooks of the module's functions are compiled into that target. When
  the entrypoint's function table would overlap a module image, the manifest's `function_table_base` moves it.
- **Codegen.** The manifest's `[rexcrt]` is `[shim]`; the generated init header is
  `generated/default/port_init.h`; CMake uses `find_package(rexglue 0.12)` and
  `rexglue_project(port OUTPUT_DIR generated/default)`.

## Build, run, measure

- Build one port: `python games/<port>/tools/build_local.py --game-files <dir> --llvm-dir <llvm>
  --sdk-dir <sdk> [--reuse-generated] [--jobs N]`; the executable is
  `games/<port>/.local/build/game.exe`.
- Run: `game.exe --game_data_root=<dir> --log_file=<file>`; `PCS_FPS_LOG=1` logs fps every 5 s;
  `<PORT>_AUDIO_LOG=1` logs the audio and XMA counters every second.
- Check the launcher settings: `python tools/settings_check.py games/<port> --game-files <dir>
  --seconds 60` (one game at a time).

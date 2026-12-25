# Adapting a game build

The plugin uses [profile_catalog.inc](profile_catalog.inc). Each [fixed profile](profiles/) is self-contained, including builds that used to share a scanner template. Selection requires an x64 PE32+ image and equality of `TimeDateStamp`, `AddressOfEntryPoint` and `SizeOfImage`. The version string is a log label. Duplicate identities or labels fail the build. The plugin never opens the game file to hash it.

Each code point is an RVA paired with the first eight bytes interpreted as a little-endian integer. Data and vtable points contain RVAs. The plugin checks section access, entry bytes, selected vtable slots and layout invariants before publishing any addresses. Unknown builds and damaged points fail without a scan. Changes outside those checks can still affect compatibility.

## Generate a draft

From the repository root in PowerShell, build the plugin and developer executables. Substitute the new DLL path and ten-digit release label in this example.

```powershell
.\build.bat
cmake --build build/native --config Release --target training_profile_gen training_verify
$bin = ".\build\native\Release"
$game = (Resolve-Path ".\samples\soundvoltex-2026102700.dll").Path
$version = "2026102700"
& "$bin\training_profile_gen.exe" $game $version ".\build"
```

An existing output directory selects the canonical name `profile_<timestamp>_<entry>.inc`. Both fields are lowercase hexadecimal PE values padded to eight digits. This sample generates `build/profile_6adae954_007c5308.inc`. Pass a file path instead to keep a separately named revision. Existing files are never overwritten.

The tool maps the DLL without resolving imports or running its entry point. It uses the offline [scanner templates](scan/catalog.inc) and gameplay scanner. Only the generator and scanner tests link discovery code.

| Exit | Meaning |
| --- | --- |
| 0 | A complete candidate passed the fixed point checks. Review it before registration. |
| 1 | The arguments, input or output failed. |
| 2 | The tool wrote an incomplete draft with a blocking `#error` and `REVIEW` notes. |

If no complete template matches, the generator keeps the template with the most unique function matches, records unresolved functions and retains consistent references. Treat all copied object layouts as estimates. Check the constructor and field accesses, especially the result record, score isolation, stage-data access, input, timer, judgment callback, gauge and camera. A changed calling convention also requires updating the corresponding C++ adapter.

## Correct and register

Pass additional `name=value` arguments to regenerate a candidate with selected corrections. Use a module-relative RVA for a point and a byte offset for a member. The generator recalculates code guards. For example, these values apply only to the 2026102700 sample.

```powershell
& "$bin\training_profile_gen.exe" $game $version ".\build\revised.inc" judge=0x4ac4c0 flags=88
```

The field names are listed in [profile_symbols.inc](profile_symbols.inc) and [feature_symbols.inc](feature_symbols.inc), plus `knob_note_vtable` and `knob_render`. Edit the named world and result fields, capability flags and camera defaults directly in the draft. Keep zero RVAs only for the explicitly absent interfaces of that build. Resolve all review notes before removing `#error`. Compare the new draft with any earlier manual corrections before accepting it.

For `2026122101`, the offline scanner recovers only part of the build. Use the [reviewed profile](profiles/profile_6b2265ba_007f0918.inc) for comparison. The result prefix copy at `0x37D310` contains empty vectors and a shared pointer in a practice record. Set `hash_base=0` to omit the old inline hash table. The copy at `0x37D1D0` starts the gauge array at byte 696 and the record tail at byte 1524. The append routine advances by 1552 bytes. Check the [gauge history and callback](judgement-monitor.md#offline-compatibility) together when reviewing a later build.

1. Save the reviewed file as `src/native/profiles/profile_<timestamp>_<entry>.inc`.
2. For a new build, add one `#include "native/profiles/profile_<timestamp>_<entry>.inc"` to [profile_catalog.inc](profile_catalog.inc). For an existing build, edit its own file.
3. Rebuild the DLL and the verification executable. The verifier uses the same [hook list](game_hooks.inc) and fixed table as the plugin. It creates hooks without enabling them or running game code.

```powershell
.\build.bat
cmake --build build/native --config Release --target training_checks
& "$bin\training_verify.exe" $game
ctest --preset release
```

For the full local replay matrix, configure with the known reference DLLs and rebuild the tests. Some replay tests execute isolated native routines and substitute external dependencies. Use reviewed samples for those tests.

```powershell
$dlls = (Get-ChildItem .\samples -Filter "soundvoltex-*.dll").FullName -join ";"
cmake -S . -B build/native "-DSDVX_COMPATIBILITY_DLLS:STRING=$dlls"
cmake --build build/native --config Release --target training_checks
ctest --preset release
```

Test the new release in a practice session before distributing it. Check song entry, transport, looping, AutoPlay modes, inputs, timing, visuals, judgment, gauge, track exit and score isolation. Use `--debug` for per-hook names and RVAs. Ship `trainingmaster.dll` with the repository’s `trainingmaster.ini`. Keep the existing INI when updating an installation.

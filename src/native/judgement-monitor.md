# Judgement Monitor

The Judgement Monitor displays each grade and its total above the corresponding timing band in one draggable window. The footer shows the signed and absolute mean timing offsets between EARLY and LATE.

The [implementation](../ui/judgement_monitor.cpp) handles the totals, timing samples, rendering and preferences tab. The INI section `[JudgementMonitor]` stores `AlwaysShow`, `Size` and four independent display settings. `Counts`, `JudgeNames`, `EarlyLate` and `AverageOffset` all default to `true`. Hiding all four items leaves the timing bar, hit markers and zero reference visible. The monitor continues to count judgements and calculate averages even when hidden.

## Native timing evidence

IDA MCP analysis of `soundvoltex.dll` version `2026102700`, SHA-256 `050effda75a63aaab67aff3a49774defe09e4f5ea926c8175bd5cc4288c1a44c`. All addresses below are RVAs in that sample.

- `0x41E840` selects the standard table at `0xBD23C0` or the alternate table at `0xBD23D0` for lanes 5 and 6 with a nonzero chart field at +12. At `0x41EEEE` the caller passes that field in R9D. The ButtonNote constructor stores R9D at **ButtonNote +24** (`0x4B2285`) and an independent float at +28 (`0x4B2292`). The callback receives a pointer to the shared pointer, so dereference it once before reading the flag. The separate JudgeResult structure still stores the button subtype at +28.
- `0x4AC370` dispatches manual chips to `0x4AC930`, which subtracts note time from press time. The lookup at `0x4AD5A0` advances while the signed offset is greater than or equal to the next threshold. The interval includes its lower bound and excludes its upper bound.
- Initializers `0x853F0` and `0x855A0` supply the following binary32 thresholds in seconds. Milliseconds are rounded here for readability.

| Lower bound (ms) | Float bits | Standard kind | Flagged FX kind |
| ---: | --- | --- | --- |
| −233.333 | `BE6EEEEF` | 1 · ERROR | 0 · ignored |
| −133.333 | `BE088888` | 2 · NEAR | 3 · CRITICAL |
| −41.667 | `BD2AAAAA` | 3 · CRITICAL | 3 · continues |
| −20.833 | `BCAAAAAA` | 4 · S-CRITICAL | 4 |
| 0 | `00000000` | 6 · S-CRITICAL | 6 |
| +20.833 | `3CAAAAAC` | 7 · CRITICAL | 7 |
| +41.667 | `3D2AAAAB` | 8 · NEAR | 8 |
| +133.333 | `3E088889` | 10 · miss | 10 |

Offsets below the first threshold produce no judgment. These chip tables have no timed late ERROR interval. The rightmost ERROR band preserves the familiar seven-column layout and can display a timed kind 9 if supplied. A kind 10 miss counts without a flash.

## BT and FX holds

The LongButtonNote constructor at `0x474AF0` emits a type 2 head at point zero. Later points can use either type 2 or type 3. `0x4ACC50` skips completed points and stores the point index at JudgeResult +16 and the button subtype at +28. The monitor requires both type 2 and index zero for a hold, with the same button tags as a chip.

The head table at `0xBD23E0` is initialized by `0x85730`. It awards kind 5 from −133.333 ms (`BE088888`) up to the +100 ms miss threshold (`3DCCCCCD`). JudgeResult +8 contains the signed judgment time relative to the head. The monitor maps each side of zero separately into the central band. The body uses a different table at `0xBD23F0` and contributes only to the totals.

## Display

The existing callback at `0x4C3880` provides the grade and signed seconds at JudgeResult +0 and +8. The renderer uses the native grade to choose the band and interpolates the offset within it. S-CRITICAL occupies the middle 10% of the bar. CRITICAL, NEAR and ERROR occupy 15%, 20% and 10% respectively on each side. Disabling S-CRITICAL combines the three central totals into one CRITICAL count above a single band. The triangle below the bar marks zero. EARLY is on the left and LATE on the right, following the game's color setting.

AutoJudge at `0x4AC4C0` also populates button metadata. The current AutoPlay mode therefore filters automatic button hits from timing samples while keeping their counts. Knob-only AutoPlay still accepts manual presses. Hold ticks after the head, lasers and misses do not contribute afterimages or affect the mean.

The last 64 timed presses use a monotonic clock. Each has a short bright core and a 650 ms fade, independent of playback speed. A seek or track reset clears the trail. The standalone `training_preview.exe` shows simulated presses by default. Use `--no-judgement-monitor` to disable them or `--smoke` to write a frame to `preview.bmp` in the working directory.

Set the CMake cache path `TRAINING_PREVIEW_CONTENTS` to the local game contents directory to preview song 2304 (MAXIMUM). The preview reads the chart and jacket locally and simulates playback. Pass `--contents="<path>"` to override the directory at launch. With no directory configured, it checks the working directory. If the chart is unavailable, it uses the simulated track.

## Offline compatibility

All 17 samples listed in the [profile catalog](profile_catalog.inc) from `2025120900` through `2026122101` share the ButtonNote field layout, 40-byte JudgeResult, manual chip and hold routines, and lookup logic. The standard, flagged FX, hold head and hold body tables have identical grade sequences and binary32 thresholds across these samples. The three score callback bodies use the same argument layout. The effective S-CRITICAL field and palette accessor come from each build's profile.

| Sample labels (inclusive) | Callback bytes | GameWorld S-CRITICAL offset | Palette accessor bytes |
| --- | ---: | ---: | ---: |
| 2025120900 | 708 | 1196 | 102 |
| 2025122600–2026071400 | 708 | 1196 | 83 |
| 2026080500 | 708 | 1212 | 83 |
| 2026082500–2026102700 | 670 | 1180 | 83 |
| 2026122101 | 669 | 1188 | 83 |

In `2026122101`, the lane builder at `0x449DB0` passes the FX flag to `0x4DBBC0`, which stores it at ButtonNote +24. The manual chip and hold routines at `0x4D6870` and `0x4D6B90` use the lookup at `0x4D74E0`. The score callback at `0x4ECE40` reads the secondary gauge interface at operand +537 and calls slot 18. Each 12-byte gauge history entry now stores its failure flag at +8. Resetting a gauge must leave that byte zero even above the clear threshold.

These checks cover the supplied binaries only. When reviewing a new build, follow the table selection through the constructor and check its destination field independently from the callback signature. Verify the signed delta and hold point index in the result producer, then test the overlay during play.

# Loop scoring

The [loop score controller](../game/loop_score.cpp) computes a local normal score for a single pass. Its denominator includes every native judgment point with a chart time in the closed interval [IN, OUT]. This includes individual hold and laser ticks. The [judgment filter](../game/judgment_filter.cpp) also checks song time and, for timed chips, the press on the song clock. Playback buffers cannot earn points.

For a nonempty selection, the score is `floor(10,000,000 × (2 × criticals + nears) / (2 × points))`. Both CRITICAL and S-CRITICAL earn full credit. An unplayed point remains in the denominator. An empty selection scores zero. The controller counts a point once and rolls back judgments at or beyond a seek target. The normal score returns to the latest native value when Loop is disabled. EX-only displays keep their native behavior.

Repeat clears the total on return. A single loop holds its result through the return and pause, then clears it on resume, seek or a change to the selection.

## IDA MCP findings

All addresses are RVAs for `soundvoltex.dll` version `2026102700`, SHA-256 `050effda75a63aaab67aff3a49774defe09e4f5ea926c8175bd5cc4288c1a44c`. Member offsets are decimal.

| RVA | Observation |
| --- | --- |
| `0x4C3B30`, `0x4ADE50` | The player stores its NoteScorer at +72. The constructor walks the 16-byte shared pointers at GameObjectPlayer +80, reached through player +24. The secondary note interface at +8 returns its point span through vtable +16. The normal maximum grows by 10 per 48-byte point. |
| `0x4C3880`, `0x4AE110` | JudgeResult +16 selects the point, whose first float is chart time. Kind 3–7 adds 10, 2 or 8 adds 5 and other kinds add zero. The normal total uses an integer scale of 10,000,000. The game calculates EX separately. |
| `0x4C3DF0`, `0x4C24E0` | Seeking trims score history. The vector at NoteScorer +16 has 52-byte records. The getter returns the normal total at +24 in the last record, equivalent to end −28. |
| `0x4C2EB0`, `0x4C4920` | When normal or raw EX points change, event 10 carries the total at +8, potential score at +12, raw EX at +16 and normalized EX at +20. The variant tag at +264 is 9. A miss or seek can leave the event absent. |
| `0x42F9C0`, `0x394F80`, `0x440AE0` | GameHudView's secondary event interface owns the score widget at +64. Normal setter and getter slots +24 and +56 access HudScore +76. The EX-only widget uses a different layout. |
| `0x441C40` | The widget animates the displayed value at +72 toward the target at +76. The controller writes only the target, so the game continues its animation from the current digits even when another hit arrives or the score reaches 10,000,000. |

The existing HUD hook runs the normal handler first. The controller checks the current player, song and both accessor bodies before changing the normal display. It leaves the event queue, native score history, EX, gauge, result collection and upload controls untouched.

## Replay

Build `training_checks` and run `ctest --preset release`. For a reviewed sample, run `build/native/Release/training_loop_score_tests.exe samples/soundvoltex-2026102700.dll`. The optional replay checks all ten judgment kinds against the native scorer and sends a score event through the native HUD handler with a test widget. The [fixture table](../../tests/native_fixture.hpp) provides sample-specific addresses for offline replay only. Rendering and input timing still require an in-game check.

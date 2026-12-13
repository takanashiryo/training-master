# Training Master Project Guide

Training Master targets Windows x64 and uses C++20 and CMake 3.24 or later. Module entry points and standalone tools live in `src/app/`, practice logic in `src/core/`, game integration in `src/game/` and `src/native/`, and the interface in `src/ui/`. Tests live in `tests/`.

## Development Language

English is the standard language for development. Use English for code identifiers, comments, developer documentation, diagnostics, commit messages, and code review. Use English as the source language for user-facing text.

## Build and Verification

- Keep all build outputs, test working directories, and packages under the repository's `build/` directory. Reuse the same directory for repeated builds. To try another generator, specify a fixed subdirectory such as `-B build/ninja`.
- On Windows, run `.\build.bat`. The default Visual Studio Release build produces `build/native/Release/trainingmaster.dll`. Build the test programs with `cmake --build build/native --config Release --target training_checks` before running `ctest --preset release`. See `src/native/README.md` for the offline profile tools.
- To cross-compile with LLVM MinGW and Ninja, run `bash build.sh` on Linux or macOS. These builds use `build/linux-cross/` and `build/macos-cross/`, respectively. On Windows, set `BUILD_TOOLCHAIN=llvm-mingw` and run `.\build.bat` to build into `build/llvm-mingw/`.
- When changing build paths, update `cmake/build.cmake`, `CMakePresets.json`, CI, and both README files together. Run `cmake -P tests/build_script_tests.cmake` to verify path selection, argument forwarding, and cache reuse.
- Inspect the relevant subdirectory before cleaning an old build. Archive historical DLLs, runtime configurations, and verification artifacts that need to be kept in `build/archive/`. Preserve local toolchains still in use.

<!-- CODEGRAPH_START -->
## CodeGraph

In repositories indexed by CodeGraph (a `.codegraph/` directory exists at the repo root), reach for it BEFORE grep/find or reading files when you need to understand or locate code:

- **MCP tool** (when available): `codegraph_explore` answers most code questions in one call — the relevant symbols' verbatim source plus the call paths between them, including dynamic-dispatch hops grep can't follow. Name a file or symbol in the query to read its current line-numbered source. If it's listed but deferred, load it by name via tool search.
- **Shell** (always works): `codegraph explore "<symbol names or question>"` prints the same output.

If there is no `.codegraph/` directory, skip CodeGraph entirely — indexing is the user's decision.
<!-- CODEGRAPH_END -->

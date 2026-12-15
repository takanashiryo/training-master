# Training Master

**English** | [简体中文](README.zh.md)

Training Master is a training mod for SDVX. Give you lot of training features

> [!NOTE]  
> Supports EXCEED GEAR FINAL (2025120900), NABLA and above.

## Download

- **Stable** can be downloaded from [Releases](https://github.com/takanashiryo/training-master/releases)
- **CI builds** can be downloaded from [Actions](https://github.com/takanashiryo/training-master/actions/workflows/build.yml). CI is triggered by pushes or pull requests, allowing you to try out new features before they released

## Use

Put `trainingmaster.dll` and `trainingmaster.ini` into contents root or modules folder, then use spice2x to inject hook

Open game then press `Insert`

To enable debug mode with detailed logs, add `--debug` to the end of your existing `-k` command or set

```ini
[Dev]
debug=true
```

in `trainingmaster.ini`

## Features

> [!NOTE]  
> SCORES WILL NOT UPLOAD AND RECORD WHEN ENABLED

| Feature | Description |
| --- | --- |
| Playback controls | Seek, pause, resume, or play in reverse |
| Playback rate | Adjust speed from 0.25x to 2.00x, with preset buttons |
| Pitch | Shift the music by −12 to +12 semitones. Double-click the slider to restore. |
| Looping | Mark IN and OUT points, repeat continuously, or loop once; Scores are only recorded by loop section, achieve all CRITICAL / S-CRITICAL awards 10,000,000 |
| Loop buffer | Set the time added before and after the selected loop |
| Chart view | View notes and lasers and edit loop points |
| Judgement Monitor | See totals by grade for each manual hit, hover to see average timing offsets |
| AutoPlay | Native automatic play: All, Buttons only, or Knobs only |
| Lane speed | Lock lane speed |
| Camera | Block camera movement during training |
| Song visuals (Experimental) | Hide extra sprite animations, screen effects and Live2D; some effects cannot be removed |
| Gauge | Override the gauge type and initial value |

## 3rd Party

- [ImGui](https://github.com/ocornut/imgui)
- [MinHook](https://github.com/tsudakageyu/minhook)

## AI

All code written and reversed by AI  
UI design by human

## Plan

- [ ] WebUI 
- [x] Judgement Monitor
- [x] Playback Rate Upper To 2.0x
- [x] Autoplay can set separately for button or tsumami
- [x] Disable special chart showcase

## Build and release

Install Git and CMake 3.24 or later. On Windows, install Visual Studio with Desktop development with C++. On Linux or macOS, install LLVM MinGW and Ninja

Run the command from the repository root

| Platform | Default (CI) | Release example |
| --- | --- | --- |
| Windows | `.\build.bat` | `.\build.bat "-DRELEASE_VERSION=1.2.3"` |
| Linux / macOS | `bash build.sh` | `bash build.sh -DRELEASE_VERSION=1.2.3` |

By default, Windows builds are output to `build/native/Release/trainingmaster.dll`. 

For CI builds, the "About" page displays the build timestamp, while the DLL version information is left blank;   
for official release builds, a specified version number is used and written into the DLL metadata.

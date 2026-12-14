# Training Master

**English** | [简体中文](README.zh.md)

Training Master is a training mod for SDVX. Give you lot of training features

> [!NOTE]  
> Supports EXCEED GEAR FINAL (2025120900), NABLA and above.

## Download

Go Action page and download latest build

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
| Looping | Mark IN and OUT points, repeat continuously, or loop once |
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

# 训练大师

[English](README.md) | **简体中文**

训练大师是一款 SDVX 训练模组，提供多种练习功能

> [!NOTE]  
> 支持 EXCEED GEAR FINAL（2025120900），NABLA 及以上

## 下载

- **正式版**可从 [Releases](https://github.com/takanashiryo/training-master/releases) 下载
- **CI 构建**可从 [Actions](https://github.com/takanashiryo/training-master/actions/workflows/build.yml) 下载，推送或者PR都会触发CI，可尝试未正式发布的新功能

## 使用

将 `trainingmaster.dll` 和 `trainingmaster.ini` 放入 contents 根目录或 modules 文件夹，然后使用 spice2x 注入

启动游戏后按 `Insert` 打开界面

要启用调式模式与详细日志，可在现有 `-k` 命令末尾加上 `--debug`，或在 `trainingmaster.ini` 中添加

```ini
[Dev]
debug=true
```

## 功能

> [!NOTE]  
> 开启时成绩的记录与上传会被屏蔽

| 功能 | 说明 |
| --- | --- |
| 播放控制 | 定位、暂停、继续或倒放 |
| 播放倍率 | 将速度调整为 0.25x 至 2.00x，并提供预设按钮 |
| 移调 | 在 −12 至 +12 个半音之间调节，双击滑块恢复原调 |
| 循环 | 标记 IN 和 OUT 点，持续循环或循环一次，分数只记录区间，区间内全 CRITICAL / S-CRITICAL 可得 10,000,000 分 |
| 循环缓冲 | 设置选中循环区域前后增加的时间 |
| 谱面预览 | 查看Note和旋钮轨迹，并编辑循环点 |
| 判定监视器| 统计各类判定次数，标记打击的时差，悬停可查看平均时差 |
| 自动演奏 | 启用游戏原生自动演奏：全部、仅按钮或仅旋钮 |
| 谱面流速 | 固定谱面流速 |
| 镜头 | 阻止镜头移动 |
| 隐藏歌曲演出（实验性） | 练习时隐藏额外贴图动画、画面特效和 Live2D；部分效果无法被移除 |
| 血条 | 覆盖血条类型和初始值 |

## 第三方组件

- [ImGui](https://github.com/ocornut/imgui)
- [MinHook](https://github.com/tsudakageyu/minhook)

## AI

所有代码均由 AI 编写，逆向工程由 AI 完成  
界面由人类设计

## 构建与发布

安装 Git 和 CMake 3.24 或更高版本。Windows 还需安装 Visual Studio 并勾选“使用 C++ 的桌面开发”，Linux 和 macOS 需安装 LLVM MinGW 和 Ninja

在仓库根目录运行脚本即可运行构建

| 平台 | 默认构建（CI） | 正式版构建示例 |
| --- | --- | --- |
| Windows | `.\build.bat` | `.\build.bat "-DRELEASE_VERSION=1.2.3"` |
| Linux / macOS | `bash build.sh` | `bash build.sh -DRELEASE_VERSION=1.2.3` |

Windows 默认输出到 `build/native/Release/trainingmaster.dll`。CI 版在“关于”页显示构建时间，DLL 版本信息留空；正式版使用指定版本号，写入 DLL 信息

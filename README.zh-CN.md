<p align="center">
    <img src="assets/icons/poachicken-256.png" alt="头顶菜叶的白斩鸡" width="96">
</p>

<h1 align="center">Poachicken 白斩鸡</h1>

<p align="center">
    <a href="README.md">繁體中文</a> · <strong>简体中文</strong>
</p>

Poachicken 使用“海南鸡饭”Whisper 模型，能直接把日语音频翻译成中文字幕，也可以选用 efwkjn/whisper-ja-760M 转录日文原文。将音频、视频或整个作品文件夹拖入窗口，或在窗口中选择文件或文件夹，即可生成 VTT、SRT 或 LRC 字幕。

界面支持繁体与简体中文。模型准备好后，翻译和转录都可以在本地离线运行。

**[下载最新版 Poachicken（Windows／Linux 免安装包）](https://github.com/ribeye0/poachicken/releases/latest)**

[Windows／Linux 免安装包与启动方式](#使用说明) · [免安装版的数据位置](#免安装版的数据位置)

在 RTX 4070 Ti 上批量翻译四部作品的 27 条音轨，Poachicken v0.1.3 Q8 的处理速度是 TransWithAI 普通 GPU 模式的 **4.17 倍**。[查看实测](#与-transwithai-的日译中对比)

![Poachicken 简体中文界面，显示日语音频翻译成中文字幕的设置](docs/images/poachicken-0.1.2-zh-cn.webp)

## 特色

- **下载时只选 Windows 或 Linux**　同一操作系统上的 NVIDIA、AMD 与 Intel 显卡共用同一个免安装包。支持 Vulkan 的显卡可用于推理加速，无需安装 CUDA、ROCm 或 PyTorch。启动后程序会检测硬件，自动选用 Vulkan 显卡或 CPU。
- **程序与 Whisper 模型分开下载**　免安装包约 200 MB。只做日译中就只下载翻译模型，想转录日文时再从界面加入转录模型。更新程序时可以沿用已下载的模型。
- **目录批量处理**　自动跳过图片、文档和没有音轨的视频，根据可用显存和内存，最多同时运行四个进程。读取失败的音视频文件会列入“失败列表”，其他文件继续处理。
- **批量任务续跑**　中途取消会保留已写好的字幕。下次用相同设置处理同一个目录，可选“继续处理”，只做剩下的文件。
- **字幕与原文件保存在一起**　例如 `01 开场.mp3` 翻译后得到 `01 开场.vtt`，转录则得到 `01 开场.ja.vtt`。也可以把整批字幕集中存到工具旁的 `sub/`。原目录无法写入时，按“改存到 sub 并继续”即可接着处理。

## 使用说明

发行后，从本项目的 **Releases → Assets** 选择对应平台的完整包，解压到可写入的文件夹。本地打包的文件位于 `dist/`。

| 平台 | 完整免安装包 | 解压后启动 |
| --- | --- | --- |
| Windows 10／11 x64 | [poachicken-windows-x64.zip](https://github.com/ribeye0/poachicken/releases/latest/download/poachicken-windows-x64.zip) | 双击最外层的 `poachicken.exe` |
| Linux x86-64（glibc 2.39 以上，例如 Ubuntu 24.04） | [poachicken-linux-x64.tar.gz](https://github.com/ribeye0/poachicken/releases/latest/download/poachicken-linux-x64.tar.gz) | 在文件管理器中双击最外层的 `poachicken` |

1. 启动时预选“翻译成中文”，想保留日语台词则选“转录日文”。首次使用按“现在下载”准备所选任务的 Q8 模型，中文翻译约 1.66 GB，日文转录约 0.87 GB。也可以按“稍后”，需要时再从主界面下载。
2. 可以拖入单个音视频文件、多个选中的文件或整个作品文件夹。也可以点击选择文件按钮，按住 Ctrl 或 Shift 一次选中多个文件，再勾选输出格式。默认为 VTT，可同时勾选 SRT、LRC。需要繁体中文字幕时，勾选“输出繁体字型”。
3. 处理单个文件时，点击“生成中文字幕”或“生成日文字幕”。选择多个文件或整个文件夹时，按“开始批量翻译”或“开始批量转录”才会开始。多选只处理选取的文件，拖入目录则会包含子目录。完成后按“查看字幕”即可打开字幕所在的文件夹。

### 更新程序

展开“处理设置”，按“检查更新”。有新版时会显示版本与下载量，按“下载更新”后可继续翻译、转录或选取文件。下载好的更新会保留到下次打开。等目前工作结束，再按“安装并重启”应用更新。模型、设置和已生成的字幕都会保留。

## 方法

FFmpeg 先提取音视频文件的音轨，转为 16 kHz 单声道音频，再由 whisper.cpp 运行所选的 GGML 模型。中文翻译模型直接根据原始音频生成译文与时间戳。日文转录模型则输出原文与时间戳，各种字幕格式共用同一次推理结果。

### 语音切分

翻译和转录都会用 FireRedVAD 在停顿处切分音频，保留完整原音。遇到连续语音时，相邻片段会重叠 2 秒。翻译时，每个片段的首句字幕可从实际开口的位置开始，减少前段静音时字幕提前出现的情况。遇到可疑的窗口末尾字幕，程序会取附近的原音再次识别。单个文件、多个文件和整个文件夹都采用相同的处理方式。

### 模型

| 字幕任务 | 模型 | Q8（默认） | F16 |
| --- | --- | ---: | ---: |
| 翻译成中文 | [海南鸡饭 · Whisper large-v2 translate zh](https://huggingface.co/chickenrice0721/whisper-large-v2-translate-zh-v0.2-st) | 1.66 GB | 3.09 GB |
| 转录日文 | [Whisper JA 760M](https://huggingface.co/efwkjn/whisper-ja-760M) | 0.87 GB | 1.62 GB |

在“管理模型”可切换 Q8 与 F16。下载来源默认先试 Hugging Face，5 秒内未收到第一个字节便改用 ModelScope，也可直接选“ModelScope（大陆可直连）”。

自备官方 GGML 模型时，按“模型文件夹”，将文件以原文件名放入打开的目录，选好字幕任务和精度，再按“重新检查”进行 SHA-256 校验。若模型损坏，可从界面按“重新下载模型”修复。

## 免安装版的数据位置

Windows 与 Linux 的目录结构相同。例如解压到 `D:\poachicken`，模型、下载缓存和音频解码产生的临时文件就都会保存在 D 盘。刚解压时只有启动文件、`app/` 和空的 `models/`，其余项目会在使用时自动创建。

```text
poachicken/
├── poachicken.exe   Windows 启动文件（Linux 版为 poachicken）
├── app/             程序组件与随附工具
├── models/          官方模型（.bin）
│   └── imported/    从界面导入的自定义模型副本
├── data/
│   ├── settings.ini 界面与处理设置
│   └── batches/     批量任务续跑记录
├── cache/
│   ├── updates/     程序更新临时文件与上一版程序备份
│   ├── downloads/   模型下载缓存，含可续传的 .part 文件
│   └── tmp/         音频解码等任务的临时文件，任务结束或取消后自动清除
└── sub/             选择集中保存字幕时使用
```

若要沿用旧版已下载的官方模型，把原有的 `.bin` 复制到 `models/`，选好字幕任务与模型精度，再按“重新检查”即可。

## 与 TransWithAI 的日译中对比

在 Windows 11、RTX 4070 Ti 12 GB、Ryzen 7 5800X 上对比 Poachicken 和 TransWithAI 1.10（CUDA 12.8）。两者都用“海南鸡饭”模型翻译。要复现本次批量翻译，请下载 [v0.1.3 免安装包](https://github.com/ribeye0/poachicken/releases/tag/v0.1.3)，选择默认 Q8 模型并输出 VTT。其余测试同时输出 VTT、SRT 和 LRC。

单文件测试从每部作品各选一条音轨，批量测试则逐部输入整个文件夹，共 27 条音轨、6 小时 17 分 21 秒。表中为四部作品各跑一次的合计耗时（分:秒），从进程启动计到结束，包含模型加载、推理和字幕写入。

| 工具与设置 | 单文件合计（4 轨） | 批量合计（27 轨） | 相对普通 GPU 的批量速度 |
| --- | ---: | ---: | ---: |
| Poachicken · Q8 + FireRedVAD | 1:47 | 5:12（Poachicken v0.1.3 Q8） | 4.17× |
| Poachicken · F16 + FireRedVAD | 2:09 | 6:37 | 3.27× |
| TransWithAI · 普通 GPU | 4:58 | 21:39 | 1.00× |
| TransWithAI · 高显存 GPU | 7:03 | 23:25 | 0.92× |

批量速度以 TransWithAI 普通 GPU 的总耗时为基准。以 Q8 为例，1,299.4 秒 ÷ 311.7 秒 ≈ **4.17 倍**。

[查看完整测试数据与三栏字幕对照](https://onsei.cc/poachicken/benchmark/)

<details>
<summary>日文转录耗时（模型不同）</summary>

同一批音轨改做日文转录时，Poachicken 使用 whisper-ja-760M，TransWithAI 使用 whisper-ja-1.5B-ct2。这组耗时同时受模型大小和工具实现影响。

| 工具与设置 | 单文件合计（4 轨） | 批量合计（27 轨） |
| --- | ---: | ---: |
| Poachicken · Q8 + FireRedVAD | 0:43 | 1:53 |
| Poachicken · F16 + FireRedVAD | 0:48 | 2:21 |
| TransWithAI · 普通 GPU | 3:25 | 13:22 |
| TransWithAI · 高显存 GPU | 5:01 | 14:54 |

</details>

## 日译中速度实测

在命令行中使用 `--mode speed` 搭配 Q8 模型翻译同一段 30 秒日语音频，两张 Vulkan 显卡都能在 **1.4 秒内**输出字幕，Ryzen 7 5800X 使用 CPU 约需 **9.2 秒**。

| 设备 | Q8（默认） | F16 |
| --- | ---: | ---: |
| RTX 4070 Ti | **1.156 秒** | 1.571 秒 |
| RX 9070 XT | **1.387 秒** | 1.707 秒 |
| Ryzen 7 5800X | **9.227 秒** | 11.126 秒 |

总耗时包含模型加载、推理与写出 SRT，取三次测试的中位数。这段音频在三款设备和两种模型精度下生成的字幕文本与时间戳均相同。

测试片段取自 **RJ01630712** 的 Track 1“波留羽乃乃”，时间为 **00:00:06.000 至 00:00:36.000**。

<details>
<summary>测试设置与分项耗时</summary>

Poachicken 0.1.0 在 Linux 上使用海南鸡饭 Q8_0 或 F16，命令行参数为 `--mode speed --threads 8`。每组先预热一次，再测三次，每次启动一个新进程。总耗时从启动 CLI 算到进程结束，加载与推理时间各自取中位数。

| 设备 | 模型 | 加载（秒） | 推理（秒） |
| --- | --- | ---: | ---: |
| RTX 4070 Ti | Q8 | 0.383 | 0.535 |
| RTX 4070 Ti | F16 | 0.643 | 0.655 |
| RX 9070 XT | Q8 | 0.523 | 0.641 |
| RX 9070 XT | F16 | 0.772 | 0.700 |
| Ryzen 7 5800X | Q8 | 0.327 | 8.774 |
| Ryzen 7 5800X | F16 | 0.521 | 10.460 |

</details>

<details>
<summary>如何复现 Track 1 测试</summary>

准备好日译中的 Q8_0 与 F16 模型后，从项目根目录运行下列命令。将第一行的 MP3 文件名换成原文件的路径。第二行会依次测试各 Vulkan 设备与 CPU。若模型存放在项目的 `models/`，可在命令最后加上 `--model-dir models`。使用免安装版时，可将 CLI 路径换成工具内的 `app/poachicken-cli` 或 `app/poachicken-cli.exe`。

```sh
ffmpeg -v error -i "Track1 波留羽乃乃.mp3" -ss 00:00:06.000 -t 30 -map 0:a:0 -ar 16000 -ac 1 -c:a pcm_s16le -map_metadata -1 -fflags +bitexact track1-6s-36s.wav
python3 scripts/benchmark_clip.py build/bin/poachicken-cli track1-6s-36s.wav
```

本次使用 FFmpeg n9.1，生成的 WAV 为 16 kHz、单声道、16-bit PCM，SHA-256 为 `eb4f2378d3a9751502db4b40552e885b68bf5255f1265a5841426ab896c61e18`。

</details>

<details>
<summary>先前的 12.84 秒日语视频实测</summary>

同一版 Poachicken 与相同测试设置，改用 12.84 秒的日语视频。六种组合的字幕文字与时间戳也一致。[测试视频](samples/barcelona.mp4)

**总耗时**

| 设备 | Q8（默认） | F16 |
| --- | ---: | ---: |
| RTX 4070 Ti | **1.029 秒** | 1.413 秒 |
| RX 9070 XT | **1.295 秒** | 1.674 秒 |
| Ryzen 7 5800X | **8.971 秒** | 10.651 秒 |

**分项耗时**

| 设备 | 模型 | 加载（秒） | 推理（秒） |
| --- | --- | ---: | ---: |
| RTX 4070 Ti | Q8 | 0.396 | 0.398 |
| RTX 4070 Ti | F16 | 0.671 | 0.478 |
| RX 9070 XT | Q8 | 0.551 | 0.524 |
| RX 9070 XT | F16 | 0.861 | 0.567 |
| Ryzen 7 5800X | Q8 | 0.370 | 8.469 |
| Ryzen 7 5800X | F16 | 0.581 | 9.942 |

</details>

## 许可证

Poachicken 采用 [MIT License](LICENSE)。第三方组件与模型依各自的许可条款使用。

[免安装包的 FFmpeg、Qt 源码与 Go 许可](docs/third-party-sources.md)

<p align="center">
    <img src="assets/icons/poachicken-256.png" alt="頭頂菜葉的白斬雞" width="96">
</p>

<h1 align="center">Poachicken 白斬雞</h1>

<p align="center">
    <strong>繁體中文</strong> · <a href="README.zh-CN.md">简体中文</a>
</p>

Poachicken 使用「海南雞飯」Whisper 模型直接把日語音聲直接翻譯成中文字幕，也可以選用 efwkjn/whisper-ja-760M 轉錄日文原文。可以使用拖曳或選取的方式將音聲、影片或整個作品目錄拖進視窗，輸出 VTT、SRT 或 LRC 字幕。

介面支援繁體與簡體中文。模型準備好後，翻譯和轉錄都可以在本機離線執行。

**[下載最新版 Poachicken（Windows／Linux 免安裝包）](https://github.com/ribeye0/poachicken/releases/latest)**

[Windows／Linux 免安裝包與啟動方式](#使用說明) · [免安裝版的資料位置](#免安裝版的資料位置)

在 RTX 4070 Ti 上批次翻譯四部作品共 27 軌，Poachicken v0.1.3 Q8 的處理速度是 TransWithAI 一般 GPU 模式的 **4.17 倍**。[查看實測](#與-transwithai-的日譯中比較)

![Poachicken 繁體中文介面，顯示日語音訊翻譯成中文字幕的設定](docs/images/demo_01_cht.webp)

## 特色

- **下載時只選 Windows 或 Linux**　同一作業系統上的 NVIDIA、AMD 與 Intel 顯卡共用同一個免安裝包。支援 Vulkan 的顯示卡可用於推論加速，無需安裝 CUDA、ROCm 或 PyTorch。啟動後程式會偵測硬體，自動選用 Vulkan 顯示卡或 CPU。
- **程式與 Whisper 模型分開下載**　免安裝包約 200 MB。只做日譯中就只下載翻譯模型，想轉錄日文時再從介面加入轉錄模型。更新程式時可以沿用已下載的模型。
- **目錄批次處理**　自動略過圖片、文件和沒有音軌的影片，依可用顯存與記憶體分配最多四個程序。讀取失敗的影音會列入「失敗清單」，其他檔案繼續處理。
- **批次續跑**　中途取消會保留已寫好的字幕。下次用相同設定處理同一個目錄，可選「繼續處理」，只做剩下的檔案。
- **字幕隨原檔存放**　例如 `01 開場.mp3` 翻譯後得到 `01 開場.vtt`，轉錄則得到 `01 開場.ja.vtt`。也可以把整批字幕集中存到工具旁的 `sub/`。原目錄無法寫入時，按「改存到 sub 並繼續」即可接著處理。

## 使用說明

發行後，從本專案的 **Releases → Assets** 選擇對應平台的完整包，解壓到可寫入的資料夾。本機打包的檔案位於 `dist/`。

| 平台 | 完整免安裝包 | 解壓後啟動 |
| --- | --- | --- |
| Windows 10／11 x64 | [poachicken-windows-x64.zip](https://github.com/ribeye0/poachicken/releases/latest/download/poachicken-windows-x64.zip) | 雙擊最外層的 `poachicken.exe` |
| Linux x86-64（glibc 2.39 以上，例如 Ubuntu 24.04） | [poachicken-linux-x64.tar.gz](https://github.com/ribeye0/poachicken/releases/latest/download/poachicken-linux-x64.tar.gz) | 在檔案管理員雙擊最外層的 `poachicken` |

1. 啟動時預選「翻譯成中文」，想保留日語台詞則選「轉錄日文」。首次使用按「現在下載」準備所選任務的 Q8 模型，中文翻譯約 1.66 GB，日文轉錄約 0.87 GB。也可以按「稍後」，需要時再從主畫面下載。
2. 拖入單一影音檔、多個選取的檔案或整個作品目錄。也可按選檔按鈕，用 Ctrl 或 Shift 一次選取多個檔案，再勾選輸出格式。預設為 VTT，可同時勾選 SRT、LRC。需要繁體中文字幕時，勾選「輸出繁體字型」。
3. 單檔按「產生中文字幕」或「產生日文字幕」。多選檔案或整個目錄時，按「開始批次翻譯」或「開始批次轉錄」才會開始。多選只處理選取的檔案，拖入目錄則會包含子目錄。完成後按「查看字幕」即可開啟字幕所在的資料夾。

### 更新程式

展開「處理設定」，按「檢查更新」。有新版時會顯示版本與下載量，按「下載更新」後可繼續翻譯、轉錄或選取檔案。下載好的更新會保留到下次開啟。等目前工作結束，再按「安裝並重新啟動」套用新版。模型、設定和已產生的字幕都會保留。

## 方法

FFmpeg 先取出影音的音軌，轉為 16 kHz 單聲道音訊，再由 whisper.cpp 執行所選的 GGML 模型。中文翻譯模型直接從原音產生譯文與時間戳。日文轉錄模型則輸出原文與時間戳，各種字幕格式共用同一次推論結果。

### 語音切分

翻譯和轉錄都會用 FireRedVAD 在停頓處切分音訊，保留完整原音。遇到連續語音時，相鄰片段會重疊 2 秒。翻譯時，每個片段的首句字幕可從實際開口的位置開始，減少前段靜音時字幕提前出現的情況。遇到可疑的窗尾字幕，程式會取鄰近原音再次辨識。單檔、多檔與整個資料夾都採用同一套處理方式。

### 模型

| 字幕任務 | 模型 | Q8（預設） | F16 |
| --- | --- | ---: | ---: |
| 翻譯成中文 | [海南雞飯 · Whisper large-v2 translate zh](https://huggingface.co/chickenrice0721/whisper-large-v2-translate-zh-v0.2-st) | 1.66 GB | 3.09 GB |
| 轉錄日文 | [Whisper JA 760M](https://huggingface.co/efwkjn/whisper-ja-760M) | 0.87 GB | 1.62 GB |

在「管理模型」可切換 Q8 與 F16。下載來源預設先試 Hugging Face，5 秒內未收到第一個資料位元組便改用 ModelScope，也可直接選「ModelScope（大陸可直連）」。

自備官方 GGML 模型時，按「模型資料夾」，將檔案以原檔名放入開啟的目錄，選好字幕任務和精度，再按「重新檢查」進行 SHA-256 驗證。若模型損壞，可從介面按「重新下載模型」修復。

## 免安裝版的資料位置

Windows 與 Linux 的目錄結構相同。例如解壓到 `D:\poachicken`，模型、下載快取和音訊解碼暫存就都放在 D 槽。剛解壓時只有啟動檔、`app/` 和空的 `models/`，其餘項目會在使用時自動建立。

```text
poachicken/
├── poachicken.exe   Windows 啟動檔（Linux 版為 poachicken）
├── app/             程式元件與內附工具
├── models/          官方模型（.bin）
│   └── imported/    從介面匯入的自訂模型副本
├── data/
│   ├── settings.ini 介面與處理設定
│   └── batches/     批次續跑紀錄
├── cache/
│   ├── updates/     程式更新暫存與上一版程式備份
│   ├── downloads/   模型下載快取，含可續傳的 .part 檔
│   └── tmp/         解碼音訊等工作暫存，工作結束或取消後自動清除
└── sub/             選擇集中儲存字幕時使用
```

若要沿用舊版已下載的官方模型，把原有的 `.bin` 複製到 `models/`，選好字幕任務與模型精度，再按「重新檢查」即可。

## 與 TransWithAI 的日譯中比較

在 Windows 11、RTX 4070 Ti 12 GB、Ryzen 7 5800X 上比較 Poachicken 與 TransWithAI 1.10（CUDA 12.8）。兩者都用「海南雞飯」模型翻譯。要重現本次批次翻譯，請下載 [v0.1.3 免安裝包](https://github.com/ribeye0/poachicken/releases/tag/v0.1.3)，選擇預設 Q8 模型並輸出 VTT。其餘測試同時輸出 VTT、SRT 和 LRC。

單檔測試從每部作品各選一軌，批次測試則逐部輸入整個資料夾，共 27 軌、6 小時 17 分 21 秒。表中為四部作品各跑一次的合計耗時（分:秒），從啟動程序計到結束，包含模型載入、推論及字幕寫入。

| 工具與設定 | 單檔合計（4 軌） | 批次合計（27 軌） | 相對一般 GPU 的批次速度 |
| --- | ---: | ---: | ---: |
| Poachicken · Q8 + FireRedVAD | 1:47 | 5:12（Poachicken v0.1.3 Q8） | 4.17× |
| Poachicken · F16 + FireRedVAD | 2:09 | 6:37 | 3.27× |
| TransWithAI · 一般 GPU | 4:58 | 21:39 | 1.00× |
| TransWithAI · 高顯存 GPU | 7:03 | 23:25 | 0.92× |

批次速度以 TransWithAI 一般 GPU 的總耗時為基準。以 Q8 為例，1,299.4 秒 ÷ 311.7 秒 ≈ **4.17 倍**。

[查看完整測試數據與三欄字幕對照](https://onsei.cc/poachicken/benchmark/)

<details>
<summary>日文轉錄耗時（模型不同）</summary>

同一批音軌改做日文轉錄時，Poachicken 使用 whisper-ja-760M，TransWithAI 使用 whisper-ja-1.5B-ct2。這組耗時同時受模型大小與工具實作影響。

| 工具與設定 | 單檔合計（4 軌） | 批次合計（27 軌） |
| --- | ---: | ---: |
| Poachicken · Q8 + FireRedVAD | 0:43 | 1:53 |
| Poachicken · F16 + FireRedVAD | 0:48 | 2:21 |
| TransWithAI · 一般 GPU | 3:25 | 13:22 |
| TransWithAI · 高顯存 GPU | 5:01 | 14:54 |

</details>

## 日譯中速度實測

以命令列 `--mode speed` 搭配 Q8 模型翻譯同一段 30 秒日語音訊，兩張 Vulkan 顯卡都能在 **1.4 秒內**輸出字幕，Ryzen 7 5800X 使用 CPU 約需 **9.2 秒**。

| 裝置 | Q8（預設） | F16 |
| --- | ---: | ---: |
| RTX 4070 Ti | **1.156 秒** | 1.571 秒 |
| RX 9070 XT | **1.387 秒** | 1.707 秒 |
| Ryzen 7 5800X | **9.227 秒** | 11.126 秒 |

總耗時包含模型載入、推論與寫出 SRT，取三次測試的中位數。這段音訊在三款裝置、兩種模型精度下產生的字幕文字與時間戳皆相同。

測試片段取自 **RJ01630712** 的 Track 1「波留羽乃乃」，時間為 **00:00:06.000 至 00:00:36.000**。

<details>
<summary>測試設定與分項耗時</summary>

Poachicken 0.1.0 在 Linux 上使用海南雞飯 Q8_0 或 F16，命令列參數為 `--mode speed --threads 8`。每組先暖機一次，再以新程序各跑三次。總耗時從啟動 CLI 算到程序結束，載入與推論時間各自取中位數。

| 裝置 | 模型 | 載入（秒） | 推論（秒） |
| --- | --- | ---: | ---: |
| RTX 4070 Ti | Q8 | 0.383 | 0.535 |
| RTX 4070 Ti | F16 | 0.643 | 0.655 |
| RX 9070 XT | Q8 | 0.523 | 0.641 |
| RX 9070 XT | F16 | 0.772 | 0.700 |
| Ryzen 7 5800X | Q8 | 0.327 | 8.774 |
| Ryzen 7 5800X | F16 | 0.521 | 10.460 |

</details>

<details>
<summary>如何重現 Track 1 測試</summary>

準備好日譯中的 Q8_0 與 F16 模型後，從專案根目錄執行下列指令。將第一行的 MP3 檔名換成自己的原檔路徑。第二行會依序測試各 Vulkan 裝置與 CPU。若模型存放在專案的 `models/`，可在指令最後加上 `--model-dir models`。使用免安裝版時，可將 CLI 路徑換成工具內的 `app/poachicken-cli` 或 `app/poachicken-cli.exe`。

```sh
ffmpeg -v error -i "Track1 波留羽乃乃.mp3" -ss 00:00:06.000 -t 30 -map 0:a:0 -ar 16000 -ac 1 -c:a pcm_s16le -map_metadata -1 -fflags +bitexact track1-6s-36s.wav
python3 scripts/benchmark_clip.py build/bin/poachicken-cli track1-6s-36s.wav
```

本次使用 FFmpeg n9.1，產生的 WAV 為 16 kHz、單聲道、16-bit PCM，SHA-256 為 `eb4f2378d3a9751502db4b40552e885b68bf5255f1265a5841426ab896c61e18`。

</details>

<details>
<summary>先前的 12.84 秒日語影片實測</summary>

同一版 Poachicken 與相同測試設定，改用 12.84 秒的日語影片。六種組合的字幕文字與時間戳也一致。[測試影片](samples/barcelona.mp4)

**總耗時**

| 裝置 | Q8（預設） | F16 |
| --- | ---: | ---: |
| RTX 4070 Ti | **1.029 秒** | 1.413 秒 |
| RX 9070 XT | **1.295 秒** | 1.674 秒 |
| Ryzen 7 5800X | **8.971 秒** | 10.651 秒 |

**分項耗時**

| 裝置 | 模型 | 載入（秒） | 推論（秒） |
| --- | --- | ---: | ---: |
| RTX 4070 Ti | Q8 | 0.396 | 0.398 |
| RTX 4070 Ti | F16 | 0.671 | 0.478 |
| RX 9070 XT | Q8 | 0.551 | 0.524 |
| RX 9070 XT | F16 | 0.861 | 0.567 |
| Ryzen 7 5800X | Q8 | 0.370 | 8.469 |
| Ryzen 7 5800X | F16 | 0.581 | 9.942 |

</details>

## 授權

Poachicken 採用 [MIT License](LICENSE)。第三方元件與模型依各自的授權條款使用。

[免安裝包的 FFmpeg、Qt 原始碼與 Go 授權](docs/third-party-sources.md)

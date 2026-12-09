# 進階使用與開發

[返回 Poachicken 白斬雞首頁](../README.md)

## 硬體與批次處理

「處理設定」裡的裝置、每程序 CPU 執行緒、批次程序數上限及 FireRedVAD 運算裝置，首次均為自動。程式依所選模型大小及可用顯存選擇裝得下模型的獨顯，同類顯卡優先選可用顯存較多者，其次考慮 Vulkan 內顯，最後使用 CPU。手動選定的推論裝置會保留。設定區會顯示預估配置，開始後顯示實際裝置、程序數、執行緒及 VAD 後端。按「還原硬體自動設定」可一次清除四項覆寫。

程式在獨顯上依 Vulkan 驅動回報的 FP16 與協作矩陣能力嘗試 FireRedVAD 加速，已實測 RTX 4070 Ti 和 RX 9070 XT。內顯及純 CPU 的自動設定使用 CPU FP32 做語音偵測。選「優先使用 Vulkan FP16」可在選定的內顯上也嘗試加速。硬體不支援或 VAD 初始化失敗時，使用 CPU FP32。CLI 可用 `--vad cpu`（或 `--vad-cpu`）指定 CPU VAD，Whisper 仍用選好的推論裝置。

將資料夾拖入視窗，或按「選擇資料夾…」選取來源。確認字幕任務、模型、格式及儲存位置後，按「開始批次翻譯」或「開始批次轉錄」才會開始處理。下載模型期間也可先選好資料夾，模型就緒後再手動開始。程式會遞迴掃描子資料夾，依可用系統記憶體、顯存、CPU 執行緒和檔案數分配最多四個常駐程序，每個程序載入一次模型，逐一領取不同檔案。單檔固定使用單程序。CPU 和內顯預設以單程序批次處理，可手動提高上限。圖片、文件、字幕和無音軌的影片會自動略過。可辨識為影音但讀取失敗的檔案會列入「失敗清單」，顯示相對路徑和原因。圖形介面的所有批次工作程序都使用 FireRedVAD，並套用開始時選定的儲存設定。集中輸出時，不同子資料夾內的同名影音會依序編號。

批次開始後會先比對本機完成紀錄。還有影音要處理且找到可沿用字幕時，視窗會列出已完成數與其餘候選檔數，可選「繼續處理」或「全部重做」。CLI 預設續跑，加 `--redo` 可全部重做。程式依來源檔與模型的路徑、大小、修改時間，以及任務、切窗模式、音軌、繁簡轉換、格式和輸出位置區分紀錄。每組字幕均以 SHA-256 驗證；字幕缺失或被修改時，重做會另存並保留舊檔。免安裝版將紀錄保存在啟動檔旁的 `data/batches/`。只有這一版開始產生的批次結果有完成紀錄。

完成後按「查看字幕」可列出實際輸出，選取字幕即可開啟所在資料夾。再次選取同一批並按開始，若已全部完成會直接顯示結果；如需重新產生，可在主畫面按「全部重做」。

目錄先列出候選檔並排序，再同時探測最多兩個檔案的音軌；前面的檔案確認後即可推論。集中輸出時，同檔名仍按來源路徑順序處理。

批次期間可看到工作進度，多程序模式會顯示程序數與已處理的檔案數，並可隨時取消，已完成的字幕會保留。單檔失敗會繼續處理下一檔，完成後可從「失敗清單」查看原因。批次處理會優先採用日語音軌；多條日語音軌時，優先採用其中的預設音軌，否則使用第一條日語音軌。沒有日語標記時，使用容器的預設音軌或第一條音軌。

## 資料位置

Windows 與 Linux 免安裝版的 GUI、CLI 及 CPU 工作程序都位於 `app/`，模型、設定、續傳及工作暫存隨啟動檔存放。路徑以程式所在位置解析，可從其他工作目錄執行。獨立從建置目錄執行的開發版沿用系統使用者資料目錄與系統暫存。命令列若明確傳入 `--model`，則直接讀取指定檔案。[免安裝目錄配置](../README.md#免安裝版的資料位置)

## 命令列

以下範例從建置後的專案根目錄執行。使用免安裝版時，請在解壓後的資料夾執行，將程式路徑換成 Linux 的 `./app/poachicken-cli` 或 Windows 的 `.\app\poachicken-cli.exe`，並指定自己的影音檔案。

```sh
build/bin/poachicken-cli --verify-model --precision q8
build/bin/poachicken-cli --task transcribe --download-model
build/bin/poachicken-cli --download-model --download-source modelscope
build/bin/poachicken-cli --task transcribe --format vtt,srt "/path/to/media-folder"
build/bin/poachicken-cli --devices
build/bin/poachicken-cli --format vtt "訪談 01.mp3" "訪談 03.mp3"
build/bin/poachicken-cli --precision f16 samples/barcelona.mp4
build/bin/poachicken-cli --mode quality "/path/to/media-folder"
build/bin/poachicken-cli --mode speed samples/barcelona.mp4
build/bin/poachicken-cli --jobs 1 "/path/to/media-folder"
build/bin/poachicken-cli samples/barcelona.mp4
build/bin/poachicken-cli --format vtt,lrc samples/barcelona.mp4
build/bin/poachicken-cli --device 1 --traditional samples/barcelona.mp4
build/bin/poachicken-cli --cpu --output cpu.srt samples/barcelona.mp4
build/bin/poachicken-cli --format srt,vtt "/path/to/media-folder"
```

`--download-source` 可選 `auto`（預設）、`huggingface` 或 `modelscope`。

省略 `--mode` 時使用 `quality`（FireRedVAD）。要重現無 VAD 的效能測試，可指定 `--mode speed`。單檔和批次共用 `--mode`，每個檔案的 `running` 事件會回報所用模式。預設輸出 VTT。`--format` 可重複或用逗號分隔。單選時 `--output` 指定確切路徑，多選時指定整組共用的檔名。資料夾模式會依來源檔自動命名。單檔及批次都可用 `--output-dir` 指定集中儲存的資料夾，例如從專案根目錄執行時指定 `--output-dir build/bin/sub`。每檔完成事件的 `outputs` 會列出該檔的所有輸出路徑，整批摘要在 `batch-done`。SRT 與 VTT 記錄每句起訖時間，LRC 使用每句的開始時間。

可用 `--model 檔名.bin` 指定權重。新的工作區可先執行 `poachicken-cli --download-model` 準備 Q8，或加上 `--precision f16` 準備 F16。`--jobs 1…4` 設定批次程序數上限，`--threads N` 指定每程序 CPU 執行緒，上限仍受硬體資源限制。省略時，執行緒依可用邏輯 CPU 數分配，每程序自動最多 8 條。用 `--devices` 可查看裝置編號、識別碼及資源，用 `--device 編號` 或 `--cpu` 可指定裝置。音軌有唯一日語標記時會自動選取，無法判定時會列出音軌，在 CLI 加 `--track 音軌編號` 或在 GUI 選擇。影音以串流方式解碼到暫存的 16 kHz 單聲道 PCM，速度優先每小時約需 230 MB 暫存空間。品質優先在 VAD 分析階段額外使用約 115 MB／小時的 16-bit PCM，分析後釋放。Ctrl+C 或 GUI 的「取消」可中止作業。

CLI 的 stdout 是 UTF-8 JSON Lines，包含實際後端、裝置、進度和完成路徑。詳細引擎日誌在 stderr。GPU 模式會核對 whisper.cpp 所選的 Vulkan 後端及模型權重配置紀錄，自動模式的單程序遇到可回報的顯卡模型載入或推論錯誤時，會在 CPU 重試該檔。如果所有 GPU 工作程序都因模型載入或推論失敗而退出，自動模式會以一個 CPU 程序接手剩餘工作。GUI 將解碼、推論和下載放在背景程序。

## 從原始碼建置

準備 Git、支援 C++17 的編譯器、CMake 3.25 以上、Qt 6.4 以上（Core、Widgets、Network、LinguistTools）、Vulkan 開發標頭與 loader、glslc 及 SPIRV-Headers CMake 套件。在執行環境放入 ffmpeg 和 ffprobe，可與程式並列或加入 PATH。繁體字形選項另使用 OpenCC 和 s2tw 字典。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target poachicken --parallel
```

建置桌面目標 `poachicken` 會同時產生 `poachicken-cli` 和 `poachicken-cli-cpu`（Windows 加 `.exe`），發行時將兩者放在桌面程式旁。相容版無需 Vulkan loader，且 x86 版本不要求 AVX2。若一般版缺少所需 CPU 指令、無法啟動或偵測顯卡失敗，桌面程式會使用相容版。也可用 `-DGGML_VULKAN=OFF` 單獨建置純 CPU 版本。

CMake 建置時會取得固定版本的 Eigen、kaldi-native-fbank 和 KissFFT。FireRedVAD 權重以 Qt 資源隨 CLI 打包，使用者可離線執行語音偵測，無需安裝 Python。模型來源和授權見 `assets/licenses/FireRedVAD.txt`。

Windows 建議在已載入 MSVC x64、Qt 和 Vulkan SDK 的開發終端執行上述命令。可用 `-DCMAKE_PREFIX_PATH=<Qt 的 msvc_64 路徑>` 指定 Qt。Windows 打包時將建置產物 `poachicken-launcher.exe` 放在最外層並命名為 `poachicken.exe`，實際的 Qt 桌面程式、CLI、FFmpeg 和執行依賴一併放在 `app/`。本次 Windows x64 發行檔以 MinGW-w64 交叉編譯，在 Wine 做相容性測試。已從解壓後的 Windows 程式在 Proton 11.0 驗證桌面資料夾拖放、RX 9070 XT 的 Vulkan 翻譯、RTX 4070 Ti 的雙程序品質模式及三格式繁體輸出。Wine 11.23 的 Vulkan 提交異常時，已確認自動選擇裝置可回退 CPU 完成字幕。原生 Windows 驅動實測仍待完成。

## 重建完整模型

開發時使用 Python 3.12、PyTorch 2.10.0、Transformers 4.57.6、NumPy 和 huggingface_hub。建立開發用虛擬環境後可執行：

```sh
python -m pip install torch==2.10.0 transformers==4.57.6 numpy huggingface_hub
python scripts/prepare_model.py
```

腳本預設使用 CMake 取得的 whisper.cpp 原始碼，也可傳入 `--whisper-source PATH`。它從固定版本的原始模型產生 GGML F16，核對完整檔案的 SHA-256 後放進 `models/ja-zh-f16.bin`。Q8 檔名為 `ja-zh-q8_0.bin`。要讓 GUI 與 CLI 自動找到這些權重，請將它們放入「模型資料夾」開啟的目錄。開發時也可用 `--model 路徑` 直接指定。Windows 和 Linux 使用相同模型檔。

| 項目 | 驗證版本 |
|---|---|
| 原作者模型 | `chickenrice0721/whisper-large-v2-translate-zh-v0.2-st`，revision `cc6f01704d188c6ed2d1ab84b83734f964c9a45a` |
| whisper.cpp | `45acbbae461c975622bdb6093176b6ddabd1b9ff` |
| F16 SHA-256 | `00fe516cd24ee3dc85ab7b2e723910209e8d5deef37ff0c43d55b0ac05802ea8` |
| Q8_0 SHA-256 | `05d5718bd555d8cd08986f0b6551bdb97a75a34e18c07e412127d2572aff9c9f` |

[原作者模型與使用參數](https://huggingface.co/chickenrice0721/whisper-large-v2-translate-zh-v0.2-st) · [whisper.cpp](https://github.com/ggml-org/whisper.cpp)

`assets/ja-zh-layout.qz` 包含固定模型的 tokenizer、mel filters、GGML 張量排列與來源位移。可用 `python scripts/model_layout.py model.safetensors models/ja-zh-f16.bin path/to/whisper.cpp` 從原始權重及已驗證的 F16 匯出重建。模型使用 Apache-2.0，OpenAI Whisper 資料使用 MIT，授權文字位於 `assets/`。

日文模型採用 Apache-2.0 授權，固定版本為 `c20dcc99c561d20f2fa20986bb82f3fbc1dde16c`。用 `scripts/ja760_layout.py` 可從該版本的權重、詞表、映射與 OpenAI Whisper 的 `mel_filters.npz` 重建 `assets/ja-760-layout.qz`。轉換時還原 Whisper 的詞元和時間戳編號，推論時排除裁剪過的詞元。可攜式權重檔名為 `models/ja-760m-q8_0.bin` 和 `models/ja-760m-f16.bin`。[日文模型與原始權重](https://huggingface.co/efwkjn/whisper-ja-760M)

## 實機驗證

日文原文模式已使用同一組 10 軌日語音訊測試。品質優先的 Q8 在 RX 9070 XT 上以四程序完成 10 檔，F16 在 RTX 4070 Ti 上以三程序完成 10 檔。20 份日文 VTT 的字幕起訖時間依序排列。另在 Linux 及 Wine／Proton 的 Windows 版驗證三種字幕格式。這組音訊沒有日文人工逐字稿，沒有量測字元錯誤率。

FireRedVAD 對照使用同一組 10 軌日語音訊（約 111 分鐘）、Whisper Q8 和相同的窗尾複核。下表是從啟動到寫完 VTT 的秒數。單檔逐一啟動 10 次並加總，四程序批次取兩次平均，第二次調換兩個後端的測試順序。

| Whisper 使用的獨顯 | 處理方式 | CPU FP32 VAD | Vulkan FP16 VAD |
|---|---|---:|---:|
| RTX 4070 Ti | 逐檔 | 159.6 | 137.4 |
| RTX 4070 Ti | 四程序批次 | 87.8 | 85.6 |
| RX 9070 XT | 逐檔 | 200.6 | 178.4 |
| RX 9070 XT | 四程序批次 | 78.4 | 74.4 |

兩張卡都保留先前標記的 10 處小聲台詞。原先的窗尾插句與交替重複在這批音檔中均未重現。RTX 的 10 份 VTT 與同卡的 CPU VAD 基準完全一致。RX 有 9 份一致，第 8 軌有一句等義措辭和三條字幕的時間戳差異。


Linux x86-64，Ryzen 7 5800X、RX 9070 XT（Mesa RADV）與 RTX 4070 Ti（NVIDIA 620.85.02）。樣本為 12.84 秒的日語 MP4。每次以新程序載入同一份 F16，固定 greedy 解碼、日語、translate、最多 8 執行緒。以下為系統快取暖機後三次的中位數，端到端時間從啟動程序量到輸出字幕並結束。

| 裝置 | 載入 | 推論 | 端到端 |
|---|---:|---:|---:|
| RX 9070 XT / Vulkan | 0.775 秒 | 0.536 秒 | 1.552 秒 |
| RTX 4070 Ti / Vulkan | 0.653 秒 | 0.480 秒 | 1.396 秒 |
| Ryzen 7 5800X / CPU | 0.542 秒 | 9.844 秒 | 10.518 秒 |

兩張卡的引擎日誌各記錄 3093.99 MB 模型緩衝區與對應 Vulkan 後端。另一次每約 100 ms 取樣的整卡顯存使用量，RX 從 2944 MiB 升到 6532 MiB，RTX 從 44 MiB 升到 3580 MiB。這些值包含其他桌面程式，不能作為最低顯存規格。首次執行、驅動和快取狀態會影響耗時。

兩張 GPU 與 CPU 的 F16 字幕檔逐位元組相同，兩個分段和文字亦與原始 Transformers 權重的結果相同。第一段是 0–4.90 秒，第二段是 4.90–12.84 秒。模型在這段音訊把地名和語言名稱譯錯。Q4_0 版本則分成四段。字幕是可供校對的機器翻譯。

桌面介面也已在 Qt 離屏環境實際點擊測試，確認可產生字幕、取消工作、切換繁體與保留既有檔案。

另已驗證跨越 30 秒的 41.34 秒片段、全靜音、手動和日語標記音軌、無效顯卡、字幕防覆寫，以及下載中斷後從約 800 MB 接續並通過雜湊校驗。可在另一台機器用下列命令檢查獨顯、中文路徑、字幕時間和同名檔案保護：

```sh
python scripts/smoke.py build/bin/poachicken-cli
python scripts/smoke.py build/bin/poachicken-cli --task transcribe
python scripts/smoke_batch.py build/bin/poachicken-cli
```

測試錄音取自 Google FLEURS 的 ja_jp/test，檔名 `10112379500600537933.wav`、句子 ID 1813。此專案將音訊轉成 AAC 並加入單色畫面，參考字幕則由模型產生。原始日文介紹巴塞隆納的兩種官方語言。[FLEURS 資料集](https://huggingface.co/datasets/google/fleurs) · [CC BY 4.0 授權](https://creativecommons.org/licenses/by/4.0/)

## 重建免安裝壓縮包

先建置桌面目標 `poachicken`，再執行 `python3 scripts/package_portable.py --help` 查看打包輸入。打包階段使用 Python 3.11 以上與 Go 1.22 以上（編譯獨立更新助手）；使用者執行發行包無需 Python。Linux 在 Ubuntu 24.04 x86-64 建置環境執行打包工具，使用 `ldd` 收集相依庫並以 `patchelf` 設定相對搜尋路徑。Windows 可從 Linux 交叉打包，用 GNU `objdump` 收集 PE 相依 DLL。`--compiler-bin` 應指向實際編譯程式的 GCC runtime，而 `--dll-dir` 指向與 Qt 相符的 MSYS2 mingw64/bin。兩版使用 FFmpeg-Builds 的 LGPL 靜態版（含 bin/ 和 LICENSE.txt）、OpenCC 的 s2tw 設定及配套字典、Noto Sans CJK Regular TTC。壓縮包不含 Whisper 權重。壓縮檔測試應先解壓至獨立目錄，以新的使用者設定啟動，並檢查中文路徑、首次下載與快取後的離線啟動、資料夾拖放以及 CPU 回退。

Windows 交叉建置時，請為 Vulkan、CPU 工作程序及自行建置的 OpenCC 一併設定 GCC 的 `-ffile-prefix-map=實際路徑=相對名稱`。這項設定要套用至 C 和 C++，涵蓋專案、建置目錄與外部依賴，避免 `__FILE__` 將私人路徑寫進執行檔。打包時也會檢查 EXE 與 DLL 中的專案和家目錄路徑。

更新發行版依賴時，請同步核對[第三方原始碼取得說明](third-party-sources.md)與 Go 授權。

### 發布可由介面安裝的更新

1. 在 `VERSION` 填入新的三段數字版本（例如 `0.1.1`），再建置 GUI、CPU 與 Vulkan 工作程序及兩個完整免安裝包。更新助手預設查詢 `ribeye0/poachicken`。若使用獨立的發行倉庫，從第一版開始就在打包時加上 `--release-repo OWNER/REPO`。
2. 準備好兩個完整包及 Markdown 發行說明後，在專案根目錄執行下列指令。簽署工具讀取 `VERSION`，以 Ed25519 分別簽署版本、平台檔名、大小和 SHA-256。工具會把兩筆簽章寫入發行說明的 HTML 註解。重新打包後，請以相同指令更新簽章。
3. 發布時用簽好的說明檔作為 Release 內文，並將兩個完整包加入 Assets。以下以 `VERSION` 對應的 Git 標籤發布為 Latest。

```sh
python3 scripts/sign_update.py dist --key /path/to/ed25519.pem --notes release-notes.md
gh release create "v$(cat VERSION)" --target "$(git rev-parse HEAD)" --latest --notes-file release-notes.md \
  dist/poachicken-windows-x64.zip dist/poachicken-linux-x64.tar.gz
```

公開 Release 可匿名檢查。私有測試倉庫需要有讀取權限，可在啟動程式的環境提供 `POACHICKEN_GITHUB_TOKEN`，助手只向 GitHub API 提交憑證。一般使用者發行版宜使用可匿名讀取的 Release。

更新只在使用者點擊時檢查、下載和安裝。下載檔先存入程式旁的 `cache/updates/`。安裝助手驗證 Ed25519 簽章、檔案大小與 SHA-256，解壓到暫存目錄並測試新 GUI 能否啟動，再更換 `app/`。獨立執行的 CLI 或另一個視窗仍在使用程式時，助手會停止安裝並重開原版。前一版執行元件放在 `cache/updates/previous-app/` 供復原。最外層啟動器是固定入口，若發行需要更換啟動器的版本，可透過完整免安裝包手動更新。

# Poachicken v0.1.0 免安裝包的第三方原始碼

兩個平台都隨附 FFmpeg 的 `ffmpeg`、`ffprobe` 和 Qt 動態函式庫。下列來源對應 v0.1.0 附件實際採用的版本。解壓後可在 `app/licenses/` 查閱授權文字，以及這份文件的離線副本。

## FFmpeg（Windows 與 Linux）

兩版均採用 FFmpeg-Builds 的 2026-12-08 LGPL 靜態建置，版本為 `n8.1.4-6-gb017be31ff-20261208`。下載下列兩份原始碼即可取得 FFmpeg 本體與當次發行商的建置材料。

- **FFmpeg 原始碼**，提交 `b017be31ff4553d6f20b0b50eaa4fb4405a0855b`。[下載原始碼 tar.gz](https://codeload.github.com/FFmpeg/FFmpeg/tar.gz/b017be31ff4553d6f20b0b50eaa4fb4405a0855b)
- **FFmpeg-Builds 建置配方**，提交 `451e14d68f79cb7aa7916ff7f50961fc306ffb1f`。對應組合為 `win64 lgpl 8.1` 和 `linux64 lgpl 8.1`。`scripts.d/`、`patches/` 和 `variants/` 提供相依元件來源、修補和編譯設定。要核對本包的完整 FFmpeg configure 參數，可執行 `app/ffmpeg -buildconf`（Windows 為 `app\ffmpeg.exe -buildconf`）。[下載建置配方](https://codeload.github.com/FFmpeg-Builds/FFmpeg-Builds/tar.gz/451e14d68f79cb7aa7916ff7f50961fc306ffb1f)

## Qt（Windows x64）

MSYS2 MINGW64 套件為 `mingw-w64-x86_64-qt6-base 6.12.1-2`。取得 Qt Base 6.12.1 原始碼與以下固定版本的 `mingw-w64-qt6-base/` 目錄，該目錄的 `PKGBUILD` 列出來源雜湊、發行商修補的套用順序與建置選項。

- Qt 原始碼壓縮檔 SHA-256 為 `cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53`。[下載 Qt Base 6.12.1 原始碼](https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/qtbase-everywhere-src-6.12.1.tar.xz)
- `PKGBUILD` 的 SHA-256 為 `ee20e0c8f035f49adce68433c5a8eb78eac7a5550f47f1ea87aec94548c1420d`，與二進位套件的 `.BUILDINFO` 相符。[MSYS2 建置配方與修補](https://github.com/msys2/MINGW-packages/tree/60a2509982147c5313e53e9f5899fd8ace2fd0a1/mingw-w64-qt6-base)

## Qt（Linux x86-64）

Linux 版使用 Ubuntu 24.04 的 Qt Base 與 Qt Wayland。以下為 Ubuntu 的來源套件，包含上游原始碼及該版 Debian／Ubuntu 修補。在安裝了 `devscripts` 與 `dpkg-dev` 的 Ubuntu 開發環境，執行以下指令即可下載並解開兩個來源套件。

```sh
dget 'https://archive.ubuntu.com/ubuntu/pool/universe/q/qt6-base/qt6-base_6.4.2+dfsg-21.1build5.dsc'
dget 'https://archive.ubuntu.com/ubuntu/pool/universe/q/qt6-wayland/qt6-wayland_6.4.2-5build3.dsc'
```

也可直接下載各版本的 `.dsc` 及其中列出的 `.orig.tar.*`、`.debian.tar.*` 到同一目錄，再執行 `dpkg-source -x <檔名>.dsc`。[Qt Base 套件目錄](https://archive.ubuntu.com/ubuntu/pool/universe/q/qt6-base/) · [Qt Wayland 套件目錄](https://archive.ubuntu.com/ubuntu/pool/universe/q/qt6-wayland/)

## Go（更新助手）

兩版更新助手使用 Go 1.27.5 編譯。Go 執行階段和標準函式庫的 BSD 授權收錄於免安裝包的 `app/licenses/Go-BSD.txt`。[Go 1.27.5 原始碼](https://go.dev/dl/go1.27.5.src.tar.gz) · [Go 授權](https://go.dev/LICENSE)

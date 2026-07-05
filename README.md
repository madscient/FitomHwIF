# FitomHwIF

FITOM_X ハードウェアインターフェースプラグインライブラリ。
RE1MB00GS (FT245R)、RE4 (FT2232H)、SPFM FM の塔、SPFM Light FM の台を
`hw::HWControllerBase` クラス階層で統一的に制御し、
FITOM_X コアが要求する `IHWPlugin` C API を実装した共有ライブラリ (`fitom_hw.dll` / `.so`) をビルドする。

---

## ディレクトリ構成

```
FitomHwIF/
├── include/                        # ヘッダオンリーコントローラライブラリ
│   ├── HWControllerBase.hpp        # 共通基底クラス・例外
│   ├── RE1Controller.hpp           # FT245R (RE1MB00GS) コントローラ
│   ├── RE4Controller.hpp           # FT2232H HBE (RE4) コントローラ
│   ├── SPFMController.hpp          # SPFM Tower / SPFM Light コントローラ
│   └── FTDIDeviceInfo.hpp          # FTDIデバイス列挙ユーティリティ
├── plugin_sdk/
│   └── include/fitom/
│       └── IHWPlugin.h             # FITOM_X 提供 C API ヘッダ
├── src/
│   └── HWPluginImpl.cpp            # IHWPlugin 実装 (fitom_hw DLL)
├── examples/
│   └── example.cpp                 # 使用例
├── extern/
│   └── nlohmann_json/              # git submodule
├── CMakeLists.txt
├── CMakePresets.json
└── vcpkg.json
```

---

## 依存ライブラリ

| ライブラリ | 用途 | 取得方法 |
|---|---|---|
| libftdi1 | RE1 / RE4 の USB 通信 | vcpkg / apt / brew |
| Boost.Asio | SPFM 系のシリアル通信 | vcpkg / apt / brew |
| nlohmann/json | DLL の JSON パラメータ解析 | git submodule |

---

## ビルド手順

### 前提条件

- CMake 3.20 以上
- C++17 対応コンパイラ (MSVC 2022 / GCC 11+ / Clang 14+)
- vcpkg (`VCPKG_ROOT` 環境変数を設定しておくこと)

### 1. submodule の初期化

```bash
git submodule update --init
```

### 2. Windows (Visual Studio 2022)

```powershell
# プリセットを使う場合
cmake --preset windows-vcpkg
cmake --build --preset windows-vcpkg

# 直接指定する場合
cmake -B build -G "Visual Studio 17 2022" `
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build
```

### 3. Linux

```bash
# vcpkg 経由
cmake --preset linux-vcpkg
cmake --build --preset linux-vcpkg

# apt 経由 (libftdi1-dev / libboost-dev インストール済みの場合)
cmake --preset linux-system
cmake --build --preset linux-system
```

### 4. FITOM_X SDK の場所を指定する場合

`plugin_sdk/` が別リポジトリにある場合は `FITOM_SDK_INCLUDE_DIR` を指定する。

```bash
cmake -B build -DFITOM_SDK_INCLUDE_DIR=/path/to/fitom_x/plugin_sdk/include
```

### ビルド成果物

| ターゲット | 成果物 | 説明 |
|---|---|---|
| `fitom_hw` | `fitom_hw.dll` / `libfitom_hw.so` | FITOM_X ロード対象の HW I/F プラグイン |
| `fitomhwif_example` | `fitomhwif_example.exe` / `.out` | 動作確認用サンプル実行ファイル |

---

## FITOM_X への組み込み

ビルドした `fitom_hw.dll` (Windows) または `libfitom_hw.so` (Linux) を
FITOM_X の設定ファイルで指定する。

```json
"hw_plugin": {
  "dll": "fitom_hw.dll"
}
```

デバイスの接続設定はプロファイルの `devices` セクションに記述する。
詳細は [プロファイルリファレンス](docs/profile-reference.md) を参照。

---

## 対応ハードウェア

| クラス | ハードウェア | インターフェース |
|---|---|---|
| `hw::RE1Controller` | RE1MB00GS / RE1EXT400 | USB (FT245R / libftdi1) |
| `hw::RE4Controller` | RE4 | USB (FT2232H HBE / libftdi1) |
| `hw::SPFMTower` | SPFM FM の塔 (通常版 / 高速版) | VCP シリアル 625000 / 1500000 bps |
| `hw::SPFMLight` | SPFM Light FM の台 | VCP シリアル 1500000 bps |

---

## クラス階層

```
hw::HWControllerBase          (include/HWControllerBase.hpp)
│  純粋仮想: write() / reset() / isOpen()
│  共通実装: writeBlock()
│  共通例外: hw::HWError
│
├── hw::RE1Controller          (include/RE1Controller.hpp)
├── hw::RE4Controller          (include/RE4Controller.hpp)
└── hw::SPFMBase               (include/SPFMController.hpp)
      ├── hw::SPFMTower
      └── hw::SPFMLight
```

---

## ライセンス

MIT License — 詳細は [LICENSE](LICENSE) を参照。

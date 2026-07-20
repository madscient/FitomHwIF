# CLAUDE.md — FitomHwIF プロジェクト引継ぎ情報

このファイルは Claude Code がリポジトリを操作する際に参照する引継ぎ情報です。

---

## 応答言語

ユーザーへの応答・作業報告は**日本語**で行うこと。

---

## プロジェクト概要

**FitomHwIF** は FITOM_X の HW I/F プラグイン実装リポジトリ。
RE1MB00GS (FT245R)、RE4 (FT2232H)、SPFM FM の塔、SPFM Light FM の台を
`hw::HWControllerBase` クラス階層で統一制御し、
`IHWPlugin` C API を実装した共有ライブラリ (`fitom_hw.dll` / `libfitom_hw.so`) をビルドする。

---

## ディレクトリ構成

```
FitomHwIF/
├── include/                        # ヘッダオンリーコントローラライブラリ (hw:: 名前空間)
│   ├── HWControllerBase.hpp        # 共通基底クラス・例外 (hw::HWControllerBase, hw::HWError)
│   ├── RE1Controller.hpp           # FT245R (RE1MB00GS) コントローラ (hw::RE1Controller)
│   ├── RE4Controller.hpp           # FT2232H HBE (RE4) コントローラ (hw::RE4Controller)
│   ├── SPFMController.hpp          # SPFM Tower/Light (hw::SPFMTower, hw::SPFMLight, hw::SPFMBase)
│   ├── FTDIDeviceInfo.hpp          # FTDI デバイス列挙 (hw::ftdiEnumerate, hw::FTDIDeviceInfo)
│   └── AdpcmLoader.hpp             # ADPCM メモリローダー (hw::loadAdpcmDelta 等)
├── plugin_sdk/include/fitom/
│   └── IHWPlugin.h                 # FITOM_X 提供 C API ヘッダ (変更禁止)
├── src/
│   └── HWPluginImpl.cpp            # IHWPlugin 実装本体
├── examples/
│   └── example.cpp                 # 動作確認用サンプル
├── extern/
│   └── nlohmann_json/              # git submodule (https://github.com/nlohmann/json)
├── docs/
│   ├── README.md
│   ├── api-reference.md
│   └── profile-reference.md
├── fitom_hw_profile.example.json   # プロファイルサンプル
├── CMakeLists.txt
├── CMakePresets.json
└── vcpkg.json
```

---

## ビルド

### 依存ライブラリ

| ライブラリ | 取得方法 |
|---|---|
| libftdi1 | `vcpkg install libftdi1` / `apt install libftdi1-dev` |
| Boost.Asio, Boost.System | `vcpkg install boost-asio boost-system` / `apt install libboost-dev` |
| nlohmann/json | `git submodule update --init` (extern/nlohmann_json) |

### ビルドコマンド

```powershell
# Windows — VS2022
cmake --preset windows-vs2022
cmake --build --preset windows-vs2022

# Windows — VS2026
cmake --preset windows-vs2026
cmake --build --preset windows-vs2026

# Linux (apt)
cmake --preset linux-system
cmake --build --preset linux-system
```

直接指定する場合（ソースディレクトリ汚染を避けるため `-B build` を必ず使う）:

```powershell
cmake -B build -G "Visual Studio 17 2022" `
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build
```

### ビルド成果物

| ターゲット | 成果物 |
|---|---|
| `fitom_hw` | `fitom_hw.dll` / `libfitom_hw.so` — FITOM_X ロード対象 |
| `fitomhwif_example` | 動作確認用実行ファイル |

---

## クラス階層と名前空間

すべてのクラス・関数・定数は **`hw` 名前空間** に属する。個別の `RE1::` / `spfm::` 等の
サブ名前空間は使用しない。

```
hw::HWControllerBase          (純粋仮想: write / reset / isOpen, 共通実装: writeBlock)
├── hw::RE1Controller          FT245R — 2フェーズ転送 (コントロールバイト + データバイト)
├── hw::RE4Controller          FT2232H HBE — Channel B (MCU mode) + Channel A (Bitbang + /RESET)
└── hw::SPFMBase               Boost.Asio VCP シリアル
      ├── hw::SPFMTower        625000 / 1500000 bps 自動判別
      └── hw::SPFMLight        1500000 bps 固定、"LT" 応答で確認
```

共通例外: `hw::HWError` (`std::runtime_error` 継承)

---

## HWPluginImpl.cpp アーキテクチャ

### 初期化フロー (オンデマンド、DLL ロード時は何もしない)

```
HWPlugin_Open() 初回呼び出し
  └── PluginRegistry::ensureInitialized()
        └── PluginRegistry::load()
              ├── fitom_hw_profile.json を探して読み込む
              │     優先順: params_json["profile"] > $FITOM_HW_PROFILE
              │              > DLL同ディレクトリ > カレントディレクトリ
              ├── "pcm_catalog" キーが あれば PcmCatalog::load()
              └── interfaces[] をループ
                    ├── InterfaceInstance 生成・コントローラオープン
                    │     識別優先順: description > serial > index
                    ├── SlotInfo 読み込み
                    ├── load_adpcm_for_slot() — PCMカタログからADPCMをチップへ転送
                    └── startFlushThread() — 遅延送出スレッド起動
```

### 初期化状態と関数動作

| 状態 | `GetName` | `Enumerate` | `Open` | `Write`/`Reset` |
|---|---|---|---|---|
| 未初期化 | ✅ 常に成功 | ✅ 空配列 `[]` | ⚡ 初期化を試みる | ❌ null handle → `HW_ERR_INVALID_ARG` |
| 初期化成功 | ✅ | ✅ 一覧 | ✅ | ✅ |
| 初期化失敗 | ✅ | ✅ `[]` | ❌ `HW_ERR_OPEN_FAILED` | ❌ |

### スレッドモデル

- **MIDI 処理スレッド**: `HWPlugin_Write` → `writeDelayed` → 即時 or キュー積み
- **遅延送出スレッド**: `flushQueue` → `ctrl->write` (インターフェースごとに独立)
- **排他**: `InterfaceInstance::mtx` (write 排他)、`queue_mtx` (キュー操作)

### シャットダウン

```
HWPlugin_Shutdown()
  └── 全 InterfaceInstance::stopFlushThread()
        └── flush_running = false → thread.join()
```

`HWPlugin_Shutdown` は FITOM_X が `GetProcAddress`/`dlsym` で探して呼ぶ任意実装。
DLL_PROCESS_DETACH 外から呼ばれるため join が安全に行える。
デストラクタでも同処理が走るが、先に停止させることでデッドロックを回避。

---

## IHWPlugin C API 一覧

```c
// 情報
const char* HWPlugin_GetName();

// 列挙 (呼び出し元が HWPlugin_FreeString で解放)
const char* HWPlugin_Enumerate();
void        HWPlugin_FreeString(const char* str);

// 開閉
HWResult HWPlugin_Open(const char* params_json, HWHandle* out_handle);
void     HWPlugin_Close(HWHandle handle);

// I/O (Write/WriteBlock はスレッドセーフ必須)
// addr: 上位8bit = a_high (SPFM拡張アドレス), 下位8bit = レジスタアドレス
HWResult HWPlugin_Write(HWHandle, uint16_t addr, uint8_t data);
HWResult HWPlugin_WriteBlock(HWHandle, uint8_t startAddr, const uint8_t* data, size_t len);
HWResult HWPlugin_Reset(HWHandle, unsigned int pulse_us);

// メタ情報
int  HWPlugin_GetClock(HWHandle);
int  HWPlugin_GetPanpot(HWHandle);
bool HWPlugin_IsOpen(HWHandle);

// レイテンシ同期
uint32_t HWPlugin_GetLatencySamples(HWHandle);  // 物理チップは常に 0
void     HWPlugin_SetDelaySamples(HWHandle, uint32_t delay_samples);

// シャットダウン (任意実装、GetProcAddress/dlsym で探して呼ぶ)
void HWPlugin_Shutdown();
```

---

## プロファイル (`fitom_hw_profile.json`)

```jsonc
{
  "pcm_catalog": "samples/pcm_image_catalog.json",  // PCM カタログへの相対パス
  "interfaces": [
    {
      "type":        "RE1",           // RE1 / RE4 / SPFM_TOWER / SPFM_LIGHT
      "description": "RE1MB00GS",    // 識別子 (優先: description > serial > index)
      "slots": [
        {
          "slot": 0, "chip": "OPNA", "clock": 7987200, "pan": 0,
          // adpcm_type 省略時はチップ名から自動推定
          // 明示する場合: "OPNA" / "Y8950" / "OPNB_A" / "OPNB_B"
          "adpcm_type": "OPNA"
        }
      ]
    }
  ]
}
```

### チップ → PCMカタログキー → ADPCM ロード方式

| `chip` | `adpcm_type` | カタログキー | ロード方式 |
|---|---|---|---|
| `OPNA` | `OPNA` (自動推定) | `ADPCM-B` | チップ直接 (`loadAdpcmDelta` + `ChipAdpcmRegmap::opna()`) |
| `Y8950` | `Y8950` (自動推定) | `ADPCM-B` | チップ直接 (`loadAdpcmDelta` + `ChipAdpcmRegmap::y8950()`) |
| `OPNB`/`OPNBB` ADPCM-A | `OPNB_A` (要明示) | `ADPCM-A` | SPFM コンテナ経由 (`loadAdpcmOpnbA`, mode=1) |
| `OPNB`/`OPNBB` ADPCM-B | `OPNB_B` (要明示) | `OPNB_ADPCM-B` | SPFM コンテナ経由 (`loadAdpcmOpnbB`, mode=0) |

`OPNB_ADPCM-B` は `ADPCM-B` とアドレッシング境界が異なるため別カタログキー。
`OPNB` は ADPCM-A と ADPCM-B を別スロットとして 2 エントリ定義して `adpcm_type` で使い分ける。

### `HWPlugin_Open` `params_json`

```json
{
  "type": "RE1", "description": "RE1MB00GS",
  "slot": 0, "clock": 7987200, "pan": 0,
  "sample_rate": 44100,
  "profile": "/path/to/fitom_hw_profile.json"
}
```

`profile` フィールドは初回 `HWPlugin_Open` 時のみ参照される。

---

## コーディング規約

- **名前空間**: すべて `hw::` に統一。`RE1::`/`spfm::` 等のサブ名前空間は使用しない
- **例外**: `hw::HWError` のみ。C API 境界では必ず catch してエラーコードに変換
- **Windows インクルード順**: `SPFMController.hpp` (boost/asio → winsock2.h) を
  `RE1Controller.hpp` / `RE4Controller.hpp` より**必ず先に**インクルードする
- **WIN32_LEAN_AND_MEAN** / **NOMINMAX**: `RE1Controller.hpp` / `RE4Controller.hpp` 内で定義済み
- **_WIN32_WINNT**: `0x0A00` (Windows 10 以降)
- **C++ 標準**: C++17 (`std::filesystem`, `std::optional`, `if constexpr` 等を使用)
- **スレッドセーフ**: `HWPlugin_Write`/`HWPlugin_WriteBlock` は必ずスレッドセーフにする
- **DLL エクスポート**: `extern "C"` + `FITOM_HWP_API` + `FITOM_HWP_CALL` を必ず付ける

---

## 既知の TODO / 注意事項

- `RE1_IC_RESET` (`RE1Controller.hpp`) のビット位置は回路図未確認のためプレースホルダー (`0x00`)。
  実機確認後に修正が必要。
- ADPCM 転送失敗は現在 `catch (...) {}` で無視している。
  ロギング機構が用意されたらここで出力する。
- `HWPlugin_Enumerate` の SPFM スキャン機能は現在 `PluginRegistry` ベースに変更済みのため、
  プロファイル未設定時は空配列を返す（旧実装のような COM ポートスキャンは行わない）。
- `adpcm_voices` テーブルは現在 prog=0 の 1 エントリのみ使用している（ダンプイメージ全体を
  prog=0 として連続書き込み）。複数 prog への分割ロードは未実装。

# FitomHwIF

FITOM_X ハードウェアインターフェースプラグインライブラリ。  
RE1MB00GS (FT245R)、RE4 (FT2232D)、SPFM FM の塔、SPFM Light FM の台、
MSXPLAYer Game Cartridge Adapter (MSXGCA) に挿した MSX 用の音源カートリッジを
`hw::HWControllerBase` クラス階層で統一的に制御し、
FITOM_X コアが要求する `IHWPlugin` C API を実装した共有ライブラリ (`fitom_hw.dll` / `.so`) をビルドする。

---

## アーキテクチャ

```
FITOM core
  └── HWPort (IPort アダプター)
        └── IHWPlugin C API  ← fitom_hw.dll（このライブラリ）
              ├── PluginRegistry  (static singleton, HWPlugin_Init で初期化・以後不変)
              │     ├── InterfaceInstance [RE1: serial=ABCD1234]
              │     │     ├── hw::RebirthBusAdapter → hw::RE1Controller
              │     │     ├── SlotInfo[0]  OPN  slot=0  (RE1-YM2203)
              │     │     └── SlotInfo[1]  OPNA slot=1  (RE1-YM2608)
              │     ├── InterfaceInstance [RE4: serial=EFGH5678]
              │     │     ├── hw::RebirthBusAdapter → hw::RE4Controller
              │     │     └── SlotInfo[0]  OPM  slot=0  (RE1-YM2151)
              │     ├── InterfaceInstance [SPFM_TOWER: port=COM4]
              │     │     ├── hw::SPFMTower
              │     │     ├── SlotInfo[0]  OPM  slot=0
              │     │     └── SlotInfo[1]  OPNA slot=1
              │     ├── InterfaceInstance [SPFM_LIGHT: port=COM6]
              │     │     ├── hw::RebirthBusAdapter → hw::SPFMLight
              │     │     └── SlotInfo[0]  OPL2 slot=0  (RE1-YM3812_3526)
              │     └── InterfaceInstance [MSXGCA: port=COM5]
              │           ├── hw::MSXGCAController
              │           ├── SlotInfo[0]  Y8950 slot=0  (MSE+FS-CA1)
              │           └── SlotInfo[1]  OPLL  slot=1  (MSE+FS-CA1 の MSE)
              └── HWPlugin_Open → HWDeviceOpaque (InterfaceInstance + SlotInfo への参照)
```

### スレッドモデル

| スレッド | 操作 | ロック |
|---|---|---|
| MIDI 処理スレッド | `HWPlugin_Write` → `InterfaceInstance::writeDelayed` | `InterfaceInstance::mtx` |
| 遅延送出スレッド | `InterfaceInstance::flushQueue` → `ctrl->write` | `queue_mtx` + `mtx` |
| MSXGCA の送受信スレッド | 貯めた書き込みを MGA へ送り、応答を読む | `MSXGCAController` の内部 |

遅延送出スレッドはインターフェースごとに独立するため、異なるインターフェースへの Write は並行実行される。

---

## ディレクトリ構成

```
FitomHwIF/
├── include/                        # ヘッダオンリーコントローラライブラリ
│   ├── HWControllerBase.hpp        # 共通基底クラス・例外
│   ├── RE1Controller.hpp           # FT245R (RE1MB00GS) コントローラ
│   ├── RE4Controller.hpp           # FT2232D HBE (RE4) コントローラ
│   ├── SPFMController.hpp          # SPFM Tower / SPFM Light コントローラ
│   ├── FtdiPort.hpp                # RE1 / RE4 の FTDI の口 (Windows は D2XX、ほかは libftdi1)
│   ├── FTDIDeviceInfo.hpp          # FTDIデバイス列挙ユーティリティ
│   ├── AdpcmLoader.hpp             # ADPCM メモリローダー (PCM カタログ連携)
│   ├── ChipWaits.hpp               # チップの書き込みの後の待ち
│   ├── MSXGCAController.hpp        # MSXGCA コントローラ
│   ├── MSXGCACatalog.hpp           # MSXGCA のカートリッジ定義
│   ├── MSXGCAScript.hpp            # MGA のスクリプトの命令列
│   ├── MSXGCASerial.hpp            # MGA のシリアルポートと探索
│   └── RebirthModules.hpp          # RE:Birth のモジュール定義と、バスの書き込みへの変換
├── plugin_sdk/
│   └── include/fitom/
│       └── IHWPlugin.h             # FITOM_X 提供 C API ヘッダ
├── src/
│   ├── HWPluginImpl.cpp            # IHWPlugin 実装 (fitom_hw DLL)
│   ├── common/                     # 定義ファイルの読み込みに共通の部品
│   ├── msxgca/                     # MSXGCA の実装
│   └── rebirth/                    # RE:Birth のモジュール定義の実装
├── tests/                          # 試験 (Catch2)。MGA の偽物を含む
├── examples/
│   └── example.cpp                 # 使用例
├── extern/
│   └── nlohmann_json/              # git submodule
├── docs/                           # 本ドキュメント一式
├── fitom_hw_profile.example.json   # プロファイルサンプル
├── msxgca_cartridges.json          # MSXGCA のカートリッジ定義 (既知のカートリッジ)
├── rebirth_modules.json            # RE:Birth のモジュール定義 (既知のモジュール)
├── chip_waits.json                 # チップの書き込みの後の待ち (既知のチップ)
├── CMakeLists.txt
├── CMakePresets.json
└── vcpkg.json
```

---

## 依存ライブラリ

| ライブラリ | 用途 | 取得方法 |
|---|---|---|
| FTDI D2XX (`ftd2xx.h`) | RE1 / RE4 の USB 通信 (Windows) | FTDI の公式サイトの D2XX ドライバのパッケージ (Windows 用の zip) |
| libftdi1 | RE1 / RE4 の USB 通信 (Linux / macOS) | apt / brew |
| Boost.Asio | SPFM 系のシリアル通信 | vcpkg / apt / brew |
| nlohmann/json | プロファイル・JSON パラメータ解析 | git submodule (`extern/nlohmann_json`) |
| Catch2 3 | 試験 (無ければ試験を組まない) | vcpkg / apt |

Windows では、ビルドに D2XX のパッケージの `ftd2xx.h` だけを使い、`ftd2xx.lib` はリンクしない。
`ftd2xx.dll` は RE1 / RE4 を開くときに読み込む。FTDI のドライバを入れると `ftd2xx.dll` も入る。
RE1 / RE4 の装置には FTDI のドライバを付けたまま使う。WinUSB などに替えると、D2XX から開けない。
RE1 / RE4 を使わないなら、実行時に `ftd2xx.dll` は要らない。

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
cmake -B build -G "Visual Studio 17 2022" `
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
      -DFTD2XX_DIR=<D2XX のパッケージを展開したディレクトリ>
cmake --build build --config Release
```

`FTD2XX_DIR` は `ftd2xx.h` のあるディレクトリ。環境変数 `FTD2XX_DIR` に置いてもよい (プリセットはこちらを使う)。

プリセットを使う場合 (Release で組む):

```powershell
cmake --preset windows-vs2022
cmake --build --preset windows-vs2022
```

Visual Studio 2026 では、`windows-vs2022` を `windows-vs2026` に、`Visual Studio 17 2022` を `Visual Studio 18 2026` に替える。

### 3. Linux

```bash
# apt 経由
cmake --preset linux-system
cmake --build --preset linux-system
```

### 4. FITOM_X SDK の場所を指定する場合

```bash
cmake -B build -DFITOM_SDK_INCLUDE_DIR=/path/to/fitom_x/plugin_sdk/include
```

### ビルド成果物

| ターゲット | 成果物 | 説明 |
|---|---|---|
| `fitom_hw` | `fitom_hw.dll` / `libfitom_hw.so` | FITOM_X ロード対象の HW I/F プラグイン |
| `fitomhwif_example` | `fitomhwif_example.exe` | 動作確認用サンプル |
| `fitomhwif_tests` | `fitomhwif_tests.exe` | 試験 (Catch2 があるときだけ組む) |

`fitom_hw` を組むと、`msxgca_cartridges.json`、`rebirth_modules.json`、`chip_waits.json` が DLL と同じディレクトリに写される。

### 試験

```powershell
ctest --test-dir build -C Release
```

試験は実機を使わない。MGA の振る舞いを写した偽物と、書き込みを記録するだけのコントローラを相手にする。

---

## FITOM_X への組み込み

### 1. プロファイルを配置する

`fitom_hw_profile.example.json` をコピーして `fitom_hw_profile.json` として編集し、
`fitom_hw.dll` と同じディレクトリに置く。

```json
{
  "pcm_catalog": "samples/pcm_image_catalog.json",
  "interfaces": [
    {
      "type":   "RE1",
      "serial": "ABCD1234",
      "slots": [
        { "slot": 0, "module": "RE1-YM2608", "pan": 0 }
      ]
    }
  ]
}
```

`pcm_catalog` は ADPCM を持つチップ (OPNA / Y8950 / OPNB 等) にサンプルメモリイメージを転送するための PCM カタログファイル (`pcm_image_catalog.schema.json` 準拠) へのパス。省略可 (ADPCM 転送が不要な構成では不要)。詳細は [プロファイルリファレンス](/docs/profile-reference.md#pcm-カタログとの連携) を参照。

### 2. fitom.conf.json を設定する

```json
"hw_plugin": {
  "dll": "fitom_hw.dll"
}
```

### 3. プロファイルからデバイスを開く

FITOM コアは `HWPlugin_Init()` でプロファイルを読み込ませたあと、
`HWPlugin_Open()` で各スロットをオープンする。`HWPlugin_Enumerate()` が返すのはインターフェースの一覧だけで、
スロットとチップは入らない。そのため FITOM_X のプロファイルでは、`auto_devices` を使わず `devices` にチップを 1 つずつ書く。

```json
{ "type": "RE1", "serial": "ABCD1234", "slot": 0 }
```

詳細は [プロファイルリファレンス](/docs/profile-reference.md) を参照。

---

## FitomEmuIF との互換性

本ライブラリは [FitomEmuIF](https://github.com/madscient/FitomEmuIF) と同一の
`IHWPlugin` C API を実装する。FITOM コアからは区別なく扱える。

| | FitomHwIF | FitomEmuIF |
|---|---|---|
| 対象 | 物理チップ (RE1 / RE4 / SPFM / MSXGCA) | FM エンジンエミュレーター |
| プロファイル | `fitom_hw_profile.json` | `fmemuif_profile.json` |
| `Enumerate` | インターフェースの一覧 | エンジン+チップ情報 |
| レイテンシ | `GetLatencySamples` = 0 | `GetLatencySamples` = `buffer_frames` |
| `SetDelaySamples` | 遅延キューで補正 | no-op |
| 部位ごとのゲイン | 調整できる部位なし (`GetPartCount` = 0) | FM エンジンが持つ部位を調整できる |
| マスターボリューム (`SetMasterVolume`) | 実装しない | 出力に掛ける |
| オフライン描画 (`InitOffline`・`Render`) | 実装しない | 対応 |

---

## 対応ハードウェア

| クラス | ハードウェア | インターフェース | スロット数 |
|---|---|---|---|
| `hw::RE1Controller` | RE1MB00GS / RE1-EXT400 | USB (FT245R) | 最大 16 (RE1-EXT400 を 4 枚つないだとき。つながないときは 1) |
| `hw::RE4Controller` | RE4 | USB (FT2232D HBE) | 最大 16 (モジュールエキスパンダー使用時。使わないときは 1) |
| `hw::SPFMTower` | SPFM FM の塔 | VCP シリアル | 最大 3 (CS1–CS3) |
| `hw::SPFMLight` | SPFM Light FM の台 | VCP シリアル | 最大 2 (slot 0–1) |
| `hw::MSXGCAController` | MSXPLAYer Game Cartridge Adapter + MSX 用の音源カートリッジ | USB CDC シリアル | カートリッジのチップ数による |

MSXGCA で使えるカートリッジ: Y8960 は MGA に直接挿して使える (MGA の電源で足りれば。
足りなければ MSX SOUND ENHANCER 経由で使う)。FM-PAC、FS-CA1、AudioWave、SFG-01、SFG-05、Makoto、MoonSound、
SCC、SCC+ (SNATCHER / SD SNATCHER のサウンドカートリッジ) は、MSX SOUND ENHANCER のパススルースロットに挿して使う
(MGA は音声出力・±12V・正確な 3.579545MHz を持たないため)。MSX SOUND ENHANCER 自身の OPLL と PSG も使える。
互換機は `msxgca_cartridges.json` に書き足して使う (`docs/profile-reference.md` の「MSXGCA のカートリッジ定義」)。

RE1・RE4・SPFM Light のスロットには、RE:Birth のモジュール規格に沿うモジュールを載せ、プロファイルの `module` に型番を書く。
定義済みのモジュールは OPM・OPL3・PSG・OPN2・Y8950・OPN3・OPNA・OPN・OPLL・OPL2 のもの。SN76489 のモジュールと、
専用のコマンドで動くモジュール (SPW2、RE1-EXT-MSCCX+) は使えない。新しいモジュールは `rebirth_modules.json` に書き足して使う
(`docs/profile-reference.md` の「RE:Birth のモジュール定義」)。

チップに書いた後の待ちは、チップ名で `chip_waits.json` から引く。載っていないチップは、大きめの既定値で動く
(`docs/profile-reference.md` の「チップの書き込みの後の待ち」)。

---

## 実機での確認状況

実機をつなぎ、鳴った音を録音して確かめた範囲。どれも手元の 1 台ずつで、Windows で確かめた。ここに無い組み合わせは、鳴らしたことが無い。

| インターフェース | 鳴ることを確かめたもの | 確かめていないもの・鳴らなかったもの |
|---|---|---|
| RE1 (RE1MB00GS + RE1-EXT400) | `RE1-YM3812_3526` の YM3812、`RE1-Y8950` の FM と ADPCM、`RE1-YM2413` の YM2413 と YM2423 | ほかのモジュール。RE1-EXT400 をつながない使い方 |
| RE4 | なし | すべて |
| SPFM FM の塔 (3000000 bps の版) | OPNA の FM・SSG・リズム、OPM、OPNB の FM・SSG | OPNA・OPNB の ADPCM。625000 bps・1500000 bps の版 |
| SPFM Light FM の台 | `RE1-YM2608` の FM・SSG、`RE1-YM3812_3526` の YM3812、`RE1-Y8950` の FM、`RE1-YM2151` の YM2151 と YM2414 | ほかのモジュール。`RE1-YM2608` のリズムと ADPCM。`RE1-Y8950` の ADPCM は鳴らなかった (原因は分かっていない) |
| MSXGCA | `MSE` の OPLL、`MSE+FM-PAC` の OPLL、`MSE+FS-CA1` と `MSE+AudioWave` の Y8950 の FM、`MSE+MoonSound` の OPL4 (互換の MSXBlaster)、`Y8960` の 5 つの音源 | `MSE` の PSG、`MSE+SFG-01`、`MSE+SFG-05`、`MSE+Makoto`、`MSE+SCC+`、`MSE+Y8960`。Y8950 と `Y8960` の ADPCM。`MSE+SCC` は、電源を入れてから初期化までを 3 秒に延ばした定義でだけ鳴った |

FITOM_X 本体につないだ動作と、Linux・macOS でのビルドは確かめていない。

---

## ライセンス

MIT License — 詳細は [LICENSE](/LICENSE) を参照。

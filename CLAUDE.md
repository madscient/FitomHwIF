# CLAUDE.md — FitomHwIF プロジェクト引継ぎ情報

このファイルは Claude Code がリポジトリを操作する際に参照する引継ぎ情報です。

---

## 応答言語

ユーザーへの応答・作業報告は**日本語**で行うこと。

---

## プロジェクト概要

**FitomHwIF** は FITOM_X の HW I/F プラグイン実装リポジトリ。
RE1MB00GS (FT245R)、RE4 (FT2232D)、SPFM FM の塔、SPFM Light FM の台、
MSXGCA (MSXPLAYer Game Cartridge Adapter。以下 MGA) に挿した MSX 用の音源カートリッジを
`hw::HWControllerBase` クラス階層で統一制御し、
`IHWPlugin` C API を実装した共有ライブラリ (`fitom_hw.dll` / `libfitom_hw.so`) をビルドする。

---

## 最初に読むもの

- `dev/plan.md` — 作業計画、決めたこと (理由と前提)、見送った案、未決事項、残りの作業、経緯。
  経緯はこの文書にだけ書く。チャットで決まったことは、その都度ここに書く

## 文書の役割

| 文書 | 読者 |
|---|---|
| `dev/plan.md` | AI・開発者 |
| `README.md`・`docs/README.md` (同じ内容。片方を直したら写す。リンクは、どちらからも開けるように `/` で始まるリポジトリの根からのパスで書く) | 開発者・エンドユーザー |
| `docs/api-reference.md`・`docs/profile-reference.md` | 開発者・エンドユーザー |
| `tools/mga_stall_repro/README.md` | MGA のファームの作者 (MGA が受信を止める現象の再現) |
| `CLAUDE.md` | AI |

`README.md` と `docs/` には、経緯や `dev/` への参照を書かない。

## 試験

```powershell
ctest --test-dir build -C Release
```

- 試験は Catch2 で、実機を使わない。MSXGCA は `tests/fake/FakeMga.*` (ファームの振る舞いの写し) を相手にする
- 試験を足したら、変更前のコードか、わざと壊したコードに当てて落ちることを見る
- **プロファイルを使う試験では、MSXGCA の `port` を必ず書く。** 省くと VID:PID で本物の MGA を探して
  電源を入れにいく。`tests/test_plugin.cpp` は MGA ではないポート名を書いている

## 実機 (MGA)

- **実機で試験したのは、MSXGCA の MSE 単体の OPLL (録音のスペクトルで確認) と、MSE+FM-PAC の FM-PAC/OPLL (電源を入れてから
  3 秒あけて書いたとき、録音で確認。4 回) と、MSE+FS-CA1 の FS-CA1/Y8950 の FM 部 (同じく 3 秒あけて書いたとき、録音で確認。
  3 回。ADPCM は試していない) と、`MSE+AudioWave` の AudioWave/Y8950 の FM 部 (同じく 3 秒あけて書いたとき、録音で確認。3 回。
  ADPCM は試していない) と、直挿しの Y8960 の OPLLEX・OPL2EX・SSGEX・SCCEX・OPM (同じく 3 秒あけて書いたとき、録音で確認。
  各 3 回。OPM はミキサーの 7FFDh を 20h に下げて。ADPCM と `MSE+Y8960` は試していない) と、`MSE+SCC` の Konami SCC の SCC
  (ミラーの試験。録音で確認。3 回。電源を入れてから 3 秒待って初期化を書く作業用の定義で。待たない定義では試していない) と、`MSE+MoonSound` に挿した互換の
  MSXBlaster の OPL4 の FM 部と AWM (録音で確認。各 3 回。直挿しでは音が出ない。MGA に 12V が無い) と、SPFM FM の塔 (3000000 bps の版) の
  OPNA (FM・SSG・リズム)・OPM・OPNB (FM・SSG。ADPCM は試していない) (録音で確認。各 3 回) と、SPFM Light の台のスロット 0 の
  `RE1-YM2608` の OPNA (FM・SSG。リズムは録音が飽和して判定できず) と `RE1-YM3812_3526` の YM3812 と `RE1-Y8950` の Y8950 の
  FM 部 (録音で確認。各 3 回。`RE1-Y8950` の ADPCM は鳴らなかった。`dev/plan.md` の「RE1・RE4・SPFM Light のモジュール定義」の
  未決事項) と、同じ台の `RE1-YM2151` に載せた YM2151 (スロット 1) と YM2414 (スロット 0) (OPZ のキーオン・出力・
  打ち直しの試験 `OPMKEY`・`OPZKEY` だけ。録音で確認。各 3 回。`dev/plan.md` の「OPZ（YM2414）の実チップの試験」) と、
  RE1-MB00 のマザー (RE1-EXT400 につないだもの。Windows の D2XX) の `RE1-YM3812_3526` の YM3812 (スロット 0) と `RE1-Y8950` の
  Y8950 の FM 部と ADPCM (スロット 1) と、`RE1-YM2413` に載せた YM2423 (`OPLLX`。スロット 2) (録音で確認。各 3 回。
  `dev/plan.md` の「RE1・RE4 の FTDI の口」) だけ。
  ほかのインターフェースとカートリッジは実機で試験したことが無く、
  FITOM_X 本体と接続した実績も無い。**
  `README.md` の「実機での確認状況」の表は、この一覧の要約。この一覧を直したら、表も直す。
  実機や FITOM_X で動かないときは、既存の部分も同じ重さで疑う。疑う範囲と候補は `dev/plan.md` の
  「試験のときに疑う範囲」
- MGA と実物のカートリッジは、このリポジトリを作業するもう一方のマシンにある。実機の試験はそちらで行う
- 実機の試験の道具・試験用のパッチ・手順は FMEngineTest の `dev/hwtest/` (`README.md`)。新しい測定の記録はそこの `plan.md` に書く
- **実機で走らせる前・ポートに何かを送る前に、利用者に一声かける**
- **break を送らない。** MGA の試作機が応答しなくなった (`../mgadump/doc/porting-notes.md`)
- MGA 以外のシリアルポートには送らない。`MSXGCAController` は VID:PID が MGA のポートだけを開く
- MGA のファームとコマンド仕様書は [`v9938/MSXPLAYer_GameAdapter`](https://github.com/v9938/MSXPLAYer_GameAdapter)。
  仕様書 (`com_command.md`) は実装と食い違う箇所がある。食い違いは `../y8960upd_gca/doc/spec.md` の 6 章にまとまっている

---

## ディレクトリ構成

```
FitomHwIF/
├── include/                        # ヘッダオンリーコントローラライブラリ (hw:: 名前空間)
│   ├── HWControllerBase.hpp        # 共通基底クラス・例外 (hw::HWControllerBase, hw::HWError)
│   ├── RE1Controller.hpp           # FT245R (RE1MB00GS) コントローラ (hw::RE1Controller)
│   ├── RE4Controller.hpp           # FT2232D HBE (RE4) コントローラ (hw::RE4Controller)
│   ├── SPFMController.hpp          # SPFM Tower/Light (hw::SPFMTower, hw::SPFMLight, hw::SPFMBase)
│   ├── FtdiPort.hpp                # RE1・RE4 の FTDI の口 (hw::FtdiPort)。Windows は D2XX (ftd2xx.dll を実行時に読む)、ほかは libftdi1
│   ├── FTDIDeviceInfo.hpp          # FTDI デバイス列挙 (hw::ftdiEnumerate, hw::FTDIDeviceInfo)
│   ├── AdpcmLoader.hpp             # ADPCM メモリローダー (hw::loadAdpcmDelta 等)
│   ├── ChipWaits.hpp               # チップの書き込みの後の待ち (hw::ChipWaitCatalog, hw::ChipWaitTable)
│   ├── MSXGCAController.hpp        # MSXGCA (hw::MSXGCAController, hw::MSXGCASlotConfig)
│   ├── MSXGCACatalog.hpp           # カートリッジ定義 (hw::CartridgeCatalog ほか)
│   ├── MSXGCAScript.hpp            # MGA のスクリプトの命令列 (hw::MgaScript)
│   ├── MSXGCASerial.hpp            # シリアルポートと MGA の探索 (hw::SerialPort, hw::findMgaPorts)
│   └── RebirthModules.hpp          # RE:Birth のモジュール定義と変換 (hw::RebirthCatalog, hw::RebirthBusAdapter)
├── plugin_sdk/include/fitom/
│   └── IHWPlugin.h                 # FITOM_X 提供 C API ヘッダ (変更禁止)
├── src/
│   ├── HWPluginImpl.cpp            # IHWPlugin 実装本体
│   ├── common/                     # 定義ファイルの読み込みに共通の部品 (CatalogJson.hpp)、待ちの表 (静的ライブラリ chipwaits)
│   ├── msxgca/                     # MSXGCA の実装 (静的ライブラリ msxgca)
│   └── rebirth/                    # RE:Birth のモジュール定義の実装 (静的ライブラリ rebirth)
├── tests/                          # 試験 (Catch2)。fake/ に MGA の偽物
├── tools/
│   └── mga_stall_repro/            # MGA が USB の受信を止める現象の再現プログラム (単体。ビルドには入れていない)
├── dev/
│   └── plan.md                     # 作業計画と経緯
├── msxgca_cartridges.json          # MSXGCA のカートリッジ定義 (プリセット)。ビルドで DLL の隣に写す
├── rebirth_modules.json            # RE:Birth のモジュール定義 (プリセット)。ビルドで DLL の隣に写す
├── chip_waits.json                 # チップの書き込みの後の待ち (プリセット)。ビルドで DLL の隣に写す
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
| FTDI D2XX の `ftd2xx.h` (Windows) | FTDI の D2XX ドライバのパッケージ。展開したディレクトリを `-DFTD2XX_DIR` か環境変数 `FTD2XX_DIR` で渡す。`ftd2xx.dll` はリンクせず、RE1・RE4 を開くときに読み込む |
| libftdi1 (Linux・macOS) | `apt install libftdi1-dev`。Windows では使わない (`vcpkg.json` で `!windows`) |
| Boost.Asio, Boost.System | `vcpkg install boost-asio boost-system` / `apt install libboost-dev` |
| nlohmann/json | `git submodule update --init` (extern/nlohmann_json) |
| Catch2 3 | `vcpkg.json` に入っている。無ければ試験を組まない |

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
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
      -DFTD2XX_DIR=<D2XX のパッケージを展開したディレクトリ>
cmake --build build --config Release
```

`build/Release/fitom_hw.dll` は、ほかのリポジトリのセッション (FMEngineTest の `mkhw.py` など) が
そのまま読み込んで実機を鳴らしていることがある。組み直す前に、読み込んでいるプロセスが無いかを見る。いるなら別の
ディレクトリ (`build/` の下なら git の対象外) で組む。

### ビルド成果物

| ターゲット | 成果物 |
|---|---|
| `fitom_hw` | `fitom_hw.dll` / `libfitom_hw.so` — FITOM_X ロード対象 |
| `fitomhwif_example` | 動作確認用実行ファイル |
| `fitomhwif_tests` | 試験 (`fitom_hw.dll` と同じディレクトリに出る) |
| `msxgca` | MSXGCA の静的ライブラリ (`fitom_hw` と試験が使う) |
| `rebirth` | RE:Birth のモジュール定義の静的ライブラリ (`fitom_hw` と試験が使う) |
| `chipwaits` | チップの書き込みの後の待ちの静的ライブラリ (`msxgca` と `rebirth` が使う) |

---

## クラス階層と名前空間

すべてのクラス・関数・定数は **`hw` 名前空間** に属する。個別の `RE1::` / `spfm::` 等の
サブ名前空間は使用しない。

```
hw::HWControllerBase          (純粋仮想: write / reset / isOpen, 共通実装: writeBlock / streamTimeUs / padUs / discardInput)
├── hw::RE1Controller          FT245R の非同期ビットバング — 3 つの 74HC574 に 4 bit ずつ詰め、/BSEL と /WR を動かす。1 回の書き込みは 16 バイト
├── hw::RE4Controller          FT2232D MCU Host Bus Emulation — チャネル A でコマンド。1 回の書き込みは 93h 1 回、/IC は 82h
├── hw::SPFMBase               Boost.Asio VCP シリアル
│     ├── hw::SPFMTower        3000000 / 1500000 / 625000 bps の順に試す (SCCI と同じ)。初期化の応答は "OK" か "T2"。"T2" の版はコマンドの形を変える。書き込みの後に SCCI と同じ数の NOP を詰める。スロット 0〜2 は固定の構成 (kSpfmTowerChips) の CS1〜CS3
│     └── hw::SPFMLight        1500000 bps 固定、"LT" 応答で確認
├── hw::MSXGCAController       MGA (USB CDC)。書き込みをスクリプトに直して BRCV/BSCR で送る。送受信スレッドを持つ
└── hw::RebirthBusAdapter      RE1・RE4・SPFM Light を包み、FITOM のレジスタの書き込みをモジュールのポートの定義で直す。
                               チップの待ちは包んだコントローラの streamTimeUs / padUs で作る
```

MSXGCA の作りの要点 (理由と前提は `dev/plan.md` の「決めたこと」):
- スクリプトを置く領域は MGA のバッファの先頭寄りに 8 個 (各 2KB)。領域を使い回すのは、その `BSCR` の
  終端を受け取った後だけ (ファームは `BRCV` の本体を受信した時点でバッファに書く)
- 待ちはチップ (FITOM のスロット) ごとに「次に書く前に要る µs」を持ち、足りない分だけ Wait を挟む。
  値は `chip_waits.json` からチップ名で引く (カートリッジ定義には書かない)。
  送ったスクリプトがすべて終わったら 0 に戻す
- `HWPlugin_Shutdown` は遅延送出スレッドを止めた後、`MSXGCAController::shutdown()` で送受信スレッドを
  止めて `SPOFF` を送る
- 開くとき `HVER` に答えなければ、前の実行が送りかけた `BRCV` の本体の残りを MGA が待っているとみて、LF を
  最大 `kRegionSize` + 64 バイト流して埋め、`HVER` を送り直す (決めたことの 24)

共通例外: `hw::HWError` (`std::runtime_error` 継承)

---

## HWPluginImpl.cpp アーキテクチャ

### 初期化フロー (HWPlugin_Init で明示的に行う。DLL ロード時は何もしない)

```
HWPlugin_Init(profile_path)
  └── PluginRegistry::init()
        ├── find_profile() — fitom_hw_profile.json を探す
        │     profile_path の指定あり: そのパスだけを見る (無ければ失敗)
        │     nullptr / 空文字: $FITOM_HW_PROFILE > DLL同ディレクトリ > カレントディレクトリ
        └── PluginRegistry::load()
              ├── "pcm_catalog" キーが あれば PcmCatalog::load()
              └── interfaces[] をループ
                    │     RE1・RE4・SPFM_LIGHT があれば rebirth_modules.json、MSXGCA があれば msxgca_cartridges.json を読む。
                    │     どちらかがあれば chip_waits.json も読む
                    ├── SlotInfo 読み込み (プロファイルの不備は、装置を開く前に HW_ERR_INVALID_ARG にする)
                    ├── InterfaceInstance 生成・コントローラオープン
                    │     識別優先順: description > serial > index
                    │     RE1・RE4・SPFM_LIGHT は hw::RebirthBusAdapter で包む
                    ├── load_adpcm_for_slot() — PCMカタログからADPCMをチップへ転送
                    └── startFlushThread() — 遅延送出スレッド起動
```

`HWPlugin_Init` の戻り値:

| 戻り値 | 条件 |
|---|---|
| `HW_OK` | 初期化に成功した |
| `HW_ERR_INVALID_ARG` | プロファイルが見つからない、または内容が不正 (`pcm_catalog` を読めない場合を含む) |
| `HW_ERR_OPEN_FAILED` | コントローラをオープンできなかった (`DeviceOpenError`)。または初期化済みの状態で再度呼んだ |

失敗したときは `interfaces` を空にして未初期化の状態に戻す (再度呼び出せる)。
失敗した `Init` の直後に DLL がアンロードされても、遅延送出スレッドが残らないようにするため。

### 初期化状態と関数動作

| 状態 | `GetName` | `Init` | `Enumerate` | `Open` | `Write`/`Reset` |
|---|---|---|---|---|---|
| 未初期化 (`Init` 失敗後を含む) | ✅ 常に成功 | ⚡ 初期化を試みる | ❌ `nullptr` | ❌ `HW_ERR_OPEN_FAILED` | ❌ null handle → `HW_ERR_INVALID_ARG` |
| 初期化成功 | ✅ | ❌ `HW_ERR_OPEN_FAILED` | ✅ 一覧 | ✅ | ✅ |

部位ゲインの 4 関数 (`GetPartCount` / `GetPartName` / `SetPartGain` / `GetPartGain`) は、
初期化状態とハンドルの値に関わらず「部位は無い」と答える。

### スレッドモデル

- **MIDI 処理スレッド**: `HWPlugin_Write` → `writeDelayed` → 即時 or キュー積み
- **遅延送出スレッド**: `flushQueue` → `ctrl->write` (インターフェースごとに独立)。50ms ごとに `ctrl->discardInput` も呼ぶ
  (RE1 が返し続けるバイトを読み捨てる。止めると、書き込みがチップに届く時刻が ms の桁で揺れる)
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

// 初期化 (DLL ロード後、他の関数より前に呼ぶ。profile_path が nullptr / 空文字なら既定の探索)
HWResult HWPlugin_Init(const char* profile_path);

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

// 部位ごとのゲイン (任意実装、4 関数を組でエクスポートする)
// このプラグインはどのデバイスにも「部位は無い」と答える
uint32_t    HWPlugin_GetPartCount(HWHandle);                  // 常に 0
const char* HWPlugin_GetPartName(HWHandle, uint32_t index);   // 常に nullptr
HWResult    HWPlugin_SetPartGain(HWHandle, const char* part,
                                 float gain_l, float gain_r); // 常に HW_ERR_INVALID_ARG
HWResult    HWPlugin_GetPartGain(HWHandle, const char* part,
                                 float* out_gain_l, float* out_gain_r); // 同上

// マスターボリューム (任意実装)。このプラグインはエクスポートしない
// HWResult HWPlugin_SetMasterVolume(HWHandle, uint8_t volume);

// オフライン描画 (任意実装、2 関数を組でエクスポートする)。このプラグインはどちらもエクスポートしない
// HWResult HWPlugin_InitOffline(const char* profile_path, uint32_t sample_rate);
// HWResult HWPlugin_Render(float* out, uint32_t frames);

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
      "type":        "RE1",           // RE1 / RE4 / SPFM_TOWER / SPFM_LIGHT / MSXGCA
      "description": "RE1MB00GS",    // 識別子 (優先: description > serial > index)
      "slots": [
        {
          // RE1・RE4・SPFM_LIGHT は module (rebirth_modules.json の name) を書く。チップとクロックはそこから決まる。
          // MSXGCA は cartridge を書く
          "slot": 0, "module": "RE1-YM2608", "pan": 0
        }
      ]
    },
    // SPFM_TOWER は slots を書かない。チップ・クロック・定位は基板で決まっている (hw::kSpfmTowerChips)
    { "type": "SPFM_TOWER", "port": "COM4" }
  ]
}
```

### チップ → メモリ → PCM カタログキー → 書き方

FITOM_X はチップのメモリに波形を書かない (FITOM_X の `core/src/ADPCM_new.cpp` の `initPcmData`)。プラグインが
`HWPlugin_Init` で、スロットのチップが持つメモリごとに書く (`hw::chipMemories`)。書き方はインターフェースとチップの組で
選ぶ (`hw::memoryPath`)。メモリの名前とカタログキーは FitomEmuIF の `pcm_mappings_for_chip` と同じ。

| チップ | メモリ | カタログキー | 書けるインターフェース | 書き方 |
|---|---|---|---|---|
| `OPNA` | `ADPCM_B` | `ADPCM-B` | すべて | `loadAdpcmDelta` + `ChipAdpcmRegmap::opna()` |
| `Y8950` | `ADPCM_B` | `ADPCM-B` | すべて | `loadAdpcmDelta` + `ChipAdpcmRegmap::y8950()` |
| `OPL2EX` | `ADPCM_B` | `ADPCM-B` | `MSXGCA` (Y8960) | `loadAdpcmDelta` + `ChipAdpcmRegmap::y8950()` |
| `OPNB` | `ADPCM_A` | `ADPCM-A` | `SPFM_TOWER` | 塔の YM2610 の装置の A2 側 (`loadAdpcmOpnbA`, 03h = 1) |
| `OPNB` | `ADPCM_B` | `OPNB_ADPCM-B` | `SPFM_TOWER` | 塔の YM2610 の装置の A2 側 (`loadAdpcmOpnbB`, 03h = 0) |

`OPNB_ADPCM-B` は `ADPCM-B` とアドレッシング境界が異なるため別カタログキー。
スロットに `adpcm_type` を書くと `HW_ERR_INVALID_ARG`。

### `HWPlugin_Open` `params_json`

```json
{
  "type": "RE1", "description": "RE1MB00GS",
  "slot": 0, "clock": 7987200, "pan": 0,
  "sample_rate": 44100
}
```

プロファイルのパスは `HWPlugin_Init` の `profile_path` で受け取る。`params_json` では受け取らない。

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

- `RE1Controller` は RE1-MB00(GS) Rev.1.3 と RE1-EXT400 Rev.1.2 の回路図、FT245RN のデータシートと AN232R-01 に照らして書いた。
  試験は、回路図の配線を写したラッチの模型にバイト列を流して見ている。実機で確かめていないもの (未検証) と根拠は
  `dev/plan.md` の「試験のときに疑う範囲」の RE1 の項
- RE1・RE4 の FTDI の口は `hw::FtdiPort` (`include/FtdiPort.hpp`)。Windows は D2XX で、装置は FTDI の標準のドライバのまま使う。
  実機の RE1 のマザーを、ほかのプロセスが SPFM を開いている中で開き、YM3812 と Y8950 を鳴らした (確認済み：録音、各 3 回)。
  RE1 の /IC は回路図どおり制御のラッチの bit2 (確認済み：鳴っている音に 1 ビットずつ当てた 1 回)。確かめていないもの
  (未検証)：RE4 の D2XX の経路 (チャネル A の選び方は推測を含む)、Linux の libftdi の経路 (組んでいない)。
  理由と前提は `dev/plan.md` の「RE1・RE4 の FTDI の口」
- ADPCM 転送失敗は現在 `catch (...) {}` で無視している。
  ロギング機構が用意されたらここで出力する。
- `HWPlugin_Enumerate` はプロファイルに定義されたインターフェースだけを返す
  （COM ポートのスキャンは行わない）。
- 初期化まわりで、実機が無いため確かめていないもの (未検証):
  - 実機をつないだ状態での `HWPlugin_Init` の成功 (コントローラのオープン、ADPCM 転送、
    遅延送出スレッドの起動)
  - `HWPlugin_Init` が途中で失敗したとき、先にオープンしたインターフェースが閉じること
    (1 台目が開けて 2 台目が開けない構成が要る)
  - FITOM_X からのロード (FITOM_X のローダーが探すシンボルが DLL に揃っていることまでは確認済み)
  - Linux でのビルド
- ADPCM のメモリには、カタログのイメージ全体を prog=0 として、番地 0 から境界に寄せずに連続して書く
  (FITOM_X はイメージの中の番地を先頭 0 から数える)。複数 prog への分割ロードは未実装。
- SPFM で、実機が無いため確かめていないもの (未検証。試験はコマンドのバイトと書き込みの並びだけを見ている):
  - 応答待ちの時間切れ (200ms。非同期の読み込みを `run_for` で止めて `cancel` する)。塔の速さの判別がこれに頼る
  - 手元の塔は 3000000 bps の版で、FFh に "T2" を返す。SCCI と同じ形 (`(ポート << 2) | E1h・D1h・B1h`) と NOP で書く
    プラグインで、OPNA の FM・SSG・リズム、OPM、OPNB の FM・SSG が鳴った (確認済み: 各 3 回の録音。`dev/plan.md` の
    「SPFM の仕様との照合」の決めたことの 9 と経緯)。確かめていないもの: 625000・1500000 bps の版 (手元に無い)、
    塔の OPNB の ADPCM の書き込み口
  - 塔の YM2610 の A2 側の書き込み口 (SPFM の仕様書に無い。SPFMPlayer の `vgm.cpp` の写し)
  - Linux では 625000・1500000 bps を設定できない見込み (Boost.Asio の POSIX の速度の表に無い)
  - 塔は書き込みの後の待ちを入れない。SPFMPlayer は高速版のときだけ、YM2610 の一部のレジスタの後に 80h を 1 つ挟む
  詳しくは `dev/plan.md` の「SPFM の仕様との照合」
- 部位ごとのゲイン (`HWPlugin_GetPartCount` ほか 3 関数) は、どのデバイスにも「部位は無い」と
  答える固定実装。前提 (利用者の指定): このプラグインが扱うインターフェースに、ゲインを
  調整できるものが無いこと。MSXGCA の Y8960 はミキサー (音源ごとの音量 7FF7h〜7FFAh・7FFDh、
  マスター音量 7FFEh) を持つが、プラグインは触らずリセットの値 (最大) のまま使っているので、
  この前提は「調整できるもののミキサーを使わないこと」に狭まっている。どちらを実装するかは
  `dev/plan.md` の MSXGCA の未決事項。調整できるようにするときは、スロットごとの
  部位の一覧と、設定したゲインを `HWPlugin_Close` で既定値に戻す処理が要る
  (`IHWPlugin.h` の規定)。
- マスターボリューム (`HWPlugin_SetMasterVolume`) はエクスポートしない。前提: このプラグインが
  扱うインターフェースに、プラグインから出力音量を掛けられるものが無いこと (Y8960 のマスター音量は
  使わない。上の項)。エクスポートすると
  FITOM が呼ぶようになるので、実装するなら `IHWPlugin.h` の規定 (0〜127、未呼び出し時は 127 扱い、
  128 以上は `HW_ERR_INVALID_ARG`) に従う。
- オフライン描画 (`HWPlugin_InitOffline` / `HWPlugin_Render`) はエクスポートしない。前提: このプラグインが
  扱うインターフェースに、チップの出力音を取り込む手段が無いこと。片方だけをエクスポートすると、
  `HWPlugin_InitOffline` があって `HWPlugin_Render` が無い場合に FITOM がロードに失敗させる
  (`IHWPlugin.h` の規定)。
- `HWPlugin_Shutdown` の後の挙動 (未検証、`src/HWPluginImpl.cpp` を読んで書いたもので走らせていない):
  キューに残った書き込みを送出してからスレッドが止まる。停止後、遅延を設定したデバイスへの
  書き込みはキューに積まれるだけで送出されない。初期化済みの状態は残るので、`HWPlugin_Init` を
  再度呼ぶと `HW_ERR_OPEN_FAILED` になる。
- MSXGCA で、実機が無いため確かめていないもの (未検証。試験は偽の MGA でだけ通している):
  - MGA の実機での開く手順、スクリプトの送受信、`SPOFF`
  - 各カートリッジの配置
  - 応答の往復がどのチップの待ちよりも長いという前提 (`dev/plan.md` の「決めたこと」の 6)
  - Linux の `findMgaPorts` (兄弟の `y8960upd_gca` では WSL で確認済みのコードの写し)
  - `SCHK` が何を見て挿入と判定するか (回路図の読みでは、`SLT_SW1` は CN3 の 46 番ピン、44 番ピンは GND。カートリッジが
    44 と 46 を短絡すると挿入、という見立ては推測)。MSE 単体 (`slot_detect: false`。`SCHK` を送らない) は、SW1-2 が
    短絡されていなくても MGA が制御を受け付けた (確認済み: 2026-11-09、OPLL の発音を録音で確認、1 回)。
    `dev/plan.md` の「MSXGCA の実機の試験」の経緯
  - MSE 単体 (外部電源) では、`SPON` の直後にポップ (録音で -3〜-5dBFS) と、995Hz・4.3kHz・8.5kHz などの線の列 (振幅
    -62〜-69dBFS、全帯域の RMS -57dBFS) が出て、`SPOFF` まで続く。`SPOFF` にもポップ (-18dBFS)。`SRST` では変わらない。
    MSE の電源をスロット電源に替えると、ポップは -17dBFS、線は 4252Hz・8508Hz の -76〜-78dBFS だけになる (`SPON` は
    過電流にならなかった)。原因は未確認 (確認済み: 録音 5 回。`dev/plan.md` の同じ箇所)
  - スロット電源の MSE 単体では、OPLL の音が録音に出なかった (3 回)。`SPON`・`SRST` は OK だが、`IOWR` は全部 `FAIL` で、
    MGA が書き込みを断った (確認済み: 1 回。MGA の供給能力が足りない、という利用者の見立てと合う。外部電源では OK)。
    `FMEngineTest` は `HWPlugin_Write` の戻り値を見ないので、`0 failed` は書き込みの成功を意味しない。実機の試験は
    録音で確かめる
- MGA は、鳴らしている途中で USB の受信を止めることがある (確認済み: このマシンの実機で、約 8 分の書き込みを 6 回流して 1 回。
  別のリポジトリの実機の測定でも 5 回)。書き込みが 5 秒で時間切れ (Win32 error 121) になり、以後の `HWPlugin_Write` は `HW_ERR_IO`。
  原因は未確認 (`dev/plan.md` の「MSXGCA 対応」の未決事項)。止まった MGA は、送りかけた `BRCV` の本体の残りを待ったまま残り、次の
  `HWPlugin_Init` の `HVER` を食べる。開くときに LF で埋めて戻す (決めたことの 24)。確認済み: 偽の MGA の試験と、実機でわざと
  固めた MGA から `HWPlugin_Init` が通ったこと (1 回。4.24 秒。固まっていないときは 0.74 秒)。自然に固まった MGA から
  プラグインで開いたことはまだ無い (同じ手順を使い捨ての道具で当てて戻したことは 1 回ある)
- FM-PAC (`MSE+FM-PAC`) は、電源を入れてから約 1.5 秒 (推定。実機 1 台での観測) は書き込みが効かない。プラグインは待たず、
  FMEngineTest の `dev/hwtest/mkhw.py` が試験用パッチの先頭の空きを延ばして吸収する。理由と前提は `dev/plan.md` の「MSXGCA の実機の試験」の
  決めたこと 12。`HWPlugin_Reset` の後に同じ間があるかは確かめていない
- FS-CA1 (`MSE+FS-CA1`) は、電源を入れてから約 2.2 秒、Y8950 の音が出口で約 49dB 絞られる。書き込みはその間も届く (確認済み:
  1 命令ずつ送った試験 1 回と、プラグイン経由の録音 1 回)。試験は FM-PAC と同じく `mkhw.py` が先頭の空きを 3000ms にする。
  先頭の空きを 200ms にしたプラグイン経由の録音 1 回では、`SPON` の約 2.5 秒後から後の書き込みが届かず、最後まで鳴らなかった。
  原因は未確認で、追わないことにした (`dev/plan.md` の「MSXGCA の実機の試験」の見送った案。再開の最初の手もそこにある)
- AudioWave の定義は、FS-CA1 の互換機として `MSE+AudioWave` だけを置いている (`dev/plan.md` の「MSXGCA 対応」の決めたことの 21・22)。
  FM 部が鳴った (上の一覧。I/O を開く手順は FS-CA1 と同じで足りる)。直挿しは、初期化は通る (`SCHK` に答える) が音が出ない
  (確認済み：1 回。MSXBlaster の直挿しと同じ形。12V かスロットのクロックかは未確認) ので、定義を外した。クロックが自前か
  (MSE の自前のクロックと同じ値なので録音で分けられない) と ADPCM は未検証
- Y8960 (`Y8960`・`MSE+Y8960`) の定義は、兄弟の `openMSX_Y8960` の `doc/fork/y8960/hardware-notes.md` (仕様書と RTL の読解) から
  書き、直挿しの `Y8960` の 5 チップをプラグイン経由で鳴らした (確認済み: Config v0.9.12 / BIOS v0.5.6、各 3 回。`dev/plan.md` の
  「MSXGCA の実機の試験」の経緯)。電源を入れた直後は書き込みが届かないので、プリセットの `power_on_wait_ms` (1000) で `SRST` と
  `init` の間に待つ。待たないと `init` (9000h に 3Fh。SCC の窓) が届かず、SCCEX が鳴らない (`dev/plan.md` の「MSXGCA 対応」の
  決めたことの 18。前提: FITOM_X がハードウェアのポートの Reset を呼ばないこと)。`SPON` の直後の `SRST` も効かず、OPL2EX が電源投入の
  状態のまま残る (兄弟の実測)。開くときは `SPON` と `SRST` の間にも同じ時間待つ (同じ節の決めたことの 23)。確かめていないもの (未検証):
  - `MSE+Y8960`。1000ms より短い待ち
  - 23 の順で開いたとき、プラグイン経由で OPL2EX の電源投入の状態が消えること (兄弟は自前の道具で確かめた)
  - Y8960 が足したレジスタ (SCCEX の定位の窓 9900h〜9904h、OPLLEX・OPL2EX の定位と音色バンク、SSGEX の音量と定位)。試験のパッチは
    これらを書かない
  - `chip_waits.json` の OPLLEX・OPL2EX・SSGEX・SCCEX の値 (資料に待ちの記述が無く、互換の元のチップの値を置いた)
  - OPL2EX の打楽器が対照より 1〜6dB 低い。原因は未確認 (`dev/plan.md` の「MSXGCA の実機の試験」の未決事項)
  - ミキサーはリセットの値 (最大) のままで、OPM はほかの音源より約 12dB 大きく出る (兄弟の実測、v0.9.10)。FITOM で使うときの値は
    未決 (同じ未決事項)
  - OPL2EX の ADPCM の RAM に正しく書けること。BUF_RDY を読まず、書き込みの後の待ち (データの後 24µs) で 1 バイトごとの
    間を空ける。それが SRAM への書き込みに足りるかは推測。時間は実機で測った：256KB のイメージで `HWPlugin_Init` が約 11 秒、
    64KB で約 3 秒止まる (確認済み：各 1 回。転送の後に FM が鳴った)。`dev/plan.md` の「MSXGCA 対応」の決めたことの 19
- RE1・RE4・SPFM Light のモジュール定義で、確かめていないもの (未検証。試験は書き込みを記録するだけの偽のコントローラでだけ通している。
  実機では SPFM Light の `RE1-YM2608`・`RE1-YM3812_3526`・`RE1-Y8950` (FM 部) と、RE1 の `RE1-YM3812_3526`・`RE1-Y8950` (FM 部)
  だけを鳴らした。それは上の一覧):
  - 実機で、レジスタの書き込みを「アドレス → データ」のバスの書き込みに直した並びが正しく届くこと (上のもの以外。RE4 は全部)
  - SPFM Light の `RE1-Y8950` の ADPCM。RAM に書いた像も、RAM を通さず 0Fh に流したデータも音にならなかった。原因は未確認
    (`dev/plan.md` の「RE1・RE4・SPFM Light のモジュール定義」の未決事項)。RE1 のマザーでは同じ試験が鳴った (確認済み：録音 3 回)
  - プリセットのモジュールのクロック (利用者の情報。OPN・OPN2 は 8MHz。`RE1-YM2608` の 8MHz は音程で確かめた)
  - プラグインが、モジュールのクロックと分周から `HWPlugin_GetClock` の値を作ること (`RE1-YM2608` は FMEngineTest がチップを飛ばさずに
    鳴らしたので合っている。分周のあるモジュールは未検証)
- `RE4Controller` は FT2232D のデータシートと AN_108 に照らして書いた。試験は送るバイト列だけを見ている。
  実機で確かめていないもの (未検証) と根拠は `dev/plan.md` の「試験のときに疑う範囲」の RE4 の項
- チップの書き込みの後の待ち (`chip_waits.json`) で、確かめていないもの (未検証。試験は偽のコントローラと偽の MGA でだけ通している):
  - プリセットの OPM・OPL4・SSG の値 (出所の記録が無い)。資料の無いチップは既定値 (10µs・50µs) で動く
  - RE4 で、ホストで空回りした間隔がチップに届く間隔の下限になること
  - RE1 で、詰めたバイトの数だけ間が空くこと。1 バイトの間隔は 1µs で数えるが、実測は 4µs ほど (確認済み: 長い送りにかかる
    時間から、2 回)。待ちは指定の 4 倍ほどになる
  - SPFM Light のファームが受信に追いつき、80h を詰めた数だけ間が空くこと。アドレスと値の間の待ちは置けない
  - プラグインが、スロットのチップ名で引いた表を変換層と MSXGCA に渡すこと (プラグインの試験は装置を開く前で止まる)
  詳しくは `dev/plan.md` の「チップの書き込みの後の待ち」
- MSXGCA の `HWPlugin_Shutdown` の後は、`write` が `hw::HWError` を投げるので、遅延なしのデバイスへの
  `HWPlugin_Write` は `HW_ERR_IO` を返す (未検証。コードの読解)
- `plugin_sdk/include/fitom/IHWPlugin.h` は FITOM_X の同名ファイルの写し。差し替えるときは
  FITOM_X の特定コミットからバイト単位でそのまま取り出す (`git show <rev>:<path>` を bash で
  リダイレクトする。Windows PowerShell 5.1 の `>` は文字コードを変える)。同一かどうかは
  `git hash-object` と FITOM_X 側の `git rev-parse <rev>:<path>` の一致で確かめる。

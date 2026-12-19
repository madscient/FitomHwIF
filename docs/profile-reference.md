# FitomHwIF プロファイルリファレンス

---

## プロファイルファイルの配置

`fitom_hw.dll` / `libfitom_hw.so` は **`HWPlugin_Init` が呼ばれた時点**でプロファイルを読み込む。

`HWPlugin_Init` の `profile_path` にパスを指定した場合は、そのパスだけを見る
(そこに無ければ初期化は失敗し、下記の探索は行わない)。

`profile_path` が `nullptr` または空文字の場合は、以下の順でプロファイルを探す。

| 優先度 | 場所 |
|---|---|
| 1 | 環境変数 `FITOM_HW_PROFILE` で指定したパス |
| 2 | `fitom_hw.dll` と同じディレクトリの `fitom_hw_profile.json` |
| 3 | カレントディレクトリの `fitom_hw_profile.json` |

プロファイルが見つからない場合は `HWPlugin_Init` が `HW_ERR_INVALID_ARG` を返す。
初期化に成功するまで、`HWPlugin_Open` は `HW_ERR_OPEN_FAILED` を、`HWPlugin_Enumerate` は `nullptr` を返す。

---

## プロファイル (`fitom_hw_profile.json`) フォーマット

```jsonc
{
  "pcm_catalog": "samples/pcm_image_catalog.json",  // PCM カタログへのパス (省略可)
  "interfaces": [
    {
      "type":        "RE1",          // 必須
      "description": "RE1MB00GS",   // 識別子 (優先順: description > serial > index)
      "serial":      "ABCD1234",    // フォールバック識別子
      "index":       0,             // 同種インターフェースの通し番号 (省略時自動採番)
      "slots": [
        {
          "slot":   0,
          "module": "RE1-YM2608",   // RE:Birth のモジュール定義の name
          "pan":    0
          // チップ (OPNA) とクロック (8MHz) はモジュール定義から決まる
          // OPNA の ADPCM-B の RAM には pcm_catalog の "ADPCM-B" のイメージを書く
        }
      ]
    },
    {
      "type": "SPFM_TOWER",
      "port": "COM4"                // 塔のスロットは決まっているので slots を書かない
    }
  ]
}
```

---

## トップレベルフィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `pcm_catalog` | string | 省略可 | PCM カタログファイル (`pcm_image_catalog.schema.json` 準拠) へのパス。プロファイルファイルからの相対パス、または絶対パス |
| `msxgca_cartridges` | string | 省略可 | MSXGCA のカートリッジ定義ファイルへのパス。プロファイルファイルからの相対パス、または絶対パス (下記「MSXGCA のカートリッジ定義」を参照) |
| `rebirth_modules` | string | 省略可 | RE:Birth のモジュール定義ファイルへのパス。プロファイルファイルからの相対パス、または絶対パス (下記「RE:Birth のモジュール定義」を参照) |
| `chip_waits` | string | 省略可 | チップの書き込みの後の待ちのファイルへのパス。プロファイルファイルからの相対パス、または絶対パス (下記「チップの書き込みの後の待ち」を参照) |
| `interfaces` | array | **必須** | インターフェース定義の配列 |

`pcm_catalog` を省略した場合、ADPCM を持つチップのスロットが定義されていても ADPCM 転送は一切行われない (エラーにはならない)。

---

## `interfaces[]` フィールド

### 共通フィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `type` | string | **必須** | `RE1` / `RE4` / `SPFM_TOWER` / `SPFM_LIGHT` / `MSXGCA` |
| `description` | string | 省略可 | EEPROM デスクリプション文字列。**RE1/RE4 の推奨識別子** |
| `serial` | string | 省略可 | EEPROM シリアル番号。`description` 未指定時のフォールバック |
| `index` | number | 省略時自動採番 | 同種インターフェースの通し番号 |
| `slots` | array | `SPFM_TOWER` 以外は**必須** | スロット定義の配列。`SPFM_TOWER` には書かない (書くと `HW_ERR_INVALID_ARG`) |

### RE1/RE4 のインターフェース識別優先順

```
description が指定されている → openByDescription()
  ↓ なければ
serial が指定されている → openBySerial()
  ↓ なければ
index で識別 → openByIndex()
```

`description` と `serial` は、EEPROM に書いた文字列と完全一致でマッチする。RE4 (FT2232D) にはチャンネルの文字を付けずに書く。複数の RE1/RE4 が接続されている場合はデスクリプションで区別するのが最も確実。デスクリプションの書き込みには **FT_Prog** (Windows) または **ftdi_eeprom** (Linux) を使用する。

`description` も `serial` も書かないときは、`index` を、同じ VID/PID のデバイスの中での順番として使って開く。SPFM なども FTDI の同じ VID/PID を使うので、ほかの FTDI のデバイスをつなぐときは `description` か `serial` で書く。

Windows では、RE1/RE4 を FTDI のドライバのまま使う (D2XX で開く)。ほかのプログラムが開いているデバイス (COM ポートとして開いているものを含む) は開けない。

### SPFM_TOWER / SPFM_LIGHT 固有フィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `port` | string | **必須** | COMポート名 (例: `"COM4"`, `"/dev/ttyUSB0"`) |

### MSXGCA 固有フィールド

MSXGCA は MSXPLAYer Game Cartridge Adapter (MGA) に挿した MSX 用の音源カートリッジを鳴らす。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `port` | string | 省略可 | MGA の COM ポート名 (例: `"COM5"`, `"/dev/ttyACM0"`)。省略すると USB の ID で MGA を探し、1 台だけ見つかればそれを使う |

- `port` を指定しても、USB の ID が MGA でないポートは開かない (何も送らない)
- MGA が 2 台以上つながっているときは `port` が必須
- 初期化のときにカートリッジが挿してあるかを確かめ、スロットの電源を入れてリセットする。`HWPlugin_Shutdown` で電源を切る

#### MGA に挿せるカートリッジ

MGA は音声出力と ±12V を持たず、スロットに正確な 3.579545MHz を出せない。MGA に直接挿して使えるのは、
音声出力とマスタークロックを自前で持ち、+5V だけで動くカートリッジに限られる。

それ以外のカートリッジは、MSX SOUND ENHANCER (以下 MSE) のパススルースロットに挿し、MSE を MGA に挿して使う。
MSE には外部電源をつなぎ、クロックは自前のものを選んでおく。音は MSE の出力から取る。
MSE とパススルーのカートリッジは、合わせて 1 つのカートリッジとして定義する (`MSE+FS-CA1` など)。

| カートリッジ | MGA に直接 | MSE 経由 | 備考 |
|---|---|---|---|
| FM-PAC | 不可 | `MSE+FM-PAC` | I/O は MSE の OPLL と重なるので、メモリの 7FF4h / 7FF5h で書く |
| FS-CA1 | 不可 | `MSE+FS-CA1` | |
| AudioWave | 不可 | `MSE+AudioWave` | FS-CA1 の互換機。ADPCM の RAM は 256KB。音は AudioWave の出力から取れる (MSE の OPLL と PSG はそこに出ない) |
| SFG-01 / SFG-05 | 不可 | `MSE+SFG-01` / `MSE+SFG-05` | MSE に挿すにはスロットアダプタが要る |
| Makoto | 不可 | `MSE+Makoto` | |
| MoonSound | 不可 | `MSE+MoonSound` | +12V を使う |
| SCC / SCC+ | 不可 | `MSE+SCC` / `MSE+SCC+` | |
| Y8960 | `Y8960` | `MSE+Y8960` | 音は Y8960 の出力から取る。I/O は MSE の OPLL と重なるので、どの構成でもメモリの窓で書く |
| MSE だけ | — | `MSE` | |

「MGA に直接」のカートリッジも、MGA の電源で足りるかはカートリッジによる。MGA は電源の容量を超えるとスロットの電源を
切る。直接挿して動かないときは、MSE に外部電源をつないで MSE 経由で使う。

`MSE+FM-PAC` の FM-PAC は、電源を入れてから約 1.5 秒の間、書き込みが効かず、音色や発音が欠ける。
`HWPlugin_Init` は FM-PAC のためには待たないので、その直後に書くときは 3 秒ほどあけること。`HWPlugin_Reset` の後にも同じ間があるかは
確かめていない。実機 1 台での観測で、1.5 秒は推定、3 秒あけると欠けなかった。

`MSE+FS-CA1` の FS-CA1 は、電源を入れてから約 2.2 秒の間、音が出口で大きく (約 49dB) 絞られる。書き込みは効いているが、
音はほとんど聞こえない。この間に書き続けたとき、その後の書き込みが届かなくなったことが 1 回あり、原因は分かっていない。
`HWPlugin_Init` の直後に書くときは 3 秒ほどあけること。`HWPlugin_Reset` の後にも同じ間があるかは確かめていない。
実機 1 台での観測で、3 秒あけると欠けなかった。

`MSE+AudioWave` は、実機 1 台で、`HWPlugin_Init` の 3 秒後から書いて FM 部が鳴ることを確かめた。それより早く書いたときと、
ADPCM は確かめていない。クロックは自前の 3.579545MHz として定義してあり、MSE のクロックで動いているかは確かめていない。

`Y8960` と `MSE+Y8960` の Y8960 は、電源を入れた直後は書き込みが届かない (Flash から SRAM へ BIOS を写している間とみている)。
待たずに初期化の値 (9000h に 3Fh) を書くと、`SCCEX` が鳴らない。この間は MGA のリセット (`SRST`) も効かず、`OPL2EX` が電源を入れた
ときの状態のまま残る。その状態では、キーオンを書かずに音が出ることがある。リセットの後も、BIOS が読めるようになるまで同じような間がある。
そのため、この 2 つの定義は `power_on_wait_ms` を 1000 にしてある。`HWPlugin_Init` は電源を入れた後とリセットの後にそれぞれ 1 秒
(合わせて 2 秒) 待ち、`HWPlugin_Reset` はリセットの後に 1 秒待つ。同じ MGA に挿したほかのカートリッジも、その間は待つ。
`HWPlugin_Reset` は、どのスロットに対して呼んでも MGA 全体をリセットし直すので、呼ぶたびに 1 秒待つ。
実機 1 台での観測で、リセットの後に 1000ms 待つと `SCCEX` が鳴った。電源を入れた後の 1 秒の待ちは、BIOS が読めるようになる時間
(実機 1 台で 0.5 秒前後) から決めた値で、このプラグインからは実機で確かめていない。それより短い待ちは試していない。

---

## `slots[]` フィールド

スロットのフィールドは、インターフェースの種類で違う。

| `type` | 節 |
|---|---|
| `RE1` / `RE4` / `SPFM_LIGHT` | 「RE1・RE4・SPFM_LIGHT の `slots[]`」 |
| `SPFM_TOWER` | 「SPFM_TOWER のスロット」 (書かない) |
| `MSXGCA` | 「MSXGCA の `slots[]`」 |

どのインターフェースでも、ADPCM のメモリはスロットのチップで決まる (下記「PCM カタログとの連携」)。
スロットに `adpcm_type` を書くと、初期化は `HW_ERR_INVALID_ARG` で失敗する。

### RE1・RE4・SPFM_LIGHT の `slots[]`

RE1・RE4・SPFM Light のスロットには、RE:Birth のモジュール規格に沿うモジュールを載せる。
スロット 1 つが、そこに載ったモジュールのチップ 1 つにあたる。チップの種類・クロック・ポートはモジュール定義から引く
(下記「RE:Birth のモジュール定義」)。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `slot` | number | **必須** | スロット番号。RE1 は `0`–`15` (RE1-EXT400 のスロット。JP4 で決めた拡張基板の番号 × 4 + CN3〜CN6 の順番。RE1-EXT400 をつながないときは `0` だけ。RE1-EXT400 を使うときはマザーボードのソケットにモジュールを挿さない)、RE4 は `0`–`15` (モジュールエキスパンダーのモジュール番号。エキスパンダーを使わず /BSEL をジャンパでつないだときは `0` だけ)、SPFM Light は `0`–`1`。`HWPlugin_Open` の `slot` で指定する番号 |
| `module` | string | **必須** | モジュールの型番。モジュール定義の `name` と一致させる (大文字と小文字を区別する) |
| `chip` | string | 省略可 | 載せているチップの種類。差し替えて載せたとき (OPM のモジュールに OPP を載せた、など) に書く。省略時はモジュール定義の既定 |
| `module_clock` | number | 省略時モジュール定義の値 | モジュールに入るクロック [Hz]。マザーのクロックを選んだとき、オシレータを替えたときに書く |
| `clock` | number | 省略時モジュール定義から決まる値 | チップのマスタークロック [Hz]。分周を含めた値を直接上書きする |
| `pan` | number | 省略時 `0` | `0`=Stereo, `1`=L only, `2`=R only |
| `adpcm_ram_kb` | number | 省略時モジュール定義の値 | ADPCM の RAM の大きさ [KB] (1〜256)。ADPCM の RAM を持たないモジュールに書くと `HW_ERR_INVALID_ARG` |

- 同じ `slot` を 2 回書く、範囲の外の `slot` を書く、定義に無い `module` や載せられない `chip` を書くと、
  初期化は装置を開く前に `HW_ERR_INVALID_ARG` で失敗する
- FITOM のレジスタの書き込みは、モジュール定義のポートでバスの書き込みに直して送る

```json
{
  "interfaces": [
    {
      "type": "RE1",
      "description": "RE1MB00GS",
      "slots": [
        { "slot": 0, "module": "RE1-YM2151", "chip": "OPP" },
        { "slot": 1, "module": "RE1-YM2608", "pan": 0 },
        { "slot": 2, "module": "RE1-YMF288M+", "chip": "OPN2L", "module_clock": 7670454 }
      ]
    }
  ]
}
```

### SPFM_TOWER のスロット

SPFM FM の塔は、チップ・クロック・定位が基板で決まっている。プロファイルには `type` と `port` だけを書き、
`slots` は書かない。`HWPlugin_Open` の `slot` には次の番号を指定する。

| `slot` | チップ | クロック | CS | ADPCM のメモリ |
|---|---|---|---|---|
| `0` | `OPNA` (YM2608) | 8 MHz | CS1 (デバイス 1) | ADPCM-B (256 KB) |
| `1` | `OPM` (YM2151) | 4 MHz | CS2 (デバイス 2) | なし |
| `2` | `OPNB` (YM2610) | 8 MHz | CS3 (デバイス 3) | ADPCM-A と ADPCM-B |

定位はプロファイルでは指定しない。`HWPlugin_GetPanpot` は、`HWPlugin_Open` で `pan` を指定しなければ `0` (Stereo) を返す。

```json
{ "type": "SPFM_TOWER", "port": "COM4" }
```

### MSXGCA の `slots[]`

MSXGCA では、スロット 1 つがカートリッジのチップ 1 つにあたる。チップの配置はカートリッジ定義から引く。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `slot` | number | **必須** | スロット番号 (0–255)。`HWPlugin_Open` の `slot` で指定する番号 |
| `cartridge` | string | **必須** | カートリッジの製品名。カートリッジ定義の `name` と一致させる (大文字と小文字を区別する) |
| `chip` | string | 省略可 | どのチップか。チップの名前 (`MSE/OPLL` など) か、そのカートリッジに 1 つしかないチップの種類 (`Y8950` など)。カートリッジのチップが 1 つなら省略できる |
| `cartridge_slot` | number | 省略時 `1` | MGA のスロット番号 (`1` または `2`) |
| `slot_clock` | number | 省略時カートリッジ定義の値 | スロットのクロック [Hz]。MSE では MSE のクロック。下記を参照 |
| `clock` | number | 省略時カートリッジ定義から決まる値 | マスタークロック [Hz]。このチップだけを上書きする |
| `pan` | number | 省略時 `0` | `0`=Stereo, `1`=L only, `2`=R only |
| `adpcm_ram_kb` | number | 省略時カートリッジ定義の値 | ADPCM の RAM の大きさ [KB] (1〜256)。256KB に増設した FS-CA1 では `256` |

- 同じ `cartridge_slot` に違うカートリッジを書くと、初期化は `HW_ERR_INVALID_ARG` で失敗する
- `adpcm_ram_kb` を、カートリッジ定義で ADPCM の RAM を持たないチップに書くと `HW_ERR_INVALID_ARG`。
  PCM のイメージが RAM より大きいときは、RAM に入る分だけを書く
- `chip` の種類が 2 つ以上のチップに当たるとき (`MSE+FM-PAC` の `OPLL`) は、名前で書く。書かないと `HW_ERR_INVALID_ARG`

`slot_clock` は、スロットのクロックで動くチップ (MSE の OPLL と PSG、パススルーの FM-PAC・FS-CA1・SFG・SCC) に入る。
自前のクロックを持つチップ (Makoto の OPNA、MoonSound の OPL4、Y8960 のチップ) には効かない。MSE の PSG (YMZ294) は内部で 2 分周するので、
`HWPlugin_GetClock` は `slot_clock` の半分を返す。

- 同じ `cartridge_slot` のどのスロットに書いてもよい。書かなかったスロットも、その値を使う
- 同じ `cartridge_slot` に違う値を書くと `HW_ERR_INVALID_ARG`
- スロットのクロックで動くチップが無いカートリッジ (`Y8960`) に書くと `HW_ERR_INVALID_ARG`

```json
{
  "interfaces": [
    {
      "type": "MSXGCA",
      "port": "COM5",
      "slots": [
        { "slot": 0, "cartridge": "MSE+FS-CA1", "chip": "Y8950", "pan": 0 },
        { "slot": 1, "cartridge": "MSE+FS-CA1", "chip": "MSE/OPLL" },
        { "slot": 2, "cartridge": "MSE+FS-CA1", "chip": "MSE/SSG" },
        { "slot": 3, "cartridge": "Y8960", "chip": "OPLLEX", "cartridge_slot": 2 }
      ]
    }
  ]
}
```

---

## MSXGCA のカートリッジ定義

製品名と音源チップの配置を結び付けるファイル。配布物の `msxgca_cartridges.json` に、既知のカートリッジを書いてある。
互換機や新しいカートリッジは、このファイルにエントリを足して使う。

### 探す順

| 優先度 | 場所 |
|---|---|
| 1 | プロファイルの `msxgca_cartridges` で指定したパス (指定があればここだけを見る) |
| 2 | プロファイルと同じディレクトリの `msxgca_cartridges.json` |
| 3 | `fitom_hw.dll` と同じディレクトリの `msxgca_cartridges.json` |

見つからない、または書式が違う場合は `HWPlugin_Init` が `HW_ERR_INVALID_ARG` を返す。プロファイルに MSXGCA が無ければ読まない。

### 定義済みのカートリッジ

`MSE` と `MSE+` で始まるカートリッジは、どれも MSE の 2 チップを持つ。`slot_clock` の既定は 3579545 Hz。

| チップの名前 | 種類 | 書き込み先 | クロック |
|---|---|---|---|
| `MSE/OPLL` | `OPLL` | I/O 7Ch (アドレス) / 7Dh (データ) | `slot_clock` |
| `MSE/SSG` | `SSG` | I/O A0h / A1h | `slot_clock` の半分 |

これに、パススルーのカートリッジのチップが続く。

| `name` | チップの名前 | 種類 | 書き込み先 | クロック | 初期化で書く値 |
|---|---|---|---|---|---|
| `MSE` | (MSE の 2 チップだけ) | | | | なし |
| `MSE+FM-PAC` | `FM-PAC/OPLL` | `OPLL` | メモリ 7FF4h / 7FF5h | `slot_clock` | なし |
| `MSE+FS-CA1` | `FS-CA1/Y8950` | `Y8950` | I/O C0h / C1h。ADPCM の RAM は 32KB | `slot_clock` | メモリ 7FFFh に 01h |
| `MSE+AudioWave` | `AudioWave/Y8950` | `Y8950` | I/O C0h / C1h。ADPCM の RAM は 256KB | 3579545 Hz | メモリ 7FFFh に 01h |
| `MSE+SFG-01` | `SFG-01/OPM` | `OPM` | メモリ 3FF0h / 3FF1h | `slot_clock` | なし |
| `MSE+SFG-05` | `SFG-05/OPM` | `OPM` | メモリ 3FF0h / 3FF1h | `slot_clock` | なし |
| `MSE+Makoto` | `Makoto/OPNA` | `OPNA` | I/O 14h / 15h (ポート 0)、16h / 17h (ポート 1)。ADPCM の RAM は 256KB | 8000000 Hz | なし |
| `MSE+MoonSound` | `MoonSound/OPL4` | `OPL4` | I/O C4h / C5h (FM バンク 0)、C6h / C7h (FM バンク 1)、7Eh / 7Fh (AWM) | 33868800 Hz | なし |
| `MSE+SCC` | `SCC/SCC` | `SCC` | メモリ 9800h + レジスタ番号 | `slot_clock` | メモリ 9000h に 3Fh |
| `MSE+SCC+` | `SCC+/SCCP` | `SCCP` | メモリ B800h + レジスタ番号 | `slot_clock` | メモリ BFFEh に 20h、B000h に 80h |
| `Y8960` | `OPLLEX` | `OPLLEX` | メモリ 7FF4h / 7FF5h | 3579545 Hz | メモリ 9000h に 3Fh |
| | `OPL2EX` | `OPL2EX` | メモリ 7FF2h / 7FF3h。ADPCM の RAM は 256KB | 3579545 Hz | |
| | `SSGEX` | `SSGEX` | メモリ 7FF0h / 7FF1h | 1789772 Hz | |
| | `SCCEX` | `SCCEX` | メモリ 9800h + レジスタ番号 (ポート 0)、9900h + レジスタ番号 (ポート 1。定位) | 3579545 Hz | |
| | `OPM` | `OPM` | メモリ 7FFBh / 7FFCh | 3579545 Hz | |
| `MSE+Y8960` | `Y8960/OPLLEX` など | `Y8960` と同じ | `Y8960` と同じ | `Y8960` と同じ | `Y8960` と同じ |

書き込みの後の待ちは、このファイルには書かない。チップ名で「チップの書き込みの後の待ち」から引く。

Y8960 のチップは、どれも直接の I/O を開かず、メモリの窓で書く。窓は、マッパーがリセットの状態 (互換モード) のときに出る。
Y8960 のミキサー (音源ごとの音量とマスター音量) には書かず、リセットの値 (最大) のまま使う。`OPL2EX` の ADPCM の RAM には、
PCM カタログの `ADPCM-B` のイメージを書く (下記「PCM カタログとの連携」)。

`MSE` (単体) だけ `slot_detect` が `false`。MSE は、パススルーのカートリッジが SW1-2 を短絡していればそれを上書きしないよう、
自分では短絡しないので、MGA の `SCHK` が MSE 単体を検出しない。そのため開くときに `SCHK` を送らない。
`slot_detect` が `true` のカートリッジ (ほかのすべて) は、`SCHK` が挿入なしと答えると開けない。

MSE は外部電源をつないで使う。MSE の電源をスロット電源にすると、MGA が過電流を検出してスロット電源を切り、
以後の書き込みを `FAIL` で断ることがある (MSE 単体で確認。MGA の電源インジケータが数秒で消える)。

### 書式

```jsonc
{
  "cartridges": [
    {
      "name": "MSE+FS-CA1",                // 必須。プロファイルの cartridge に書く名前
      "description": "MSE + FS-CA1",       // 省略可
      "power_on_wait_ms": 0,               // 省略可。電源を入れてからリセットまでの待ちと、リセットから初期化の書き込みまでの待ち [ms]。同じ MGA の定義のうち最大の値を、HWPlugin_Init では両方で、HWPlugin_Reset ではリセットの後で待つ
      "slot_detect": true,                 // 省略可 (既定 true)。false なら、開くときに MGA の SCHK で挿入を確かめない。MGA が検出しないもの (MSE 単体) に使う
      "slot_clock": 3579545,               // "clock": "slot" のチップがあれば必須、無ければ書けない [Hz]
      "init": [                            // 省略可。初期化とリセットの後に書く値
        { "space": "mem", "address": "0x7FFF", "data": "0x01" }
      ],
      "chips": [                           // 必須 (この例では MSE/OPLL を略している)
        {
          "name": "MSE/SSG",               // 省略可。省くと chip と同じ。カートリッジの中で重ならないこと
          "chip": "SSG",                   // 必須。FITOM のチップ名
          "clock": "slot",                 // 必須。数 [Hz] か "slot" (slot_clock で動く)
          "clock_divider": 2,              // 省略可 (既定 1)。"slot" のときだけ。FITOM に渡すクロックは slot_clock ÷ この値
          "ports": [                       // 必須。FITOM のポート番号 0, 1, 2 … の順
            { "type": "latch", "space": "io", "address": "0xA0", "data": "0xA1" }
          ]
        },
        {
          "name": "FS-CA1/Y8950", "chip": "Y8950", "clock": "slot",
          "adpcm_ram_kb": 32,              // 省略可 (1〜256)。ADPCM の RAM の大きさ [KB]。省くと転送の大きさを制限せず、プロファイルでも指定できない
          "ports": [
            { "type": "latch", "space": "io", "address": "0xC0", "data": "0xC1" }
          ]
        }
      ]
    }
  ]
}
```

- 数値は 10 進の数か、`"0x"` で始まる 16 進の文字列で書く
- `"_"` で始まるキーは注記として読み飛ばす。それ以外の知らないキーはエラーになる
- `space` は `"io"` (I/O ポート) か `"mem"` (メモリ)。メモリへの書き込みは `cartridge_slot` のスロットに対して行う
- MGA はスロットに正確なクロックを出せない。スロットのクロックで動くチップは、自前のクロックを持つ MSE を通して使う
  ものとして `"clock": "slot"` と `slot_clock` で書く

`ports[]` の要素は 2 種類ある。

| `type` | フィールド | 動作 |
|---|---|---|
| `latch` | `address`、`data` | `address` にレジスタ番号を書き、アドレスの後の待ちを置いて `data` に値を書く |
| `window` | `base`、`size` (1〜256) | `base` + レジスタ番号に値を書く。`size` 以上のレジスタ番号はエラー (`HW_ERR_IO`) |

どちらの種類も、同じチップへの次の書き込みは、データの後の待ちを置いてから行う。

どちらの種類にも `busy` を付けられる。書く前ごとに `address` を読み、`mask` のビットがすべて 0 になるまで読み直す。

```json
"busy": { "space": "io", "address": "0xC4", "mask": "0x01" }
```

ビジーが解けないまま読み直しの上限 (MGA の既定で 1000 回) に達すると、そのインターフェースはエラーの状態になり、以後の書き込みは `HW_ERR_IO` を返す。

### 書き込みの遅れ

書き込みは MGA のスクリプト機能でまとめて送る。`HWPlugin_Write` はすぐに戻り、チップに届くのは数 ms 後になる。

### MGA が受信を止めたとき

MGA は、鳴らしている途中で USB の受信を止めることがある。送信が 5 秒で時間切れになると、そのインターフェースはエラーの状態になり、
以後の書き込みは `HW_ERR_IO` を返す。このとき MGA は、送信の途中だったデータの残りを待ったまま残り、次に届いたコマンドに答えない。

`HWPlugin_Init` は、MGA が答えないと、改行を送ってその残りを埋めてから確かめ直す。それでも答えなければ `HW_ERR_OPEN_FAILED` を返す。
そのときは MGA の USB を抜き差ししてから、もう一度 `HWPlugin_Init` を呼ぶ。

---

## RE:Birth のモジュール定義

モジュールの型番とチップ・クロック・ポートを結び付けるファイル。RE1・RE4・SPFM Light で共有する。
配布物の `rebirth_modules.json` に、既知のモジュールを書いてある。新しいモジュールは、このファイルにエントリを足して使う。

### 探す順

| 優先度 | 場所 |
|---|---|
| 1 | プロファイルの `rebirth_modules` で指定したパス (指定があればここだけを見る) |
| 2 | プロファイルと同じディレクトリの `rebirth_modules.json` |
| 3 | `fitom_hw.dll` と同じディレクトリの `rebirth_modules.json` |

見つからない、または書式が違う場合は `HWPlugin_Init` が `HW_ERR_INVALID_ARG` を返す。プロファイルに RE1・RE4・SPFM_LIGHT が無ければ読まない。

### 定義済みのモジュール

| `name` | 既定のチップ | 差し替えて載せられるチップ (`chip`) | モジュールのクロック | FITOM に渡すクロック | ADPCM の RAM |
|---|---|---|---|---|---|
| `RE1-YM2151` | `OPM` | `OPP`、`OPZ` (少しの改造が要る) | 3579545 Hz | 同じ | — |
| `RE1-YMF262-M` | `OPL3` | — | 14318180 Hz | 同じ | — |
| `RE1-89XX` | `PSG` (AY-3-8910/8912/8913) | `SSG` (YMZ294)、`EPSG` (AY-3-8930) | 3579545 Hz | 半分 (AY は基板の分周スイッチで、YMZ294 はチップの中で 1/2) | — |
| `RE1-YM2612/3438` | `OPN2` | `OPN2C` (YM3438) | 8000000 Hz | 同じ | — |
| `RE1-Y8950` | `Y8950` | — | 3579545 Hz | 同じ | 256KB |
| `RE1-YMF288M+` | `OPN3` | `OPN2L` (変換基板を使う) | 8000000 Hz | 同じ | — |
| `RE1-YM2608` | `OPNA` | — | 8000000 Hz | 同じ | 256KB |
| `RE1-YM2608 SMD` | `OPNA` | — | 8000000 Hz | 同じ | 256KB |
| `RE1-YM2203` | `OPN` | — | 8000000 Hz | 同じ | — |
| `RE1-YM2413` | `OPLL` | `OPLLX`、`OPLL2`、`OPLLP` | 3579545 Hz | 同じ | — |
| `RE1-YM3812_3526` | `OPL2` | `OPL` (YM3526) | 3579545 Hz | 同じ | — |

- バスの A0〜A3 はチップにそのままつながる。A0 がアドレスとデータの切り替え、A1 が 2 つ目のポート
- OPN2L は 8MHz でも動く。メガドライブと同じ音程にするときは 7.67MHz のオシレータに替え、`module_clock` に書く
- どのモジュールも、マザーのクロックと自前のクロックをスイッチで選べる。マザーのクロックを選んだときは `module_clock` に書く
- SN76489 のモジュールと、専用のコマンドで動くモジュール (SPW2、RE1-EXT-MSCCX+) は定義していない
- `RE1-YM2612/3438` のクロックは確かめていない

### 書式

```jsonc
{
  "modules": [
    {
      "name": "RE1-89XX",                  // 必須。プロファイルの module に書く名前
      "description": "PSG",                // 省略可
      "clock": 3579545,                    // 必須。モジュールに入るクロック [Hz]
      "chips": [                           // 必須
        {
          "name": "PSG",                   // 省略可。省くと chip と同じ。モジュールの中で重ならないこと
          "chip": "PSG",                   // 必須。既定のチップ (FITOM のチップ名)
          "alternatives": ["SSG", "EPSG"], // 省略可。差し替えて載せられるチップ
          "clock_divider": 2,              // 省略可 (既定 1)。FITOM に渡すクロックは clock ÷ この値
          "adpcm_ram_kb": 256,             // 省略可 (1〜256)。ADPCM の RAM の大きさ [KB]
          "ports": [                       // 必須。FITOM のポート番号 0, 1, 2 … の順
            { "address": 0, "data": 1 }    // レジスタ番号を書くバスの番地と、値を書く番地 (A3〜A0 の値、0〜15)
          ]
        }
      ]
    }
  ]
}
```

- 数値は 10 進の数か、`"0x"` で始まる 16 進の文字列で書く
- `"_"` で始まるキーは注記として読み飛ばす。それ以外の知らないキーはエラーになる
- RE1・RE4 では、1 回のレジスタの書き込みを「`address` にレジスタ番号」「`data` に値」の 2 回のバスの書き込みにする
- SPFM Light では、台がアドレスとデータを書き分けるので、`address` の A1〜A3 だけを台に渡す。
  `address` が偶数で `data` が `address + 1` でないモジュールは、SPFM Light に載せると `HW_ERR_INVALID_ARG`

---

## チップの書き込みの後の待ち

チップにレジスタ番号や値を書いた後に置く待ちを、チップ名で引くファイル。RE1・RE4・SPFM Light・MSXGCA で共有する。
配布物の `chip_waits.json` に、既知のチップを書いてある。

### 探す順

| 優先度 | 場所 |
|---|---|
| 1 | プロファイルの `chip_waits` で指定したパス (指定があればここだけを見る) |
| 2 | プロファイルと同じディレクトリの `chip_waits.json` |
| 3 | `fitom_hw.dll` と同じディレクトリの `chip_waits.json` |

見つからない、または書式が違う場合は `HWPlugin_Init` が `HW_ERR_INVALID_ARG` を返す。プロファイルに RE1・RE4・SPFM_LIGHT・MSXGCA が無ければ読まない。

### 定義済みのチップ

| チップ | アドレスの後 [µs] | データの後 [µs] | 出所 |
|---|---|---|---|
| `OPNA` | 3 | 12 (ポート 0 の $10 は 80) | YM2608 のアプリケーションマニュアル (8MHz) |
| `OPLL` | 4 | 24 | YM2413 のアプリケーションマニュアル (3.58MHz) |
| `Y8950` | 4 | 24 (ポート 0 の $00〜$1A は 4) | Y8950 のアプリケーションマニュアル (3.58MHz) |
| `OPM` | 2 | 20 | 未確認 |
| `OPL4` | 2 | 3 | 未確認 |
| `SSG` | 1 | 1 | 未確認 |
| `SCC`、`SCCP` | 0 | 0 | — |
| 上に無いチップ (既定) | 10 | 50 | — |

### 書式

```jsonc
{
  "default": { "after_address_us": 10, "after_data_us": 50 },  // 必須。chips に無いチップの待ち
  "chips": [                                                    // 必須
    {
      "chip": "OPNA",              // 必須。FITOM のチップ名
      "after_address_us": 3,       // 必須。レジスタ番号を書いてから値を書くまで [µs]
      "after_data_us": 12,         // 必須。値を書いてから、同じチップへ次に書くまで [µs]
      "registers": [               // 省略可。ポートとレジスタ番号の範囲ごとの上書き
        { "port": 0, "from": "0x10", "to": "0x10", "after_data_us": 80 }
      ]
    }
  ]
}
```

- 単位は µs (0〜65535)。値は、そのチップを動かすいちばん遅いクロックで足りるように取る。データシートの待ちは
  マスタークロックのサイクル数なので、クロックが下がると µs で長くなる
- `registers` の要素は `port` (FITOM のポート番号)、`from`・`to` (レジスタ番号の範囲)、`after_address_us`・`after_data_us`
  (少なくとも一方) を持つ。書いていない値はチップの値を使う。同じポートの中で範囲を重ねるとエラーになる
- 数値は 10 進の数か、`"0x"` で始まる 16 進の文字列で書く
- `"_"` で始まるキーは注記として読み飛ばす。それ以外の知らないキーはエラーになる

### 待ちの置き方

| インターフェース | 待ちの作り方 |
|---|---|
| RE1・RE4 | 書き込みの間でホストが待つ。1 回の書き込みを USB の転送を終えてから次に進むので、ホストで置いた間隔を、チップに届く間隔の下限として扱う |
| SPFM Light | 何もしないコマンド (80h) を詰める。1 バイトの送信に 6.67µs かかることを使う。アドレスと値は台が続けて書くので、アドレスの後の待ちは置けない |
| MSXGCA | MGA のスクリプトに Wait を挟む |

別のチップへの書き込みにかかった時間は、待ちから差し引く。

---

## PCM カタログとの連携

ADPCM のメモリを持つチップ (OPNA / Y8950 / OPL2EX / OPNB) には、プロファイル読み込み時 (`HWPlugin_Init`) に、
`pcm_catalog` が指すカタログファイルのイメージを書く。FITOM_X 本体は波形をメモリに書かず、
カタログと同じ配置の `pcm_banks` から開始・終了のアドレスを決める。
**スロットごとにファイルパスを直接指定する仕組みはない** — カタログ経由の間接参照のみ。

### 全体の流れ

```
fitom_hw_profile.json
  "pcm_catalog": "samples/pcm_image_catalog.json" ──┐
                                                      ▼
                                        pcm_image_catalog.json ("images" キー)
                                          "ADPCM-B":      "opna_pcm.bin"
                                          "OPNB_ADPCM-B": "ym2610b_adpcmb.bin"
                                          "ADPCM-A":      "ym2610b_adpcma.bin"
                                                      ▲
  スロットのチップ ─────────────────────────────────┘
    → チップが持つメモリごとにカタログキーを決め、インターフェースに合う方法で書く
```

カタログに該当キーが無いメモリ、そのインターフェースからは書けないメモリは何もしない (エラーにならない)。
書き込み自体に失敗した場合も警告扱いで、インターフェースは引き続き使用可能。

### PCM カタログファイル (`pcm_catalog` が指すファイル) の形式

FITOM_X 本体が定義する `pcm_image_catalog.schema.json` に準拠する。FITOM_X 本体はこのファイルを解釈せず、hwif プラグイン (本ライブラリ) 側の管轄となる。
FitomEmuIF も同じ形式のカタログを読むので、実機とエミュレーターで同じファイルを使える。

```jsonc
{
  "images": {
    "ADPCM-A":      "samples/ym2610b_adpcma.bin",   // OPNB の ADPCM-A
    "ADPCM-B":      "samples/opna_adpcmb.bin",       // OPNA / Y8950 / OPL2EX の ADPCM-B
    "OPNB_ADPCM-B": "samples/ym2610b_adpcmb.bin"     // OPNB の ADPCM-B (アドレッシング境界が異なるため別イメージ)
  }
}
```

各値は生バイナリのメモリダンプイメージへのパス (カタログファイルからの相対パス、または絶対パス)。イメージはメモリの番地 0 から、そのまま連続して書き込まれる。FITOM_X はイメージの中の番地を先頭 0 から数えるので、サンプルをチップのアドレスの境界に揃えるのは、イメージを作る側の仕事になる。

### チップ → メモリ → カタログキー → 書き方 の対応

| チップ | メモリ | カタログキー | 書けるインターフェース | 書き方 | アドレス単位 |
|---|---|---|---|---|---|
| `OPNA` | ADPCM-B | `ADPCM-B` | すべて | チップのレジスタ経由 | bit (÷32) |
| `Y8950` | ADPCM-B | `ADPCM-B` | すべて | チップのレジスタ経由 | bit (÷32) |
| `OPL2EX` | ADPCM-B | `ADPCM-B` | `MSXGCA` (Y8960) | チップのレジスタ経由 (`Y8950` と同じ) | bit (÷32) |
| `OPNB` | ADPCM-A | `ADPCM-A` | `SPFM_TOWER` | 塔の YM2610 の装置の A2 側の書き込み口 | byte (256B アライン) |
| `OPNB` | ADPCM-B | `OPNB_ADPCM-B` | `SPFM_TOWER` | 塔の YM2610 の装置の A2 側の書き込み口 | byte (256B アライン) |

OPNB は ADPCM-A と ADPCM-B を両方持ち、1 つのスロットで両方を書く。`OPNB_ADPCM-B` は `ADPCM-B` とメモリのアドレッシング境界が異なるため、カタログ内で別エントリとして管理する。

### OPNB の構成例

```json
{
  "pcm_catalog": "samples/pcm_image_catalog.json",
  "interfaces": [
    { "type": "SPFM_TOWER", "port": "COM4" }
  ]
}
```

塔のスロット `2` (OPNB) に、カタログの `ADPCM-A` と `OPNB_ADPCM-B` のイメージを書く。スロット `0` (OPNA) には `ADPCM-B` を書く。

---

## `HWPlugin_Open` `params_json` フォーマット

プロファイルで定義されたスロットを `(type, 識別子, slot)` で特定する。

```json
{
  "type":        "RE1",
  "description": "RE1MB00GS",
  "slot":        0,
  "clock":       7987200,
  "pan":         0,
  "sample_rate": 44100
}
```

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `type` | string | **必須** | インターフェース種別 |
| `description` | string | 省略可 | デスクリプション照合 (最優先) |
| `serial` | string | 省略可 | シリアル番号照合 (次優先) |
| `port` | string | 省略可 | ポート名照合 (SPFM 系・MSXGCA) |
| `index` | number | 省略時 `0` | 上記なしのとき通し番号照合 |
| `slot` | number | **必須** | スロット番号 |
| `clock` | number | 省略時プロファイル値 | チップクロック上書き |
| `pan` | number | 省略時プロファイル値 | パノラマ上書き |
| `sample_rate` | number | 省略時 `44100` | 遅延補正用サンプルレート [Hz] |

---

## `HWPlugin_Enumerate` 返却フォーマット

インターフェース単位で返す。識別子フィールドはプロファイルの識別子に対応して付加される。

```json
[
  { "type": "RE1",        "description": "RE1MB00GS", "index": 0 },
  { "type": "RE4",        "description": "RE4-A",     "index": 0 },
  { "type": "SPFM_TOWER", "port":        "COM4",      "index": 0 },
  { "type": "SPFM_LIGHT", "port":        "COM6",      "index": 0 },
  { "type": "MSXGCA",     "port":        "COM5",      "index": 0 }
]
```

description / serial のどちらかが設定されていればそれを返す。未設定時は `index` のみ。
MSXGCA の `port` は、プロファイルで省略した場合も、見つけた MGA のポート名を返す。

---

## エラーコード

| コード | 値 | 説明 |
|---|---|---|
| `HW_OK` | `0` | 成功 |
| `HW_ERR_NOT_FOUND` | `-1` | 指定の `(type, 識別子, slot)` がプロファイルに存在しない |
| `HW_ERR_OPEN_FAILED` | `-2` | `HWPlugin_Init`: デバイスをオープンできない、または初期化済み。`HWPlugin_Open`: 未初期化、またはスロットが既にオープン済み |
| `HW_ERR_IO` | `-3` | I/O エラー。MSXGCA では、MGA が応答しない、スクリプトが失敗した、などでエラーの状態になった後の書き込みも含む |
| `HW_ERR_INVALID_ARG` | `-4` | `HWPlugin_Init`: プロファイルが見つからない、または内容が不正。`HWPlugin_Open`: `params_json` 不正 (`type`/`slot` 欠落、JSON 解析失敗等) |

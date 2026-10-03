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
          "slot":  0,
          "chip":  "OPNA",
          "clock": 7987200,
          "pan":   0
          // adpcm_type 省略時は chip="OPNA" から自動推定
          // → pcm_catalog の "ADPCM-B" エントリを OPNA 方式でロード
        }
      ]
    }
  ]
}
```

---

## トップレベルフィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `pcm_catalog` | string | 省略可 | PCM カタログファイル (`pcm_image_catalog.schema.json` 準拠) へのパス。プロファイルファイルからの相対パス、または絶対パス |
| `interfaces` | array | **必須** | インターフェース定義の配列 |

`pcm_catalog` を省略した場合、ADPCM を持つチップのスロットが定義されていても ADPCM 転送は一切行われない (エラーにはならない)。

---

## `interfaces[]` フィールド

### 共通フィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `type` | string | **必須** | `RE1` / `RE4` / `SPFM_TOWER` / `SPFM_LIGHT` |
| `description` | string | 省略可 | EEPROM デスクリプション文字列。**RE1/RE4 の推奨識別子** |
| `serial` | string | 省略可 | EEPROM シリアル番号。`description` 未指定時のフォールバック |
| `index` | number | 省略時自動採番 | 同種インターフェースの通し番号 |
| `slots` | array | **必須** | スロット定義の配列 |

### RE1/RE4 のインターフェース識別優先順

```
description が指定されている → openByDescription()
  ↓ なければ
serial が指定されている → openBySerial()
  ↓ なければ
index で識別 → openByIndex()
```

`description` は `ftdi_usb_open_desc` の前方一致でマッチする。複数の RE1/RE4 が接続されている場合はデスクリプションで区別するのが最も確実。デスクリプションの書き込みには **FT_Prog** (Windows) または **ftdi_eeprom** (Linux) を使用する。

### SPFM_TOWER / SPFM_LIGHT 固有フィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `port` | string | **必須** | COMポート名 (例: `"COM4"`, `"/dev/ttyUSB0"`) |

---

## `slots[]` フィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `slot` | number | **必須** | 物理スロット番号 (0–3) |
| `chip` | string | **必須** | チップ種別文字列 (`OPNA` / `OPM` / `OPL2` / `OPNB` / `Y8950` 等) |
| `clock` | number | 省略時 `0` | マスタークロック [Hz] |
| `pan` | number | 省略時 `0` | `0`=Stereo, `1`=L only, `2`=R only |
| `adpcm_type` | string | 省略可 | PCM カタログとの照合方式を明示指定する (下記「PCM カタログとの連携」を参照)。省略時は `chip` から自動推定 |

### SPFM Tower の slot 番号と CS ピンの対応

| `slot` | CS 状態 |
|---|---|
| `0` | CS1=0, CS2=1, CS3=1 (デバイス 1) |
| `1` | CS1=1, CS2=0, CS3=1 (デバイス 2) |
| `2` | CS1=1, CS2=1, CS3=0 (デバイス 3) |

---

## PCM カタログとの連携

ADPCM メモリを持つチップ (OPNA / Y8950 / OPNB / OPNBB) に対しては、
プロファイル読み込み時 (`HWPlugin_Init`) に、
`pcm_catalog` が指すカタログファイルからダンプイメージを検索して自動的に転送する。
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
  slots[].chip (+ 省略可 adpcm_type) ─────────────────┘
    → カタログキーと adpcm_type (ロード方式) を決定
```

カタログに該当キーが存在しないチップ/スロットの ADPCM ロードはスキップされる (エラーにならない)。ロード自体に失敗した場合も警告扱いで、インターフェースは引き続き使用可能。

### PCM カタログファイル (`pcm_catalog` が指すファイル) の形式

FITOM_X 本体が定義する `pcm_image_catalog.schema.json` に準拠する。FITOM_X 本体はこのファイルを解釈せず、hwif プラグイン (本ライブラリ) 側の管轄となる。

```jsonc
{
  "images": {
    "ADPCM-A":      "samples/ym2610b_adpcma.bin",   // OPNB/OPNBB の ADPCM-A
    "ADPCM-B":      "samples/opna_adpcmb.bin",       // OPNA / Y8950 の ADPCM-B
    "OPNB_ADPCM-B": "samples/ym2610b_adpcmb.bin"     // OPNB/OPNBB の ADPCM-B (アドレッシング境界が異なるため別イメージ)
  }
}
```

各値は生バイナリのメモリダンプイメージへのパス (カタログファイルからの相対パス、または絶対パス)。プログラム 0 として連続して書き込まれる。ファイルサイズ以外に制約はなく、チップごとの境界処理 (256Kbit / 1MB) はローダーが自動的に行う。

### `chip` / `adpcm_type` → カタログキー → ロード方式 の対応

| `chip` | `adpcm_type` | カタログキー | ロード方式 | アドレス単位 | 境界 |
|---|---|---|---|---|---|
| `OPNA` | 省略時 `OPNA` に自動推定 | `ADPCM-B` | チップ直接書き込み (レジスタ経由) | bit (÷32) | 256Kbit (32KB) ごと |
| `Y8950` | 省略時 `Y8950` に自動推定 | `ADPCM-B` | チップ直接書き込み (レジスタ経由) | bit (÷32) | 256Kbit (32KB) ごと |
| `OPNB` / `OPNBB` | `OPNB_A` (**要明示**) | `ADPCM-A` | SPFM コンテナ経由 (mode=1) | byte (256B アライン) | 1MB ごと |
| `OPNB` / `OPNBB` | `OPNB_B` (**要明示**) | `OPNB_ADPCM-B` | SPFM コンテナ経由 (mode=0) | byte (256B アライン) | なし |

OPNB/OPNBB は ADPCM-A (最大 6ch) と ADPCM-B (1ch) を独立して持つため、それぞれ別スロットとして定義し `adpcm_type` で明示的に使い分ける (自動推定では `OPNB_A` が選ばれる)。`OPNB_ADPCM-B` は `ADPCM-B` とメモリのアドレッシング境界が異なるため、カタログ内で別エントリとして管理する。

### OPNB の構成例

```json
{
  "pcm_catalog": "samples/pcm_image_catalog.json",
  "interfaces": [
    {
      "type": "SPFM_TOWER",
      "port": "COM4",
      "slots": [
        { "slot": 0, "chip": "OPNB", "clock": 8000000, "pan": 0, "adpcm_type": "OPNB_A" },
        { "slot": 1, "chip": "OPNB", "clock": 8000000, "pan": 0, "adpcm_type": "OPNB_B" }
      ]
    }
  ]
}
```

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
| `port` | string | 省略可 | ポート名照合 (SPFM 系) |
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
  { "type": "SPFM_LIGHT", "port":        "COM6",      "index": 0 }
]
```

description / serial のどちらかが設定されていればそれを返す。未設定時は `index` のみ。

---

## エラーコード

| コード | 値 | 説明 |
|---|---|---|
| `HW_OK` | `0` | 成功 |
| `HW_ERR_NOT_FOUND` | `-1` | 指定の `(type, 識別子, slot)` がプロファイルに存在しない |
| `HW_ERR_OPEN_FAILED` | `-2` | `HWPlugin_Init`: デバイスをオープンできない、または初期化済み。`HWPlugin_Open`: 未初期化、またはスロットが既にオープン済み |
| `HW_ERR_IO` | `-3` | I/O エラー |
| `HW_ERR_INVALID_ARG` | `-4` | `HWPlugin_Init`: プロファイルが見つからない、または内容が不正。`HWPlugin_Open`: `params_json` 不正 (`type`/`slot` 欠落、JSON 解析失敗等) |

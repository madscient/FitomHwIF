# FitomHwIF プロファイルリファレンス

---

## プロファイルファイルの配置

`fitom_hw.dll` / `libfitom_hw.so` は **`HWPlugin_Open` が初めて呼ばれた時点**で
以下の順でプロファイルを探す。

| 優先度 | 場所 |
|---|---|
| 1 | 環境変数 `FITOM_HW_PROFILE` で指定したパス |
| 2 | `fitom_hw.dll` と同じディレクトリの `fitom_hw_profile.json` |
| 3 | カレントディレクトリの `fitom_hw_profile.json` |

プロファイルが見つからない場合は `HWPlugin_Open` が `HW_ERR_OPEN_FAILED` を返す。
`HWPlugin_Enumerate` は空配列 `[]` を返す。

---

## プロファイル (`fitom_hw_profile.json`) フォーマット

```jsonc
{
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
          "pan":   0,
          "adpcm": {                // ADPCM 設定 (省略可)
            "type": "OPNA",
            "file": "pcm/opna_pcm.bin"
          }
        }
      ]
    }
  ]
}
```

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
| `adpcm` | object | 省略可 | ADPCM メモリロード設定 |

### SPFM Tower の slot 番号と CS ピンの対応

| `slot` | CS 状態 |
|---|---|
| `0` | CS1=0, CS2=1, CS3=1 (デバイス 1) |
| `1` | CS1=1, CS2=0, CS3=1 (デバイス 2) |
| `2` | CS1=1, CS2=1, CS3=0 (デバイス 3) |

---

## `adpcm` フィールド

ADPCM メモリを持つチップに対して、プロファイル読み込み時にダンプイメージを転送する設定。省略した場合は ADPCM 転送を行わない。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `type` | string | **必須** | ADPCMロード方式。下表参照 |
| `file` | string | **必須** | PCM ダンプイメージファイルのパス。プロファイルファイルからの相対パス、または絶対パス |

### `adpcm.type` の値

| 値 | 対象チップ | ロード方式 | アドレス単位 | 境界 |
|---|---|---|---|---|
| `"OPNA"` | YM2608 (OPNA) | チップ直接書き込み (レジスタ経由) | bit (÷32) | 256Kbit (32KB) ごと |
| `"Y8950"` | Y8950 (YM3801) | チップ直接書き込み (レジスタ経由) | bit (÷32) | 256Kbit (32KB) ごと |
| `"OPNB_A"` | YM2610 ADPCM-A | SPFM コンテナ経由 (mode=1) | byte (256B アライン) | 1MB ごと |
| `"OPNB_B"` | YM2610 ADPCM-B | SPFM コンテナ経由 (mode=0) | byte (256B アライン) | なし |

### ロードのタイミング

ADPCM データはコントローラのオープン直後 (`HWPlugin_Open` の初回呼び出し時の初期化フェーズ) に転送される。転送失敗は警告扱いでインターフェース自体は引き続き使用可能。

### ファイルフォーマット

各チップのメモリダンプイメージ（生バイナリ）を想定している。プログラム 0 として連続して書き込まれる。ファイルサイズ以外に制約はなく、チップの境界処理（256Kbit / 1MB）はローダーが自動的に行う。

### OPNB の構成例

YM2610 は ADPCM-A (最大 6ch) と ADPCM-B (1ch) を独立して持つ。それぞれ別スロットとして定義する。

```json
{
  "type": "SPFM_TOWER",
  "port": "COM4",
  "slots": [
    {
      "slot": 0, "chip": "OPNB", "clock": 8000000, "pan": 0,
      "adpcm": { "type": "OPNB_A", "file": "pcm/opnb_adpcma.bin" }
    },
    {
      "slot": 1, "chip": "OPNB", "clock": 8000000, "pan": 0,
      "adpcm": { "type": "OPNB_B", "file": "pcm/opnb_adpcmb.bin" }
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
| `HW_ERR_OPEN_FAILED` | `-2` | 初期化失敗、またはスロットが既にオープン済み |
| `HW_ERR_IO` | `-3` | I/O エラー |
| `HW_ERR_INVALID_ARG` | `-4` | `params_json` 不正 (`type`/`slot` 欠落、JSON 解析失敗等) |

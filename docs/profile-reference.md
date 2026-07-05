# FitomHwIF プロファイルリファレンス

---

## プロファイルファイルの配置

`fitom_hw.dll` / `libfitom_hw.so` はロード時に以下の順でプロファイルを探す。

| 優先度 | 場所 |
|---|---|
| 1 | 環境変数 `FITOM_HW_PROFILE` で指定したパス |
| 2 | `fitom_hw.dll` と同じディレクトリの `fitom_hw_profile.json` |
| 3 | カレントディレクトリの `fitom_hw_profile.json` |

プロファイルが見つからない場合は空構成（デバイスなし）として初期化される。
プロファイルは DLL ロード時に一度だけ読み込まれ、FITOM とのリンク中は変更が反映されない。

---

## フォーマット

```jsonc
{
  "interfaces": [       // 必須: 物理インターフェースの配列
    {
      "type":        "RE1",       // 必須: RE1 / RE4 / SPFM_TOWER / SPFM_LIGHT
      "serial":      "ABCD1234",  // RE1/RE4: シリアル番号
      "port":        "COM4",      // SPFM 系: COMポート名
      "index":       0,           // 同種インターフェースが複数ある場合の通し番号
      "sample_rate": 44100,       // 遅延キューのサンプルレート [Hz] (省略時 44100)
      "slots": [
        { "slot": 0, "chip": "OPN",  "clock": 3993600, "pan": 0 },
        { "slot": 1, "chip": "OPNA", "clock": 7987200, "pan": 0 }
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
| `type` | string | **必須** | インターフェース種別。`RE1` / `RE4` / `SPFM_TOWER` / `SPFM_LIGHT` |
| `index` | number | 省略時 `0`、出現順で自動採番 | 同種インターフェースが複数ある場合の通し番号。`HWPlugin_Open` の `index` フィールドと対応 |
| `sample_rate` | number | 省略時 `44100` | レイテンシ補正用のサンプルレート [Hz]。`HWPlugin_SetDelaySamples` で遅延が設定されたときにのみ影響する |
| `slots` | array | **必須** | スロット定義の配列 |

### RE1 固有フィールド

対象ハードウェア: RE1MB00GS / RE1EXT400 (FT245R, USB VID=0403 PID=6001)

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `serial` | string | 省略時 `index` で識別 | EEPROM に書き込まれたシリアル番号。複数台接続時の推奨 |

```json
{
  "type":   "RE1",
  "serial": "ABCD1234",
  "sample_rate": 44100,
  "slots": [
    { "slot": 0, "chip": "OPN",  "clock": 3993600, "pan": 0 },
    { "slot": 1, "chip": "OPNA", "clock": 7987200, "pan": 0 }
  ]
}
```

### RE4 固有フィールド

対象ハードウェア: RE4 (FT2232H, USB VID=0403 PID=6010)

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `serial` | string | 省略時 `index` で識別 | EEPROM に書き込まれたシリアル番号 |

```json
{
  "type":   "RE4",
  "serial": "EFGH5678",
  "sample_rate": 44100,
  "slots": [
    { "slot": 0, "chip": "OPM", "clock": 3579545, "pan": 0 }
  ]
}
```

### SPFM_TOWER 固有フィールド

対象ハードウェア: SPFM FM の塔 (通常版 625000 bps / 高速版 1500000 bps)  
ボーレートは 625000 → 1500000 の順で自動判別される。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `port` | string | **必須** | COMポート名 (Windows: `"COM4"`、Linux: `"/dev/ttyUSB0"`) |

`slot` 番号と SPFM の CS ピンの対応:

| `slot` | CS 状態 | 説明 |
|---|---|---|
| `0` | CS1=0, CS2=1, CS3=1 | デバイス 1 |
| `1` | CS1=1, CS2=0, CS3=1 | デバイス 2 |
| `2` | CS1=1, CS2=1, CS3=0 | デバイス 3 |

```json
{
  "type": "SPFM_TOWER",
  "port": "COM4",
  "sample_rate": 44100,
  "slots": [
    { "slot": 0, "chip": "OPM",  "clock": 3579545, "pan": 0 },
    { "slot": 1, "chip": "OPNA", "clock": 7987200, "pan": 0 }
  ]
}
```

### SPFM_LIGHT 固有フィールド

対象ハードウェア: SPFM Light FM の台 (1500000 bps)  
接続時に `"LT"` 応答でデバイスを確認し、自動リセットする。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `port` | string | **必須** | COMポート名 |

`slot` は `0` または `1`。

```json
{
  "type": "SPFM_LIGHT",
  "port": "COM6",
  "sample_rate": 44100,
  "slots": [
    { "slot": 0, "chip": "OPL2", "clock": 3579545, "pan": 1 },
    { "slot": 1, "chip": "SCC",  "clock": 3579545, "pan": 2 }
  ]
}
```

---

## `slots[]` フィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `slot` | number | **必須** | 物理スロット番号 (0–3)。インターフェース種別ごとの対応は上表参照 |
| `chip` | string | **必須** | 搭載チップの種別文字列。FITOM コアがパッチ解決に使用する。値は任意だが慣習的に `OPN` / `OPNA` / `OPM` / `OPL2` / `OPL3` / `SCC` 等を使う |
| `clock` | number | 省略時 `0` | チップのマスタークロック [Hz]。`0` は FITOM が別途管理 |
| `pan` | number | 省略時 `0` | パノラマ。`0`=Stereo、`1`=L only、`2`=R only |

---

## `HWPlugin_Open` `params_json` フォーマット

FITOM コアが `HWPlugin_Open()` を呼ぶときに渡す JSON。
プロファイルで定義されたスロットを `(type, serial/port, index, slot)` の組で特定する。

```json
{
  "type":   "RE1",
  "serial": "ABCD1234",
  "slot":   0,
  "pan":    0
}
```

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `type` | string | **必須** | インターフェース種別 |
| `serial` | string | 省略時 `index` で識別 | RE1/RE4: シリアル番号 |
| `port` | string | 省略時 `index` で識別 | SPFM 系: ポート名 |
| `index` | number | 省略時 `0` | `serial`/`port` 未指定時の通し番号 |
| `slot` | number | **必須** | スロット番号 |
| `pan` | number | 省略時プロファイル値 | パノラマ上書き。省略時はプロファイルの `pan` を引き継ぐ |

プロファイルに定義されていない `(type, serial/port/index, slot)` の組は `HW_ERR_NOT_FOUND` を返す。
既に `HWPlugin_Open` 済みのスロットを再オープンすると `HW_ERR_OPEN_FAILED` を返す。

---

## `HWPlugin_Enumerate` 返却フォーマット

プロファイルに定義された全スロットを配列で返す。
FitomEmuIF と同一の JSON 構造を踏襲し、各エントリにスロット・チップ情報を付加する。

```json
[
  { "type": "RE1",        "serial": "ABCD1234", "index": 0, "slot": 0, "chip": "OPN",  "clock": 3993600, "pan": 0 },
  { "type": "RE1",        "serial": "ABCD1234", "index": 0, "slot": 1, "chip": "OPNA", "clock": 7987200, "pan": 0 },
  { "type": "RE4",        "serial": "EFGH5678", "index": 0, "slot": 0, "chip": "OPM",  "clock": 3579545, "pan": 0 },
  { "type": "SPFM_TOWER", "port":   "COM4",     "index": 0, "slot": 0, "chip": "OPM",  "clock": 3579545, "pan": 0 },
  { "type": "SPFM_TOWER", "port":   "COM4",     "index": 0, "slot": 1, "chip": "OPNA", "clock": 7987200, "pan": 0 },
  { "type": "SPFM_LIGHT", "port":   "COM6",     "index": 0, "slot": 0, "chip": "OPL2", "clock": 3579545, "pan": 1 },
  { "type": "SPFM_LIGHT", "port":   "COM6",     "index": 0, "slot": 1, "chip": "SCC",  "clock": 3579545, "pan": 2 }
]
```

FitomEmuIF の `FMHWIF` エントリとの対比:

| フィールド | FitomHwIF | FitomEmuIF |
|---|---|---|
| `type` | `RE1` / `RE4` / `SPFM_TOWER` / `SPFM_LIGHT` | `FMHWIF` 固定 |
| 識別子 | `serial` (RE系) または `port` (SPFM系) | `engine` (DLL名) |
| スロット | `slot` (物理スロット番号) | `index` (同種チップ通し番号) |
| チップ情報 | `chip` / `clock` / `pan` | `chip` / (clockは別途) |

---

## 同種インターフェース複数台の例

```json
{
  "interfaces": [
    {
      "type":   "SPFM_LIGHT",
      "port":   "COM6",
      "index":  0,
      "slots":  [{ "slot": 0, "chip": "OPL2", "clock": 3579545, "pan": 0 }]
    },
    {
      "type":   "SPFM_LIGHT",
      "port":   "COM7",
      "index":  1,
      "slots":  [{ "slot": 0, "chip": "OPL3", "clock": 14318181, "pan": 0 }]
    }
  ]
}
```

この場合 `HWPlugin_Open` では以下のように区別する:

```json
{ "type": "SPFM_LIGHT", "port": "COM6", "slot": 0 }  // 1台目の OPL2
{ "type": "SPFM_LIGHT", "port": "COM7", "slot": 0 }  // 2台目の OPL3
```

ポートを指定しない場合は `index` で区別する:

```json
{ "type": "SPFM_LIGHT", "index": 0, "slot": 0 }  // 1台目
{ "type": "SPFM_LIGHT", "index": 1, "slot": 0 }  // 2台目
```

---

## エラーコード

| コード | 値 | 説明 |
|---|---|---|
| `HW_OK` | `0` | 成功 |
| `HW_ERR_NOT_FOUND` | `-1` | 指定した `(type, serial/port/index, slot)` がプロファイルに存在しない |
| `HW_ERR_OPEN_FAILED` | `-2` | デバイスのオープン失敗、またはスロットが既にオープン済み |
| `HW_ERR_IO` | `-3` | I/O エラー |
| `HW_ERR_INVALID_ARG` | `-4` | `params_json` が不正（必須フィールド欠落、JSON 解析失敗等）|

---

## レイテンシ同期

FitomHwIF は物理チップ（即時デバイス）のため `HWPlugin_GetLatencySamples()` は常に `0` を返す。

FitomEmuIF（FM エンジン内蔵 hwif）と混在する場合、FITOM コアが最大レイテンシを算出して `HWPlugin_SetDelaySamples()` で通知する。この値が `0` より大きい場合、`HWPlugin_Write()` はキューに積まれ、wall-clock から推算した累積サンプル位置が遅延量に達した時点で実際の USB 転送が行われる。サンプルレートはプロファイルの `sample_rate` フィールドで設定する。

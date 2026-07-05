# FitomHwIF プロファイルリファレンス

`HWPlugin_Open()` に渡す `params_json` および FITOM_X プロファイルの
`devices` セクションにおける HW デバイス設定の仕様。

---

## `params_json` フォーマット

`HWPlugin_Open()` の第一引数に渡す JSON オブジェクト。

### 共通フィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `type` | string | **必須** | デバイス種別。`RE1` / `RE4` / `SPFM_TOWER` / `SPFM_LIGHT` |
| `slot` | number | 省略時 `0` | チップのスロット番号。SPFM 系の CS 番号に相当 |
| `clock` | number | 省略時 `0` | チップのマスタークロック [Hz]。`0` は呼び出し元が別途管理 |
| `pan` | number | 省略時 `0` | パノラマ。`0`=Stereo、`1`=L only、`2`=R only |
| `sample_rate` | number | 省略時 `44100` | レイテンシ同期に使用するサンプルレート [Hz] |

### RE1 固有フィールド

`type` = `"RE1"` の場合。対象: RE1MB00GS / RE1EXT400 (FT245R)。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `serial` | string | 省略時 `index` で識別 | FT245R の EEPROM シリアル番号。複数台接続時の推奨 |
| `index` | number | 省略時 `0` | `serial` 未指定時の接続順インデックス (USB 認識順、0始まり) |

```json
{
  "type":        "RE1",
  "serial":      "ABCD1234",
  "slot":        0,
  "clock":       3579545,
  "pan":         0,
  "sample_rate": 44100
}
```

### RE4 固有フィールド

`type` = `"RE4"` の場合。対象: RE4 (FT2232H)。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `serial` | string | 省略時 `index` で識別 | FT2232H の EEPROM シリアル番号 |
| `index` | number | 省略時 `0` | `serial` 未指定時の接続順インデックス |

```json
{
  "type":        "RE4",
  "serial":      "EFGH5678",
  "slot":        0,
  "clock":       7987200,
  "pan":         0,
  "sample_rate": 44100
}
```

### SPFM_TOWER 固有フィールド

`type` = `"SPFM_TOWER"` の場合。対象: SPFM FM の塔 (通常版 / 高速版)。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `port` | string | **必須** | COMポート名 (Windows: `"COM3"`、Linux: `"/dev/ttyUSB0"`) |

`slot` は CS 番号に対応する。内部では以下の定数に変換される。

| `slot` 値 | 内部定数 | CS ピン |
|---|---|---|
| `0` | `SPFM_TOWER_DEVICE1` = `0x60` | CS1=0, CS2=1, CS3=1 |
| `1` | `SPFM_TOWER_DEVICE2` = `0x50` | CS1=1, CS2=0, CS3=1 |
| `2` | `SPFM_TOWER_DEVICE3` = `0x30` | CS1=1, CS2=1, CS3=0 |

```json
{
  "type":        "SPFM_TOWER",
  "port":        "COM4",
  "slot":        0,
  "clock":       7987200,
  "pan":         0,
  "sample_rate": 44100
}
```

### SPFM_LIGHT 固有フィールド

`type` = `"SPFM_LIGHT"` の場合。対象: SPFM Light FM の台。

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `port` | string | **必須** | COMポート名 (Windows: `"COM6"`、Linux: `"/dev/ttyUSB1"`) |

`slot` はスロット番号 `0` または `1`。

```json
{
  "type":        "SPFM_LIGHT",
  "port":        "COM6",
  "slot":        0,
  "clock":       3579545,
  "pan":         0,
  "sample_rate": 44100
}
```

---

## デバイスの識別方法

FT245R (RE1) と FT2232H (RE4) は PID が異なるため異種デバイスは自動的に区別される。同種デバイスを複数台接続する場合は以下のいずれかで識別する。

| 方法 | `params_json` | 安定性 | 備考 |
|---|---|---|---|
| シリアル番号 | `"serial": "ABCD1234"` | ◎ | EEPROM への書き込みが必要 |
| インデックス | `"index": 0` | △ | USB 接続順依存。抜き差しで変わる |

シリアル番号は Windows では **FT_Prog** (FTDI 公式ツール)、Linux では `ftdi_eeprom` コマンドで確認・書き込みができる。`hw::ftdiEnumerate()` でも一覧表示できる。

---

## FITOM_X プロファイル記述例

FITOM_X の `*.profile.json` の `devices` セクションに HW デバイスを記述する。

```json
{
  "devices": [
    {
      "if":    "HW",
      "label": "OPNA (RE1MB)",
      "type":  "RE1",
      "serial": "ABCD1234",
      "slot":   0,
      "clock":  7987200,
      "pan":    0
    },
    {
      "if":    "HW",
      "label": "OPM (SPFM Tower)",
      "type":  "SPFM_TOWER",
      "port":  "COM4",
      "slot":  0,
      "clock": 4000000,
      "pan":   0
    },
    {
      "if":    "HW",
      "label": "OPL2 (SPFM Light)",
      "type":  "SPFM_LIGHT",
      "port":  "COM6",
      "slot":  0,
      "clock": 3579545,
      "pan":   0
    }
  ]
}
```

---

## アドレス変換規則

`HWPlugin_Write(handle, addr, data)` の `addr` は 16bit で渡される。

```
addr 上位 8bit (addr >> 8)   → a_high
addr 下位 8bit (addr & 0xFF) → チップレジスタアドレス
```

これは FITOM コアの `IPort::write()` と同じ慣習。2 ポートチップ (OPNA / OPN2 / OPL3) では `addr >= 0x100` が自動的に `a_high = 1` に変換されてポート 1 アクセスになる。

各コントローラでの `a_high` の解釈:

| コントローラ | `a_high` の意味 |
|---|---|
| RE1Controller | 使用しない (無視) |
| RE4Controller | 使用しない (無視) |
| SPFMTower | bit0=A1, bit1=A2 |
| SPFMLight | bit1=A1, bit2=A2, bit3=A3 (bit0=A0 は強制 0) |

---

## エラーコード

| コード | 値 | 説明 |
|---|---|---|
| `HW_OK` | `0` | 成功 |
| `HW_ERR_NOT_FOUND` | `-1` | 指定デバイスが見つからない |
| `HW_ERR_OPEN_FAILED` | `-2` | デバイスのオープンに失敗 |
| `HW_ERR_IO` | `-3` | I/O エラー (書き込み中断等) |
| `HW_ERR_INVALID_ARG` | `-4` | 引数不正 (`type` 不明、JSON 解析失敗、`port` 未指定等) |

---

## レイテンシ同期

物理チップと FM エンジン内蔵 hwif (`fitom_fmhwif`) を混在使用する場合、FITOM コアが以下の手順で発音タイミングを揃える。

1. 全デバイスの `HWPlugin_GetLatencySamples()` を収集 → 最大値を基準レイテンシに決定
2. 全デバイスに `HWPlugin_SetDelaySamples(max_latency)` を設定

物理チップ (`fitom_hw`) は `GetLatencySamples()` = `0` を返す。`SetDelaySamples(delay)` で遅延量を設定すると、以降の `HWPlugin_Write()` はキューに積まれ、wall-clock から推算した累積サンプル位置が `delay_samples` 進んだ時点で実際の USB 転送が行われる。

単一デバイス構成では `delay_samples = 0` のまま (遅延なし) で使用できる。

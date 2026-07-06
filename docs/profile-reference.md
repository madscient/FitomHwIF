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

DLL ロード時には初期化を行わない。プロファイルが見つからない場合、または読み込みに失敗した場合は
`HWPlugin_Open` が `HW_ERR_OPEN_FAILED` を返す。`HWPlugin_Enumerate` は空配列 `[]` を返す。
初期化成功後はリンク中にプロファイルを変更しても反映されない。

---

## プロファイル (`fitom_hw_profile.json`) フォーマット

```jsonc
{
  "interfaces": [       // 必須: 物理インターフェースの配列
    {
      "type":   "RE1",       // 必須: RE1 / RE4 / SPFM_TOWER / SPFM_LIGHT
      "serial": "ABCD1234",  // RE1/RE4: シリアル番号
      "index":  0,           // 省略可: 同種インターフェースが複数ある場合の番号
      "slots": [
        { "slot": 0, "chip": "OPN",  "clock": 3993600, "pan": 0 },
        { "slot": 1, "chip": "OPNA", "clock": 7987200, "pan": 0 }
      ]
    }
  ]
}
```

プロファイルには「何がどこに接続されているか」だけを定義する。
`sample_rate` 等の動作パラメータは `HWPlugin_Open` の `params_json` で渡す。

---

## `interfaces[]` フィールド

### 共通フィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `type` | string | **必須** | `RE1` / `RE4` / `SPFM_TOWER` / `SPFM_LIGHT` |
| `index` | number | 省略時は出現順で自動採番 | 同種インターフェースが複数ある場合の通し番号 |
| `slots` | array | **必須** | スロット定義の配列 |

### RE1 固有フィールド

対象: RE1MB00GS / RE1EXT400 (FT245R, VID=0x0403 PID=0x6001)

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `serial` | string | 省略時 `index` で識別 | EEPROM シリアル番号。複数台接続時の推奨 |

### RE4 固有フィールド

対象: RE4 (FT2232H, VID=0x0403 PID=0x6010)

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `serial` | string | 省略時 `index` で識別 | EEPROM シリアル番号 |

### SPFM_TOWER 固有フィールド

対象: SPFM FM の塔 (625000 / 1500000 bps 自動判別)

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `port` | string | **必須** | COMポート名 (例: `"COM4"`, `"/dev/ttyUSB0"`) |

`slot` 番号と SPFM CS ピンの対応:

| `slot` | CS 状態 |
|---|---|
| `0` | CS1=0, CS2=1, CS3=1 (デバイス 1) |
| `1` | CS1=1, CS2=0, CS3=1 (デバイス 2) |
| `2` | CS1=1, CS2=1, CS3=0 (デバイス 3) |

### SPFM_LIGHT 固有フィールド

対象: SPFM Light FM の台 (1500000 bps)

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `port` | string | **必須** | COMポート名 |

`slot` は `0` または `1`。

---

## `slots[]` フィールド

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `slot` | number | **必須** | 物理スロット番号 (0–3) |
| `chip` | string | **必須** | 搭載チップの種別文字列 (`OPN` / `OPNA` / `OPM` / `OPL2` / `OPL3` / `SCC` 等) |
| `clock` | number | 省略時 `0` | チップのマスタークロック [Hz]。`0` は FITOM が別途管理 |
| `pan` | number | 省略時 `0` | デフォルトパノラマ。`0`=Stereo, `1`=L only, `2`=R only |

---

## `HWPlugin_Open` `params_json` フォーマット

プロファイルで定義されたスロットを `(type, serial/port/index, slot)` の組で特定する。
スロットの動作パラメータ（`sample_rate` 等）はここで渡す。

```json
{
  "type":        "RE1",
  "serial":      "ABCD1234",
  "slot":        0,
  "clock":       3993600,
  "pan":         0,
  "sample_rate": 44100
}
```

| フィールド | 型 | 省略 | 説明 |
|---|---|---|---|
| `type` | string | **必須** | インターフェース種別 |
| `serial` | string | 省略時 `index` で識別 | RE1/RE4: シリアル番号 |
| `port` | string | 省略時 `index` で識別 | SPFM 系: ポート名 |
| `index` | number | 省略時 `0` | `serial`/`port` 未指定時の通し番号 |
| `slot` | number | **必須** | スロット番号 |
| `clock` | number | 省略時プロファイル値 | チップクロック Hz の上書き |
| `pan` | number | 省略時プロファイル値 | パノラマの上書き |
| `sample_rate` | number | 省略時 `44100` | レイテンシ補正用サンプルレート [Hz]。`SetDelaySamples` で遅延が設定されたときに使用 |

プロファイルに存在しない `(type, serial/port/index, slot)` の組は `HW_ERR_NOT_FOUND`。
既に `HWPlugin_Open` 済みのスロットを再オープンすると `HW_ERR_OPEN_FAILED`。

---

## `HWPlugin_Enumerate` 返却フォーマット

仕様書フォーマット準拠。インターフェース単位で返す（スロット詳細は含めない）。
未初期化・初期化失敗時は空配列 `[]` を返す。

```json
[
  { "type": "RE1",        "serial": "ABCD1234", "index": 0 },
  { "type": "RE4",        "serial": "EFGH5678", "index": 0 },
  { "type": "SPFM_TOWER", "port":   "COM4",     "index": 0 },
  { "type": "SPFM_LIGHT", "port":   "COM6",     "index": 0 }
]
```

スロット詳細（`chip` / `clock` / `pan`）は `HWPlugin_Open` 後に
`HWPlugin_GetClock` / `HWPlugin_GetPanpot` で取得できる。

---

## 初期化状態と関数の動作

| 状態 | `GetName` | `Enumerate` | `Open` | `Write` / `Reset` | `IsOpen` 等 |
|---|---|---|---|---|---|
| 未初期化 | ✅ `"FitomHwIF"` | ✅ `[]` | ⚡ 初期化を試みる | ❌ `HW_ERR_INVALID_ARG` (null handle) | ✅ `false` / `0` |
| 初期化成功 | ✅ | ✅ デバイス一覧 | ✅ | ✅ | ✅ |
| 初期化失敗 | ✅ | ✅ `[]` | ❌ `HW_ERR_OPEN_FAILED` | ❌ | ✅ |

---

## エラーコード

| コード | 値 | 説明 |
|---|---|---|
| `HW_OK` | `0` | 成功 |
| `HW_ERR_NOT_FOUND` | `-1` | 指定の `(type, serial/port/index, slot)` がプロファイルに存在しない |
| `HW_ERR_OPEN_FAILED` | `-2` | 初期化失敗、またはスロットが既にオープン済み |
| `HW_ERR_IO` | `-3` | I/O エラー |
| `HW_ERR_INVALID_ARG` | `-4` | `params_json` 不正、`null` ハンドル |

---

## レイテンシ同期

`HWPlugin_GetLatencySamples()` は常に `0` を返す（物理チップは即時デバイス）。

`HWPlugin_SetDelaySamples(handle, delay)` で遅延量（サンプル数）を設定すると、
以降の `HWPlugin_Write()` はキューに積まれ、wall-clock から推算した累積サンプル位置が
`delay_samples` 進んだ時点で USB 転送が実行される。`delay_samples == 0` は即時送出。

wall-clock → サンプル位置の変換に使うサンプルレートは `HWPlugin_Open` の `params_json` の
`"sample_rate"` フィールドで指定する（省略時 44100 Hz）。

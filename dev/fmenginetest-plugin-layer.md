# FMEngineTest に IHWPlugin の層を足す計画

この文書は、`../FMEngineTest` に IHWPlugin の DLL を読んで鳴らす層を足す作業の、出発点の計画を持つ。
読者は、FMEngineTest で作業する次のクロコと開発者。

- 出所：利用者との 2026-11-05 のチャット（FitomHwIF の MSXGCA 対応の作業中。FitomHwIF `36bfc7f` の時点）
- 作業は FMEngineTest のリポジトリで行う。FMEngineTest の `CLAUDE.md` の約束に従い、決めたことと経緯は
  FMEngineTest の `docs/CHANGELOG.md` に書く。この文書はそこへ移すまでの置き場で、移したら役目を終える
- 下の「読んで分かったこと」は、書いてある版を読んだ範囲のもので、網羅ではない。着手の前に各リポジトリの
  HEAD を見て、変わっていないかを確かめる

## 確度

- **確認済み** — 動かして確かめた
- **未検証** — ソースや文書を読んで分かったことで、動かしてはいない
- **推測** — 根拠を一行添える

この文書の「読んで分かったこと」は、断りの無い限り**未検証**（読んだだけ）。

## 目的

同じパッチを、FITOM_X と同じ経路（IHWPlugin）で、エミュレータと実機の両方で鳴らし分けて比べる。

- エミュレータ：FMEngineTest → IHWPlugin → FitomEmuIF → FmEngineApi のエンジン
- 実機：FMEngineTest → IHWPlugin → FitomHwIF → MSXGCA（MGA）→ 実チップ

## 決まったこと（利用者の決定）

- **FMEngineTest の側に IHWPlugin の層を作る。**
- **見送った案**：FitomHwIF に、FmEngineApi を実装して中で IHWPlugin を叩く中間の DLL を作る案。理由は次のとおり
  - FITOM_X から見ると、FitomHwIF・FitomEmuIF・FitomSf2IF は同じ層に並ぶ。FMEngineTest は FitomEmuIF の代わりに
    なるものなので、層は FMEngineTest の側に置くのが筋（利用者）
  - 中間の DLL は、FITOM_X が通らない経路を一枚挟んだ所を試すことになる
  - 実機は音を返せないので、中間の DLL は `FmEngine_Generate` で無音を返すことになり、FmEngineApi の約束に反する。
    IHWPlugin の層なら、`HWPlugin_InitOffline` / `HWPlugin_Render` をエクスポートしているかどうかで、
    オフライン描画ができるかを判断できる

## 利用者から聞いたこと

- SCC+ のパッチの形式は SCC とまったく同じ。違うのは、レジスタの番地と、5ch の波形が独立している点だけ。
  FITOM_X 本体は両方に対応しているはず
- FitomHwIF は、どのインターフェースでも実機で試験したことが無く、FITOM_X 本体と接続した実績も無い。
  実機で動かないときは、FitomHwIF の既存の部分も疑う（FitomHwIF の `dev/plan.md` の「試験のときに疑う範囲」）

## 読んで分かったこと

### FMEngineTest（`ca502c5`）

- `src/main.cpp`（993 行）の流れ：`loadApi` で FmEngineApi の DLL を開く → `addChipsFromFile` がパッチの
  `chips`（チップ名をキーにしたオブジェクト）ごとに `FmEngine_AddChip`・`FmEngine_SetGain`・外部メモリ
  （ROM ファイル）の `FmEngine_SetMemory` を呼ぶ → `playChipsFromFile` が `init`・`key_on`・`key_off` を
  `FmEngine_Write(chip_id, reg, val, port)` で書く
- 音の長さは、本体のスレッドが `sleepMs(note_ms)` / `sleepMs(rest_ms)` で刻む。音は RtAudio のコールバックで
  `FmEngine_Generate` を呼んで出す
- `output_wav` のあるテストスイートのエントリは、`renderToWav` でオフライン描画する
- テストスイートのエントリの欄は `engine`・`sample_rate`・`device`・`patches`・`output_wav`（`docs/patch-format.md`）
- `src/patches/scc.json` は emu2212 の `SCC_writeReg` の番号で書かれている（ファイルの注記：0x00-0x9F 波形、
  0xC0-0xC9 周波数、0xD0-0xD4 音量、0xE1 有効）

### IHWPlugin（FITOM_X `faaf183` の `plugin_sdk/include/fitom/IHWPlugin.h`。FitomHwIF と FitomEmuIF が同じ版を写している）

- `HWPlugin_Init(profile_path)` → `HWPlugin_Open(params_json, &handle)` → `HWPlugin_Write(handle, addr, data)` →
  `HWPlugin_Close` → `HWPlugin_Shutdown`（任意）
- `addr` の上位 8bit がポート番号、下位 8bit がレジスタ番号。`FmEngine_Write` の `port` と `reg` を
  `port << 8 | reg` に詰めれば対応する
- オフライン描画は `HWPlugin_InitOffline(profile_path, sample_rate)` と `HWPlugin_Render(out, frames)` の
  組の任意関数。片方だけのエクスポートは FITOM がロードに失敗させる
- `FmEngine_SetGain` に当たるものは無い（部位ごとのゲインの任意関数はある）。外部メモリ（ROM）を渡す関数も無く、
  ADPCM などはプラグインが自分のプロファイルから読む

### 各プラグインの開き方

| プラグイン（読んだ版） | `params_json` の例 | オフライン描画 | 音の出し方 |
|---|---|---|---|
| FitomEmuIF（`3d16a0f`） | `{"type":"FMHWIF","engine":"YMEngine","chip":"OPM","index":0,"pan":0}` | あり | プラグインが自分で RtAudio に出す |
| FitomHwIF（`36bfc7f`） | `{"type":"MSXGCA","port":"COM5","slot":0}` | なし | 実チップ。書き込みは貯めてから送るので、届くのは数 ms 後 |
| FitomSf2IF（`ae15e91`） | — | — | `HWPlugin_WriteBlock` で生の MIDI バイト列を受け取る |

- FitomSf2IF はレジスタを書くパッチに乗らない。今回の範囲の外とみなした（推測：README の「生MIDIバイト列を
  受け取るだけ」から。範囲に入れるかは利用者に聞く）
- `params_json` の欄はプラグインごとに違う。テストスイートには、チップごとの開き方をそのまま書ける欄が要る
- FitomHwIF の `HWPlugin_Init` は、初期化済みの状態で呼ぶと `HW_ERR_OPEN_FAILED` を返す。失敗した後なら
  呼び直せる。`HWPlugin_Shutdown` で MSXGCA の送受信を止め、スロットの電源を切る

### SCC の番号

- 今の DSAemuEngine（`46c2fbe`）は、SCC を `0x9800 + reg`、SCC+（チップ名 `SCCP`）を `0xB800 + reg` で書く
  （`src/DSAemuEngine.cpp` の `FmEngine_Write`）。実チップの配置で、FITOM_X の `CSCC`（`core/src/PSG_new.cpp`）と
  FitomHwIF の MSXGCA と同じ
- FMEngineTest の `engines/DSAemuEngine` にある写しは古い（`1d11be7`）。SCC を `0xC000 + reg` で書き、SCC+ を持たない。
  `scc.json` の番号はこちらに合っている
- このため、**`scc.json` は今のエンジンに対して古くなっている**見込み。IHWPlugin の層を通して比べるなら、
  実チップの配置で書いた SCC と SCC+ のパッチが要る

## 計画（今書ける範囲）

順番は目安。外に出る値（テストスイートの欄の名前、CLI のオプション）は、決める前に利用者に聞く。

1. **本体の抽象**：FmEngineApi の経路と IHWPlugin の経路を切り替えられるようにする。FmEngineApi の経路の振る舞いは変えない
2. **テストスイートの欄**：プラグインの DLL、プロファイルのパス、チップごとの `params_json` を書く欄を足す
   （名前と形は未定。`docs/patch-format.md` を同じコミットで直す）
3. **リアルタイム再生**：IHWPlugin の経路では、FMEngineTest は RtAudio を開かない（推測：FitomEmuIF は自分で音を
   出し、FitomHwIF は実チップなので、FMEngineTest が開くと二重になるか無音の流れになる）。音の長さは今の `sleepMs` のまま。
   終わりに `HWPlugin_Close` の前で、書き込みが届くまで待つ（FitomHwIF は数 ms 遅れて届く）
4. **`output_wav`**：プラグインが `HWPlugin_InitOffline` と `HWPlugin_Render` をエクスポートしているときだけ、
   それで描画する。無ければ、無音の WAV を作らずに、そのエントリを理由を添えて飛ばす
5. **寿命**：DLL を読んだら `HWPlugin_Init` を一度、終わりに `HWPlugin_Shutdown`（あれば）を呼んでから DLL を閉じる
6. **IHWPlugin.h の写し**：FITOM_X の特定のコミットからバイト単位で写し、出所を記録する（FitomHwIF の `CLAUDE.md` の
   手順：`git show <rev>:<path>` を bash でリダイレクトし、`git hash-object` で一致を見る）
7. **SCC と SCC+ のパッチ**：実チップの配置で書く。今の `scc.json` をどうするか（直すか、古いエンジン用に残すか）は利用者に聞く
8. **試験**：呼び出しを記録するだけの IHWPlugin の偽の DLL を作って、層を確かめる（FMEngineTest の `CLAUDE.md` の
   「実装したエンジンがまだ無い API を確かめるとき」と同じ考え方）。エクスポートを欠いた変種
   （`HWPlugin_Render` だけ無い、など）も作り、落ちるべきものが落ちることを見る

## 未決事項（利用者に聞く）

- テストスイートの欄の名前と形。FmEngineApi のエントリと IHWPlugin のエントリを 1 つのスイートに混ぜられるか
- FitomSf2IF を範囲に入れるか
- 今の `scc.json` と、`engines/` の古い写しの扱い
- 実機と比べる手段。耳で聴くか、ライン出力を録音して数字で比べるか。録音と比較の道具は `../openMSX_Y8960` の
  `doc/fork/y8960/level/` にある（MGA から鳴らしてライン出力を録った実績がある）

## 実機を使うときの注意

FitomHwIF の `CLAUDE.md` の「実機 (MGA)」の節に従う。要点：

- 実機で走らせる前・ポートに何かを送る前に、利用者に一声かける
- MGA に break を送らない
- 自動の試験で使うプロファイルには、MSXGCA の `port` を必ず書く。省くと、本物の MGA を探して電源を入れにいく
- MGA と実物のカートリッジは、利用者の 2 台のマシンのうち片方にだけある

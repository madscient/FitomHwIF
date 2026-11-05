# 作業計画と経緯

この文書は、作業の計画、決めたこと（理由と前提）、見送った案、未決事項、経緯を持つ。
読者は、このリポジトリで作業する開発者と AI。経緯はこの文書にだけ書く。

## 確度

事実の主張には確度を添える。

- **確認済み** — 動かして確かめた。何で確かめたかを添える
- **未検証** — ソースや文書を読んで分かったことや、作ったが動かしていないもの
- **推測** — 根拠を一行添える

---

## 試験のときに疑う範囲（プラグイン全体）

**このプラグインは、どのインターフェースでも実機をつないで試験したことが無く、FITOM_X 本体と接続した実績も無い**
（利用者の情報、2026-11-05）。MSXGCA の改修より前からある部分も、動くことを確かめていない。実機や FITOM_X で
試して動かないときは、今回足した部分だけでなく、既存の部分も同じ重さで疑う。

確かめたことの範囲：

- 変更前のコードが組めること（確認済み：2026-11-05、VS2026 の Release）
- FITOM_X のローダーが探すシンボルが DLL に揃っていること（`CLAUDE.md` の TODO の記述。このセッションでは確かめていない）
- 試験は、MSXGCA の部分（偽の MGA を相手）と、プロファイルの不備で `HWPlugin_Init` が失敗することだけを見ている。
  RE1・RE4・SPFM 系のコントローラ、`HWPlugin_Open` から `HWPlugin_Write` までの経路、遅延送出のキュー、ADPCM の転送は、
  試験が無い

既存の部分で、コードを読んで気づいた未確認の候補（どれも動かして確かめていない）：

- `loadAdpcmDelta`（`include/AdpcmLoader.hpp`）は `a_high` を常に 0 で書く。OPNA の ADPCM のレジスタはポート 2 側にあるので、
  OPNA では FM・SSG のレジスタに書かれる見込み。MSXGCA の Makoto もこれに当たる
- `HWPlugin_Reset` は `InterfaceInstance::mtx` を取らずに `ctrl->reset` を呼ぶ。RE1・RE4・SPFM 系では、遅延送出のスレッドの
  `ctrl->write` と並ぶことがある（MSXGCA のコントローラは内部で排他を取る）
- `HWPlugin_GetLatencySamples` は常に 0 を返す。実機までの遅れ（USB の往復など）を FITOM に伝えていない
- `fitom_hw_profile.example.json` の RE1 の例で、`"pan": 0` の後ろにカンマが無く、JSON として読めない。写して使うと
  `HWPlugin_Init` が `HW_ERR_INVALID_ARG` を返す

切り分けの手がかり：同じ症状が RE1・SPFM など MSXGCA 以外のインターフェースでも出るなら、既存の部分から見る。
MSXGCA だけで出るなら、`dev/plan.md` の MSXGCA の「決めたこと」の前提（特に 5 と 6）から見る。

---

## MSXGCA（MSXPLAYer Game Cartridge Adapter）対応

### 目的

MSXGCA（以下 MGA。ハードの作者の文書と兄弟のツールはこの略を使う）に MSX 用の音源カートリッジを挿し、
FITOM_X の実音源チップとして使えるようにする。

出所：利用者の依頼（2026-11-05 のチャット）。対象に挙がったカートリッジは FM-PAC、FS-CA1、MoonSound、Y8960、
Makoto、SFG-01/05 とそれらの互換機。続く指示で SCC と SCC+（SNATCHER のサウンドカートリッジ）が加わった。

### 参照した資料

どれも読むだけで、書かない。

- MGA のファームとコマンド仕様書：[`v9938/MSXPLAYer_GameAdapter`](https://github.com/v9938/MSXPLAYer_GameAdapter)
  の `bb58f7b`（ファーム 260927）。`com_command.md`、`FIRMWARE/main.c`、`FIRMWARE/slot_bus_b2.c`
- `../mgadump` の `7734878`：`doc/porting-notes.md`（MGA を PC から操作する作法）
- `../y8960upd_gca` の `b4efaf2`：`doc/spec.md` の 6 章（MGA の実機で確かめたこと）、`src/serial/`、
  `src/mga/`、`test/fake/`（移植の元。同じ作者の MIT）
- `../openMSX_Y8960` の `d95107199`：各カートリッジのレジスタの配置（`src/sound/MSXFmPac.cc`、
  `MSXYamahaSFG.cc`、`MSXMakoto.cc`、`MSXMoonSound.cc`、`MSXSCCPlusCart.cc`、`share/extensions/*.xml`）
- `../FITOM_X` の `0dff97b`：`IHWPlugin.h` と `IPort.h` のアドレスの約束、`CFITOM.h` の OPL4 の AWM 部の配置、
  `PSG_new.cpp` の `CSCC` のレジスタの位置

### 決めたこと

1. **インターフェースの `type` は `"MSXGCA"`**（利用者の決定）
2. **プロファイルではカートリッジを製品名で指定する。** 製品名と音源チップの配置を結び付ける中間の設定ファイルを
   JSON で作り、既知のものをプリセットとしてそこに書いておく（利用者の決定）。互換機は利用者がこのファイルに
   書き足す
3. **最初の範囲**：FM-PAC、FS-CA1（ADPCM の RAM への転送を含む）、SFG-01/05、Makoto、MoonSound の FM 部と、
   SCC・SCC+（利用者の決定）。Y8960 と MoonSound の波形メモリへの転送は次の段に回す。前提：Y8960 は拡張レジスタの
   割り当てを FITOM_X の OPLLEX・OPL2EX とすり合わせる必要があり、それが済むまで配置の表を書けないこと
4. **実機での試験は、MGA と実物のあるもう一方のマシンで行う**（利用者の指示）。このマシンでは、ファームの
   振る舞いを写した偽の MGA で試験する
5. **書き込みはスクリプトモードでまとめて送る。** FITOM の書き込みを MGA のスクリプト（4 バイトの命令列）に
   直して貯め、`BRCV` で送って `BSCR` で実行させる。理由：
   - 1 コマンドの往復は約 1ms（兄弟の実測）。往復を待つとレジスタ 1 本に 2ms かかる
   - 行単位のコマンドには待ちの命令が無い。IO の書き込みはバスの約 0.4µs で終わり（`slot_bus_b2.c` の
     `io_write`。未検証）、続けて送ると OPLL・Y8950 がデータの後に要る約 23µs を守れない
   - スクリプトの Wait は µs 単位で待つ（`main.c` の `executeCommands`。仕様書の ms は誤り。未検証）
   - 前提：ファームが受信をコア 0 で、実行をコア 1 で行い、コマンドを 2048 件まで積めること（`main.c` の
     `cdc_task` と `core1_entry`。未検証）。`BRCV` の本体はコア 0 が受信した時点でバッファに書くので、
     実行中か実行待ちのスクリプトが置かれた領域へは送らない。領域を使い回すのは、その `BSCR` の `OK` を
     受け取った後だけにする
6. **待ちは、チップごとに「書いた後に要る時間」を持ち、次に同じチップへ書く前に足りない分だけ Wait を挟む。**
   スクリプトの命令の実行時間は数えない（そのぶん長めに待つ）。送ったスクリプトがすべて終わって `OK` が
   返ったら、要る時間を 0 に戻す。前提：`OK` の往復には USB の 1 フレーム（1ms）以上かかり、どのチップの
   待ちよりも長いこと
7. **待ちの値と、ビジーフラグを見て待つかどうかは、中間の設定ファイルにチップの口ごとに書く。** プリセットの
   値はデータシートの値を写したもので、実機ではまだ確かめていない
8. **C++ は 17 のまま。** 兄弟（C++20）から移植するコードは `std::span`・`std::format` を外して書き直す。
   前提：このリポジトリの規約（`CLAUDE.md`）が C++17 であること
9. **試験は Catch2 で組む。** 兄弟と揃える。vcpkg の依存に足す

### 外に出る値（このセッションで決めたもの。変えるならプロファイルの書式・文書・プリセットに波及する）

- 中間の設定ファイルの名前：`msxgca_cartridges.json`
- プロファイルのトップレベルのキー `msxgca_cartridges`（中間の設定ファイルへのパス。省略可）
- `slots[]` のキー `cartridge`（製品名）、`cartridge_slot`（MGA のスロット番号、省略時 1）
- 中間の設定ファイルのキー（`docs/profile-reference.md` の「MSXGCA」の節に書く）
- プリセットの製品名：`FM-PAC`、`FS-CA1`、`SFG-01`、`SFG-05`、`Makoto`、`MoonSound`、`SCC`、`SCC+`

### 見送った案

- **行単位のコマンド（`IOWR`・`SMWR`）を応答を待たずに流す案。** 待ちを挟めないので見送った（決めたことの 5）
- **待ちを `HSET` の `MEMWAIT` で作る案。** メモリの書き込みにしか効かず（`slot_bus_b2.c` の `io_write` は
  `memWait` を見ない）、設定が装置に残ってほかのツールにも効く（mgadump の `porting-notes.md`）ので見送った
- **兄弟の `Mga` クラス（1 コマンドずつ往復する）をそのまま使う案。** 往復を待つ作りなので、書き込みの経路には
  使えない。開くときの同期（`resync`）の作法だけを写した

### 既存のコードで見つけたこと（今回は直していない）

- `loadAdpcmDelta`（`include/AdpcmLoader.hpp`）は `a_high` を常に 0 で書く。OPNA の ADPCM のレジスタは
  ポート 2 側にあるので、OPNA では FM・SSG のレジスタに書かれる見込み（未検証。コードの読解）。Makoto の
  ADPCM の転送はこれに当たる
- `fitom_hw_profile.example.json` の RE1 の例で、`"pan": 0` の後ろにカンマが無く、JSON として読めない
  （未検証。目で見た）

### 未決事項

- MGA が CLOCK 端子に出す約 3.58MHz（PIO の分周 2.7947。`main.c` と `pwm_low_hiz.pio` の読解。未検証）で、
  スロットのクロックを使うカートリッジがどこまで正しく鳴るか。どのカートリッジがスロットのクロックを
  使うかは確かめていない
- `HWPlugin_GetLatencySamples` は物理チップとして 0 を返している。MGA には数 ms の遅れがある見込み（推測：
  USB の往復とスクリプトの貯め方から）。返す値を変えるかは、実機で遅れを測ってから決める
- SFG-05 の OPM のクロック（プリセットは SFG-01 と同じ 3579545 Hz にした。推測）
- 試験の道具。利用者の案（2026-11-05）：`../FMEngineTest` でエミュレータと実機を対照する。
  比べた 2 案（利用者の返事待ち）
  - a. このリポジトリに、FmEngineApi を実装して中で MSXGCA を叩く中間の DLL を作る
  - b. FMEngineTest の側に IHWPlugin を読む層を作り、FitomHwIF・FitomEmuIF・FitomSf2IF を同じ道具で
    鳴らす（利用者の案。クロコも b を推す）。理由：FITOM_X と同じ経路を試せる。実機は音を返せないので、
    a は `FmEngine_Generate` で無音を返す嘘が要る。b は `HWPlugin_Render` の有無でオフライン描画の
    可否を判断できる
  - どちらでも、FMEngineTest の `scc.json` は emu2212 の番号（周波数 C0h〜、音量 D0h〜、有効 E1h）で、
    実チップと FITOM_X の配置（周波数 80h〜、音量 8Ah〜、有効 8Fh）と違う。実チップの配置のパッチが要る。
    SCC+ は SCC と同じ書式で、レジスタの位置と、5ch の波形が独立している点だけが違う（利用者の情報）
- 次の段の Y8960 は、ミキサーに音量のレジスタ（7FF7h〜7FFEh。`../openMSX_Y8960` の
  `doc/fork/y8960/hardware-notes.md` の 3 章）を持つ。`CLAUDE.md` の TODO にある、部位ごとのゲインと
  マスターボリュームを実装しない前提（「調整できるインターフェースが無いこと」）が崩れる。Y8960 に
  入る前に、どちらを実装するかを決める

### 残りの作業

- [x] 中間の設定ファイルとその読み込み
- [x] シリアルの移植（Windows・POSIX）と MGA の探索。POSIX は組んでいない（このマシンに Linux の環境を用意していない）
- [x] スクリプトの組み立てと待ちの計算
- [x] 送受信のスレッドと領域の管理
- [x] `HWPluginImpl.cpp` への組み込み（`type: "MSXGCA"`、Shutdown での停止）
- [x] 偽の MGA と試験
- [x] 文書（`docs/profile-reference.md`、`docs/api-reference.md`、`README.md`・`docs/README.md`、`CLAUDE.md`）
- [ ] もう一方のマシンでの実機の試験。道具は「未決事項」の試験の道具が決まってから
- [ ] 次の段：Y8960、MoonSound の波形メモリ

### 経緯

- 2026-11-05：依頼を受け、MGA のファームと兄弟の記録を読んで設計を立てた。利用者が `type` の名前、
  製品名での指定と中間の設定ファイル、範囲（SCC・SCC+ を追加）、実機の試験の場所を決めた。
  このマシンでは submodule `extern/nlohmann_json` が未取得で、`fitom_hw` が組まれていなかった。取得して、
  変更前のコードが組めることを確かめた（確認済み：VS2026 の Release で `fitom_hw.dll` ができた）
- 2026-11-05：MSXGCA を実装した。兄弟の `y8960upd_gca` からシリアルと偽の MGA を移植した。
  試験 20 件が通る（確認済み：VS2026 の Release、`ctest`）。要の試験の判別力は、実装をわざと壊して
  確かめた（確認済み：待ちを挟まない・実行待ちの領域を使い回す・スクリプトをまたぐ待ちを捨てる・
  カートリッジの有無を見ない、の 4 通りが、それぞれ狙った試験で落ちた）。偽の MGA は、コマンドを
  ホストが読みに来たときに 2 件ずつ実行し、BRCV の本体は受け取った時点でバッファに書く（ファームの
  2 つのコアの分担の写し）。偽の MGA の時計はスクリプトの Wait と、実行待ちが空のときに応答を
  ホストが受け取った後の 1ms でだけ進む

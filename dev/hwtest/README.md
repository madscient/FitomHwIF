# MSXGCA の実機の試験：対照と測り方

この文書は、MSXGCA に挿したカートリッジを FMEngineTest で鳴らし、エミュレータで鳴らした対照と比べる手順を持つ。
読者は、実機の試験をする開発者と AI。決めたことの理由、見つけたこと、経緯は `../plan.md` の
「MSXGCA の実機の試験」に書く。

## 確度

- **確認済み** — 動かして確かめた
- **未検証** — 作ったが、実機や本物の録音では動かしていない
- **推測** — 根拠を一行添える

この手順を実機と本物の録音で通したのは、MSE 単体の OPLL、`MSE+FM-PAC` の OPLL、`MSE+FS-CA1` と `MSE+AudioWave` の Y8950 の FM 部、
直挿しの `Y8960` の 5 チップ（OPM はミキサーを下げて）、`MSE+MoonSound`（MSXBlaster）の OPL4 の FM 部と AWM
（`../plan.md` の「MSXGCA の実機の試験」の経緯）と、SPFM FM の塔
（3000000 bps の版）の OPNA・OPM（OPM4M）・OPNB（`../plan.md` の「SPFM の仕様との照合」の経緯）と、SPFM Light の台の
`RE1-YM2608`（OPNA）・`RE1-YM3812_3526`（YM3812）・`RE1-Y8950`（Y8950 の FM 部）（`../plan.md` の「RE1・RE4・SPFM Light の
モジュール定義」の経緯）と、SPFM Light の台の `RE1-YM2151` の YM2151 と YM2414 の `OPMKEY`・`OPZKEY`（`../plan.md` の
「OPZ（YM2414）の実チップの試験」の経緯）だけ。ほかのカートリッジとチップは、対照の描画と、
録音機の模型（`recsim.py`）で作った WAV での判定までしか確かめていない（**未検証**）。

## 何と何を比べるか

- 実機：FMEngineTest → IHWPlugin → `fitom_hw.dll`（MSXGCA）→ MGA → カートリッジのチップ。リアルタイム再生のライン出力を
  録音する
- 対照：FMEngineTest → IHWPlugin → FitomEmuIF → エンジン。オフライン描画。チップに対応するエンジンを全部使い、
  エンジンどうしの幅を「エミュレータの答えの幅」として持つ

どちらも同じパッチ（`patches/`）を鳴らす。

## 録音に由来するものの扱い

| 由来 | 扱い |
|---|---|
| 直流、ゆっくりした揺れ | 測る前に 10Hz の高域通過を掛ける（対照にも同じものを掛ける） |
| 雑音の床、ハム | 再生の前の空白から測る（ポップに引っ張られないよう中央値で）。音量は雑音の電力を差し引く。S/N の足りない値は「判定できない」にする |
| 前の音の余韻、ハム（音程のある区間） | 音量・定位を、その音の周波数のピークで取る。周波数の違う音やハムは効かない |
| 録音の利得 | 区間ごとの（実機 − 対照）の差の中央値を利得とみなして引く。壊れた区間が 1 つあっても動かない |
| 利得のふらつき、雑音の揺れ、タイミング | 同じ列を 2 回以上録り、回ごとの幅を許容に足す |
| 録音機のクロック | 全区間に共通の音程の比として、区間ごとの外れとは別に出す（チップのクロックのずれと区別できない） |
| リアルタイム再生のタイミングの誤差 | 区間ごとに発音を探し直す |
| 飽和 | 飽和した区間は、音量・定位を「判定できない」にする |
| アナログ段の帯域 | 倍音（h2〜h5）は比べない。音量の許容（±3dB）に含める |

## ファイル

| ファイル | 役割 |
|---|---|
| `patches/*.json` | 試験用のパッチ。FMEngineTest のパッチから `mkpatches.py` で作る（出所は各ファイルの `_comment`）。手で直さない |
| `targets.py` | 試験の名前（ふつうはチップ名）・パッチ・対照のエンジンの対応、クロックの差し替え |
| `mkpatches.py` | `patches/` を作る（`opl4awm.json` を除く） |
| `mkawm.py` | `patches/opl4awm.json`（OPL4 の AWM）を作る。FMEngineTest に AWM のパッチが無いので、FITOM_X の音色表から作る |
| `mksccmirror.py` | `patches/sccmirror.json`（SCC）と `patches/sccexmirror.json`（Y8960 の SCC）を作る。9890h-989Fh が 9880h-988Fh のミラーかを見る試験 |
| `sccmirror.py` | SCC のミラーの試験を、鳴らした WAV から判定する（`compare.py` の代わり。下の「SCC のミラーの試験」） |
| `mkchvol.py` | `patches/opl2chvol.json`（YM3812）と `patches/opl2exchvol.json`（Y8960 の OPL2EX）を作る。9 チャンネルの音量が揃っているかを見る試験 |
| `chvol.py` | チャンネルの音量の試験を、鳴らした WAV から判定する（`compare.py` の代わり。下の「OPL2 のチャンネルの音量の試験」） |
| `mkopz.py` | `patches/opzkey.json`（OPZ）と `patches/opmkey.json`（OPM の対照）を作る。OPZ のキーオンの方式・左右の出力・打ち直しの落ち込みを見る試験 |
| `opzkey.py` | OPZ の試験を、鳴らした WAV から測り、仮説ごとの見込みと並べる（`compare.py` の代わり。下の「OPZ のキーオン・出力・打ち直しの試験」） |
| `opzfreq.py` | OPZ の周波数の試験を、鳴らした WAV から測り、2 つの見込みと比べる（`compare.py` の代わり。下の「OPZ の周波数の試験」） |
| `opzref/` | OPZ の試験の判定を描画で確かめる道具。ymfm を直接回すもの（`opzrender.cpp`）と、YM2414-LLE を回して SO・SH1・SH2 を WAV に解くもの（`lle_render.c`・`lle_decode.py`）、パッチを書き込みの時刻表にするもの（`timeline.py`）。組み方は各ファイルの頭 |
| `sccprobe.ps1` | MGA に 1 命令ずつ送り、Konami SCC のカートリッジの ROM の頭と SCC の窓（波形の RAM）を読み戻す。カートリッジに読み書きが届いているかを見る。実機に送るので、走らせる前に利用者に一声かける |
| `mkadpcm.py` | `patches/y8950adpcm.json`（Y8950 の ADPCM）を作る。`--image DIR` で、ADPCM の RAM に書く像（正弦波）とカタログを DIR に書く（像はリポジトリに置かない） |
| `adpcmrb.ps1` | MGA に 1 命令ずつ送り、Y8950 の ADPCM の RAM に像の頭を書いて読み戻す（`-Mode` で書き方を選ぶ。`MSE+FS-CA1`・`MSE+AudioWave` の構成で、スロットは `-Slot`）。実機に送るので、走らせる前に利用者に一声かける |
| `control.py` | 対照を描画して測り、`control/` に書く |
| `control/<エンジン>_<チップ>.csv` | 対照の測定値（区間ごと） |
| `control/<エンジン>_<チップ>.env.json` | 対照の 10ms 枠の包絡。録音の位置合わせに使う |
| `control/binaries.txt` | 対照に使った実行物のコミットとハッシュ |
| `control_wav/` | 聞き比べ用の WAV（git 非追跡。`listen.py` が作る） |
| `notes.py` | WAV を区間ごとに測る。測る値の定義は先頭の説明 |
| `compare.py` | 実機の測定値（1 回以上）を対照の幅と比べ、外れに `*`、判定できないものに `?` を付ける。判定の手順は先頭の説明 |
| `recorder.py` | 録音機の無音を録った WAV から、雑音の床・ハムの線・直流・L/R の相関を出す |
| `mkhw.py` | 実機で鳴らすプロファイルとテストスイートを作る（走らせない）。写す実行物の素性を `binaries.txt` に書き、古い実行物があれば止まる |
| `listen.py` | 録音と対照を耳で聞き比べる WAV を作る（`control_wav/` に書く。git 非追跡） |
| `bands.py` | 録音と対照の、1/3 オクターブ帯域ごとの大きさの表を出す（高域を見る。判定ではない） |
| `recsim.py` | 録音機の模型（直流、ハム、白色雑音、利得のふらつき、クロックのずれ、帯域、L/R の漏れ、ポップ） |
| `checkalign.py` | 位置合わせの精度を、簡単な模型（利得・雑音・ずれだけ）で確かめる |
| `checkjudge.py` | 判定を、録音機の模型で端から端まで確かめる（正常で印が出ないこと、壊した区間に印が出ること） |

Python は numpy の入った 3.x で走らせる（scipy は要らない）。

## カートリッジとパッチ

Y8960 以外は、MSX SOUND ENHANCER（MSE）のパススルースロットに挿して鳴らす（`../plan.md` の決めたことの 11）。
MSE には外部電源をつなぎ、クロックは自前を選ぶ。録音は MSE の出力から取る。Y8960 は MGA に直接挿せる
（MGA の電源で足りれば。足りなければ MSE 経由の定義で鳴らす）。Y8960 は音をスロットに戻さないので、どちらの構成でも
録音は Y8960 の出力から取る。MoonSound（互換の MSXBlaster も）は +12V を使うので、12V の無い MGA には直接挿せない。
`MSE+MoonSound` で鳴らし、録音は MoonSound のライン出力から取る（MSE の出力はモノラルになる）。

| カートリッジ（`--cartridge`） | チップ（`--chip`） | パッチ | 対照のエンジン |
|---|---|---|---|
| `MSE+FM-PAC` | OPLL | `opll.json` | DSAemuEngine、YMFMEngine、NukedEngineApi |
| `MSE+FS-CA1` | Y8950 | `y8950.json` | DSAemuEngine、YMFMEngine |
| `MSE+AudioWave`（下の注） | Y8950 | `y8950.json` | DSAemuEngine、YMFMEngine |
| `MSE+FS-CA1`、`MSE+AudioWave` | Y8950（ADPCM。`--test Y8950ADPCM`。下の注） | `y8950adpcm.json` | DSAemuEngine、YMFMEngine |
| `MSE+SFG-01`、`MSE+SFG-05` | OPM | `opm.json` | YMFMEngine、NukedEngineApi、FmGenEngine |
| `MSE+Makoto` | OPNA | `opna.json`（8000000 Hz） | YMFMEngine、FmGenEngine |
| `MSE+MoonSound` | OPL4（FM 部。`--test OPL4`） | `opl4.json` | YMFMEngine |
| 同上 | OPL4（AWM。`--test OPL4AWM`） | `opl4awm.json` | YMFMEngine |
| `MSE+SCC` | SCC（`--test SCC`） | `scc.json` | DSAemuEngine |
| 同上 | SCC（ミラーの試験。`--test SCCMIRROR`。下の「SCC のミラーの試験」） | `sccmirror.json` | DSAemuEngine |
| `MSE+SCC+` | SCCP | `sccp.json` | DSAemuEngine |
| `Y8960`、`MSE+Y8960` | OPLLEX | `opllex.json` | DSAemuEngine、Y8960emuEngine |
| 同上 | OPL2EX（`--test OPL2EX`） | `opl2ex.json` | DSAemuEngine、Y8960emuEngine |
| 同上 | OPL2EX（チャンネルの音量の試験。`--test OPL2EXCHVOL`。下の「OPL2 のチャンネルの音量の試験」） | `opl2exchvol.json` | DSAemuEngine |
| 同上 | SSGEX | `ssgex.json`（1789772 Hz） | DSAemuEngine |
| 同上 | SCCEX（`--test SCCEX`） | `sccex.json` | DSAemuEngine |
| 同上 | SCCEX（ミラーの試験。`--test SCCEXMIRROR`） | `sccexmirror.json` | DSAemuEngine |
| 同上 | OPM | `opm.json` | YMFMEngine、NukedEngineApi、FmGenEngine |
| `MSE`（`--chip MSE/OPLL`） | OPLL | `opll.json` | DSAemuEngine、YMFMEngine、NukedEngineApi |

MSE の PSG（`MSE/SSG`）のパッチは無い。

AudioWave は FS-CA1 の互換機（`../plan.md` の「MSXGCA 対応」の決めたことの 21・22）。MGA に直接挿すと音が出ないので、
`MSE+AudioWave` で鳴らす。録音は AudioWave のライン出力から取る（MSE の OPLL と SSG はそこに出ない。利用者の情報）。
この取り口では音が R にだけ入り、Y8950 はモノラルなので、`compare.py` の定位（`pan`）の印は読まない。
I/O を開く手順（FS-CA1 と同じ、メモリの 7FFFh に 01h）と挿入の検出（`SCHK`）は実機で通った。クロック（自前の
3.579545MHz）は、MSE の自前のクロックと同じ値なので、どちらで動いているかは録音で分けられない（**未検証**）。
先頭の空きは FS-CA1 と同じ 3000ms にしてある（電源を入れた後に音が絞られる間が AudioWave にもあるかは確かめていない）。

Y8950 は FM 部（`Y8950`）と ADPCM（`Y8950ADPCM`）の 2 つの試験を持つので、`mkhw.py` で `--test` を書いて選ぶ（書かないと止まる）。
ADPCM の試験は、プラグインが `HWPlugin_Init` で ADPCM の RAM に書く像が要る。`py mkadpcm.py --image <DIR>` で像とカタログを
リポジトリの外に作り、`mkhw.py` に `--pcm-catalog <DIR>/y8950adpcm_catalog.json` を付ける（`control.py`・`listen.py` の
`--pcm-catalog` にも同じものを渡す）。`MSE+AudioWave` では、再生した音程が注記より 15〜45% 高く化けた（`../plan.md` の
「MSXGCA の実機の試験」の未決事項）。`control/` に ADPCM の対照はまだ無い（`control.py --out` で描いたものを `compare.py --control` で使った）。

SPFM FM の塔（`--interface SPFM_TOWER`）は、カートリッジの代わりにチップを選ぶ。録音は塔の LINE OUT から取る。

| チップ（`--chip`） | 試験の名前 | パッチ | 対照のエンジン |
|---|---|---|---|
| OPNA | `OPNA` | `opna.json`（8000000 Hz） | YMFMEngine、FmGenEngine |
| OPM | `OPM4M` | `opm4m.json`（4000000 Hz） | YMFMEngine、NukedEngineApi、FmGenEngine |
| OPNB | `OPNB` | `opnb.json`（FM 4 音と SSG 3 音。ADPCM は鳴らさない） | YMFMEngine、FmGenEngine |

SPFM Light の台（`--interface SPFM_LIGHT`）は、スロットに挿したモジュールを `--module` で書く（`rebirth_modules.json` の
name）。録音は台の音声出力から取る（利用者の情報。端子を間違えると、録音の頭から 50・60Hz 系の大きな雑音だけが入る）。
台の出力には音量のつまみがあり、飽和しない位置に合わせてから録る。実機で通したのは `RE1-YM2608`（OPNA）と `RE1-YM3812_3526`（YM3812）と
`RE1-Y8950`（Y8950 の FM 部）（`../plan.md` の「RE1・RE4・SPFM Light のモジュール定義」の経緯の 2026-11-12・2026-11-14）と、
`RE1-YM2151` の YM2151 と YM2414 の `OPMKEY`・`OPZKEY`（`../plan.md` の「OPZ（YM2414）の実チップの試験」の経緯）だけ。
`RE1-Y8950` の ADPCM は鳴らなかった（同じ節の未決事項）。ほかのモジュールは未検証。音が出ないときは、モジュールに
オシレータが載っているかも見る（OPNA のモジュールに載っていなかったことがある）。
台は開くたびにリセットのコマンドを送る（`SPFMLight::initSequence`）ので、チップは毎回リセットの後の状態から鳴る。
逆に、FMEngineTest が終わってもチップは止まらず、最後の状態のまま鳴り続ける（MGA のように電源を切らない）。`y8950.json` の HH は
鍵を離しても止まらない（音色の RR が 0）ので、次の回の録音の頭に入り、`notes.py` が雑音の床を取り違える。回ごとに、録音を始める前に
台を一度開いてリセットする。`mkhw.py` は台のとき、作業用のディレクトリに lead だけを鳴らすスイート `suite_reset_<名前>.json` を作る
（像の転送をしないよう `pcm_catalog` を外したプロファイルで開く）。`FMEngineTest.exe suite_reset_SPFM_LIGHT_Y8950.json` のように走らせる。
作業用のディレクトリの `chip_waits.json` の写しで待ちを変えるときは、範囲を重ねない。重ねると読み込みが断り、`HWPlugin_Init` が
−4 で止まる。既にある範囲を分けて書く（例：00h〜1Ah を 00h〜0Eh・0Fh・10h〜1Ah に）。
台が開けないとき（`HWPlugin_Init` が -2）は、塔を開いたときの経緯（`../plan.md` の「SPFM の仕様との照合」の決めたことの 7。
速さと応答が仕様書と違った）を先に読む。台の応答は "LT"、速さは 1500000 bps だけを試している。

| モジュール（`--module`） | 載せたチップ（`--chip`） | `--module-clock` | 試験の名前 | 対照のエンジン |
|---|---|---|---|---|
| `RE1-YM2203` | OPN | | `OPN_8M` | YMFMEngine、FmGenEngine |
| 同上（オシレータを 4MHz に替えたとき） | OPN | 4000000 | `OPN_4M` | 同上 |
| `RE1-YM2608` | OPNA | | `OPNA` | YMFMEngine、FmGenEngine |
| `RE1-YM2612/3438` | OPN2（YM3438 は `--chip OPN2C`） | | `OPN2_8M` | YMFMEngine、NukedEngineApi |
| `RE1-YMF288M+` | OPN3（YMF288） | | `OPNA` | YMFMEngine、FmGenEngine |
| 同上 | `--chip OPN2L`（YMF276） | | `OPN2_8M` | YMFMEngine、NukedEngineApi |
| `RE1-YM3812_3526` | OPL2（`--test OPL2`） | | `OPL2` | DSAemuEngine、YMFMEngine、NukedEngineApi |
| 同上 | OPL2（チャンネルの音量の試験。`--test OPL2CHVOL`） | | `OPL2CHVOL` | DSAemuEngine |
| `RE1-Y8950` | Y8950（FM 部。`--test Y8950`） | | `Y8950` | DSAemuEngine、YMFMEngine |
| 同上 | Y8950（ADPCM。`--test Y8950ADPCM`。`--pcm-catalog` が要る） | | `Y8950ADPCM` | DSAemuEngine、YMFMEngine |
| `RE1-YMF262-M` | OPL3 | | `OPL3` | YMFMEngine、NukedEngineApi |
| `RE1-89XX` | PSG（AY-3-8910。YMZ294 は `--chip SSG`） | | `PSG` | EPSGemuEngine |
| `RE1-YM2151` | OPM（OPZ の試験の対照。`--test OPMKEY`。下の「OPZ のキーオン・出力・打ち直しの試験」） | | `OPMKEY` | YMFMEngine |
| 同上（YM2414 に差し替えたもの） | OPZ（`--chip OPZ --test OPZKEY`） | | `OPZKEY` | YMFMEngine |
| 同上（YM2414 に差し替えたもの） | OPZ（周波数の試験。`--chip OPZ --test OPZFREQ`） | | `OPZFREQ` | YMFMEngine |

- `--module-clock` は、モジュールのオシレータが定義の `clock` と違うときに書く。そのクロックのパッチと対照が無ければ
  `mkhw.py` が止まる（3.579545MHz の OPN の試験は無い）
- 対照のエンジンが名前を持たないチップ（OPN3、OPN2L、OPN2C、`RE1-89XX` の SSG・EPSG）は、レジスタが互換のチップのパッチで
  鳴らす（`targets.py` の `HW_PATCH_CHIP`）。FMEngineTest は、プラグインの経路ではパッチのチップ名を Open の表の鍵と表示に
  しか使わない（確認済み：FMEngineTest の `src/main.cpp` の `HWPluginTarget` を読んだ）。`opna.json` は ADPCM のレジスタも
  分周のレジスタ（2Dh〜2Fh）も書かない（確認済み：パッチの書き込みを全部数えた）ので、どちらも無い YMF288 にも使う
- OPN2L（YMF276）と OPN2C（YM3438）の対照は、YM2612 のエンジンのもの。YM2612 とは DAC の作りが違う（私の記憶。資料は
  読んでいない）。エンジンがその違いを持つかも読んでいないので、音量の印が出たら、まずここを疑う
- `OPN_8M`・`OPN_4M` のパッチは、初期化の頭で 2Dh を書いて分周を FM 1/6・SSG 1/4 に固定し、SSG の 3 音の注記を
  「クロック / (32 × TP)」で書き直してある（元のパッチの注記はその半分。`targets.py` の `OPN_FIX`）。`OPNA` のパッチは 2Dh を
  書かないので、YM2608・YMF288 はリセットの後の分周のまま鳴る
- `OPN_8M`・`OPN_4M`・`OPN2_8M` のパッチは、FM の音の RR を 15 にしてある（`targets.py` の `FAST_RELEASE`）。OPN 系の元の
  パッチは RR が 1 で、キーオフの後も音がほとんど下がらず、次の区間に重なる。`OPNA`・`OPNB` のパッチは元のまま（重なる）
- YMF288 は、SSG を FM・リズムとデジタルで混ぜて出す。資料（`YMF288.pdf` の 5-2-2）では、SSG の 1 チャンネル（レベル 15）は
  FM の 1 スロット（TL = 0）の 0.25 倍。OPNA（SSG は別のアナログ出力）とは、SSG と FM の大きさの比が違ってよい
- OPL3 のスネア（SD）とハイハット（HH）は、対照では右に振り切っている（確認済み：対照の `pan_head`。推測：SD と HH は、
  パッチが右に振った CH7 のオペレータを使う）。模型で、
  別の区間の左右を入れ替えた回に SD の定位の印が 1 つ出た（原因は未確認）。SD の定位の印だけでは、実機の不具合と言えない
- `OPL2`（YM3812）の録音は、`../plan.md` の「MSXGCA の実機の試験」の未決事項「OPL2EX の打楽器が対照より低い理由」の決め手に
  なる。`opl2.json` と `opl2ex.json` は、チップ名のほかは同じ（確認済み：中身を比べた）。YM3812 の録音を、`OPL2` の対照の
  ほかに OPL2EX の対照でも測り（`notes.py patches/opl2ex.json <録音> --ref control/DSAemuEngine_OPL2EX.env.json`、
  `compare.py OPL2EX <CSV> --all`）、打楽器の 5 音の `rel` を、Y8960 の録音（2026-11-09）の値と並べる（確認済み：エンジンの
  WAV でこの手順が通る）
- SN76489 は鳴らせない（モジュールの定義と書き込みの手順が無い）

試験の名前は、`notes.py` に渡すパッチ、`compare.py`・`listen.py`・`recorder.py`・`bands.py` の引数、対照のファイル名
（`control/<エンジン>_<試験の名前>.csv`）に使う。ふつうはチップ名と同じで、違うのは塔の OPM（`OPM4M`）、OPL4 の AWM
（`OPL4AWM`）、RE:Birth のモジュールの OPN と OPN2（`OPN_8M`・`OPN_4M`・`OPN2_8M`。クロックを名前に持つ）。塔の OPM は SFG と Y8960 の OPM（3579545 Hz）とクロックが違うので、パッチと対照を分けている。
`opm4m.json` は `opm.json` と書き込みが同じで、クロックと注記の周波数だけが違う（音程は 4000000 / 3579545 倍の 292〜585Hz）。
OPL4 は FM 部と AWM の試験が同じチップとクロックなので、`mkhw.py` で `--test` を書いて選ぶ（書かないと止まる）。

`opl4awm.json` は、内蔵の波形 ROM の 6 音色（オルガン、フルート、リコーダー、クラリネット、矩形波、クワイア）を 1 音ずつ
鳴らす。波形番号と音程・音量の校正値は FITOM_X の音色表、レジスタの値の式と書き込みの並びは FITOM_X の AWM の運転手と同じ。
初期化で NEW2（FM 部の 105h）を立てる。波形番号を書いた直後に、待たずに音量・定位・音程・キーオンを書く（FITOM_X と同じ）。
実チップは波形番号を書くと音色のヘッダを読む（約 300µs。データシートの値として openMSX の注記にある。データシートは読んで
いない）ので、AWM が鳴らなければ、まずこの間の書き込みを疑う。

Y8960 のパッチは、元のチップ（OPLL・OPL2・SSG・SCC）のパッチのチップ名を替えたもので、書き込みは同じ。Y8960 が足した
レジスタ（音色バンク・定位・音量）は書かず、リセットの値（元のチップの音色、中央の定位、最大の音量）のまま鳴らす。
`MSE+Y8960` で Y8960 のチップを選ぶときは、`--chip Y8960/OPLLEX` のように名前で書いてもよい（種類が 1 つしかないので
`--chip OPLLEX` でも選べる）。Y8960 は書き込んだ版（Config と BIOS）で振る舞いが変わる（`../../../openMSX_Y8960` の
`doc/fork/y8960/hardware-notes.md` の冒頭の表）ので、録った結果を `../plan.md` に書くときは版を添える。

MSXBlaster（MoonSound の互換機）は、I/O の番地が MoonSound と同じ（利用者の情報）なので、`MSE+MoonSound` の定義で鳴らす。

## 対照を作り直す

`control/` の値は、`control/binaries.txt` の版で作ったもの。エンジンや FMEngineTest を更新したとき、
パッチや `notes.py` の測り方を変えたときに作り直す。FMEngineTest・FitomEmuIF・各エンジンのリポジトリを、
このリポジトリの隣に置いて Release で組んでおく。

```
py mkpatches.py ../../../FMEngineTest     # パッチを作り直すときだけ
py mkawm.py ../../../FITOM_X              # AWM のパッチを作り直すときだけ
py control.py <作業用のディレクトリ> --pcm-catalog <PCM のカタログ>   # WAV は作業用のディレクトリに残る（リポジトリの外に置く）
py checkalign.py <同じディレクトリ>        # 位置合わせの精度
py checkjudge.py <同じディレクトリ>        # 判定。最後の「NG の数」が 2 であること（OPL2EX と OPL2 の「1 回だけ」。結果の読み方）
```

試験を足したときは、`control.py`・`checkalign.py`・`checkjudge.py` に `--only <試験の名前> ...` を付けると、その試験だけを
描いて確かめる（ほかの対照は描き直さない。`control/binaries.txt` の実行物が今のものと違えば止まる）。
上の「NG の数が 2」は、全部を通して回した値ではない（**未検証**）。この文書の前の版の値（1。OPL2EX）に、2026-11-11 に
足した 6 つの試験を `--only` で回した結果（OPL2 の「1 回だけ」の 1 件だけ）を足した数。

`--pcm-catalog` には、FITOM の `pcm_image_catalog.json` の形のカタログを渡す。OPL4 の AWM の対照は、カタログのキー
`OPL4AWM` の像（内蔵の波形 ROM、YRW801）で描く。像はリポジトリに置かず、`control/binaries.txt` に sha256 の頭 16 桁だけを書く。
同じ ROM か確かめるときは、その値と比べる。

描き直すと、FmGenEngine の OPNA と OPNB は、SSG の区間の値が描くたびに少し変わる（原因は未確認。`../plan.md` の
「MSXGCA の実機の試験」の見つけたことの 10）。`control/` の OPNA は 2026-11-05 に描いたものを置いている。ほかの対照は、
同じ版の実行物なら 1 バイトも変わらない。

## 実機で鳴らす

MGA とカートリッジのあるマシンで行う。**走らせる前に利用者に一声かける。**

1. このリポジトリを Release で組む（`fitom_hw.dll` と隣の `msxgca_cartridges.json`、`ftdi1.dll`、`libusb-1.0.dll`）。
   FMEngineTest も、隣のリポジトリで Release で組む
2. 録音の経路を決める。録音機の自動の音量調整、雑音の抑制、OS の音の「拡張」は切る（推測：どれも区間ごとに音量を
   変えるので、相対の音量の比較を壊す）。48000 Hz、16bit、ステレオで録る（44100 Hz でも測れる）。
   録音の道具の候補：`openMSX_Y8960` の `doc/fork/y8960/level/tones-mga.ps1` の `-RecordOnly <秒>`（MGA に触れずに
   録音だけをする。未検証：この使い方では試していない）
3. 録音機の無音を測る。つないで、何も鳴らさずに 10 秒録る。MSE の電源は、MGA が `SPON` を送るまで入らない
   （外部電源をつないでいても、外部電源のリレーはスロット電源で駆動される）ので、この録音は MSE の出力を見ていない。
   録音機とケーブルだけの床になる

   ```
   py recorder.py silence.wav --chip OPLL
   ```

   いちばん大きい区間を −6dBFS 前後に合わせたときに、いちばん小さい区間が雑音の床から 16dB 以上上に来るかを見る
   （届かない区間は「判定できない」になる）。ハムの線が強ければ、配線を見直す
4. 録る大きさを合わせる。1 回鳴らして、いちばん大きい音が −6dBFS 前後で、飽和しないように録音の利得を決める。
   以後、利得を変えない
5. プロファイルとスイートを作る。`--port` は必須（省くと MGA を探して電源を入れにいく）

   ```
   py mkhw.py <作業用のディレクトリ> --port COMn --cartridge MSE+FM-PAC
   ```

   SPFM FM の塔は `--interface SPFM_TOWER --chip OPNA` で作る（`--chip` は OPNA・OPM・OPNB のどれか 1 つ。`--cartridge` は
   書かない。チップとクロックは塔で決まっている）。塔の録音は、塔の LINE OUT から取る。
   塔のポートを開いている間、録音に 1kHz とその倍音が -83dBFS 前後で出る（USB の雑音とみている）ので、試験の音程に 1kHz の
   倍数を使わない

   SPFM Light の台は `--interface SPFM_LIGHT --module <モジュール>` で作る（上の表。スロットは `--light-slot`、既定は 0）

   ```
   py mkhw.py <作業用のディレクトリ> --port COMn --interface SPFM_LIGHT --module RE1-YM2203
   ```

   鳴らすパッチは、チップ名と装置のクロックが合う試験を `targets.py` から選ぶ。最後に出る「測る試験の名前」を、手順 7 の
   `notes.py` のパッチと `compare.py` の引数に使う（塔の OPM は `OPM4M` で、パッチは `patches/opm4m.json`）

   作業用のディレクトリの `binaries.txt` に、写した実行物の素性（元のリポジトリと HEAD、入力に未コミットの変更があるか、
   sha256 の頭 16 桁、更新日時）と、録音の道具（`tones-mga.ps1`）の素性が入る。録った結果を `../plan.md` に書くときは、この
   行を添える。`fitom_hw.dll` か `FMEngineTest.exe` が組むときの入力より古い、または DLL の隣の `msxgca_cartridges.json`・
   `chip_waits.json` がリポジトリのものと違うと止まるので、そのリポジトリを Release で組み直す。組み直しても止まるときは、
   `mkhw.py` の `INPUTS` に、その実行物を組み直させないファイルが入っている（`--allow-stale` で通して `INPUTS` を直す）

   鳴らすチップは 1 回に 1 つ（`notes.py` が 1 つのパッチの区間を測るため）。省くと MSE のものを除いたチップ
   （`MSE+FM-PAC` なら `FM-PAC/OPLL`）で、それが 2 つ以上あると止まる（`Y8960` は 5 つ）。そのときは `--chip` で選ぶ。
   MSE の OPLL を鳴らすときは `--chip MSE/OPLL`。
   カートリッジのクロックとパッチのクロックが違うと止まる（FMEngineTest がそのチップを飛ばすため）

   `FM-PAC/OPLL` は、電源を入れてから約 1.5 秒は書き込みが効かない（`docs/profile-reference.md`）。`FS-CA1/Y8950` は、電源を
   入れてから約 2.2 秒、音が出口で約 49dB 絞られる。Y8960 は、電源を入れた直後は書き込みが届かない（Flash から SRAM へ BIOS を
   写している間とみている）。プラグインは FM-PAC と FS-CA1 では待たないので、これらのチップ（Y8960 は MSE のものを
   除く全部）では、作業用のディレクトリに、先頭の空き（lead）を 3000ms に延ばしたパッチを書く（`--lead-ms` で変える）。
   Y8960 の `init`（9000h に 3Fh。SCC の窓を出す）は lead では守れないので、プリセットの `power_on_wait_ms`（1000）で、`SPON` と
   `SRST` の間と、`SRST` と `init` の間にプラグインが待つ（`SPON` の直後の `SRST` は効かない）。`SCCEX` だけが鳴らなければ、まず作業用のディレクトリの `msxgca_cartridges.json` のこの値を見る。
   OPM はミキサーの値（リセットで最大）のままだと録音が飽和する（直挿し、録音機の利得を変えない条件で）。作業用のディレクトリの
   定義の `init` に 7FFDh = 20h を足して下げる（`../plan.md` の経緯）。手順 7 の `notes.py` には
   元のパッチ（`patches/opll.json`）を渡してよい。位置合わせは対照の包絡との相互相関で決まり、lead の長さの違いを吸収する
   （確認済み：lead が 200ms のパッチで、録音側の頭の空きが 3 秒の録音 1 回を測り、位置が合った）
6. 録る。録音を始めてから **1 秒以上待って**（雑音の床をここで取る）、作業用のディレクトリで
   `FMEngineTest.exe suite_hw_<カートリッジ>.json` を走らせる。終わってから 1 秒ほど録ってから止める。
   録る長さは `mkhw.py` が出す時間に 3 秒ほど足す。**同じことを 3 回録る**（回ごとの揺らぎを測るため。2 回以上）
7. 回ごとに測り、まとめて比べる。`--ref` には、そのチップのどれか 1 つのエンジンの包絡を渡す（位置合わせにだけ使う）

   ```
   py notes.py patches/opll.json take1.wav --ref control/YMFMEngine_OPLL.env.json --csv take1.csv
   py notes.py patches/opll.json take2.wav --ref control/YMFMEngine_OPLL.env.json --csv take2.csv
   py notes.py patches/opll.json take3.wav --ref control/YMFMEngine_OPLL.env.json --csv take3.csv
   py compare.py OPLL take1.csv take2.csv take3.csv
   ```

   `notes.py` が「雑音の床を取れた長さが 1 秒に足りない」と言ったら、録り直す。
   「注記の音程が見えた区間が半分に足りない」と言ったら、鳴っていないか、全体の位置がずれている。区間ごとの `f0`・`fnear` を、
   前後の区間の `fexp` と見比べる（各区間に隣の区間の音程が入っていれば、位置のずれ）

## 結果の読み方

- `*` は、対照のエンジンの幅から、許容と回ごとの幅を足しても外れた値。`?` は、S/N が足りない・飽和した、などで
  判定できなかった値。`--all` で全部の行を出す
- 対照の幅そのものが広い区間（エンジンどうしで食い違う区間）は、外れなくても実機の答えを決めたことにはならない
- 全体の音程の比：チップのクロックと録音機のクロックの積。全区間が一様にずれたチップは区間ごとの印にならず、ここに出る
  （±0.3% を超えると `*`）。スロットのクロックを使うチップでは、MSE の水晶のずれがこの比に出る。録音機のクロックの
  ずれは、通常 ±0.02% 以下（推測：一般的な水晶の精度から）
- 比は、対照のエンジンの音程の中央値に対する値。OPLLEX・OPL2EX は、Y8960emuEngine の音程がレジスタからの計算値より +0.32%
  高く、エンジンが 2 つなので中央値が +0.16% 寄る。計算値どおりの音程の実機は、比が約 0.9984 と出る。区間ごとの音程の幅も
  0.32% 広い
- OPM4M は、対照の音程がエンジンで違う（注記の周波数に対して、YMFMEngine は ±0.02%、FmGenEngine は +0.14〜+0.20%、
  NukedEngineApi は +0.48〜+0.52%）。中央値が FmGenEngine に寄るので、注記どおりの音程の実機は、比が約 0.998 と出る
- OPL4AWM の注記の音程は、FITOM_X の音色表の校正値（ALSA が実機で測った値の写し）が合っていれば鳴る音程。対照の YMFMEngine は、
  注記に対して 0〜+0.5%（確認済み：対照の fnear）。対照のエンジンが 1 つなので、エンジンの間の幅は無い
- OPL2 も、1 回だけ録って比べると CY の音量に印が出ることがある（次の項の OPL2EX と同じ）
- OPL2EX を 1 回だけ録って比べると、CY の音量（`rel`）に、正常でも印が出ることがある（録音機の模型の 1 回分で起きた。
  3 回分では出ない）。3 回録る
- 音量は、録音の利得を除いた相対の値で比べる
- 打楽器・雑音の音色は、音程を比べない。音量（peak）と、発音の頭で取った定位だけを見る
- 「鳴らない」`*` は、録音でその区間に見込まれる S/N が十分あるのに、鳴っていなかったもの。見込みが足りなければ `?`
- 発音の位置の精度：模型の録音で、ほとんどの区間で 10ms 以内、立ち上がりの遅い音や余韻の重なる区間で 100ms まで
  外れる。位置がずれると `attack`・`rel20` が動くので、この 2 つは `compare.py` では比べない

## SCC のミラーの試験

SCC の 9890h-989Fh（周波数・音量・チャンネルの有効）が 9880h-988Fh のミラーかを見る。Konami SCC（`MSE+SCC`）と
Y8960 の SCC（`Y8960`）で同じ書き込みをする。CH.A だけを鳴らし、どちらの番地に書くかで区間を分けてある。区間ごとに、
ミラーが効くときと効かないときで、鳴る音程か無音かが違う（値は `mksccmirror.py`、見込みはパッチの `_sccmirror`）。

| 区間 | 9890h 系に書くもの | ミラーが効くとき | 効かないとき |
|---|---|---|---|
| S1 | 無し（すべて 9880h 系） | 261Hz | 261Hz（基準） |
| S2 | 周波数・音量・有効 | 439Hz | 無音 |
| S3 | 周波数 | 330Hz | 195Hz（9880h 系に先に書いた値） |
| S4 | 音量 | 261Hz | 無音 |
| S5 | 有効 | 294Hz | 無音 |
| S6 | 無し（すべて 9880h 系） | 261Hz | 261Hz（基準。途中で壊れていないこと） |

```powershell
py mkhw.py <RUN_DIR> --port COMn --cartridge MSE+SCC --chip SCC --test SCCMIRROR
py mkhw.py <RUN_DIR> --port COMn --cartridge Y8960 --chip SCCEX --test SCCEXMIRROR
# いつもどおり鳴らして録る（「実機で鳴らす」）。判定は compare.py ではなく sccmirror.py
py sccmirror.py patches\sccmirror.json <録音.wav> [<録音2.wav> ...]
```

区間ごとに `MIRRORED`（ミラーが効く見込みに合う）、`NOT mirrored`（効かない見込みに合う）、`unclear`（どちらでもない）を出す。
S1・S6 が `reference ok` でなければ、位置合わせか録音がおかしいので、その録音の判定は使わない（そう書いて出す）。
位置は、S1 の音程（261.4Hz）の持続音を探して合わせる。録音の最初の音で合わせないのは、実機の録音では電源を入れた音が
S1 より前に入るため。`--ref` に対照の WAV か包絡を渡すと、対照に合わせる。対照は
`py control.py <RUN> --only SCCMIRROR SCCEXMIRROR --out <DIR>` で描ける。ミラーの見込みが違っても、S1・S3・S6 が両方の
見込みで鳴るので、どちらの対照に合わせても位置は合う。SCCEX の対照でミラーが効くのは、DSAemuEngine `047946d` から。
音が鳴っているかは、同じ区間のスペクトルで、音程の窓のピークが近くの床（音程の ±30% の中央値）より 24dB 以上高く、
基準の区間の音から 20dB 以内であることで決める。床を同じ区間から取るのは、電源が入ると録音の床が 20〜25dB 上がるため。

`MSE+SCC` は、作業用のディレクトリの `msxgca_cartridges.json` に `"power_on_wait_ms": 3000` を足し、電源を入れて 3 秒
待ってから初期化（9000h に 3Fh）を書いて鳴らした。リポジトリの定義（待ち無し）で鳴るかは確かめていない。SCC が鳴らない
ときは、`sccprobe.ps1` で ROM と SCC の窓を読み戻す。パススルーのカートリッジの端子の接触が悪いと、`SCHK` が `0000` になり、
ROM の頭（4000h）が `FF` で読める（2026-11-16 に 1 回。挿し直すと `0010` と `41 42` になった）。

確かめたこと（2026-11-16。`../plan.md` の経緯）：
- 実機（Konami SCC と Y8960 の SCC、各 3 回）：S2-S5 がすべて `MIRRORED`。S1 の音程で合わせても、`--ref` で合わせても同じ
- 鳴らなかった実機の録音 3 本（電源の音と、電源の後の床だけ）：どれも「判定は使わない」。`--ref` で合わせても同じ
- 判別力：鳴らなかった録音に DSAemuEngine の `SCC`（ミラーを持たない）の描画を足した WAV と、描画そのもの（`--offline`）は、
  S2-S5 がすべて `NOT mirrored`
- 閾値：鳴らなかった録音の全体で、雑音だけの窓の「近くの床からの高さ」は最大 +12dB。実機で鳴った音は最小 +37dB
- `recsim.py` の模型と `checkjudge.py` の悪い模型は、今の判定では走らせていない

## OPL2 のチャンネルの音量の試験

OPL2 の 9 チャンネルの音量が揃っているかを見る。YM3812（SPFM Light の `RE1-YM3812_3526`）と Y8960 の OPL2EX（`Y8960`）で
同じ書き込みをする。各チャンネルで、キャリアだけ（CAR）とモジュレータだけ（MOD）を、330.0Hz の同じ音色の正弦波で鳴らす
（AR 15・DR 0・SL 0・持続・RR 15・TL 0。CON = 1 で、鳴らさない側は TL 63・AR 0）。試す区間の前に毎回、CH0 のキャリアの
基準（REF）を挟む（値は `mkchvol.py`、区間の並びはパッチの `_chvol`）。

| 区間 | 鳴らすもの |
|---|---|
| MARK1 | CH0 のキャリア、261.7Hz（位置合わせの目印） |
| REF01、CAR CH0、REF02、CAR CH1、…、REF09、CAR CH8 | 基準と、各チャンネルのキャリアだけ（330.0Hz） |
| REF10、MOD CH0、…、REF18、MOD CH8 | 基準と、各チャンネルのモジュレータだけ（330.0Hz） |
| REF19、MARK2 | 基準と、終わりの目印（261.7Hz） |

1 区間は発音 500ms・余韻 200ms で、全体は約 28 秒（先頭の空きを除く）。どの区間も同じ大きさで鳴るので、録音の利得は
1 区間が −6dBFS 前後になるように合わせる。

```powershell
py mkhw.py <RUN_DIR> --port COMn --interface SPFM_LIGHT --module RE1-YM3812_3526 --test OPL2CHVOL
py mkhw.py <RUN_DIR> --port COMn --cartridge Y8960 --chip OPL2EX --test OPL2EXCHVOL
# いつもどおり鳴らして録る（「実機で鳴らす」。台は録る前にリセットのスイートを走らせる）。判定は compare.py ではなく chvol.py
py chvol.py patches\opl2chvol.json <録音.wav> [<録音2.wav> ...]
```

`chvol.py` は、試す区間の 330Hz の大きさを、両隣の基準の平均との差（`rel`）にする。録音の利得のゆっくりした揺れは、これで
消える。判定は 18 区間の `rel` の中央値からの差（`dev`）で行う：|dev| ≤ 0.5dB で `equal`、dev ≤ −1.0dB で `LOWER`、
dev ≥ 1.0dB で `HIGHER`、その間は `unclear`、S/N 30dB 未満は `?`。閾値は録る前に決めた。位置は MARK1 の音程の持続音を探して
合わせる（`sccmirror.py` と同じ。`--ref` に対照の WAV か包絡を渡すと対照に合わせる。対照は
`py control.py <RUN> --only OPL2CHVOL OPL2EXCHVOL --out <DIR>`）。MARK1・MARK2 が鳴っていなければ、その録音の判定は使わない。
録音を複数渡すと、区間ごとの `dev` の平均と回ごとの幅を最後に出す。

jtopl の master のチャンネルごとの音量の段（`hdl/jtopl_acc.v`。注記では CH1 −3dB、CH2・CH3 −2dB）が注記どおりに掛かれば、
CAR CH1〜CH3 が `LOWER` になる。

確かめたこと（2026-11-17。`../plan.md` の経緯）：
- DSAemuEngine の描画（`--offline`）：OPL2・OPL2EX とも、18 区間すべて `equal`（dev 0.00dB）
- 判別力：描画の CAR CH1 を −3dB、CAR CH2・CH3 を −2dB にした WAV で、その 3 区間だけが `LOWER`。`recsim.py`（既定値）で 3 回ずつ
  録った WAV を目印で合わせると、揃った方は全部 `equal`（|dev| の最大 0.06dB）、段を掛けた方は同じ 3 区間だけが `LOWER`
- 何も鳴らない録音は「判定は使わない」
- 実機では未検証

## OPZ のキーオン・出力・打ち直しの試験

OPZ（YM2414）のキーオンの方式、左右の出力、リリースの途中で打ち直したときの落ち込み（ダンプ）を見る。資料（ymfm、sr4、
oykenkyu、Undocumented Sound Chips、YM2414-LLE）がここで食い違う。同じ書き込みを本物の YM2151 でも鳴らし（`OPMKEY`）、判定の
道具と録音の経路の確かめにする。資料の食い違いと結果は `../plan.md` の「OPZ（YM2414）の実チップの試験」。

どの区間も CH0 の C2 だけを正弦波で鳴らす。区間の群（値は `mkopz.py`、区間の並びはパッチの `_opzkey`）：

| 群 | 区間 | 見るもの |
|---|---|---|
| MARK | MARK1、MARK2 | 位置合わせの目印。08h と 20h の bit6 の両方でキーオンし、どの仮説でも鳴る |
| K | K1〜K7 | キーオンの方式。08h だけ、20h の bit6 だけ、両方で入れて片方で切る、08h のスロットマスク |
| P | P11〜P46 | 左右の出力。20h の bit7・bit6 と 30h の bit0 の 6 通りを、テストレジスタ（0Ah・15h）の 4 通りの値で |
| D | D1A・D1B、D2A・D2B | 打ち直し。A で鳴らして離し、リリースの途中に B で打ち直す |
| S | SD2 | キーオンしない区間。D の組の間で、前の組のリリースの尾を消す |

```powershell
py mkopz.py   # パッチを作り直すときだけ
py mkhw.py <RUN_DIR> --port COMn --interface SPFM_LIGHT --module RE1-YM2151 --chip OPZ --test OPZKEY
py mkhw.py <RUN_DIR> --port COMn --interface SPFM_LIGHT --module RE1-YM2151 --light-slot 1 --test OPMKEY
# いつもどおり鳴らして録る（「実機で鳴らす」。台は録る前にリセットのスイートを走らせる）。判定は compare.py ではなく opzkey.py
py opzkey.py patches\opzkey.json <録音.wav> [<録音2.wav> ...]
py opzkey.py patches\opmkey.json <録音.wav> [<録音2.wav> ...]
```

`opzkey.py` は区間ごとに、L・R に鳴っているか（`LR`・`L`・`R`・`-`。区間の音程に無く、別の音程で鳴れば頭に `~`）、鍵を離した
後に止まるか（`stop`・`cont`）、D の B では打ち直しの落ち込み（`DAMP`・`continuous`）を出し、仮説ごとの見込みと並べる。見込みは
区間の書き込みを仮説ごとの模型に通して出す（模型の中身は `opzkey.py` の先頭の説明）。位置は、MARK1 と MARK2 の間隔から書き込み
1 件の時間を求めて時刻表を直し、区間ごとにその音程が鳴り始める位置で追い直す（リアルタイム再生では、区間の頭の書き込みの時間
だけ遅れが積もる）。`control/` に対照は無い（判定は対照と比べない。YMFMEngine は ymfm の OPZ の出力の片側しか出さない）。

確かめたこと（2026-11-29。`../plan.md` の経緯）：
- 判別力：ymfm の OPZ の描画は模型 `ymfm` と、YM2414-LLE の描画は模型 `lle` と、ymfm の OPM の描画は模型 `opm` と、35 区間すべてで
  合う。`ymfm` と `lle` は 32 区間で見込みが違う
- 実機の OPM（3 回）：模型 `opm`（データシート）と 35 区間すべてで合い、打ち直しは continuous
- 実機の OPZ（3 回）：区間ごとの記号は 3 回とも同じ。キーオン（K）と打ち直し（D）は `lle` と合い、`ymfm` と違う。出力（P）は、
  L と R を入れ替えると `lle` と合う（`../plan.md` の未決事項）
- 鳴らない録音（台の別の端子から録ったもの）は、「最初の目印（MARK1）の音が見つからない」と出して判定を使わない

判定の道具や模型を変えたら、描画で確かめ直す。`opzref/` の道具を組み（各ファイルの頭。YMEngine と YM2414-LLE をこのリポジトリの
隣に置く。YM2414-LLE は GPL-2.0 なので、このリポジトリには入れない）、作業用のディレクトリで：

```powershell
py opzref\timeline.py patches\opzkey.json <DIR>\opz.txt      # 最後の区間の終わり（ms）を出す。描く長さはそれに 500ms 足す
<DIR>\opzrender.exe OPZ <DIR>\opz.txt <DIR>\ymfm_opz.wav <長さ ms>
<DIR>\lle_render.exe <DIR>\opz.txt <DIR>\lle_opz.bin <長さ ms>   # 実時間の約 3 倍かかる
py opzref\lle_decode.py <DIR>\lle_opz.bin <DIR>\lle_opz.wav
py opzkey.py patches\opzkey.json <DIR>\ymfm_opz.wav <DIR>\lle_opz.wav --offline
```

ymfm の描画は模型 `ymfm` と、LLE の描画は模型 `lle` と、35 区間すべてで合うこと（OPM は `opmkey.json` を `opzrender.exe OPM` で描き、
模型 `opm` と合うこと）。2 つを一緒に渡すと、最後の「回をまとめて」に、記号が違う区間が 33 出る。

## OPZ の周波数の試験

OPZ の倍率のモード（MUL・FINE・DT2）と固定周波数のモード（FXR・FXF・FINE）で鳴る周波数を測り、YM2414-LLE の読みと
Undocumented Sound Chips の式の 2 つの見込みと比べる（`patches/opzfreq.json`。値は `mkopz.py` の `FREQ_RATIO`・`FREQ_FIXED`・
`freq_predict()`）。どの区間も CH0 の C2 だけを正弦波で鳴らし、KC は 4Ah。固定周波数は、録音の経路の低域で削られないよう
250Hz 以上の設定にしてある。

```powershell
py mkhw.py <RUN_DIR> --port COMn --interface SPFM_LIGHT --module RE1-YM2151 --chip OPZ --test OPZFREQ
# いつもどおり鳴らして録る。判定は opzfreq.py
py opzfreq.py patches\opzfreq.json <録音.wav> [<録音2.wav> ...]
```

`opzfreq.py` は区間ごとに、測った周波数、2 つの見込みとの比、判定（`LLE`・`page`・`both`・`neither`。許容は ±0.1%）を出す。
チップと録音機のクロックの比は MARK1・MARK2 で取って見込みに掛ける。位置合わせは `opzkey.py` と同じ。

確かめたこと（2026-11-29。`../plan.md` の経緯）：
- 判別力：YM2414-LLE の描画は、21 区間すべてで LLE の見込みに合う（16 区間は LLE だけ、5 区間は両方の見込みが同じ値）。
  ymfm の描画は、MUL = 0・FINE = 8 と FXF = 0・FINE = 8 の 2 区間だけ `neither`
- 実機の OPZ（3 回）：21 区間すべてで LLE の見込みに合い、判定は 3 回とも同じ

## 耳で聞き比べる

`compare.py` が見るのは、基音の周波数・大きさ・定位と、打楽器の音量だけで、音色は比べない。音色は、録音と対照を
区間ごとに「対照 → 実測」の順に並べた WAV で聞く。

```
py listen.py take1.wav --label MSE_OPLL_take1    # 既定：OPLL、DSAemuEngine、出力先 control_wav/
```

`control_wav/`（git 非追跡）に、対照（`DSAemuEngine_OPLL.wav`）、録音の再生部分（`MSE_OPLL_take1.wav`）、
聞き比べ（`AB_MSE_OPLL_take1_vs_DSAemuEngine.wav` と、区間の一覧の `.txt`）を書く。

- 対照は FitomEmuIF のオフライン描画で作る。FitomEmuIF.dll が `HWPlugin_InitOffline` を持つ版でないと、描画が
  飛ばされて失敗する。エンジンは 1 つだけ描く（`--engine`。`targets.py` の対照のエンジンから選ぶ）。`--chip` は試験の名前で、
  `OPL4AWM` には `--pcm-catalog` も要る（`control.py` と同じ）
- 聞き比べでは、実測の利得を、音程のある区間の基音の大きさの差の中央値で対照に合わせる。音色の違いは揃えない。
  全体を −6dBFS に揃えるので、聞く前に再生音量を下げておく
- 録音の再生部分には、電源を入れたときの衝撃音が頭に入ることがある
- 聴感は、聞く人の聴力と再生系の帯域に依る。高域の違いを拾える保証が無いので、判定の根拠には使わない。音色は
  `compare.py` も比べていない（基音と倍音 h2〜h5 まで）ので、高域は測定でも未確認
- 確認済み：MSE 単体の OPLL の録音 1 回と DSAemuEngine で、MSE+FS-CA1 の Y8950 の録音 1 回と DSAemuEngine・YMFMEngine で
  通した（描いた対照は `control/` の CSV と同じ値）。ほかのチップとエンジンは未検証

## 高域を帯域で比べる

`compare.py` は基音と倍音 h2〜h5 までしか比べない。それより上は、帯域ごとの大きさの表で見る。

```
py bands.py --control control_wav/DSAemuEngine_OPLL.wav take1.wav take2.wav take3.wav
```

- 区間ごとに 1/3 オクターブ帯域（250Hz〜20kHz）の大きさを出し、録音の利得を引いて対照と比べる。帯域ごとに、差
  （実測 − 対照）の中央値と範囲、回ごとの幅を出す。|中央値| が 6dB 以上の帯域に `!` を付ける（目安で、判定ではない）
- 録音の雑音の床から 10dB 上がらない帯域は使わない。実機のアナログ段の帯域は引いていない
- 対照の WAV は `listen.py` が `control_wav/` に描く
- 確認済み：MSE 単体の OPLL の録音 3 回と、MSE+FM-PAC の OPLL の録音 3 回（先頭の空きを 3000ms に延ばしたもの）を、DSAemuEngine で通した。
  MSE+FS-CA1 の Y8950 の録音 3 回（同じく 3000ms）を、DSAemuEngine と YMFMEngine で通した。録音に合成した音を足したコピーで、その帯域だけに
  差が出ることを見た。ほかのチップとエンジンは未検証

## 実機を使うときの注意

`../../CLAUDE.md` の「実機 (MGA)」に従う。要点：走らせる前に一声かける。break を送らない。MGA 以外のポートに送らない。
試験のプロファイルには `port` を必ず書く。

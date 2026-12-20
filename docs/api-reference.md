# FitomHwIF API リファレンス

---

## C++ コントローラ API (`include/`)

### 名前空間 `hw`

すべてのクラス・関数・定数は `hw` 名前空間に属する。

---

### `hw::HWError`

**ヘッダ:** `HWControllerBase.hpp`

すべてのコントローラが送出する例外クラス。`std::runtime_error` を継承する。

```cpp
try {
    ctrl.open();
} catch (const hw::HWError& e) {
    std::cerr << e.what() << "\n";
}
```

---

### `hw::HWControllerBase`

**ヘッダ:** `HWControllerBase.hpp`

全コントローラの共通基底クラス。コピー不可。

#### メンバ関数

```cpp
virtual void write(uint8_t slot, uint8_t addr, uint8_t data,
                   uint8_t a_high = 0) = 0;
```
指定スロットの指定アドレスにデータを書き込む。

| 引数 | 型 | 説明 |
|---|---|---|
| `slot` | `uint8_t` | スロット番号。RE1 は /EXSEL0-3、RE4 は BSEL0-3 に出すモジュールの番号 (0–15)、SPFMTower は 0–2 (CS1–CS3)、SPFMLight は 0–1 |
| `addr` | `uint8_t` | RE1/RE4: バスの A3–A0 の値 (0x00–0x0F)。SPFM 系・`MSXGCAController`・`RebirthBusAdapter`: チップのレジスタ番号 |
| `data` | `uint8_t` | 書き込みデータ |
| `a_high` | `uint8_t` | 拡張アドレスビット。RE1/RE4 では無視される。SPFMTower: bit0=A1, bit1=A2。SPFMLight: bit1=A1, bit2=A2, bit3=A3。`MSXGCAController`・`RebirthBusAdapter`: FITOM のポート番号 |

```cpp
virtual void reset(unsigned int pulseUs = 10u) = 0;
```
デバイスをリセットする。RE1/RE4 は /IC を `pulseUs` の間 (最低 1ms) 下げる。SPFM 系はソフトウェアコマンド方式のため `pulseUs` は無視される。

```cpp
[[nodiscard]] virtual bool isOpen() const noexcept = 0;
```
デバイスが使用可能状態かを返す。

```cpp
[[nodiscard]] virtual uint64_t streamTimeUs() const;
virtual void padUs(unsigned us);
```
チップの書き込みの後の待ちを作るための 2 つ。`streamTimeUs` は書き込みの流れの時刻 [µs] で、2 回呼んだ値の差が、
その間にチップの側で少なくとも経った時間になる。`padUs` は流れに少なくとも `us` の間を入れる。
既定はホストの時計とホストでの空回り (`RE4Controller`)。`SPFMLight` と `RE1Controller` は送ったバイト数で時刻を数え、`SPFMLight` は 80h を、`RE1Controller` はどのラッチも取り込まないバイトを詰めて間を入れる。

```cpp
virtual void discardInput();
```
装置から届いて溜まっている、誰も読まないバイトを捨てる。既定は何もしない。`RE1Controller` を Windows で使うときは、
0.3 秒より短い間隔で呼ぶ (呼ばないと、書き込みがチップに届くまでの時間が ms の桁で揺れる)。`fitom_hw` は 50ms ごとに呼ぶ。
ほかのメンバ関数と同時に呼ばないこと。

```cpp
virtual void writeBlock(uint8_t slot, uint8_t startAddr,
                        const uint8_t* data, std::size_t len);
```
`write()` を繰り返す共通実装。アドレスは `startAddr` から順にインクリメントされ、下位 4bit でマスクされる。

---

### `hw::RE1Controller`

**ヘッダ:** `RE1Controller.hpp`  
**依存:** Windows は FTDI D2XX (`ftd2xx.h`。実行時に `ftd2xx.dll`)、ほかは libftdi1 (`FtdiPort.hpp` 経由)  
**対象ハードウェア:** RE1MB00GS / RE1-EXT400 (FT245R)

`HWControllerBase` を継承。コピー不可、ムーブ可。

#### ピン接続

FT245R を非同期ビットバングモード (8 本とも出力) で使う。D0-D7 は 3 つの 74HC574 につながる。

| ピン | RE1 での役目 |
|---|---|
| D0-D3 | ラッチに送る 4 bit |
| D4 | D0-D7 のラッチのクロック。4 bit ずつ 2 回で、下位、上位の順に詰める |
| D5 | A0-A3 と /EXSEL0-3 のラッチのクロック。A0-A3、/EXSEL0-3 の順に詰める |
| D6 | 制御のラッチのクロック。4 bit の bit0 が /WR、bit1 が /RD (常に High)、bit2 が /IC、bit3 が /BSEL |
| D7 | アクセスランプ (Low で点く) |

1 回の `write` は 16 バイトで、A0-A3 と /EXSEL0-3、D0-D7 を詰めてから /BSEL を下げ、/WR を下げて上げ、/BSEL を上げる。
バイトは 4µs ほどの間隔でピンに出る。`slot` (0〜15) をそのまま 2 進で /EXSEL0-3 に出す (High が 1)。
RE1-EXT400 はこれをデコードして各スロットのモジュールを選ぶ。RE1-EXT400 をつながないときは /EXSEL0-3 を見る者がいないので、
`slot` は 0 だけを使う。RE1-EXT400 を使うときは、マザーボードのモジュールのソケット (CN1) にモジュールを挿さない
(/BSEL を受けるので、どのスロットへの書き込みも受け取る)。`reset` は /IC を最低 1ms 下げる (指定がそれより短くても延ばす)。
書き込みの後の待ち (`padUs`) は、どのラッチも取り込まないバイトを 1µs に 1 個の数で送って作る。実際の待ちは指定の 4 倍ほどになる。

#### メンバ関数

```cpp
RE1Controller();
```
デバイスはまだオープンしない。Windows では、`ftd2xx.dll` はオープンするときに読み込む。読み込めなければオープンが
`hw::HWError` を投げる。

```cpp
void open(int vid = 0x0403, int pid = 0x6001);
```
VID/PID でデバイスをオープンする。同種デバイスが 1 台のみの場合に使用する。

```cpp
void openByDescription(const std::string& description,
                       int vid = 0x0403, int pid = 0x6001);
```
EEPROM に書き込まれたデスクリプション文字列 (完全一致) でデバイスを識別してオープンする。

```cpp
void openBySerial(const std::string& serial,
                  int vid = 0x0403, int pid = 0x6001);
```
シリアル番号でデバイスを識別してオープンする。複数台接続時の推奨手段。`serial` は EEPROM に書き込まれたシリアル番号文字列。

```cpp
void openByIndex(unsigned int index,
                 int vid = 0x0403, int pid = 0x6001);
```
同じ VID/PID のデバイスの中での順番 (0始まり) でオープンする。シリアル番号未設定時に使用する。順番は USB 抜き差しで変わる点に注意。
FT232R を使う SPFM なども同じ VID/PID なので、ほかの FTDI のデバイスがつながっているときは使わない。

Windows では、ほかのプログラムが開いているデバイス (COM ポートとして開いているものを含む) は、デスクリプションでも
シリアル番号でも見つからず、順番にも数えない。見つからないときの `hw::HWError` のメッセージに、同じ VID/PID で
見えたデバイスのデスクリプションとシリアル番号と、ほかで開かれているデバイスの数が入る。

```cpp
void close() noexcept;
```
デバイスをクローズする。デストラクタでも自動的に呼ばれる。

---

### `hw::RE4Controller`

**ヘッダ:** `RE4Controller.hpp`  
**依存:** Windows は FTDI D2XX (`ftd2xx.h`。実行時に `ftd2xx.dll`)、ほかは libftdi1 (`FtdiPort.hpp` 経由)  
**対象ハードウェア:** RE4 (FT2232D)

`HWControllerBase` を継承。コピー不可、ムーブ可。

#### ピン接続

FT2232D を MCU Host Bus Emulation モードで使う。このモードは両方のチャンネルのピンを使い、
コマンドはチャンネル A で受ける。

| ピン | MCU モードでの役目 | RE4 での信号 |
|---|---|---|
| BD0-BD3 | A8-A11 | A0-A3 |
| BD4-BD7 | A12-A15 | BSEL0-BSEL3 (モジュールの番号。モジュールエキスパンダーがデコードする) |
| AD0-AD7 | AD0-AD7 | D0-D7 |
| BC3 | WR# | /WR |
| BC2 | RD# | /RD |
| BC0 | CS# | /BSEL (エキスパンダーを使わないとき、ジャンパでつなぐ) |
| AC0 | I/O0 | /IC (アクティブ Low) |
| AC2 | IORDY | GND に落とす。/WR の幅が 1 クロックから 6 クロック (標準 500ns) に延び、YM2608・Y8950 などの要求を満たす |

1 回の `write` は、拡張アドレスの書き込みのコマンド 1 回になる。`reset` は /IC を最低 1ms 下げる (指定がそれより短くても延ばす)。`slot` (0〜15) をそのまま 2 進で BSEL0-BSEL3 に出す。
エキスパンダーを使わないときは BSEL0-BSEL3 を見る者がいないので、`slot` は 0 だけを使う。開くときに、チップがコマンドを解釈することを
確かめる。応答が無ければ `hw::HWError` を投げる。

#### メンバ関数

`RE1Controller` と同一のシグネチャで `open()` / `openByDescription()` / `openBySerial()` / `openByIndex()` / `close()` を提供する。デフォルト VID/PID は `0x0403` / `0x6010`。
デスクリプションとシリアル番号は EEPROM に書いたもの (チャンネルの文字を付けない) を渡す。Windows の D2XX はチャンネルごとに
デバイスを並べ、シリアル番号の末尾にチャンネルの文字 (A、B) を付ける。`RE4Controller` はチャンネル A を選ぶ。

---

### `hw::SPFMBase`

**ヘッダ:** `SPFMController.hpp`  
**依存:** Boost.Asio

`HWControllerBase` を継承した SPFM 系共通基底クラス。直接インスタンス化しない。

`isOpen()` はシリアルポートの open 状態を返す。

初期化とリセットで装置の応答 (2 バイト) を待つのは `kResponseTimeout` (200 ms) まで。応答が無ければ失敗として扱う。

---

### `hw::SPFMTower`

**ヘッダ:** `SPFMController.hpp`  
**対象ハードウェア:** SPFM FM の塔 (通常版 625000 bps / 高速版 1500000 bps / 3000000 bps の版)

```cpp
explicit SPFMTower(const std::string& portName);
```
3000000 → 1500000 → 625000 bps の順に試してオープンし初期化する。初期化の応答が `"OK"` か `"T2"` なら開けたとする。

```cpp
SPFMTower(const std::string& portName, uint32_t baud);
```
ボーレートを明示してオープンする。`baud` は `3000000`・`1500000`・`625000` のどれか。ほかの値は `hw::HWError`。

```cpp
void write(uint8_t slot, uint8_t addr, uint8_t data, uint8_t a_high = 0) override;
```
`slot` は `kSpfmTowerChips` の添字 (0〜2)。それ以外は `hw::HWError`。`a_high` の bit0=A1, bit1=A2 (OPNA 拡張 FM 部アクセス時に使用)。
コマンド・レジスタ・値の 3 バイトの後に、`nopsFor` の数の NOP (80h) を続けて送る。

```cpp
static uint8_t commandByte(uint8_t slot, uint8_t a_high, bool t2);
```
データ送信コマンドの 1 バイト目を返す。`t2` が `false` なら、bit7 を 1、出力する CS だけを 0 にし、A1・A2 を下位 2 bit に置いた値
(スロット 0 は `E0h`、1 は `D0h`、2 は `B0h`)。`t2` が `true` (初期化の応答が `"T2"` の版) なら、bit0 を 1 にし、A1・A2 を 2 bit 左に置く
(スロット 0 は `E1h`、ポート 1 は `E5h`、1 は `D1h`、2 は `B1h`)。

```cpp
static unsigned nopsFor(uint32_t baud, bool t2, uint8_t slot, uint8_t a_high, uint8_t addr);
```
書き込みの後に詰める NOP の数。OPNA は 3 (ポート 1 の 08h で +3、ポート 0 の 10h で +5)、OPM は 4、OPNB は 3 (ポート 2 は 0、
ポート 1 の 00h で +5)。`t2` なら 2 倍。`baud` が 1500000 未満なら 0。

```cpp
void reset(unsigned int pulseUs = 10u) override;  // pulseUs 無視。初期化と同じ FFh を送り、"OK" か "T2" を待つ
void nop();                                         // NOP コマンド送信 (1500000 bps と 3000000 bps の版)
uint32_t baud() const noexcept;                     // 開けた速さ
bool isT2() const noexcept;                         // 初期化の応答が "T2" だったか
static bool isInitResponse(const uint8_t r[2]);     // 初期化の 2 バイトの応答が "OK" か "T2" か
static bool isT2Response(const uint8_t r[2]);       // 初期化の 2 バイトの応答が "T2" か
```
FFh を送る前に、受信バッファに残ったバイトを捨てる。

#### 塔の構成

```cpp
struct SPFMTowerChip { const char* chip; int clock; uint8_t cs; unsigned adpcmRamKb; };
inline constexpr SPFMTowerChip kSpfmTowerChips[] = {
    {"OPNA", 8000000, 0x60, 256},   // スロット 0: CS1
    {"OPM",  4000000, 0x50, 0},     // スロット 1: CS2
    {"OPNB", 8000000, 0x30, 0},     // スロット 2: CS3
};
```
塔のチップ・クロック・CS は基板で決まっている。プラグインはこの表から塔のスロットを作る。

```cpp
inline constexpr uint32_t kSpfmTowerBauds[] = {3000000, 1500000, 625000};
```
開くときに試す速さ。この順に試す。

---

### `hw::SPFMLight`

**ヘッダ:** `SPFMController.hpp`  
**対象ハードウェア:** SPFM Light FM の台 (1500000 bps)

```cpp
explicit SPFMLight(const std::string& portName);
```
1500000 bps で接続し、インターフェース確認 (`"LT"` 応答) とリセットを行う。

```cpp
void write(uint8_t slot, uint8_t addr, uint8_t data, uint8_t a_high = 0) override;
```
`slot` は 0 または 1。`a_high` の bit1=A1, bit2=A2, bit3=A3 (bit0=A0 は強制 0)。

```cpp
void reset(unsigned int pulseUs = 10u) override;  // pulseUs 無視
void nop();
```

---

### `hw::spfmAutoDetect()`

**ヘッダ:** `SPFMController.hpp`

```cpp
std::unique_ptr<hw::HWControllerBase> spfmAutoDetect(const std::string& portName);
```

指定ポートを SPFMLight → SPFMTower の順で試み、接続できたほうのインスタンスを返す。両方失敗した場合は `hw::HWError` を送出する。

---

### `hw::MSXGCAController`

**ヘッダ:** `MSXGCAController.hpp`  
**依存:** nlohmann/json (カートリッジ定義)。Windows では setupapi  
**対象ハードウェア:** MSXPLAYer Game Cartridge Adapter (MGA) と、そこに挿した MSX 用の音源カートリッジ

`HWControllerBase` を継承。コピー不可。

書き込みを MGA のスクリプト (4 バイトの命令列) に直して貯め、内部のスレッドが MGA へ送って実行させる。
チップごとの待ち (`MSXGCASlotConfig::waits`) はスクリプトの Wait 命令で挟む。`write()` は貯めるだけで戻る。

```cpp
MSXGCAController(const std::string& port, std::vector<MSXGCASlotConfig> slots);
MSXGCAController(const std::string& port, std::vector<MSXGCASlotConfig> slots, Options options);
```
MGA を開き、カートリッジの有無を確かめ (`SCHK`。カートリッジ定義の `slot_detect` が `false` のカートリッジだけなら送らない)、スロットの電源を入れ (`SPON`)、スロットをリセットし (`SRST`)、カートリッジ定義の `init` を書く。
カートリッジ定義に `power_on_wait_ms` があれば、`SPON` と `SRST` の間、`SRST` と `init` の間で、それぞれその時間待つ (同じ MGA の定義のうち最大の値)。
`port` が空なら USB の ID (VID:PID = 0B49:26D2) で MGA を探し、1 台だけ見つかったときに使う。
`port` を指定しても、USB の ID が MGA でなければ開かずに `hw::HWError` を送出する。
開くときに MGA が `HVER` に答えなければ、前の実行が送信の途中で止まり、MGA が `BRCV` の本体の残りを待っているとみなす。
改行 (LF) を最大 `kRegionSize` + 64 バイト送って埋めてから、`HVER` を送り直す。それでも答えなければ、スロットの電源を入れずに `hw::HWError` を送出する。

```cpp
struct MSXGCASlotConfig {
    uint8_t       slotNo;         // write() の slot に渡す番号
    int           cartridgeSlot;  // MGA のスロット (1 か 2)
    CartridgeDef  cartridge;      // カートリッジ定義 (CartridgeCatalog から写す)
    std::size_t   chipIndex;      // cartridge.chips の添字
    ChipWaitTable waits;          // チップの待ち (ChipWaitCatalog::forChip から写す)。既定は待たない
};
```

```cpp
void write(uint8_t slot, uint8_t addr, uint8_t data, uint8_t a_high = 0) override;
```
`a_high` はチップの口 (カートリッジ定義の `ports[]` の添字)。口が無い、または窓の外のレジスタなら `hw::HWError`。
MGA が応答しない・スクリプトが失敗したなどでエラーの状態になると、以後の `write()` は `hw::HWError` を送出し、`isOpen()` は `false` を返す。

```cpp
void reset(unsigned int pulseUs = 10u) override;  // pulseUs 無視
```
MGA の `SRST` でスロットをリセットし、カートリッジ定義の `init` を書き直す。貯めた書き込みを送り切るまで待つ。
`power_on_wait_ms` があれば、`SRST` と `init` の間でその時間待つ。

```cpp
void flush();
```
貯めた書き込みを送り、MGA が実行し終えるまで待つ。エラーの状態なら `hw::HWError`。

```cpp
void shutdown();
```
貯めた書き込みを送り切ってからスレッドを止め、スロットの電源を切る (`SPOFF`)。デストラクタも同じことをする。二度目以降は何もしない。

---

### `hw::CartridgeCatalog`

**ヘッダ:** `MSXGCACatalog.hpp`

カートリッジ定義ファイル (`msxgca_cartridges.json`) を読む。書式は `profile-reference.md` の「MSXGCA のカートリッジ定義」。

```cpp
static CartridgeCatalog load(const std::filesystem::path& path);
static CartridgeCatalog parse(const nlohmann::json& root);
const CartridgeDef* find(const std::string& name) const;  // 無ければ nullptr
```
書式が違えば、どこが違うかを添えて `hw::HWError` を送出する。

```cpp
// CartridgeDef
std::size_t chipIndex(const std::string& key) const;          // プロファイルの chip と同じ選び方
int         chipClock(std::size_t index, int slotClock = 0) const;  // slotClock が 0 なら定義の slot_clock
bool        usesSlotClock() const;                            // "clock": "slot" のチップがあるか
```
`chipIndex` は、`key` と名前が一致するチップか、種類が一致するただ 1 つのチップの添字を返す。
無いか 1 つに決まらなければ `hw::HWError` を送出する。

---

### `hw::RebirthCatalog`

**ヘッダ:** `RebirthModules.hpp`

RE:Birth のモジュール定義ファイル (`rebirth_modules.json`) を読む。書式は `profile-reference.md` の「RE:Birth のモジュール定義」。

```cpp
static RebirthCatalog load(const std::filesystem::path& path);
static RebirthCatalog parse(const nlohmann::json& root);
const RebirthModule* find(const std::string& name) const;  // 無ければ nullptr

// RebirthModule
Choice choose(const std::string& key) const;  // プロファイルの chip と同じ選び方。Choice は { chipIndex, chip }
```
書式が違えば、どこが違うかを添えて `hw::HWError` を送出する。
`choose` は、`key` が空ならチップが 1 つのモジュールの既定のチップを、`key` がチップの名前ならその既定のチップを、
それ以外は `key` を載せられるただ 1 つのチップを選ぶ。

---

### `hw::RebirthBusAdapter`

**ヘッダ:** `RebirthModules.hpp`

RE1・RE4・SPFM Light のコントローラを包み、FITOM のレジスタの書き込み (`addr` = レジスタ番号、`a_high` = ポート番号) を、
スロットに載ったモジュールのポートの定義でコントローラの書き込みに直す。プラグインは RE1・RE4・SPFM Light をこれで包む。

```cpp
enum class Mode { Bus, SpfmLight };
RebirthBusAdapter(std::unique_ptr<HWControllerBase> inner, Mode mode,
                  std::map<uint8_t, std::vector<RebirthPort>> portsBySlot,
                  std::map<uint8_t, ChipWaitTable> waitsBySlot);
```

| `Mode` | 1 回のレジスタの書き込み |
|---|---|
| `Bus` (RE1・RE4) | `inner.write(slot, port.address, addr)` の後に `inner.write(slot, port.data, data)` |
| `SpfmLight` | `inner.write(slot, addr, data, port.address & 0x0E)` (台が A0 を受け持つ) |

`portsBySlot` に無いスロット、モジュールに無いポートへの書き込みは `hw::HWError`。`SpfmLight` で、`address` が偶数で
`data` が `address + 1` でないポートを渡すと、コンストラクタが `hw::HWError` を送出する。`writeBlock` はレジスタ番号を切り詰めない。

待ちは `waitsBySlot` のそのスロットの表から引き、`inner` の `streamTimeUs` と `padUs` で作る。`Bus` ではアドレスと値の
間に「アドレスの後」を置く。同じスロットへの次の書き込みの前には、「データの後」のうち、まだ経っていない分を置く。
`waitsBySlot` に無いスロットは待たない。`SpfmLight` では、アドレスと値を台が続けて書くので、「アドレスの後」は置けない。

---

### `hw::ChipWaitCatalog`

**ヘッダ:** `ChipWaits.hpp`

チップの書き込みの後の待ちのファイル (`chip_waits.json`) を読む。書式は `profile-reference.md` の「チップの書き込みの後の待ち」。

```cpp
static ChipWaitCatalog load(const std::filesystem::path& path);
static ChipWaitCatalog parse(const nlohmann::json& root);
ChipWaitTable forChip(const std::string& chip) const;  // 無ければ既定値で、範囲の上書きを持たない表
bool          contains(const std::string& chip) const;

// ChipWaitTable
WriteWait lookup(uint8_t port, uint8_t reg) const;      // { afterAddressUs, afterDataUs }
```
書式が違えば、どこが違うかを添えて `hw::HWError` を送出する。`lookup` は、`port` と `reg` に当たる範囲があれば
その値でチップの値を上書きして返す。

---

### ADPCM メモリローダー (`AdpcmLoader.hpp`)

**ヘッダ:** `AdpcmLoader.hpp`  
**依存:** `HWControllerBase.hpp` のみ

チップ種別ごとの ADPCM メモリ書き込みユーティリティ。プラグイン層 (`HWPluginImpl.cpp`) から利用され、PCM カタログの各エントリをチップに転送する際の下請けとして働く。詳細なプロファイル連携は [プロファイルリファレンス](profile-reference.md#pcm-カタログとの連携) を参照。

```cpp
struct AdpcmVoice {
    uint32_t staddr = 0; // チップアドレス空間上の開始アドレス
    uint32_t length = 0; // 確保ブロックサイズ (バイト or ビット単位はチップ依存)
};
```
ロード先チップ内のアドレス管理用エントリ。`prog` 番目のボイスがどこに配置されたかを記録し、次の `prog` の開始アドレス算出に使う。現在はカタログ側が prog=0 の 1 エントリのみを使用する。

```cpp
struct ChipAdpcmRegmap {
    static constexpr ChipAdpcmRegmap opna();
    static constexpr ChipAdpcmRegmap y8950();
};
```
OPNA (YM2608) / Y8950 (YM3801) のチップ内蔵 ADPCM-B メモリ書き込みに使うレジスタアドレス一式。
OPNA はポート 1 (`a_high` = 1) の ADPCM-B のレジスタに書く。Y8950 の 08h は 0 (256Kbit DRAM) で書く。
OPL2EX (Y8960) は `y8950()` で書く (レジスタの配置と番地の単位が Y8950 と同じ)。

```cpp
void loadAdpcmDelta(HWControllerBase& ctrl, uint8_t slot_no,
                     const ChipAdpcmRegmap& regmap,
                     std::vector<AdpcmVoice>& voices, int prog,
                     const uint8_t* data, size_t length,
                     size_t ramBytes = 0);
```
OPNA / Y8950 / OPL2EX の ADPCM-B メモリへレジスタ経由で直接書き込む。PCM カタログの `"ADPCM-B"` エントリに対応。アドレス単位は bit (÷32)。`prog` が 1 以上のときは、256Kbit (32KB) の境界をまたぐなら次の境界へ揃える。`prog` 0 は番地 0 から揃えずに書く。
`ramBytes` が 0 でなければ、RAM に入らない分のデータは書かない。

```cpp
void loadAdpcmOpnbB(HWControllerBase& ctrl, uint8_t slot_no,
                     std::vector<AdpcmVoice>& voices, int prog,
                     const uint8_t* data, size_t length);
void loadAdpcmOpnbA(HWControllerBase& ctrl, uint8_t slot_no,
                     std::vector<AdpcmVoice>& voices, int prog,
                     const uint8_t* data, size_t length);
```
SPFM FM の塔の OPNB (YM2610) の ADPCM-B / ADPCM-A メモリへ、YM2610 の装置の A2 側の書き込み口 (`a_high` = 2) から書き込む。00h〜02h に先頭の番地、03h に書き先 (0 = ADPCM-B、1 = ADPCM-A)、04h にデータを順に書く。PCM カタログの `"OPNB_ADPCM-B"` / `"ADPCM-A"` エントリに対応。256byte アライン。`loadAdpcmOpnbA` のみ、`prog` が 1 以上のとき 1MB 境界チェックを行う。

```cpp
struct ChipMemory { const char* memory; const char* catalogKey; };
std::vector<ChipMemory> chipMemories(const std::string& chip);

enum class MemoryPath { None, OpnaRegisters, Y8950Registers, SpfmTowerOpnbA, SpfmTowerOpnbB };
MemoryPath memoryPath(const std::string& ifType, const std::string& chip, const std::string& memory);
```
`chipMemories` はチップが持つメモリの名前 (`"ADPCM_A"` / `"ADPCM_B"`) とカタログキーの一覧を返す。OPNA・Y8950・OPL2EX は ADPCM_B だけ、OPNB は ADPCM_A と ADPCM_B。`memoryPath` は、インターフェースの種類 (プロファイルの `type`) とチップとメモリの組から書き方を返す。書けない組は `MemoryPath::None`。

---

### `hw::FTDIDeviceInfo` と `hw::ftdiEnumerate()`

**ヘッダ:** `FTDIDeviceInfo.hpp`  
**依存:** Windows は FTDI D2XX (`ftd2xx.h`。実行時に `ftd2xx.dll`)、ほかは libftdi1、libusb-1.0

```cpp
struct FTDIDeviceInfo {
    int         vid;
    int         pid;
    std::string manufacturer; // Windows では空
    std::string description;
    std::string serial;       // EEPROM 未設定の場合は空
    bool        opened;       // Windows: ほかのプログラムが開いている
};

std::vector<FTDIDeviceInfo> ftdiEnumerate(int vid = 0, int pid = 0);
void ftdiPrintDevices(const std::vector<FTDIDeviceInfo>& devices);
```

接続中の FTDI デバイスを列挙する。`vid` / `pid` で絞り込める (0 = すべて)。`ftdiPrintDevices()` はデバッグ用の標準出力への一覧表示。

Windows では D2XX の一覧から作る。2 チャンネルのチップはチャンネルごとに並び、シリアル番号の末尾にチャンネルの文字が付く。
ほかのプログラムが開いているデバイスは `opened` だけが立ち、VID/PID・デスクリプション・シリアル番号は取れない
(`vid` / `pid` で絞り込んでも残る)。

**使用例:**
```cpp
#include "FTDIDeviceInfo.hpp"

auto devices = hw::ftdiEnumerate();
hw::ftdiPrintDevices(devices);
// [0] 0403:6001  FT245R USB FIFO       serial="ABCD1234"

hw::RE1Controller re1;
re1.openBySerial(devices[0].serial);
```

---

## IHWPlugin C API (`plugin_sdk/include/fitom/IHWPlugin.h`)

FITOM_X コアが `fitom_hw.dll` / `libfitom_hw.so` を通じて呼び出す C API。

### 型定義

```c
typedef enum HWResult {
    HW_OK              =  0,
    HW_ERR_NOT_FOUND   = -1,
    HW_ERR_OPEN_FAILED = -2,
    HW_ERR_IO          = -3,
    HW_ERR_INVALID_ARG = -4,
} HWResult;

typedef struct HWDeviceOpaque* HWHandle;
```

### プラグイン情報

```c
const char* HWPlugin_GetName();
```
プラグイン名 `"FitomHwIF"` を返す。初期化状態に関わらず常に成功する。

### 初期化

```c
HWResult HWPlugin_Init(const char* profile_path);
```

プロファイルを読み込み、定義されたインターフェースをすべてオープンする。DLL のロード後、他の関数より前に 1 回呼ぶ。`profile_path` に `nullptr` または空文字を渡すと、既定の場所からプロファイルを探す (探索順は [プロファイルリファレンス](profile-reference.md) を参照)。

| 戻り値 | 条件 |
|---|---|
| `HW_OK` | 初期化に成功した |
| `HW_ERR_INVALID_ARG` | プロファイルが見つからない、または内容が不正 (`pcm_catalog` が指すカタログを読めない場合を含む) |
| `HW_ERR_OPEN_FAILED` | デバイスをオープンできなかった。または初期化済みの状態で再度呼んだ |

失敗した場合は未初期化の状態に戻る。原因を取り除いてから再度呼び出せる。

### シャットダウン

```c
void HWPlugin_Shutdown();
```

`IHWPlugin` の任意関数。FITOM は DLL をアンロードする前にこの関数を探し、見つかれば呼ぶ。

インターフェースごとの遅延送出スレッドをすべて停止し、終了を待ってから戻る。キューに残っている書き込みは、停止の直前にすべて送出する。`HWPlugin_Init` が成功していなければ何もしない。

`HWPlugin_Shutdown` の後は、`HWPlugin_SetDelaySamples` で遅延を設定したデバイスへの `HWPlugin_Write` は送出されない。遅延を設定していないデバイスへの書き込みは、そのまま送出される。

この関数が呼ばれないままプロセスが終了した場合も、プラグインの終了処理で同じ停止を行う。

### デバイス列挙

```c
const char* HWPlugin_Enumerate();
void        HWPlugin_FreeString(const char* str);
```

`HWPlugin_Enumerate()` はプロファイルに定義済みのインターフェース一覧を JSON 配列文字列で返す。呼び出し元は `HWPlugin_FreeString()` で解放すること。**`HWPlugin_Init` が成功する前に呼ぶと `nullptr` を返す。**

**返却フォーマット:**
```json
[
  { "type": "RE1",        "description": "RE1MB00GS", "index": 0 },
  { "type": "RE4",        "description": "RE4-A",     "index": 0 },
  { "type": "SPFM_TOWER", "port":   "COM4",     "index": 0 },
  { "type": "SPFM_LIGHT", "port":   "COM6",     "index": 0 }
]
```
`description` / `serial` のどちらかが設定されていればそれを付加する (`description` 優先)。SPFM 系は常に `port` を付加する。

### デバイス開閉

```c
HWResult HWPlugin_Open(const char* params_json, HWHandle* out_handle);
void     HWPlugin_Close(HWHandle handle);
```

`HWPlugin_Open()` は `params_json` を解析し、プロファイルに定義されたスロットを特定してハンドルを返す。エンジン本体は `PluginRegistry` が管理するため、Open/Close の繰り返しは安全。`params_json` のフォーマットは [プロファイルリファレンス](profile-reference.md) を参照。`HWPlugin_Init` が成功する前に呼ぶと `HW_ERR_OPEN_FAILED` を返す。

### I/O

```c
HWResult HWPlugin_Write(HWHandle handle, uint16_t addr, uint8_t data);
HWResult HWPlugin_WriteBlock(HWHandle handle, uint8_t startAddr,
                              const uint8_t* data, size_t len);
HWResult HWPlugin_Reset(HWHandle handle, unsigned int pulse_us);
```

`HWPlugin_Write()` / `HWPlugin_WriteBlock()` はスレッドセーフ。MIDI 処理スレッドから並行して呼ばれる。

**アドレス変換規則:**

```
addr 上位 8bit (addr >> 8)   → a_high (SPFM 拡張アドレス / OPL3 Array1 等)
addr 下位 8bit (addr & 0xFF) → チップレジスタアドレス
```

RE1・RE4・SPFM Light では、上位 8bit をポート番号として、スロットに載ったモジュールの定義でバスの書き込みに直す
(`hw::RebirthBusAdapter`)。

### メタ情報

```c
int    HWPlugin_GetClock(HWHandle handle);          // マスタークロック [Hz]
int    HWPlugin_GetPanpot(HWHandle handle);          // パノラマ設定値
bool   HWPlugin_IsOpen(HWHandle handle);             // 使用可能状態か
```

### レイテンシ同期

```c
uint32_t HWPlugin_GetLatencySamples(HWHandle handle);
void     HWPlugin_SetDelaySamples(HWHandle handle, uint32_t delay_samples);
```

物理チップ実装では `HWPlugin_GetLatencySamples()` は常に `0` を返す。`HWPlugin_SetDelaySamples()` で遅延量 (サンプル数) を設定すると、以降の `HWPlugin_Write()` がその分だけキューイングされて送出される。`delay_samples == 0` の場合は即時送出 (遅延なし)。

### 部位ごとのゲイン

```c
uint32_t    HWPlugin_GetPartCount(HWHandle handle);
const char* HWPlugin_GetPartName(HWHandle handle, uint32_t index);
HWResult    HWPlugin_SetPartGain(HWHandle handle, const char* part,
                                 float gain_l, float gain_r);
HWResult    HWPlugin_GetPartGain(HWHandle handle, const char* part,
                                 float* out_gain_l, float* out_gain_r);
```

チップが別々の端子から出す出力 (OPNA の FM と SSG 等) を部位と呼び、そのゲインを調整するための関数群。`IHWPlugin` の任意関数で、4 関数を組でエクスポートする。

このプラグインが扱うインターフェースの多くは、ゲインを調整できない (部位のミックスはボード上の回路で決まる)。MSXGCA の Y8960 は音源ごとの音量を持つが、このプラグインは触らず、リセットの値 (最大) のまま使う。そのため、どのデバイスも部位を持たないものとして答える。

| 関数 | 戻り値 |
|---|---|
| `HWPlugin_GetPartCount` | 常に `0` |
| `HWPlugin_GetPartName` | 常に `nullptr` |
| `HWPlugin_SetPartGain` | 常に `HW_ERR_INVALID_ARG` |
| `HWPlugin_GetPartGain` | 常に `HW_ERR_INVALID_ARG` (`out_gain_l` / `out_gain_r` には書き込まない) |

初期化状態とハンドルの値に関わらず、同じ値を返す。

### マスターボリューム (実装しない任意関数)

```c
HWResult HWPlugin_SetMasterVolume(HWHandle handle, uint8_t volume);
```

デバイスの音声出力にマスターボリュームを掛けるための `IHWPlugin` の任意関数。このプラグインはエクスポートしない。実機のチップの出力の多くには、プラグインから音量を掛けられるミキサーが無いため。MSXGCA の Y8960 はマスター音量を持つが、このプラグインは触らず、リセットの値 (最大) のまま使う。FITOM はエクスポートが無ければ呼ばない。

### オフライン描画 (実装しない任意関数)

```c
HWResult HWPlugin_InitOffline(const char* profile_path, uint32_t sample_rate);
HWResult HWPlugin_Render(float* out, uint32_t frames);
```

音声デバイスへ出さずに音を描画して返すための `IHWPlugin` の任意関数の組。SMF を WAV へ変換する `fitom_render` が使う。このプラグインはどちらもエクスポートしない。実機のチップの音を取り込む手段が無いため。

---

## インクルード順序の注意 (Windows)

Boost.Asio は `winsock2.h` を使用するため、`windows.h` より前にインクルードしなければならない。

```cpp
// 正しい順序
#include "SPFMController.hpp"   // boost/asio → winsock2.h を先に確保
#include "RE1Controller.hpp"
#include "RE4Controller.hpp"
```

#pragma once

/**
 * SPFMController.hpp
 * SPFM / SPFM Light インターフェース制御クラス
 *
 * 対応ハードウェア:
 *   - SPFM FM の塔（通常版）: 625000 bps
 *   - SPFM FM の塔（高速版）: 1500000 bps
 *   - SPFM FM の塔（3000000 bps の版）: 仕様書に無い。初期化の応答が "T2" で、書き込みのコマンドの形が違う
 *   - SPFM Light FM の台   : 1500000 bps
 */

#include "HWControllerBase.hpp"

#include <boost/asio.hpp>
#include <boost/asio/serial_port.hpp>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <string>

#ifndef _WIN32
#include <termios.h>
#endif

namespace hw {

// ─── 「FM の塔」の構成 ───────────────────────────────────────────────────────

// 塔は、どの CS にどのチップが載り、どのクロックで動くかが基板で決まっている。スロット番号はこの表の添字。
// 定位も固定で、プロファイルで指定させない。FITOM に返す pan は 0 (ステレオ)
struct SPFMTowerChip {
    const char* chip;
    int         clock;
    uint8_t     cs;          // コマンドのバイトの上位。出力する CS だけが 0
    unsigned    adpcmRamKb;  // ADPCM-B の RAM。0 なら制限しない
};

// OPNA の 256KB は ADPCM-B が指せる上限 (16 bit の番地 × 32 bit)
inline constexpr SPFMTowerChip kSpfmTowerChips[] = {
    {"OPNA", 8000000, 0x60, 256},
    {"OPM",  4000000, 0x50, 0},
    {"OPNB", 8000000, 0x30, 0},
};

inline constexpr std::size_t kSpfmTowerSlots = sizeof(kSpfmTowerChips) / sizeof(kSpfmTowerChips[0]);

// 塔のファームの版ごとの速さ。開くときは上から順に試す。順は SCCI (scci.dll) の塔の開き方と同じ。
// 3000000 は仕様書に無い (ファームが公開されておらず、仕様書の後に足された版とみている)
inline constexpr uint32_t kSpfmTowerBauds[] = {3000000, 1500000, 625000};

// ─────────────────────────────────────────────────────────────────────────────
// SPFMBase
// ─────────────────────────────────────────────────────────────────────────────

class SPFMBase : public HWControllerBase {
public:
    ~SPFMBase() override = default;

    [[nodiscard]] bool isOpen() const noexcept override {
        return port_.is_open();
    }

    // SPFMPlayer の ReadTotalTimeoutConstant 100ms + Multiplier 50ms × 2 バイトと同じ長さ
    static constexpr std::chrono::milliseconds kResponseTimeout{200};

protected:
    boost::asio::io_context  io_;
    boost::asio::serial_port port_{io_};

    void openPort(const std::string& portName, uint32_t baud) {
        boost::system::error_code ec;
        port_.open(portName, ec);
        if (ec) throw HWError("SPFMBase: ポートのオープンに失敗しました: " + ec.message());
        port_.set_option(boost::asio::serial_port_base::baud_rate(baud));
        port_.set_option(boost::asio::serial_port_base::character_size(8));
        port_.set_option(boost::asio::serial_port_base::parity(
            boost::asio::serial_port_base::parity::none));
        port_.set_option(boost::asio::serial_port_base::stop_bits(
            boost::asio::serial_port_base::stop_bits::one));
        port_.set_option(boost::asio::serial_port_base::flow_control(
            boost::asio::serial_port_base::flow_control::none));
    }

    // 応答の無い装置 (速度の違う塔、SPFM でない装置) で止まらないように、時間を切って読む。
    // serial_port の同期の read には時間切れが無いので、非同期で読んで io_ を時間で止める
    bool readExactFor(uint8_t* buf, std::size_t len, std::chrono::milliseconds timeout) {
        bool done = false;
        boost::system::error_code result;
        std::size_t got = 0;
        io_.restart();
        boost::asio::async_read(port_, boost::asio::buffer(buf, len),
            [&](const boost::system::error_code& ec, std::size_t n) { result = ec; got = n; done = true; });
        io_.run_for(timeout);
        if (!done) {
            boost::system::error_code ec;
            port_.cancel(ec);
            io_.restart();
            io_.run();  // 取り消した読み込みのハンドラを済ませてから buf の持ち主に返す
            return false;
        }
        return !result && got == len;
    }

    // 1 バイトのコマンドを送り、2 バイトの応答が expected と一致するかを返す
    bool command(uint8_t cmd, const char (&expected)[3]) {
        writeByte(cmd);
        uint8_t resp[2] = {};
        if (!readExactFor(resp, 2, kResponseTimeout)) return false;
        return resp[0] == static_cast<uint8_t>(expected[0]) && resp[1] == static_cast<uint8_t>(expected[1]);
    }

    void writeByte(uint8_t b) {
        boost::asio::write(port_, boost::asio::buffer(&b, 1));
        ++bytesSent_;
    }

    // 前に試した速さで返った化けたバイトが残っていると、次の応答の読みがずれる (SCCI も送る前に読み捨てる)
    void discardInput() {
#ifdef _WIN32
        ::PurgeComm(port_.native_handle(), PURGE_RXCLEAR);
#else
        ::tcflush(port_.native_handle(), TCIFLUSH);
#endif
    }

    void writeBytes(const uint8_t* buf, std::size_t len) {
        boost::asio::write(port_, boost::asio::buffer(buf, len));
        bytesSent_ += len;
    }

    uint64_t bytesSent_ = 0;
};

// ─────────────────────────────────────────────────────────────────────────────
// SPFMTower
// ─────────────────────────────────────────────────────────────────────────────

class SPFMTower final : public SPFMBase {
public:
    explicit SPFMTower(const std::string& portName) {
        for (uint32_t b : kSpfmTowerBauds)
            if (tryInit(portName, b)) return;
        throw HWError("SPFMTower: 接続に失敗しました: " + portName);
    }

    SPFMTower(const std::string& portName, uint32_t baud) {
        if (std::find(std::begin(kSpfmTowerBauds), std::end(kSpfmTowerBauds), baud) == std::end(kSpfmTowerBauds))
            throw HWError("SPFMTower: 塔の速さではありません: " + std::to_string(baud));
        baud_ = baud;
        openPort(portName, baud);
        reset();
    }

    ~SPFMTower() override {
        if (port_.is_open()) {
            boost::system::error_code ec;
            port_.close(ec);
        }
    }

    /** @note pulseUs は無視 (ソフトウェアコマンド方式) */
    void reset(unsigned int /*pulseUs*/ = 10u) override {
        if (!handshake())
            throw HWError("SPFMTower: リセットの応答がありません");
    }

    [[nodiscard]] uint32_t baud() const noexcept { return baud_; }

    [[nodiscard]] bool isT2() const noexcept { return t2_; }

    // 初期化 (FFh) の 2 バイトの応答。"OK" は仕様書の値、"T2" は 3000000 bps の版の値 (仕様書に無い)。
    // SCCI は速さによらず両方を受け付け、"T2" のときだけ書き込みの形と NOP の数を変える
    static bool isInitResponse(const uint8_t r[2]) {
        return (r[0] == 'O' && r[1] == 'K') || isT2Response(r);
    }
    static bool isT2Response(const uint8_t r[2]) { return r[0] == 'T' && r[1] == '2'; }

    /**
     * @param slot    kSpfmTowerChips の添字 (0〜2)
     * @param a_high  A1/A2 ビット (bit0=A1, bit1=A2)
     */
    void write(uint8_t slot, uint8_t addr, uint8_t data,
               uint8_t a_high = 0) override {
        uint8_t buf[3 + kMaxNops];
        buf[0] = commandByte(slot, a_high, t2_);
        buf[1] = addr;
        buf[2] = data;
        const unsigned nops = nopsFor(baud_, t2_, slot, a_high, addr);
        std::fill(buf + 3, buf + 3 + nops, uint8_t(0x80));
        writeBytes(buf, 3 + nops);
    }

    // bit7 は仕様書では 0 だが、1 にする。SPFMPlayer (塔の作者の道具) も速さによらず E0h・D0h・B0h を送り、
    // 3000000 bps の版は 0 だと書き込みを受け付けない (実機で確かめた)。
    // "T2" の版は bit0 を立て、A1・A2 を 2 bit 左に置く (SCCI の scci.dll の塔の書き込みの読解。この形でないと
    // OPN 系の FM のレジスタに書けず、SSG と OPM には書けた。実機で確かめた)
    static uint8_t commandByte(uint8_t slot, uint8_t a_high, bool t2) {
        if (slot >= kSpfmTowerSlots)
            throw HWError("SPFMTower: slot " + std::to_string(slot) + " がありません (0〜2)");
        const uint8_t port = a_high & 0x03;
        return static_cast<uint8_t>(0x80 | kSpfmTowerChips[slot].cs | (t2 ? (0x01 | (port << 2)) : port));
    }

    // 書き込みの後に詰める NOP (80h) の数。数は SCCI の scci.dll の塔の書き込みと同じで、"T2" の版は 2 倍。
    // NOP は仕様書では高速版のファームだけが受け付けるので、625000 bps では詰めない (SPFMPlayer も 1500000 bps
    // のときだけ詰める。SCCI は "T2" でない版の全部に詰める)
    static unsigned nopsFor(uint32_t baud, bool t2, uint8_t slot, uint8_t a_high, uint8_t addr) {
        if (baud < 1500000) return 0;
        unsigned n = 0;
        switch (slot) {
        case 0:  // OPNA。ポート 1 の 08h は ADPCM-B のデータ、ポート 0 の 10h はリズム
            n = 3;
            if (a_high == 1 && addr == 0x08) n += 3;
            if (a_high == 0 && addr == 0x10) n += 5;
            break;
        case 1:  // OPM
            n = 4;
            break;
        case 2:  // OPNB。ポート 2 は A2 側のメモリの書き込み口、ポート 1 の 00h は ADPCM-A のキー
            if (a_high == 2) return 0;
            n = 3;
            if (a_high == 1 && addr == 0x00) n += 5;
            break;
        default:
            break;
        }
        return t2 ? 2 * n : n;
    }

    /** @note 高速版 (1500000 bps) と 3000000 bps の版が受け付ける (3000000 bps は SCCI が詰めていることから) */
    void nop() { writeByte(0x80); }

private:
    static constexpr unsigned kMaxNops = 16;

    uint32_t baud_ = 0;
    bool     t2_   = false;

    bool handshake() {
        discardInput();
        writeByte(0xff);
        uint8_t resp[2] = {};
        if (!readExactFor(resp, 2, kResponseTimeout) || !isInitResponse(resp)) return false;
        t2_ = isT2Response(resp);
        return true;
    }

    bool tryInit(const std::string& portName, uint32_t baud) {
        try {
            if (port_.is_open()) {
                boost::system::error_code ec;
                port_.close(ec);
            }
            openPort(portName, baud);
            if (!handshake()) return false;
            baud_ = baud;
            return true;
        } catch (...) { return false; }
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// SPFMLight
// ─────────────────────────────────────────────────────────────────────────────

class SPFMLight final : public SPFMBase {
public:
    static constexpr uint32_t kBaud    = 1500000;
    static constexpr uint8_t  kNop     = 0x80;
    static constexpr uint64_t kBitsPerByte = 10;  // 8N1

    explicit SPFMLight(const std::string& portName) {
        openPort(portName, kBaud);
        initSequence();
    }

    // 台の側の時刻は、送ったバイト数 × 1 バイトの UART の時間で数える。ホストの時計は使えない
    // (書いたバイトはドライバに貯まるだけで、台に届く間隔を決めない)。台のファームが受信に
    // 追いついている間だけ下限になる (未検証。ファームの書き込みは 4 バイトの送信時間より速い見込み)
    [[nodiscard]] uint64_t streamTimeUs() const override { return bytesToUs(bytesSent_); }

    // 80h の長さは分からないので、UART の時間だけを数えて詰める
    void padUs(unsigned us) override {
        uint8_t buf[64];
        std::fill(std::begin(buf), std::end(buf), kNop);
        for (uint64_t n = nopCountFor(us); n > 0;) {
            const std::size_t k = static_cast<std::size_t>(std::min<uint64_t>(n, sizeof(buf)));
            writeBytes(buf, k);
            n -= k;
        }
    }

    static constexpr uint64_t bytesToUs(uint64_t bytes) {
        return bytes * kBitsPerByte * 1000000u / kBaud;
    }

    static constexpr uint64_t nopCountFor(unsigned us) {
        return (static_cast<uint64_t>(us) * kBaud + kBitsPerByte * 1000000u - 1) / (kBitsPerByte * 1000000u);
    }

    ~SPFMLight() override {
        if (port_.is_open()) {
            boost::system::error_code ec;
            port_.close(ec);
        }
    }

    /** @note pulseUs は無視 (ソフトウェアコマンド方式) */
    void reset(unsigned int /*pulseUs*/ = 10u) override {
        if (!command(0xfe, "OK"))
            throw HWError("SPFMLight: リセットの応答がありません");
    }

    /**
     * @param slot    0 または 1
     * @param a_high  A1-A3 ビット (bit1=A1, bit2=A2, bit3=A3)
     */
    void write(uint8_t slot, uint8_t addr, uint8_t data,
               uint8_t a_high = 0) override {
        const uint8_t buf[4] = {
            static_cast<uint8_t>(slot & 0x0f),
            static_cast<uint8_t>(a_high & 0x0e),
            addr,
            data
        };
        writeBytes(buf, 4);
    }

    void nop() { writeByte(kNop); }

private:
    void initSequence() {
        if (!command(0xff, "LT"))
            throw HWError("SPFMLight: インターフェース確認の応答がありません");
        reset();
    }
};

// ─── ファクトリ関数 ──────────────────────────────────────────────────────────

inline std::unique_ptr<HWControllerBase> spfmAutoDetect(const std::string& portName) {
    try { return std::make_unique<SPFMLight>(portName); }
    catch (const HWError&) {}
    try { return std::make_unique<SPFMTower>(portName); }
    catch (const HWError&) {}
    throw HWError("spfmAutoDetect: デバイスが見つかりません: " + portName);
}

} // namespace hw

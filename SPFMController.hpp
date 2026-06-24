#pragma once

/**
 * SPFMController.hpp
 * SPFM / SPFM Light インターフェース制御クラス
 *
 * 対応ハードウェア:
 *   - SPFM FM の塔（通常版）: 625000 bps
 *   - SPFM FM の塔（高速版）: 1500000 bps
 *   - SPFM Light FM の台   : 1500000 bps
 */

#include "HWControllerBase.hpp"

#include <boost/asio.hpp>
#include <boost/asio/serial_port.hpp>

namespace hw {

// ─── 「FM の塔」用スロット定数 ───────────────────────────────────────────────

static constexpr uint8_t SPFM_TOWER_DEVICE1 = 0x60u;
static constexpr uint8_t SPFM_TOWER_DEVICE2 = 0x50u;
static constexpr uint8_t SPFM_TOWER_DEVICE3 = 0x30u;

// ─────────────────────────────────────────────────────────────────────────────
// SPFMBase
// ─────────────────────────────────────────────────────────────────────────────

class SPFMBase : public HWControllerBase {
public:
    ~SPFMBase() override = default;

    [[nodiscard]] bool isOpen() const noexcept override {
        return port_.is_open();
    }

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

    void readExact(uint8_t* buf, std::size_t len) {
        boost::asio::read(port_, boost::asio::buffer(buf, len));
    }

    void writeByte(uint8_t b) {
        boost::asio::write(port_, boost::asio::buffer(&b, 1));
    }

    void writeBytes(const uint8_t* buf, std::size_t len) {
        boost::asio::write(port_, boost::asio::buffer(buf, len));
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// SPFMTower
// ─────────────────────────────────────────────────────────────────────────────

class SPFMTower final : public SPFMBase {
public:
    explicit SPFMTower(const std::string& portName) {
        if (!tryInit(portName, 625000))
            if (!tryInit(portName, 1500000))
                throw HWError("SPFMTower: 接続に失敗しました: " + portName);
    }

    SPFMTower(const std::string& portName, uint32_t baud) {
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
        writeByte(0xff);
        uint8_t resp[2] = {};
        readExact(resp, 2);
        if (resp[0] != 'O' || resp[1] != 'K')
            throw HWError("SPFMTower: リセット応答が不正です");
    }

    /**
     * @param slot    SPFM_TOWER_DEVICE1/2/3
     * @param a_high  A1/A2 ビット (bit0=A1, bit1=A2)
     */
    void write(uint8_t slot, uint8_t addr, uint8_t data,
               uint8_t a_high = 0) override {
        const uint8_t cmd = static_cast<uint8_t>((slot & 0x70) | (a_high & 0x03));
        const uint8_t buf[3] = {cmd, addr, data};
        writeBytes(buf, 3);
    }

    void nop() { writeByte(0x80); }

private:
    bool tryInit(const std::string& portName, uint32_t baud) {
        try {
            if (port_.is_open()) {
                boost::system::error_code ec;
                port_.close(ec);
            }
            openPort(portName, baud);
            writeByte(0xff);
            uint8_t resp[2] = {};
            readExact(resp, 2);
            return (resp[0] == 'O' && resp[1] == 'K');
        } catch (...) { return false; }
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// SPFMLight
// ─────────────────────────────────────────────────────────────────────────────

class SPFMLight final : public SPFMBase {
public:
    explicit SPFMLight(const std::string& portName) {
        openPort(portName, 1500000);
        initSequence();
    }

    ~SPFMLight() override {
        if (port_.is_open()) {
            boost::system::error_code ec;
            port_.close(ec);
        }
    }

    /** @note pulseUs は無視 (ソフトウェアコマンド方式) */
    void reset(unsigned int /*pulseUs*/ = 10u) override {
        writeByte(0xfe);
        uint8_t resp[2] = {};
        readExact(resp, 2);
        if (resp[0] != 'O' || resp[1] != 'K')
            throw HWError("SPFMLight: リセット応答が不正です");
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

    void nop() { writeByte(0x80); }

    void writeSN76489(uint8_t data) {
        const uint8_t buf[5] = {0x20, data, 0x00, 0x00, 0x00};
        writeBytes(buf, 5);
    }

private:
    void initSequence() {
        writeByte(0xff);
        uint8_t resp[2] = {};
        readExact(resp, 2);
        if (resp[0] != 'L' || resp[1] != 'T')
            throw HWError("SPFMLight: インターフェース確認応答が不正です");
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

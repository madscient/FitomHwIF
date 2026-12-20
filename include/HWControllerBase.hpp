#pragma once

/**
 * HWControllerBase.hpp
 * ハードウェアコントローラ共通基底クラス
 *
 * ─── クラス階層 ──────────────────────────────────────────────────────────────
 *
 *   hw::HWControllerBase
 *   ├── RE1Controller       (FT245R / libftdi1)
 *   ├── RE4Controller       (FT2232D MCU Host Bus Emulation / libftdi1)
 *   └── SPFMBase            (VCP / Boost.Asio)
 *         ├── SPFMTower
 *         └── SPFMLight
 */

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace hw {

static constexpr uint8_t ADDR_MASK = 0x0Fu;

// ─── 共通例外 ────────────────────────────────────────────────────────────────

class HWError : public std::runtime_error {
public:
    explicit HWError(const std::string& msg) : std::runtime_error(msg) {}
};

// ─────────────────────────────────────────────────────────────────────────────

class HWControllerBase {
public:
    virtual ~HWControllerBase() = default;

    /**
     * @brief スロット/アドレスにデータを書き込む
     * @param a_high 拡張アドレスビット (SPFM 系のみ使用、他は無視)
     */
    virtual void write(uint8_t slot, uint8_t addr, uint8_t data,
                       uint8_t a_high = 0) = 0;

    /**
     * @brief デバイスをリセットする
     * @param pulseUs パルス幅 [μs] (GPIO 方式のみ使用、SPFM 系は無視)
     */
    virtual void reset(unsigned int pulseUs = 10u) = 0;

    /** @brief デバイスが使用可能状態かを返す */
    [[nodiscard]] virtual bool isOpen() const noexcept = 0;

    /**
     * @brief 書き込みの流れの時刻 [µs]
     *
     * 2 回呼んだ値の差は、その間にチップの側で少なくとも経った時間になる。既定はホストの時計で、
     * 1 回の書き込みを同期の転送で送り終えてから戻るコントローラ (RE4) に当てはまる
     */
    [[nodiscard]] virtual uint64_t streamTimeUs() const {
        using namespace std::chrono;
        return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
    }

    /**
     * @brief 書き込みの流れに、少なくとも us の間を入れる
     *
     * 既定はホストで空回りして待つ。待ちは数十 µs の桁で、眠る API の粒度 (Windows では ms) では粗すぎる
     */
    virtual void padUs(unsigned us) {
        using namespace std::chrono;
        const auto end = steady_clock::now() + microseconds(us);
        while (steady_clock::now() < end) {}
    }

    /**
     * @brief 装置から届いて溜まっている、誰も読まないバイトを捨てる
     *
     * 書いていない間も装置がバイトを返し続けるコントローラ (RE1) のためのもので、プラグインが一定の間隔で呼ぶ。
     * write() などと同時に呼ばないこと。既定は何もしない
     */
    virtual void discardInput() {}

    /**
     * @brief 連続アドレスへの複数バイト書き込み (write() による共通実装)
     */
    virtual void writeBlock(uint8_t slot, uint8_t startAddr,
                            const uint8_t* data, std::size_t len) {
        for (std::size_t i = 0; i < len; ++i) {
            write(slot,
                  static_cast<uint8_t>((startAddr + i) & ADDR_MASK),
                  data[i]);
        }
    }

    HWControllerBase(const HWControllerBase&)            = delete;
    HWControllerBase& operator=(const HWControllerBase&) = delete;

protected:
    HWControllerBase() = default;
};

} // namespace hw

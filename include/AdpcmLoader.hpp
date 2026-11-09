#pragma once

/**
 * AdpcmLoader.hpp
 * チップ種別ごとの ADPCM メモリ書き込みユーティリティ
 *
 * ─── 対応チップとロード方式 ──────────────────────────────────────────────────
 *
 *  OPNA (YM2608) / Y8950 (YM3801) / OPL2EX (Y8960):
 *    CYmDelta::LoadVoice() に相当するレジスタ書き込みシーケンス。
 *    チップ内蔵 ADPCM-B メモリへ直接転送する。
 *    レジスタマップは ChipAdpcmRegmap 構造体で抽象化。
 *
 *    アドレス単位: bit (÷32 でチップアドレス)
 *    境界: prog 1 以降は、256Kbit (= 32768 byte) の境界をまたぐなら次の境界に揃える。prog 0 は番地 0 から書く
 *
 *  OPNB ADPCM-B / ADPCM-A (YM2610):
 *    CAdPcm2610B / CAdPcm2610A の LoadVoice() に相当。
 *    SPFM FM の塔の YM2610 の装置は、A2=1 の側にメモリへの書き込み口を持つ。
 *    00h〜02h に先頭の番地、03h に書き先 (0 = ADPCM-B、1 = ADPCM-A)、04h にデータを順に書く。
 *    SPFM の仕様書には載っておらず、SPFMPlayer (vgm.cpp のデータブロック 82h・83h) が同じ手順で書く。
 *    旧 FITOM は SCCI のポートの 200h〜204h に書き、変換を SCCI に任せていた。
 *    アドレス単位: byte (256byte アライン。ADPCM-A の prog 1 以降は 1MB 境界あり)
 *
 *  prog 0 はカタログのイメージ全体で、FITOM はイメージの中の番地を先頭 0 から数える。
 *  イメージの中のサンプルを境界に揃えるのは、イメージを作る側 (adpcm_packer) の仕事
 */

#include "HWControllerBase.hpp"

#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace hw {

// ─────────────────────────────────────────────────────────────────────────────
// ADPCM ボイスエントリ (チップ内メモリ上のアドレス管理)
// ─────────────────────────────────────────────────────────────────────────────

struct AdpcmVoice {
    uint32_t staddr = 0; ///< チップアドレス空間上の開始アドレス
    uint32_t length = 0; ///< 確保ブロックサイズ (バイト or ビット単位はチップ依存)
};

// ─────────────────────────────────────────────────────────────────────────────
// OPNA/Y8950 用レジスタマップ (CYmDelta の REGMAP に相当)
// ─────────────────────────────────────────────────────────────────────────────

struct ChipAdpcmRegmap {
    uint8_t flag;       ///< フラグレジスタ (OPNA=0x00, Y8950=0x07)
    uint8_t control1;   ///< コントロール1 (OPNA=0x01, Y8950=0x08)
    uint8_t control2;   ///< コントロール2 (OPNA=0x02, Y8950=0x09)
    uint8_t startLSB;   ///< 開始アドレス LSB
    uint8_t startMSB;   ///< 開始アドレス MSB
    uint8_t endLSB;     ///< 終了アドレス LSB
    uint8_t endMSB;     ///< 終了アドレス MSB
    uint8_t limitLSB;   ///< リミットアドレス LSB (0xff = 未使用)
    uint8_t limitMSB;   ///< リミットアドレス MSB (0xff = 未使用)
    uint8_t memory;     ///< メモリデータレジスタ
    uint8_t ctrl1init;  ///< control1 の初期値
    uint8_t ctrl2init;  ///< control2 の初期値
    uint8_t aHigh;      ///< ADPCM のレジスタがあるポート (write の a_high)

    // 旧 FITOM の CAdPcm2608 / CAdPcm3801 の REGMAP の値。REGMAP は control1 から並び、flag は 13 番目にあるので、
    // この構造体 (flag が先頭) へは並べ替えて写す。
    // CAdPcm2608: { 0x00,0x01,0x02,0x03,0x04,0x05, 0x0c,0x0d, 0x08,0x09,0x0a,0x0b, 0x10, 0x01,0x00,0xc0 }
    //   (CAdPcm2608 は COffsetPort(pt, 0x100) の先に置かれる。ADPCM-B はポート 1 の側にある)
    // CAdPcm3801: { 0x07,0x08,0x09,0x0a,0x0b,0x0c, 0xff,0xff, 0x0f,0x10,0x11,0x12, 0x04, 0x01,0x00,0x00 }
    static constexpr ChipAdpcmRegmap opna() {
        return { 0x10, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05,
                 0x0c, 0x0d, 0x08, 0x01, 0x00, 1 };
    }

    // control2 (08h) の初期値 0 は 64K ビットも 0 にする (256Kbit の DRAM を使う指定)
    static constexpr ChipAdpcmRegmap y8950() {
        return { 0x04, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c,
                 0xff, 0xff, 0x0f, 0x01, 0x00, 0 };
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// OPNA / Y8950: チップ内蔵 ADPCM-B メモリ書き込み
// CYmDelta::LoadVoice() 相当
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief OPNA (YM2608) または Y8950 の ADPCM-B メモリへデータを書き込む
 *
 * @param ctrl     コントローラ (RE1Controller または RE4Controller)
 * @param slot_no  物理スロット番号
 * @param regmap   チップ依存のレジスタマップ
 * @param voices   ボイステーブル (アドレス管理用、prog番目のエントリを更新する)
 * @param prog     書き込み先ボイス番号 (0始まり)
 * @param data     PCM データ (生バイナリ、ADPCM フォーマット)
 * @param length   データバイト数
 * @param ramBytes ADPCM の RAM の大きさ [byte]。0 なら制限しない。RAM に入らない分は書かない
 */
inline void loadAdpcmDelta(
    HWControllerBase& ctrl,
    uint8_t slot_no,
    const ChipAdpcmRegmap& regmap,
    std::vector<AdpcmVoice>& voices,
    int prog,
    const uint8_t* data,
    size_t length,
    size_t ramBytes = 0)
{
    if (prog < 0 || prog >= static_cast<int>(voices.size()))
        throw HWError("AdpcmLoader: prog out of range");

    // 開始アドレスを前のボイスの末尾から算出
    uint32_t st = 0;
    if (prog > 0) {
        st = voices[prog - 1].staddr + voices[prog - 1].length;
    }

    if (ramBytes > 0) {
        const size_t used = st >> 3;
        length = std::min(length, ramBytes > used ? ramBytes - used : size_t(0));
    }
    if (length == 0) {
        voices[prog].staddr = st;
        voices[prog].length = 0;
        return;
    }

    // ブロックサイズ = length をビット単位 (÷8) で 32bit アライン
    // blk は "チップアドレス単位" (1アドレス = 32bit = 4byte)
    size_t blk = (length * 8) >> 5; // length[byte] → length[bit] / 32
    if ((blk << 5) < (length * 8)) blk++;
    blk <<= 5; // 32bit 境界アライン (チップアドレス空間単位)

    // 256Kbit (= 0x40000 ビット) の境界をまたぐ場合は次の境界に揃える。prog 0 はイメージ全体なので揃えない
    if (prog > 0 && (st >> 18) != ((st + blk) >> 18)) {
        st = ((st >> 18) + 1) << 18;
    }

    uint32_t ed = st + static_cast<uint32_t>(blk) - 1;
    voices[prog].staddr = st;
    voices[prog].length = static_cast<uint32_t>(blk);

    auto setReg = [&](uint8_t reg, uint8_t val) {
        ctrl.write(slot_no, reg, val, regmap.aHigh);
    };

    // フラグリセット → メモリ書き込みモード設定
    setReg(regmap.flag, 0x00);
    setReg(regmap.flag, 0x80);
    setReg(regmap.control1, regmap.ctrl1init);
    setReg(regmap.control1, 0x60); // メモリ書き込みモード
    setReg(regmap.control2, regmap.ctrl2init);

    // 開始/終了アドレス設定 (アドレスビット [12:5] がLSB、[20:13] がMSB)
    setReg(regmap.startLSB, static_cast<uint8_t>((st >> 5)  & 0xff));
    setReg(regmap.startMSB, static_cast<uint8_t>((st >> 13) & 0xff));
    setReg(regmap.endLSB,   static_cast<uint8_t>((ed >> 5)  & 0xff));
    setReg(regmap.endMSB,   static_cast<uint8_t>((ed >> 13) & 0xff));
    if (regmap.limitLSB != 0xff)
        setReg(regmap.limitLSB, static_cast<uint8_t>((ed >> 5)  & 0xff));
    if (regmap.limitMSB != 0xff)
        setReg(regmap.limitMSB, static_cast<uint8_t>((ed >> 13) & 0xff));

    // データ転送 (blk/8 バイト = blk*4bit のアドレス空間に対応するバイト数)
    const size_t transfer_bytes = blk >> 3;
    for (size_t i = 0; i < transfer_bytes; ++i) {
        setReg(regmap.memory,
               (i < length) ? data[i] : uint8_t(0x80)); // 不足分はパディング
    }

    // メモリ書き込み終了
    setReg(regmap.control1, regmap.ctrl1init);
    setReg(regmap.control1, 0x00);
}

// ─────────────────────────────────────────────────────────────────────────────
// OPNB ADPCM-B (YM2610): 塔の A2 側の書き込み口
// CAdPcm2610B::LoadVoice() 相当
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief OPNB (YM2610) の ADPCM-B メモリへ、塔の A2 側の書き込み口からデータを書き込む
 *
 * @param ctrl     コントローラ (SPFMTower)
 * @param slot_no  物理スロット番号
 * @param voices   ボイステーブル
 * @param prog     書き込み先ボイス番号
 * @param data     PCM データ
 * @param length   データバイト数
 */
inline void loadAdpcmOpnbB(
    HWControllerBase& ctrl,
    uint8_t slot_no,
    std::vector<AdpcmVoice>& voices,
    int prog,
    const uint8_t* data,
    size_t length)
{
    if (prog < 0 || prog >= static_cast<int>(voices.size()))
        throw HWError("AdpcmLoader: prog out of range");

    uint32_t st = 0;
    if (prog > 0) {
        st = voices[prog - 1].staddr + voices[prog - 1].length;
    }

    // 256byte アライン
    size_t blk = length >> 8;
    if ((blk << 8) < length) blk++;
    blk <<= 8;

    voices[prog].staddr = st;
    voices[prog].length = static_cast<uint32_t>(blk);

    ctrl.write(slot_no, 0x00, static_cast<uint8_t>((st)       & 0xff), 0x02);
    ctrl.write(slot_no, 0x01, static_cast<uint8_t>((st >> 8)  & 0xff), 0x02);
    ctrl.write(slot_no, 0x02, static_cast<uint8_t>((st >> 16) & 0xff), 0x02);
    ctrl.write(slot_no, 0x03, 0x00, 0x02); // mode = 0 (ADPCM-B)

    for (size_t i = 0; i < blk; ++i) {
        ctrl.write(slot_no, 0x04,
                   (i < length) ? data[i] : uint8_t(0x80), 0x02);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// OPNB ADPCM-A (YM2610): 塔の A2 側の書き込み口
// CAdPcm2610A::LoadVoice() 相当
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief OPNB (YM2610) の ADPCM-A メモリへ、塔の A2 側の書き込み口からデータを書き込む
 *
 * @param ctrl     コントローラ (SPFMTower)
 * @param slot_no  物理スロット番号
 * @param voices   ボイステーブル
 * @param prog     書き込み先ボイス番号
 * @param data     PCM データ
 * @param length   データバイト数
 */
inline void loadAdpcmOpnbA(
    HWControllerBase& ctrl,
    uint8_t slot_no,
    std::vector<AdpcmVoice>& voices,
    int prog,
    const uint8_t* data,
    size_t length)
{
    if (prog < 0 || prog >= static_cast<int>(voices.size()))
        throw HWError("AdpcmLoader: prog out of range");

    uint32_t st = 0;
    if (prog > 0) {
        st = voices[prog - 1].staddr + voices[prog - 1].length;
    }

    // 256byte アライン
    size_t blk = length >> 8;
    if ((blk << 8) < length) blk++;
    blk <<= 8;

    // 1MB (0x100000) 境界チェック。prog 0 はイメージ全体なので揃えない
    if (prog > 0 && (st >> 20) < ((st + blk) >> 20)) {
        st = (st + 0x100000u) & 0xfff00000u;
    }

    voices[prog].staddr = st;
    voices[prog].length = static_cast<uint32_t>(blk);

    ctrl.write(slot_no, 0x00, static_cast<uint8_t>((st)       & 0xff), 0x02);
    ctrl.write(slot_no, 0x01, static_cast<uint8_t>((st >> 8)  & 0xff), 0x02);
    ctrl.write(slot_no, 0x02, static_cast<uint8_t>((st >> 16) & 0xff), 0x02);
    ctrl.write(slot_no, 0x03, 0x01, 0x02); // mode = 1 (ADPCM-A)

    for (size_t i = 0; i < blk; ++i) {
        ctrl.write(slot_no, 0x04,
                   (i < length) ? data[i] : uint8_t(0x80), 0x02);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// チップのメモリと、書く経路
// ─────────────────────────────────────────────────────────────────────────────

// メモリの名前とカタログのキーは FitomEmuIF の pcm_mappings_for_chip に揃える。同じカタログを両方のプラグインが読む
struct ChipMemory {
    const char* memory;
    const char* catalogKey;
};

inline std::vector<ChipMemory> chipMemories(const std::string& chip) {
    if (chip == "OPNA" || chip == "Y8950" || chip == "OPL2EX") return {{"ADPCM_B", "ADPCM-B"}};
    if (chip == "OPNB") return {{"ADPCM_A", "ADPCM-A"}, {"ADPCM_B", "OPNB_ADPCM-B"}};
    return {};
}

enum class MemoryPath {
    None,            // このインターフェースからは書けない
    OpnaRegisters,   // loadAdpcmDelta + ChipAdpcmRegmap::opna()
    Y8950Registers,  // loadAdpcmDelta + ChipAdpcmRegmap::y8950()
    SpfmTowerOpnbA,  // loadAdpcmOpnbA
    SpfmTowerOpnbB,  // loadAdpcmOpnbB
};

// 経路はインターフェースとチップの組で決まる。OPNB の書き込み口は塔の YM2610 の装置にしか無い
inline MemoryPath memoryPath(const std::string& ifType, const std::string& chip, const std::string& memory) {
    if (memory == "ADPCM_B" && chip == "OPNA")  return MemoryPath::OpnaRegisters;
    // OPL2EX の ADPCM は、レジスタの配置と番地の単位 (4 バイト) が Y8950 と同じ (Y8960_Cartridge の adpcm.v)。
    // 08h の 0 は、RAM を番地の全幅で使う指定になる
    if (memory == "ADPCM_B" && (chip == "Y8950" || chip == "OPL2EX")) return MemoryPath::Y8950Registers;
    if (ifType == "SPFM_TOWER" && chip == "OPNB") {
        if (memory == "ADPCM_A") return MemoryPath::SpfmTowerOpnbA;
        if (memory == "ADPCM_B") return MemoryPath::SpfmTowerOpnbB;
    }
    return MemoryPath::None;
}

} // namespace hw

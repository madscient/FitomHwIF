#pragma once

/**
 * FTDIDeviceInfo.hpp
 * FTDIデバイス列挙ユーティリティ
 *
 * 使用例:
 *   auto list = hw::ftdiEnumerate();
 *   hw::ftdiPrintDevices(list);
 *
 *   // デスクリプションで開く
 *   hw::RE1Controller re1;
 *   re1.openByDescription(list[0].description);
 */

#include "HWControllerBase.hpp"
#include "FtdiPort.hpp"

#include <cstdio>
#include <string>
#include <vector>

#if !defined(_WIN32)
#  include <libusb-1.0/libusb.h>
#endif

namespace hw {

// ─── デバイス情報構造体 ──────────────────────────────────────────────────────

struct FTDIDeviceInfo {
    int         vid = 0;
    int         pid = 0;
    std::string manufacturer; ///< Windows (D2XX の一覧) では取れないので空
    std::string description;  ///< 2 チャネルのチップは、Windows ではチャネルごとに並び、末尾にチャネルの文字が付く
    std::string serial;       ///< シリアル番号 (EEPROMに書き込まれていない場合は空)
    bool        opened = false; ///< Windows: ほかで開かれている。名前もシリアル番号も取れない
};

// ─── デバイス列挙 ────────────────────────────────────────────────────────────

/**
 * @brief 接続されているFTDIデバイスをすべて列挙する
 *
 * @param vid  絞り込むVendor ID (0 = すべて)
 * @param pid  絞り込むProduct ID (0 = すべて)
 * @return デバイス情報のリスト
 */
inline std::vector<FTDIDeviceInfo> ftdiEnumerate(int vid = 0, int pid = 0) {
    std::vector<FTDIDeviceInfo> result;

#if defined(_WIN32)
    const auto& api = detail::d2xxApiOrThrow("ftdiEnumerate");
    for (const auto& e : detail::d2xxList(api, "ftdiEnumerate")) {
        FTDIDeviceInfo info;
        info.vid         = static_cast<int>(e.id >> 16);
        info.pid         = static_cast<int>(e.id & 0xFFFFu);
        info.description = e.description;
        info.serial      = e.serial;
        info.opened      = e.opened;
        // ほかで開かれている装置は VID/PID も返らないので、絞り込まずに残す
        if (!e.opened && ((vid && info.vid != vid) || (pid && info.pid != pid))) continue;
        result.push_back(std::move(info));
    }
#else
    ftdi_context* ctx = ftdi_new();
    if (!ctx) throw HWError("ftdiEnumerate: ftdi_new() failed");

    struct Guard {
        ftdi_context* c;
        ftdi_device_list* list = nullptr;
        ~Guard() {
            if (list) ftdi_list_free(&list);
            ftdi_free(c);
        }
    } g{ctx};

    int count = ftdi_usb_find_all(ctx, &g.list, vid, pid);
    if (count < 0)
        throw HWError("ftdiEnumerate: ftdi_usb_find_all() failed: "
                      + std::string(ftdi_get_error_string(ctx)));

    char manufacturer[128], description[128], serial[128];
    for (ftdi_device_list* node = g.list; node; node = node->next) {
        FTDIDeviceInfo info{};

        int ret = ftdi_usb_get_strings(ctx, node->dev,
            manufacturer, sizeof(manufacturer),
            description,  sizeof(description),
            serial,       sizeof(serial));

        if (ret >= 0) {
            info.manufacturer = manufacturer;
            info.description  = description;
            info.serial       = serial;
        }

        libusb_device_descriptor desc{};
        if (libusb_get_device_descriptor(node->dev, &desc) == 0) {
            info.vid = desc.idVendor;
            info.pid = desc.idProduct;
        }

        result.push_back(std::move(info));
    }
#endif

    return result;
}

/**
 * @brief 列挙結果を人間が読める形式で出力する (デバッグ用)
 */
inline void ftdiPrintDevices(const std::vector<FTDIDeviceInfo>& devices) {
    if (devices.empty()) {
        std::puts("FTDIデバイスが見つかりません");
        return;
    }
    int i = 0;
    for (const auto& d : devices) {
        if (d.opened) {
            std::printf("[%d] (ほかで開かれている)\n", i++);
            continue;
        }
        std::printf("[%d] %04x:%04x  %-20s  serial=\"%s\"\n",
            i++, d.vid, d.pid, d.description.c_str(), d.serial.c_str());
    }
}

} // namespace hw

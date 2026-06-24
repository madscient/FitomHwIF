#pragma once

/**
 * FTDIDeviceInfo.hpp
 * FTDIデバイス列挙ユーティリティ
 *
 * 使用例:
 *   auto list = hw::ftdiEnumerate();
 *   for (auto& d : list) {
 *       std::cout << d.description << " [" << d.serial << "]\n";
 *   }
 *
 *   // シリアル番号で開く
 *   hw::RE1Controller re1;
 *   re1.open("FT245R", "ABCD1234");
 *
 *   hw::RE4Controller ft;
 *   ft.open("FT2232H", "EFGH5678");
 */

#include "HWControllerBase.hpp"

#include <libusb-1.0/libusb.h>
#include <ftdi.h>
#include <string>
#include <vector>
#include <memory>

namespace hw {

// ─── デバイス情報構造体 ──────────────────────────────────────────────────────

struct FTDIDeviceInfo {
    int         vid;
    int         pid;
    std::string manufacturer;
    std::string description;
    std::string serial;       ///< シリアル番号 (EEPROMに書き込まれていない場合は空)
    uint8_t     usbBus;       ///< USBバス番号
    uint8_t     usbAddr;      ///< USBデバイスアドレス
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

        // Manufacturer / Description / Serial を取得
        int ret = ftdi_usb_get_strings(ctx, node->dev,
            manufacturer, sizeof(manufacturer),
            description,  sizeof(description),
            serial,       sizeof(serial));

        if (ret >= 0) {
            info.manufacturer = manufacturer;
            info.description  = description;
            info.serial       = serial;
        }

        // VID / PID / USBバスアドレスを取得
        libusb_device* dev = node->dev;
        info.usbBus  = libusb_get_bus_number(dev);
        info.usbAddr = libusb_get_device_address(dev);

        // VID/PID は libusb から直接取得
        libusb_device_descriptor desc{};
        if (libusb_get_device_descriptor(dev, &desc) == 0) {
            info.vid = desc.idVendor;
            info.pid = desc.idProduct;
        }

        result.push_back(std::move(info));
    }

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
        std::printf("[%d] %04x:%04x  Bus=%03d Addr=%03d  %-20s  serial=\"%s\"\n",
            i++, d.vid, d.pid, d.usbBus, d.usbAddr,
            d.description.c_str(), d.serial.c_str());
    }
}

} // namespace hw

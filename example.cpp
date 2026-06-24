/**
 * example.cpp
 * HWControllerBase を使った統合使用例
 *
 * インクルード順序 (Windows):
 *   boost/asio.hpp (winsock2.h) を windows.h より先にインクルードするため
 *   SPFMController.hpp を最初にインクルードする。
 *
 * デバイス列挙が必要な場合:
 *   FTDIDeviceInfo.hpp を別途インクルードすること。
 *   #include "FTDIDeviceInfo.hpp"
 *   auto devices = hw::ftdiEnumerate();
 *   hw::ftdiPrintDevices(devices);
 */

#include "SPFMController.hpp"   // boost/asio → winsock2.h を先に確保
#include "RE1Controller.hpp"
#include "RE4Controller.hpp"
#include "FTDIDeviceInfo.hpp"

#include <iostream>
#include <memory>

// ─── 共通基底経由の操作 ──────────────────────────────────────────────────────

void runDevice(hw::HWControllerBase& dev, const std::string& name) {
    dev.reset(10);
    dev.write(0, 0x00, 0x01);
    dev.write(0, 0x01, 0xFF);
    const uint8_t buf[] = {0x10, 0x20, 0x30, 0x40};
    dev.writeBlock(0, 0x02, buf, sizeof(buf));
    std::cout << "[" << name << "] 書き込み成功\n";
}

// ─── シリアル番号で識別して開く (複数台接続時の推奨) ────────────────────────

void exampleOpenBySerial() {
    hw::RE1Controller re1;
    re1.openBySerial("ABCD1234");   // FT245R のシリアル番号
    re1.reset(10);
    re1.write(0, 0x00, 0x42);
    re1.close();
    std::cout << "[RE1] シリアル番号指定オープン成功\n";

    hw::RE4Controller re4;
    re4.openBySerial("EFGH5678");   // FT2232H のシリアル番号
    re4.reset(10);
    re4.write(0, 0x00, 0x42);
    re4.close();
    std::cout << "[RE4] シリアル番号指定オープン成功\n";
}

// ─── インデックスで識別して開く (シリアル番号未設定時) ──────────────────────

void exampleOpenByIndex() {
    hw::RE1Controller re1_0, re1_1;
    re1_0.openByIndex(0);
    re1_1.openByIndex(1);
    re1_0.write(0, 0x00, 0xAA);
    re1_1.write(0, 0x00, 0xBB);
    re1_0.close();
    re1_1.close();
    std::cout << "[RE1] インデックス指定オープン成功\n";
}

// ─── USBバスアドレスで識別して開く (物理ポート固定運用) ─────────────────────

void exampleOpenByBusAddr() {
    hw::RE1Controller re1;
    re1.openByBusAddr(1, 3);    // Bus=001 Addr=003
    re1.reset(10);
    re1.write(0, 0x00, 0x55);
    re1.close();
    std::cout << "[RE1] バスアドレス指定オープン成功\n";
}

// ─── 各デバイスの基本使用例 ──────────────────────────────────────────────────

void exampleRE1() {
    hw::RE1Controller ctrl;
    ctrl.open();
    runDevice(ctrl, "RE1Controller");
    ctrl.close();
}

void exampleRE4() {
    hw::RE4Controller ctrl;
    ctrl.open();
    runDevice(ctrl, "RE4Controller");
    ctrl.close();
}

void exampleSPFMLight() {
    hw::SPFMLight light("COM6");        // Linux: "/dev/ttyUSB1"
    runDevice(light, "SPFMLight");

    // SPFMLight 固有メソッド
    light.write(0, 0x00, 0x0f, /*a_high=*/2);
    light.writeSN76489(0x9f);
}

void exampleSPFMTower() {
    hw::SPFMTower tower("COM4");        // Linux: "/dev/ttyUSB0"
    runDevice(tower, "SPFMTower");

    // SPFMTower 固有: a_high で A1/A2 を指定
    tower.write(hw::SPFM_TOWER_DEVICE1, 0x28, 0x3f, /*a_high=*/1);
}

void exampleAutoDetect() {
    std::unique_ptr<hw::HWControllerBase> dev = hw::spfmAutoDetect("COM3");
    runDevice(*dev, "spfmAutoDetect");
}

// ─────────────────────────────────────────────────────────────────────────────

int main() {
    auto devices = hw::ftdiEnumerate();
    hw::ftdiPrintDevices(devices);
    auto run = [](auto fn, const char* label) {
        try { fn(); }
        catch (const hw::HWError& e) {
            std::cerr << "[" << label << "] エラー: " << e.what() << "\n";
        }
    };

    run(exampleOpenBySerial,  "OpenBySerial");
    run(exampleOpenByIndex,   "OpenByIndex");
    run(exampleOpenByBusAddr, "OpenByBusAddr");
    run(exampleRE1,           "RE1");
    run(exampleRE4,           "RE4");
    run(exampleSPFMLight,     "SPFMLight");
    run(exampleSPFMTower,     "SPFMTower");
    run(exampleAutoDetect,    "AutoDetect");

    return 0;
}

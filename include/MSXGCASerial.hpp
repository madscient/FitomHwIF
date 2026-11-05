#pragma once

// 出所：madscient/Y8960upd_gca の b4efaf2 の src/serial/serial_port.hpp（MIT、同じ作者）

#include "HWControllerBase.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace hw {

// break を送る操作は持たない。MGA の試作機は break で応答しなくなった
// （mgadump の doc/porting-notes.md）
class SerialPort {
public:
    virtual ~SerialPort() = default;

    virtual void write(const uint8_t* data, std::size_t len) = 0;

    // 1 バイト以上届くか、timeout が過ぎるまで待つ。タイムアウトなら 0 を返す
    virtual std::size_t read(uint8_t* buf, std::size_t len, std::chrono::milliseconds timeout) = 0;
};

// 115200 8N1、DTR と RTS を立てて開く。失敗すると HWError
std::unique_ptr<SerialPort> openSerialPort(const std::string& name);

struct SerialPortInfo {
    std::string name;
    std::string hardwareId;
};

inline constexpr uint16_t kMgaVendorId  = 0x0B49;
inline constexpr uint16_t kMgaProductId = 0x26D2;

// USB の VID:PID が MGA のポートを並べる。どのポートにも何も送らない
std::vector<SerialPortInfo> findMgaPorts();

// 利用者が渡したポートの名前 given が、findMgaPorts() の返した名前 found と同じポートを指すか
bool sameSerialPort(const std::string& given, const std::string& found);

} // namespace hw

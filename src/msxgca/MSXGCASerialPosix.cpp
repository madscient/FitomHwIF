// 出所：madscient/Y8960upd_gca の b4efaf2 の src/serial/serial_posix.cpp と poll_posix.hpp（MIT、同じ作者）

#include "MSXGCASerial.hpp"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace hw {

namespace {

std::string errnoText(const std::string& what)
{
    return what + " failed: " + std::strerror(errno);
}

// poll はシグナルで EINTR を返して早く戻る。期限まで待ち直す。戻り値と errno は poll と同じ
int pollUntil(int fd, short events, std::chrono::milliseconds timeout)
{
    using clock = std::chrono::steady_clock;
    const auto deadline = clock::now() + timeout;
    for (;;) {
        auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - clock::now());
        if (left.count() < 0) left = std::chrono::milliseconds(0);
        pollfd p{fd, events, 0};
        int r = ::poll(&p, 1, static_cast<int>(left.count()));
        if (r >= 0 || errno != EINTR) return r;
    }
}

class PosixSerialPort final : public SerialPort {
public:
    explicit PosixSerialPort(const std::string& name)
    {
        fd_ = ::open(name.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (fd_ < 0) throw HWError(errnoText("open " + name));

        termios tty{};
        if (tcgetattr(fd_, &tty) != 0) fail("tcgetattr");
        cfmakeraw(&tty);
        cfsetispeed(&tty, B115200);
        cfsetospeed(&tty, B115200);
        tty.c_cflag |= CLOCAL | CREAD;
        tty.c_cflag &= ~(CSTOPB | PARENB | CRTSCTS);
        tty.c_cc[VMIN] = 0;
        tty.c_cc[VTIME] = 0;
        if (tcsetattr(fd_, TCSANOW, &tty) != 0) fail("tcsetattr");

        int bits = TIOCM_DTR | TIOCM_RTS;
        if (ioctl(fd_, TIOCMBIS, &bits) != 0) fail("TIOCMBIS");
        tcflush(fd_, TCIOFLUSH);
    }

    ~PosixSerialPort() override
    {
        if (fd_ >= 0) ::close(fd_);
    }

    PosixSerialPort(const PosixSerialPort&) = delete;
    PosixSerialPort& operator=(const PosixSerialPort&) = delete;

    void write(const uint8_t* data, std::size_t len) override
    {
        std::size_t done = 0;
        while (done < len) {
            ssize_t n = ::write(fd_, data + done, len - done);
            if (n > 0) {
                done += static_cast<std::size_t>(n);
                continue;
            }
            if (n < 0 && errno != EAGAIN && errno != EINTR) fail("write");
            pollfd p{fd_, POLLOUT, 0};
            int r = ::poll(&p, 1, 5000);
            if (r == 0) throw HWError("write timed out");
            if (r < 0 && errno != EINTR) fail("poll");
        }
    }

    std::size_t read(uint8_t* buf, std::size_t len, std::chrono::milliseconds timeout) override
    {
        if (len == 0) return 0;
        int r = pollUntil(fd_, POLLIN, timeout);
        if (r == 0) return 0;
        if (r < 0) fail("poll");
        ssize_t n = ::read(fd_, buf, len);
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR) return 0;
            fail("read");
        }
        if (n == 0) throw HWError("device disconnected");
        return static_cast<std::size_t>(n);
    }

private:
    [[noreturn]] void fail(const std::string& what) { throw HWError(errnoText(what)); }

    int fd_ = -1;
};

std::string readFirstLine(const std::filesystem::path& p)
{
    std::ifstream f(p);
    std::string s;
    std::getline(f, s);
    return s;
}

} // namespace

std::unique_ptr<SerialPort> openSerialPort(const std::string& name)
{
    return std::make_unique<PosixSerialPort>(name);
}

std::vector<SerialPortInfo> findMgaPorts()
{
    namespace fs = std::filesystem;
    std::vector<SerialPortInfo> found;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator("/sys/class/tty", ec)) {
        fs::path device = entry.path() / "device";
        if (!fs::exists(device, ec)) continue;
        // device は USB のインターフェースを指す。VID:PID はその親（USB の機器）にある
        fs::path usb = fs::canonical(device, ec).parent_path();
        if (ec) continue;
        std::string vid = readFirstLine(usb / "idVendor");
        std::string pid = readFirstLine(usb / "idProduct");
        if (vid.empty() || pid.empty()) continue;
        unsigned long v = 0, d = 0;
        try {
            v = std::stoul(vid, nullptr, 16);
            d = std::stoul(pid, nullptr, 16);
        } catch (const std::exception&) {
            continue;
        }
        if (v != kMgaVendorId || d != kMgaProductId) continue;
        found.push_back({"/dev/" + entry.path().filename().string(), vid + ":" + pid});
    }
    return found;
}

// /dev/serial/by-id/ のシンボリックリンクでも同じポートとみなす
bool sameSerialPort(const std::string& given, const std::string& found)
{
    std::error_code ec;
    bool same = std::filesystem::equivalent(given, found, ec);
    return ec ? given == found : same;
}

} // namespace hw

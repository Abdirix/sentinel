#include "Vethernet_echo.h"
#include "sentinel/frame.hpp"
#include "verilated.h"

#include <fcntl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

class FileDescriptor {
public:
    explicit FileDescriptor(int value) : value_(value) {}
    ~FileDescriptor() {
        if (value_ >= 0) {
            close(value_);
        }
    }
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    FileDescriptor(FileDescriptor&& other) noexcept
        : value_(std::exchange(other.value_, -1)) {}
    FileDescriptor& operator=(FileDescriptor&& other) noexcept {
        if (this != &other) {
            if (value_ >= 0) {
                close(value_);
            }
            value_ = std::exchange(other.value_, -1);
        }
        return *this;
    }
    [[nodiscard]] int get() const { return value_; }

private:
    int value_;
};

[[noreturn]] void throw_system_error(const std::string& operation) {
    throw std::runtime_error(operation + ": " + std::strerror(errno));
}

void set_interface_up(const std::string& name) {
    FileDescriptor control(socket(AF_INET, SOCK_DGRAM, 0));
    if (control.get() < 0) {
        throw_system_error("socket(AF_INET)");
    }
    ifreq request{};
    std::strncpy(request.ifr_name, name.c_str(), IFNAMSIZ - 1);
    if (ioctl(control.get(), SIOCGIFFLAGS, &request) < 0) {
        throw_system_error("SIOCGIFFLAGS");
    }
    request.ifr_flags = static_cast<short>(request.ifr_flags | IFF_UP);
    if (ioctl(control.get(), SIOCSIFFLAGS, &request) < 0) {
        throw_system_error("SIOCSIFFLAGS");
    }
}

FileDescriptor open_tap(const std::string& requested_name) {
    FileDescriptor descriptor(open("/dev/net/tun", O_RDWR));
    if (descriptor.get() < 0) {
        throw_system_error("open(/dev/net/tun)");
    }

    ifreq request{};
    request.ifr_flags = IFF_TAP | IFF_NO_PI;
    std::strncpy(request.ifr_name, requested_name.c_str(), IFNAMSIZ - 1);
    if (ioctl(descriptor.get(), TUNSETIFF, &request) < 0) {
        throw_system_error("TUNSETIFF");
    }
    set_interface_up(request.ifr_name);
    std::cout << "[SIM] TAP interface " << request.ifr_name << " is ready\n";
    return descriptor;
}

class Datapath {
public:
    Datapath() {
        dut_.s_axis_tvalid = 0;
        dut_.s_axis_tdata = 0;
        dut_.s_axis_tlast = 0;
        dut_.cfg_valid = 0;
        dut_.cfg_write = 0;
        dut_.cfg_addr = 0;
        dut_.cfg_wdata = 0;
        dut_.m_axis_tready = 1;
        dut_.rst_n = 0;
        tick();
        tick();
        dut_.rst_n = 1;
        tick();
    }

    std::vector<std::uint8_t> process(const std::vector<std::uint8_t>& frame) {
        output_.clear();
        output_complete_ = false;
        for (std::size_t index = 0; index < frame.size(); ++index) {
            dut_.s_axis_tvalid = 1;
            dut_.s_axis_tdata = frame[index];
            dut_.s_axis_tlast = (index + 1 == frame.size());
            do {
                dut_.clk = 0;
                dut_.eval();
                if (dut_.s_axis_tready) {
                    tick();
                    break;
                }
                tick();
            } while (true);
        }
        dut_.s_axis_tvalid = 0;
        dut_.s_axis_tlast = 0;

        for (std::size_t cycle = 0;
             cycle < sentinel::kMaximumFrameSize + 32 && !output_complete_;
             ++cycle) {
            tick();
        }
        return output_;
    }

private:
    void tick() {
        dut_.clk = 0;
        dut_.eval();
        const bool transfer = dut_.m_axis_tvalid && dut_.m_axis_tready;
        const auto data = static_cast<std::uint8_t>(dut_.m_axis_tdata);
        const bool last = dut_.m_axis_tlast;
        dut_.clk = 1;
        dut_.eval();
        if (transfer) {
            output_.push_back(data);
            output_complete_ = last;
        }
    }

    Vethernet_echo dut_;
    std::vector<std::uint8_t> output_;
    bool output_complete_{false};
};

}  // namespace

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    std::string tap_name = "sentinel0";
    bool once = false;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--tap" && index + 1 < argc) {
            tap_name = argv[++index];
        } else if (argument == "--once") {
            once = true;
        } else {
            std::cerr << "usage: sentinel-sim [--tap NAME] [--once]\n";
            return 2;
        }
    }

    try {
        auto tap = open_tap(tap_name);
        Datapath datapath;
        std::array<std::uint8_t, 2048> buffer{};
        bool echoed_frame = false;
        do {
            const auto count = read(tap.get(), buffer.data(), buffer.size());
            if (count < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw_system_error("read(TAP)");
            }
            const std::vector<std::uint8_t> frame(buffer.begin(),
                                                  buffer.begin() + count);
            const auto response = datapath.process(frame);
            if (!response.empty()) {
                const auto written = write(tap.get(), response.data(), response.size());
                if (written != static_cast<ssize_t>(response.size())) {
                    throw_system_error("write(TAP)");
                }
                std::cout << "[SIM] Echoed " << response.size() << " bytes\n";
                echoed_frame = true;
            } else {
                std::cout << "[SIM] Dropped unsupported frame\n";
            }
        } while (!once || !echoed_frame);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] " << error.what() << '\n';
        return 1;
    }
}

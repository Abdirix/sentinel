#include "sentinel/frame.hpp"

#include <arpa/inet.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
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
    [[nodiscard]] int get() const { return value_; }

private:
    int value_;
};

struct Options {
    std::string interface_name = "sentinel0";
    int timeout_ms = 2000;
};

Options parse_options(int argc, char** argv) {
    Options options;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--interface" && index + 1 < argc) {
            options.interface_name = argv[++index];
        } else if (argument == "--timeout-ms" && index + 1 < argc) {
            options.timeout_ms = std::stoi(argv[++index]);
        } else {
            throw std::runtime_error(
                "usage: sentinel-host [--interface NAME] [--timeout-ms N]");
        }
    }
    return options;
}

[[noreturn]] void throw_system_error(const std::string& operation) {
    throw std::runtime_error(operation + ": " + std::strerror(errno));
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const auto options = parse_options(argc, argv);
        const unsigned interface_index = if_nametoindex(options.interface_name.c_str());
        if (interface_index == 0) {
            throw_system_error("if_nametoindex");
        }

        FileDescriptor socket_fd(socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL)));
        if (socket_fd.get() < 0) {
            throw_system_error("socket(AF_PACKET)");
        }

        sockaddr_ll address{};
        address.sll_family = AF_PACKET;
        address.sll_protocol = htons(ETH_P_ALL);
        address.sll_ifindex = static_cast<int>(interface_index);
        address.sll_halen = ETH_ALEN;
        std::copy(sentinel::kFpgaMac.begin(), sentinel::kFpgaMac.end(),
                  address.sll_addr);

        if (bind(socket_fd.get(), reinterpret_cast<sockaddr*>(&address),
                 sizeof(address)) < 0) {
            throw_system_error("bind(AF_PACKET)");
        }

        const auto request = sentinel::make_test_frame();
        const auto sent = sendto(socket_fd.get(), request.data(), request.size(), 0,
                                 reinterpret_cast<sockaddr*>(&address),
                                 sizeof(address));
        if (sent != static_cast<ssize_t>(request.size())) {
            throw_system_error("sendto");
        }
        std::cout << "[TX] Sending " << request.size()
                  << "-byte Ethernet frame on " << options.interface_name << '\n';

        const auto expected = sentinel::expected_reply(request);
        const auto deadline = std::chrono::steady_clock::now()
                            + std::chrono::milliseconds(options.timeout_ms);
        std::array<std::uint8_t, 2048> buffer{};

        while (std::chrono::steady_clock::now() < deadline) {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            pollfd descriptor{socket_fd.get(), POLLIN, 0};
            const int poll_result = poll(&descriptor, 1,
                                         static_cast<int>(remaining.count()));
            if (poll_result < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw_system_error("poll");
            }
            if (poll_result == 0) {
                break;
            }
            if ((descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                throw std::runtime_error(
                    "AF_PACKET socket reported an error while waiting for a reply");
            }
            if ((descriptor.revents & POLLIN) == 0) {
                continue;
            }

            sockaddr_ll sender{};
            socklen_t sender_length = sizeof(sender);
            const auto received = recvfrom(
                socket_fd.get(), buffer.data(), buffer.size(), 0,
                reinterpret_cast<sockaddr*>(&sender), &sender_length);
            if (received < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw_system_error("recvfrom");
            }
            if (sender.sll_pkttype == PACKET_OUTGOING) {
                continue;
            }
            if (static_cast<std::size_t>(received) == expected.size()
                && std::equal(expected.begin(), expected.end(), buffer.begin())) {
                std::cout << "[RX] Echo response received\n"
                          << "[RX] Payload: Hello\n"
                          << "[PASS] Ethernet echo verified\n";
                return 0;
            }
        }

        std::cerr << "[FAIL] Timed out waiting for a valid echo response\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] " << error.what() << '\n';
        return 1;
    }
}

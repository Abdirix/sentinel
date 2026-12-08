#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace sentinel {

inline constexpr std::uint16_t kEtherType = 0x88B5;
inline constexpr std::size_t kMinimumFrameSize = 60;
inline constexpr std::size_t kMaximumFrameSize = 1514;
inline constexpr std::array<std::uint8_t, 6> kHostMac{
    0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
inline constexpr std::array<std::uint8_t, 6> kFpgaMac{
    0x02, 0x00, 0x00, 0x00, 0x00, 0x02};

// V2 control-plane registers.
inline constexpr std::uint8_t kRuleSelectRegister = 0x14;
inline constexpr std::uint8_t kRuleMacHiRegister = 0x18;
inline constexpr std::uint8_t kRuleMacLoRegister = 0x1C;
inline constexpr std::uint8_t kRuleConfigRegister = 0x20;
inline constexpr std::uint8_t kFilterControlRegister = 0x24;
inline constexpr std::uint32_t kRuleCount = 4;
inline constexpr std::uint32_t kRuleValid = 1U << 0U;
inline constexpr std::uint32_t kRulePermit = 1U << 1U;
inline constexpr std::uint32_t kFilterEnable = 1U << 0U;
inline constexpr std::uint32_t kDefaultPermit = 1U << 1U;

// V4 control-plane registers and token-bucket defaults.
inline constexpr std::uint8_t kRateControlRegister = 0x28;
inline constexpr std::uint8_t kRateLimitRegister = 0x2C;
inline constexpr std::uint8_t kRateBurstRegister = 0x30;
inline constexpr std::uint32_t kRateEnable = 1U << 0U;
inline constexpr std::uint32_t kRateRefillCycles = 1024;
inline constexpr std::uint32_t kDefaultRateLimit = 16;
inline constexpr std::uint32_t kDefaultRateBurst = 64;

constexpr std::uint32_t mac_high_word(
    const std::array<std::uint8_t, 6>& mac) {
    return (static_cast<std::uint32_t>(mac[0]) << 24U)
         | (static_cast<std::uint32_t>(mac[1]) << 16U)
         | (static_cast<std::uint32_t>(mac[2]) << 8U)
         | static_cast<std::uint32_t>(mac[3]);
}

constexpr std::uint32_t mac_low_word(
    const std::array<std::uint8_t, 6>& mac) {
    return (static_cast<std::uint32_t>(mac[4]) << 8U)
         | static_cast<std::uint32_t>(mac[5]);
}

inline std::vector<std::uint8_t> make_test_frame(
    std::size_t length = kMinimumFrameSize,
    std::uint16_t ether_type = kEtherType,
    std::string_view payload = "Hello",
    const std::array<std::uint8_t, 6>& destination_mac = kFpgaMac) {
    std::vector<std::uint8_t> frame(length, 0);
    if (length < 14) {
        return frame;
    }

    std::copy(destination_mac.begin(), destination_mac.end(), frame.begin());
    std::copy(kHostMac.begin(), kHostMac.end(), frame.begin() + 6);
    frame[12] = static_cast<std::uint8_t>(ether_type >> 8U);
    frame[13] = static_cast<std::uint8_t>(ether_type & 0xFFU);

    const auto payload_length = std::min(payload.size(), length - 14);
    std::copy_n(payload.begin(), payload_length, frame.begin() + 14);
    for (std::size_t index = 14 + payload_length; index < length; ++index) {
        frame[index] = static_cast<std::uint8_t>(index & 0xFFU);
    }
    return frame;
}

inline std::vector<std::uint8_t> expected_reply(
    std::span<const std::uint8_t> request) {
    std::vector<std::uint8_t> reply(request.begin(), request.end());
    if (reply.size() >= 12) {
        std::swap_ranges(reply.begin(), reply.begin() + 6, reply.begin() + 6);
    }
    return reply;
}

inline std::vector<std::uint8_t> make_vlan_test_frame(
    std::size_t length = 64,
    std::uint16_t ether_type = kEtherType,
    std::uint16_t vlan_id = 7,
    std::string_view payload = "Hello",
    const std::array<std::uint8_t, 6>& destination_mac = kFpgaMac) {
    std::vector<std::uint8_t> frame(length, 0);
    if (length < 18) {
        return frame;
    }

    std::copy(destination_mac.begin(), destination_mac.end(), frame.begin());
    std::copy(kHostMac.begin(), kHostMac.end(), frame.begin() + 6);
    frame[12] = 0x81;
    frame[13] = 0x00;
    frame[14] = static_cast<std::uint8_t>((vlan_id >> 8U) & 0x0FU);
    frame[15] = static_cast<std::uint8_t>(vlan_id & 0xFFU);
    frame[16] = static_cast<std::uint8_t>(ether_type >> 8U);
    frame[17] = static_cast<std::uint8_t>(ether_type & 0xFFU);

    const auto payload_length = std::min(payload.size(), length - 18);
    std::copy_n(payload.begin(), payload_length, frame.begin() + 18);
    for (std::size_t index = 18 + payload_length; index < length; ++index) {
        frame[index] = static_cast<std::uint8_t>(index & 0xFFU);
    }
    return frame;
}

inline bool has_supported_header(std::span<const std::uint8_t> frame) {
    return frame.size() >= kMinimumFrameSize
        && frame.size() <= kMaximumFrameSize
        && frame[12] == static_cast<std::uint8_t>(kEtherType >> 8U)
        && frame[13] == static_cast<std::uint8_t>(kEtherType & 0xFFU);
}

}  // namespace sentinel

#include "Vethernet_echo.h"
#include "sentinel/frame.hpp"
#include "verilated.h"

#include <array>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

class Simulation {
public:
    Simulation() { reset(); }

    void reset() {
        received_.clear();
        saw_last_ = false;
        stalled_ = false;
        dut_.s_axis_tvalid = 0;
        dut_.s_axis_tdata = 0;
        dut_.s_axis_tlast = 0;
        dut_.cfg_valid = 0;
        dut_.cfg_write = 0;
        dut_.cfg_addr = 0;
        dut_.cfg_wdata = 0;
        dut_.m_axis_tready = 0;
        dut_.rst_n = 0;
        tick(false);
        tick(false);
        dut_.rst_n = 1;
        tick(false);
    }

    void send(const std::vector<std::uint8_t>& frame) {
        received_.clear();
        saw_last_ = false;
        for (std::size_t index = 0; index < frame.size(); ++index) {
            dut_.s_axis_tvalid = 1;
            dut_.s_axis_tdata = frame[index];
            dut_.s_axis_tlast = (index + 1 == frame.size());

            bool accepted = false;
            while (!accepted) {
                dut_.clk = 0;
                dut_.eval();
                accepted = dut_.s_axis_tready;
                tick(true);
            }
        }
        dut_.s_axis_tvalid = 0;
        dut_.s_axis_tlast = 0;
    }

    std::vector<std::uint8_t> drain(std::size_t maximum_cycles,
                                    bool exercise_backpressure = false) {
        for (std::size_t cycle = 0; cycle < maximum_cycles && !saw_last_;
             ++cycle) {
            const bool ready = !exercise_backpressure || (cycle % 5 != 1);
            tick(ready);
        }
        return received_;
    }

    void advance_cycles(std::size_t cycles) {
        for (std::size_t cycle = 0; cycle < cycles; ++cycle) {
            tick(false);
        }
    }

    [[nodiscard]] bool input_ready() {
        dut_.clk = 0;
        dut_.eval();
        return dut_.s_axis_tready;
    }

    [[nodiscard]] bool output_complete() const { return saw_last_; }

    void write_register(std::uint8_t address, std::uint32_t value) {
        dut_.cfg_valid = 1;
        dut_.cfg_write = 1;
        dut_.cfg_addr = address;
        dut_.cfg_wdata = value;
        tick(false);
        dut_.cfg_valid = 0;
        dut_.cfg_write = 0;
    }

    std::uint32_t read_register(std::uint8_t address) {
        dut_.cfg_valid = 1;
        dut_.cfg_write = 0;
        dut_.cfg_addr = address;
        dut_.cfg_wdata = 0;
        tick(false);
        require(dut_.cfg_rvalid, "control read did not return a response");
        const auto value = static_cast<std::uint32_t>(dut_.cfg_rdata);
        dut_.cfg_valid = 0;
        return value;
    }

private:
    void tick(bool output_ready) {
        dut_.m_axis_tready = output_ready;
        dut_.clk = 0;
        dut_.eval();

        if (stalled_) {
            require(dut_.m_axis_tvalid, "TVALID changed during a stall");
            require(dut_.m_axis_tdata == stalled_data_,
                    "TDATA changed during a stall");
            require(dut_.m_axis_tlast == stalled_last_,
                    "TLAST changed during a stall");
        }

        const bool transfer = dut_.m_axis_tvalid && dut_.m_axis_tready;
        const auto transferred_data =
            static_cast<std::uint8_t>(dut_.m_axis_tdata);
        const bool transferred_last = dut_.m_axis_tlast;

        stalled_ = dut_.m_axis_tvalid && !dut_.m_axis_tready;
        stalled_data_ = static_cast<std::uint8_t>(dut_.m_axis_tdata);
        stalled_last_ = dut_.m_axis_tlast;

        dut_.clk = 1;
        dut_.eval();
        ++time_;

        if (transfer) {
            received_.push_back(transferred_data);
            saw_last_ = transferred_last;
        }
    }

    static void require(bool condition, const std::string& message) {
        if (!condition) {
            throw std::runtime_error(message);
        }
    }

    Vethernet_echo dut_;
    std::uint64_t time_{0};
    std::vector<std::uint8_t> received_;
    bool saw_last_{false};
    bool stalled_{false};
    std::uint8_t stalled_data_{0};
    bool stalled_last_{false};
};

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void expect_echo(std::size_t length, bool exercise_backpressure) {
    Simulation simulation;
    const auto request = sentinel::make_test_frame(length);
    simulation.send(request);
    require(!simulation.input_ready(),
            "input did not apply backpressure while a frame was pending");
    const auto response = simulation.drain(length * 3 + 32,
                                            exercise_backpressure);
    require(simulation.output_complete(), "valid frame did not assert TLAST");
    require(response == sentinel::expected_reply(request),
            "valid frame was not echoed exactly");
    require(simulation.input_ready(),
            "input did not become ready after transmitting a frame");
}

void expect_drop(const std::vector<std::uint8_t>& request) {
    Simulation simulation;
    simulation.send(request);
    const auto response = simulation.drain(128);
    require(response.empty(), "invalid frame produced output");
    require(simulation.input_ready(),
            "input did not recover after dropping an invalid frame");
}

void expect_recovery_after_drop() {
    Simulation simulation;
    simulation.send(sentinel::make_test_frame(60, 0x0800));
    require(simulation.drain(16).empty(),
            "invalid frame produced output before recovery test");

    const auto request = sentinel::make_test_frame(96);
    simulation.send(request);
    const auto response = simulation.drain(320, true);
    require(simulation.output_complete(),
            "valid frame after a drop did not assert TLAST");
    require(response == sentinel::expected_reply(request),
            "datapath did not recover after dropping an invalid frame");
}

void expect_vlan_echo() {
    Simulation simulation;
    const auto request = sentinel::make_vlan_test_frame();
    simulation.send(request);
    const auto response = simulation.drain(request.size() * 3 + 32, true);
    require(simulation.output_complete(),
            "802.1Q frame did not assert TLAST");
    require(response == sentinel::expected_reply(request),
            "802.1Q frame was not echoed with swapped MACs");
}

void expect_runtime_parser_configuration() {
    Simulation simulation;
    require(simulation.read_register(0x00) == 1,
            "control register did not reset enabled");
    require(simulation.read_register(0x04) == sentinel::kEtherType,
            "allowed EtherType did not reset to the V0 default");
    require(simulation.read_register(0x08) == 0x8100,
            "VLAN EtherType did not reset to 802.1Q");

    simulation.write_register(0x04, 0x0800);
    simulation.send(sentinel::make_test_frame(60, 0x0800));
    require(!simulation.drain(256).empty(),
            "runtime EtherType configuration was not applied");

    Simulation disabled_simulation;
    disabled_simulation.write_register(0x00, 0);
    disabled_simulation.send(sentinel::make_test_frame());
    require(disabled_simulation.drain(256).empty(),
            "disabled parser still accepted a frame");
}

void expect_frame_counters() {
    Simulation simulation;
    simulation.send(sentinel::make_test_frame(128));
    simulation.drain(512, true);
    require(simulation.read_register(0x0c) == 1,
            "accepted counter did not increment once");
    require(simulation.read_register(0x10) == 0,
            "dropped counter changed for a valid frame");

    simulation.send(sentinel::make_test_frame(60, 0x0800));
    simulation.drain(128, true);
    require(simulation.read_register(0x0c) == 1,
            "accepted counter changed for an invalid frame");
    require(simulation.read_register(0x10) == 1,
            "dropped counter did not increment once");
}

void program_rule(Simulation& simulation, std::uint32_t index,
                  const std::array<std::uint8_t, 6>& destination_mac,
                  bool valid, bool permit) {
    require(index < sentinel::kRuleCount, "rule index out of range");
    simulation.write_register(sentinel::kRuleSelectRegister,
                              static_cast<std::uint8_t>(index));
    simulation.write_register(sentinel::kRuleMacHiRegister,
                              sentinel::mac_high_word(destination_mac));
    simulation.write_register(sentinel::kRuleMacLoRegister,
                              sentinel::mac_low_word(destination_mac));
    simulation.write_register(sentinel::kRuleConfigRegister,
                              (valid ? sentinel::kRuleValid : 0U)
                                  | (permit ? sentinel::kRulePermit : 0U));
}

void expect_rule_readback(Simulation& simulation, std::uint32_t index,
                          const std::array<std::uint8_t, 6>& destination_mac,
                          bool valid, bool permit) {
    simulation.write_register(sentinel::kRuleSelectRegister,
                              static_cast<std::uint8_t>(index));
    require(simulation.read_register(sentinel::kRuleSelectRegister) == index,
            "RULE_SEL did not return the selected entry");
    require(simulation.read_register(sentinel::kRuleMacHiRegister)
                == sentinel::mac_high_word(destination_mac),
            "RULE_MAC_HI did not return the programmed value");
    require(simulation.read_register(sentinel::kRuleMacLoRegister)
                == sentinel::mac_low_word(destination_mac),
            "RULE_MAC_LO did not return the programmed value");
    const auto expected_config = (valid ? sentinel::kRuleValid : 0U)
                               | (permit ? sentinel::kRulePermit : 0U);
    require(simulation.read_register(sentinel::kRuleConfigRegister)
                == expected_config,
            "RULE_CFG did not return the programmed value");
}

void expect_filtered_frame(Simulation& simulation,
                           const std::vector<std::uint8_t>& frame,
                           bool permitted) {
    simulation.send(frame);
    const auto response = simulation.drain(frame.size() * 3 + 32, true);
    require(simulation.output_complete() == permitted,
            "filter decision did not match TLAST behavior");
    const auto expected = permitted ? sentinel::expected_reply(frame)
                                    : std::vector<std::uint8_t>{};
    require(response == expected, "filter decision did not match output");
    require(simulation.input_ready(),
            "input did not recover after a filtered frame");
}

void expect_filter_reset_defaults() {
    Simulation simulation;
    require(simulation.read_register(sentinel::kRuleSelectRegister) == 0,
            "RULE_SEL did not reset to the first entry");
    require(simulation.read_register(sentinel::kFilterControlRegister)
                == (sentinel::kFilterEnable | sentinel::kDefaultPermit),
            "FILTER_CTRL did not reset to enabled with default permit");

    const std::array<std::uint8_t, 6> empty_mac{};
    for (std::uint32_t index = 0; index < sentinel::kRuleCount; ++index) {
        expect_rule_readback(simulation, index, empty_mac, false, false);
    }
}

void expect_permit_rule() {
    Simulation simulation;
    simulation.write_register(sentinel::kFilterControlRegister,
                              sentinel::kFilterEnable);
    const std::array<std::uint8_t, 6> permitted_mac{
        0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    program_rule(simulation, 0, permitted_mac, true, true);
    expect_rule_readback(simulation, 0, permitted_mac, true, true);

    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(64, sentinel::kEtherType,
                                                    "Hello", permitted_mac),
                          true);
    require(simulation.read_register(0x0c) == 1,
            "permitted rule did not increment the accepted counter");
    require(simulation.read_register(0x10) == 0,
            "permitted rule incremented the dropped counter");
}

void expect_deny_rule() {
    Simulation simulation;
    simulation.write_register(sentinel::kFilterControlRegister,
                              sentinel::kFilterEnable
                                  | sentinel::kDefaultPermit);
    const std::array<std::uint8_t, 6> denied_mac{
        0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee};
    program_rule(simulation, 1, denied_mac, true, false);
    expect_rule_readback(simulation, 1, denied_mac, true, false);

    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(64, sentinel::kEtherType,
                                                    "Hello", denied_mac),
                          false);
    expect_filtered_frame(simulation, sentinel::make_test_frame(),
                          true);
    require(simulation.read_register(0x0c) == 1,
            "default-permit path did not increment the accepted counter");
    require(simulation.read_register(0x10) == 1,
            "denied rule did not increment the dropped counter");
}

void expect_default_deny() {
    Simulation simulation;
    simulation.write_register(sentinel::kFilterControlRegister,
                              sentinel::kFilterEnable);
    program_rule(simulation, 2, sentinel::kFpgaMac, false, true);

    expect_filtered_frame(simulation, sentinel::make_test_frame(), false);
    require(simulation.read_register(0x0c) == 0,
            "invalid rule permitted a frame under default deny");
    require(simulation.read_register(0x10) == 1,
            "default deny did not increment the dropped counter");
}

void expect_disabled_filter() {
    Simulation simulation;
    simulation.write_register(sentinel::kFilterControlRegister,
                              sentinel::kFilterEnable
                                  | sentinel::kDefaultPermit);
    program_rule(simulation, 0, sentinel::kFpgaMac, true, false);
    simulation.write_register(sentinel::kFilterControlRegister, 0);

    expect_filtered_frame(simulation, sentinel::make_test_frame(), true);
    require(simulation.read_register(sentinel::kFilterControlRegister) == 0,
            "disabled filter state was not retained");
    require(simulation.read_register(0x0c) == 1,
            "disabled filter did not increment the accepted counter");
    require(simulation.read_register(0x10) == 0,
            "disabled filter incremented the dropped counter");
}

void expect_multiple_entries() {
    Simulation simulation;
    simulation.write_register(sentinel::kFilterControlRegister,
                              sentinel::kFilterEnable);
    const std::array<std::uint8_t, 6> first{0x02, 0x01, 0x02, 0x03, 0x04, 0x05};
    const std::array<std::uint8_t, 6> second{0x02, 0x10, 0x11, 0x12, 0x13, 0x14};
    const std::array<std::uint8_t, 6> third{0x02, 0x20, 0x21, 0x22, 0x23, 0x24};
    const std::array<std::uint8_t, 6> unused{0x02, 0x30, 0x31, 0x32, 0x33, 0x34};
    const std::array<std::uint8_t, 6> unknown{0x02, 0x40, 0x41, 0x42, 0x43, 0x44};

    program_rule(simulation, 0, first, true, true);
    program_rule(simulation, 1, second, true, true);
    program_rule(simulation, 2, third, true, false);
    program_rule(simulation, 3, unused, false, true);
    expect_rule_readback(simulation, 0, first, true, true);
    expect_rule_readback(simulation, 1, second, true, true);
    expect_rule_readback(simulation, 2, third, true, false);
    expect_rule_readback(simulation, 3, unused, false, true);

    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(60, sentinel::kEtherType,
                                                    "Hello", first),
                          true);
    expect_filtered_frame(simulation,
                          sentinel::make_vlan_test_frame(64,
                                                         sentinel::kEtherType,
                                                         7, "Hello", second),
                          true);
    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(96, sentinel::kEtherType,
                                                    "Hello", third),
                          false);
    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(60, sentinel::kEtherType,
                                                    "Hello", unknown),
                          false);
    require(simulation.read_register(0x0c) == 2,
            "accepted counter did not count both permitted entries");
    require(simulation.read_register(0x10) == 2,
            "dropped counter did not count the denied and unmatched entries");
}

void expect_rule_reprogramming() {
    Simulation simulation;
    simulation.write_register(sentinel::kFilterControlRegister,
                              sentinel::kFilterEnable);
    const std::array<std::uint8_t, 6> initial_mac{0x02, 0x50, 0x51, 0x52, 0x53, 0x54};
    const std::array<std::uint8_t, 6> updated_mac{0x02, 0x60, 0x61, 0x62, 0x63, 0x64};

    program_rule(simulation, 0, initial_mac, true, true);
    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(60, sentinel::kEtherType,
                                                    "Hello", initial_mac),
                          true);
    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(60, sentinel::kEtherType,
                                                    "Hello", updated_mac),
                          false);

    program_rule(simulation, 0, updated_mac, true, true);
    expect_rule_readback(simulation, 0, updated_mac, true, true);
    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(60, sentinel::kEtherType,
                                                    "Hello", initial_mac),
                          false);
    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(60, sentinel::kEtherType,
                                                    "Hello", updated_mac),
                          true);

    simulation.write_register(sentinel::kRuleConfigRegister,
                              sentinel::kRulePermit);
    expect_filtered_frame(simulation,
                          sentinel::make_test_frame(60, sentinel::kEtherType,
                                                    "Hello", updated_mac),
                          false);

    simulation.write_register(sentinel::kRuleSelectRegister, 0xff);
    require(simulation.read_register(sentinel::kRuleSelectRegister) == 3,
            "RULE_SEL did not mask to the two entry-select bits");
    require(simulation.read_register(0x0c) == 2,
            "accepted counter did not track reprogrammed entries");
    require(simulation.read_register(0x10) == 3,
            "dropped counter did not track reprogrammed entries");
}

void expect_rate_echo(Simulation& simulation,
                      const std::vector<std::uint8_t>& frame) {
    simulation.send(frame);
    const auto response = simulation.drain(frame.size() * 3 + 32);
    require(simulation.output_complete(),
            "rate-checked frame did not assert TLAST");
    require(response == sentinel::expected_reply(frame),
            "rate-checked frame was not echoed exactly");
    require(simulation.input_ready(),
            "input did not recover after a rate-checked frame");
}

void expect_rate_drop(Simulation& simulation,
                      const std::vector<std::uint8_t>& frame) {
    simulation.send(frame);
    const auto response = simulation.drain(128);
    require(response.empty(), "rate-limited frame produced output");
    require(simulation.input_ready(),
            "input did not recover after a rate-limited drop");
}

void expect_rate_reset_defaults() {
    Simulation simulation;
    require(simulation.read_register(sentinel::kRateControlRegister) == 0,
            "RATE_CTRL did not reset with limiting disabled");
    require(simulation.read_register(sentinel::kRateLimitRegister)
                 == sentinel::kDefaultRateLimit,
            "RATE_LIMIT did not reset to the configured default");
    require(simulation.read_register(sentinel::kRateBurstRegister)
                 == sentinel::kDefaultRateBurst,
            "RATE_BURST did not reset to the configured default");

    // A disabled limiter must not change the V0 accept path.
    expect_rate_echo(simulation, sentinel::make_test_frame(60));
    require(simulation.read_register(0x0c) == 1,
            "disabled limiter changed the accepted counter");
    require(simulation.read_register(0x10) == 0,
            "disabled limiter incremented the dropped counter");
}

void expect_rate_burst_then_drop() {
    Simulation simulation;
    simulation.write_register(sentinel::kRateLimitRegister, 3);
    simulation.write_register(sentinel::kRateBurstRegister, 3);
    simulation.write_register(sentinel::kRateControlRegister,
                              sentinel::kRateEnable);
    simulation.advance_cycles(sentinel::kRateRefillCycles);

    for (std::size_t index = 0; index < 3; ++index) {
        expect_rate_echo(simulation, sentinel::make_test_frame(60 + index));
    }
    expect_rate_drop(simulation, sentinel::make_test_frame(60));

    require(simulation.read_register(0x0c) == 3,
            "burst did not accept exactly the accumulated tokens");
    require(simulation.read_register(0x10) == 1,
            "empty bucket did not increment the dropped counter");
}

void expect_rate_refill() {
    Simulation simulation;
    simulation.write_register(sentinel::kRateLimitRegister, 1);
    simulation.write_register(sentinel::kRateBurstRegister, 2);
    simulation.write_register(sentinel::kRateControlRegister,
                              sentinel::kRateEnable);

    simulation.advance_cycles(sentinel::kRateRefillCycles);
    expect_rate_echo(simulation, sentinel::make_test_frame(64));
    expect_rate_drop(simulation, sentinel::make_test_frame(64));
    simulation.advance_cycles(sentinel::kRateRefillCycles);
    expect_rate_echo(simulation, sentinel::make_test_frame(64));

    require(simulation.read_register(0x0c) == 2,
            "refilled token did not permit the next frame");
    require(simulation.read_register(0x10) == 1,
            "refill test counted an unexpected drop");
}

void expect_rate_reprogramming() {
    Simulation simulation;
    simulation.write_register(sentinel::kRateLimitRegister, 2);
    simulation.write_register(sentinel::kRateBurstRegister, 2);
    require(simulation.read_register(sentinel::kRateLimitRegister) == 2,
            "RATE_LIMIT did not return the programmed value");
    require(simulation.read_register(sentinel::kRateBurstRegister) == 2,
            "RATE_BURST did not return the programmed value");
    simulation.write_register(sentinel::kRateControlRegister,
                              sentinel::kRateEnable);
    simulation.advance_cycles(sentinel::kRateRefillCycles);
    expect_rate_echo(simulation, sentinel::make_test_frame(60));
    expect_rate_echo(simulation, sentinel::make_test_frame(60));
    expect_rate_drop(simulation, sentinel::make_test_frame(60));

    // A zero limit adds nothing, and a smaller burst caps the bucket.
    simulation.write_register(sentinel::kRateLimitRegister, 0);
    simulation.write_register(sentinel::kRateBurstRegister, 1);
    require(simulation.read_register(sentinel::kRateLimitRegister) == 0,
            "reprogrammed RATE_LIMIT was not retained");
    require(simulation.read_register(sentinel::kRateBurstRegister) == 1,
            "reprogrammed RATE_BURST was not retained");
    simulation.advance_cycles(sentinel::kRateRefillCycles);
    expect_rate_drop(simulation, sentinel::make_test_frame(60));

    simulation.write_register(sentinel::kRateLimitRegister, 1);
    simulation.advance_cycles(sentinel::kRateRefillCycles);
    expect_rate_echo(simulation, sentinel::make_test_frame(60));
    expect_rate_drop(simulation, sentinel::make_test_frame(60));

    // Clearing the enable bit restores unlimited V0 behaviour.
    simulation.write_register(sentinel::kRateControlRegister, 0);
    require(simulation.read_register(sentinel::kRateControlRegister) == 0,
            "RATE_CTRL did not retain the cleared enable bit");
    expect_rate_echo(simulation, sentinel::make_test_frame(60));

    require(simulation.read_register(0x0c) == 4,
            "reprogramming test counted the wrong number of accepted frames");
    require(simulation.read_register(0x10) == 3,
            "reprogramming test counted the wrong number of dropped frames");
}

void expect_filter_precedes_rate() {
    Simulation simulation;
    simulation.write_register(sentinel::kFilterControlRegister,
                              sentinel::kFilterEnable);
    simulation.write_register(sentinel::kRateLimitRegister, 1);
    simulation.write_register(sentinel::kRateBurstRegister, 1);
    simulation.write_register(sentinel::kRateControlRegister,
                              sentinel::kRateEnable);
    simulation.advance_cycles(sentinel::kRateRefillCycles);

    // A frame rejected by the V2 filter must not spend a token.
    expect_rate_drop(simulation, sentinel::make_test_frame(64));
    simulation.write_register(sentinel::kFilterControlRegister,
                              sentinel::kFilterEnable | sentinel::kDefaultPermit);
    expect_rate_echo(simulation, sentinel::make_test_frame(64));
    expect_rate_drop(simulation, sentinel::make_test_frame(64));

    require(simulation.read_register(0x0c) == 1,
            "filter/rate ordering changed the accepted counter");
    require(simulation.read_register(0x10) == 2,
            "filter/rate ordering changed the dropped counter");
}

}  // namespace

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    try {
        expect_echo(sentinel::kMinimumFrameSize, true);
        expect_echo(128, false);
        expect_echo(sentinel::kMaximumFrameSize, true);
        expect_drop(sentinel::make_test_frame(13));
        expect_drop(sentinel::make_test_frame(14));
        expect_drop(sentinel::make_test_frame(59));
        expect_drop(sentinel::make_test_frame(60, 0x0800));
        expect_drop(sentinel::make_test_frame(1515));
        expect_drop(sentinel::make_test_frame(1600));
        expect_recovery_after_drop();
        expect_vlan_echo();
        expect_runtime_parser_configuration();
        expect_frame_counters();
        expect_filter_reset_defaults();
        expect_permit_rule();
        expect_deny_rule();
        expect_default_deny();
        expect_disabled_filter();
        expect_multiple_entries();
        expect_rule_reprogramming();
        expect_rate_reset_defaults();
        expect_rate_burst_then_drop();
        expect_rate_refill();
        expect_rate_reprogramming();
        expect_filter_precedes_rate();
        std::cout << "[PASS] Sentinel RTL Ethernet echo tests\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "[FAIL] " << error.what() << '\n';
        return 1;
    }
}

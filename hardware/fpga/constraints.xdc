## Sentinel FPGA top-level timing constraints.
## The design is fully synchronous to `clk`; `rst` is a synchronous
## active-high reset sampled on the rising edge of `clk`.

## 100 MHz clock -> 10.000 ns period, 50% duty cycle.
create_clock -name clk -period 10.000 [get_ports clk]

## Budget 100 ps for board-level jitter and clock skew in setup/hold checks.
set_clock_uncertainty 0.100 [get_clocks clk]

## Inputs are sampled on the rising edge of clk.
set_input_delay -clock clk 1.000 [get_ports { \
    rst \
    s_axis_tdata s_axis_tvalid s_axis_tlast \
    cfg_valid cfg_write cfg_addr cfg_wdata \
    m_axis_tready \
}]

## Outputs are launched on the rising edge of clk.
set_output_delay -clock clk 1.000 [get_ports { \
    s_axis_tready \
    cfg_ready cfg_rvalid cfg_rdata \
    m_axis_tdata m_axis_tvalid m_axis_tlast \
}]

## Physical pin locations (LOC) and IOSTANDARD are intentionally omitted:
## they are board-specific. Add them here when targeting a concrete board.

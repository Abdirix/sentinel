// Sentinel FPGA top level.
//
// Packages the verified ethernet_echo datapath for FPGA deployment: one
// clock/reset pair, the two AXI4-Stream interfaces, and the synchronous
// control-register bus. The register file itself is implemented by
// ethernet_echo; this wrapper only forwards the bus so that configuration
// logic is not duplicated.
module sentinel_top #(
    parameter int unsigned MIN_FRAME_SIZE    = 60,
    parameter int unsigned MAX_FRAME_SIZE    = 1514,
    parameter logic [15:0] ALLOWED_ETHERTYPE = 16'h88B5,
    parameter logic [15:0] VLAN_ETHERTYPE    = 16'h8100
) (
    input  logic       clk,
    input  logic       rst,          // active-high reset

    input  logic [7:0] s_axis_tdata,
    input  logic       s_axis_tvalid,
    output logic       s_axis_tready,
    input  logic       s_axis_tlast,

    // Synchronous control bus; ethernet_echo owns the register file.
    input  logic        cfg_valid,
    input  logic        cfg_write,
    input  logic [4:0]  cfg_addr,
    input  logic [31:0] cfg_wdata,
    output logic        cfg_ready,
    output logic        cfg_rvalid,
    output logic [31:0] cfg_rdata,

    output logic [7:0] m_axis_tdata,
    output logic       m_axis_tvalid,
    input  logic       m_axis_tready,
    output logic       m_axis_tlast
);
    logic rst_n;

    // The FPGA port is active-high; the core expects active-low reset.
    assign rst_n = ~rst;

    ethernet_echo #(
        .MIN_FRAME_SIZE    (MIN_FRAME_SIZE),
        .MAX_FRAME_SIZE    (MAX_FRAME_SIZE),
        .ALLOWED_ETHERTYPE (ALLOWED_ETHERTYPE),
        .VLAN_ETHERTYPE    (VLAN_ETHERTYPE)
    ) u_ethernet_echo (
        .clk           (clk),
        .rst_n         (rst_n),
        .s_axis_tdata  (s_axis_tdata),
        .s_axis_tvalid (s_axis_tvalid),
        .s_axis_tready (s_axis_tready),
        .s_axis_tlast  (s_axis_tlast),
        .cfg_valid     (cfg_valid),
        .cfg_write     (cfg_write),
        .cfg_addr      (cfg_addr),
        .cfg_wdata     (cfg_wdata),
        .cfg_ready     (cfg_ready),
        .cfg_rvalid    (cfg_rvalid),
        .cfg_rdata     (cfg_rdata),
        .m_axis_tdata  (m_axis_tdata),
        .m_axis_tvalid (m_axis_tvalid),
        .m_axis_tready (m_axis_tready),
        .m_axis_tlast  (m_axis_tlast)
    );
endmodule

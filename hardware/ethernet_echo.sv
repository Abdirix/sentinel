module ethernet_echo #(
    parameter int unsigned MIN_FRAME_SIZE = 60,
    parameter int unsigned MAX_FRAME_SIZE = 1514,
    parameter logic [15:0] ALLOWED_ETHERTYPE = 16'h88B5,
    parameter logic [15:0] VLAN_ETHERTYPE = 16'h8100
) (
    input  logic       clk,
    input  logic       rst_n,

    input  logic [7:0] s_axis_tdata,
    input  logic       s_axis_tvalid,
    output logic       s_axis_tready,
    input  logic       s_axis_tlast,

    input  logic       cfg_valid,
    input  logic       cfg_write,
    input  logic [4:0] cfg_addr,
    input  logic [31:0] cfg_wdata,
    output logic       cfg_ready,
    output logic       cfg_rvalid,
    output logic [31:0] cfg_rdata,

    output logic [7:0] m_axis_tdata,
    output logic       m_axis_tvalid,
    input  logic       m_axis_tready,
    output logic       m_axis_tlast
);
    localparam int unsigned LENGTH_WIDTH = $clog2(MAX_FRAME_SIZE + 2);
    localparam logic [LENGTH_WIDTH-1:0] MIN_FRAME_LENGTH =
        LENGTH_WIDTH'(MIN_FRAME_SIZE);
    localparam logic [LENGTH_WIDTH-1:0] MAX_FRAME_LENGTH =
        LENGTH_WIDTH'(MAX_FRAME_SIZE);

    typedef enum logic [1:0] {
        RECEIVE,
        SWAP_MACS,
        TRANSMIT
    } state_t;

    state_t state;
    logic [7:0] frame_memory [0:MAX_FRAME_SIZE-1];
    logic [LENGTH_WIDTH-1:0] frame_length;
    logic [LENGTH_WIDTH-1:0] transmit_index;
    logic overflow;
    logic [LENGTH_WIDTH-1:0] ether_type_offset;
    logic control_enable;
    logic [15:0] allowed_ethertype;
    logic [15:0] vlan_ethertype;
    logic [31:0] accepted_count;
    logic [31:0] dropped_count;
    integer byte_index;

    always_comb begin
        ether_type_offset = LENGTH_WIDTH'(12);
        if (frame_memory[12] == vlan_ethertype[15:8]
            && frame_memory[13] == vlan_ethertype[7:0]) begin
            ether_type_offset = LENGTH_WIDTH'(16);
        end
    end

    always_comb begin
        s_axis_tready = (state == RECEIVE);
        cfg_ready = 1'b1;
        m_axis_tvalid = (state == TRANSMIT);
        m_axis_tdata = 8'h00;
        m_axis_tlast = 1'b0;

        if (state == TRANSMIT) begin
            m_axis_tdata = frame_memory[transmit_index];
            m_axis_tlast = (transmit_index == frame_length - 1'b1);
        end
    end

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            state <= RECEIVE;
            frame_length <= '0;
            transmit_index <= '0;
            overflow <= 1'b0;
            control_enable <= 1'b1;
            allowed_ethertype <= ALLOWED_ETHERTYPE;
            vlan_ethertype <= VLAN_ETHERTYPE;
            accepted_count <= 32'b0;
            dropped_count <= 32'b0;
            cfg_rvalid <= 1'b0;
            cfg_rdata <= 32'b0;
        end else begin
            cfg_rvalid <= 1'b0;
            if (cfg_valid && cfg_ready) begin
                cfg_rvalid <= !cfg_write;
                if (cfg_write) begin
                    cfg_rdata <= cfg_wdata;
                    case (cfg_addr)
                        5'h00: control_enable <= cfg_wdata[0];
                        5'h04: allowed_ethertype <= cfg_wdata[15:0];
                        5'h08: vlan_ethertype <= cfg_wdata[15:0];
                        default: begin end
                    endcase
                end else begin
                    case (cfg_addr)
                        5'h00: cfg_rdata <= {31'b0, control_enable};
                        5'h04: cfg_rdata <= {16'b0, allowed_ethertype};
                        5'h08: cfg_rdata <= {16'b0, vlan_ethertype};
                        5'h0c: cfg_rdata <= accepted_count;
                        5'h10: cfg_rdata <= dropped_count;
                        default: cfg_rdata <= 32'b0;
                    endcase
                end
            end
            case (state)
                RECEIVE: begin
                    if (s_axis_tvalid && s_axis_tready) begin
                        if (frame_length < MAX_FRAME_LENGTH) begin
                            frame_memory[frame_length] <= s_axis_tdata;
                        end else begin
                            overflow <= 1'b1;
                        end

                        if (s_axis_tlast) begin
                            if (!overflow
                                && frame_length < MAX_FRAME_LENGTH
                                && (frame_length + LENGTH_WIDTH'(1))
                                   >= MIN_FRAME_LENGTH
                                && control_enable
                                && frame_memory[ether_type_offset]
                                   == allowed_ethertype[15:8]
                                && frame_memory[ether_type_offset + 1'b1]
                                   == allowed_ethertype[7:0]) begin
                                frame_length <= frame_length + LENGTH_WIDTH'(1);
                                accepted_count <= accepted_count + 32'd1;
                                state <= SWAP_MACS;
                            end else begin
                                frame_length <= '0;
                                overflow <= 1'b0;
                                dropped_count <= dropped_count + 32'd1;
                            end
                        end else if (frame_length < MAX_FRAME_LENGTH) begin
                            frame_length <= frame_length + LENGTH_WIDTH'(1);
                        end
                    end
                end

                SWAP_MACS: begin
                    for (byte_index = 0; byte_index < 6; byte_index = byte_index + 1) begin
                        frame_memory[byte_index] <= frame_memory[byte_index + 6];
                        frame_memory[byte_index + 6] <= frame_memory[byte_index];
                    end
                    transmit_index <= '0;
                    state <= TRANSMIT;
                end

                TRANSMIT: begin
                    if (m_axis_tvalid && m_axis_tready) begin
                        if (m_axis_tlast) begin
                            state <= RECEIVE;
                            frame_length <= '0;
                            transmit_index <= '0;
                            overflow <= 1'b0;
                        end else begin
                            transmit_index <= transmit_index + LENGTH_WIDTH'(1);
                        end
                    end
                end

                default: begin
                    state <= RECEIVE;
                    frame_length <= '0;
                    transmit_index <= '0;
                    overflow <= 1'b0;
                end
            endcase
        end
    end
endmodule

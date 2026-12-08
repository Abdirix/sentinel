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
    input  logic [5:0] cfg_addr,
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
    localparam int unsigned RULE_COUNT = 4;
    // V4 rate limiter: replenishment happens once per RATE_REFILL_CYCLES clocks.
    localparam int unsigned RATE_REFILL_CYCLES = 1024;
    localparam int unsigned REFILL_COUNTER_WIDTH = $clog2(RATE_REFILL_CYCLES);
    localparam logic [REFILL_COUNTER_WIDTH-1:0] RATE_REFILL_TERMINAL =
        REFILL_COUNTER_WIDTH'(RATE_REFILL_CYCLES - 1);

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
    logic [1:0] rule_sel;
    logic [31:0] rule_mac_hi [0:RULE_COUNT-1];
    logic [15:0] rule_mac_lo [0:RULE_COUNT-1];
    logic rule_valid [0:RULE_COUNT-1];
    logic rule_permit [0:RULE_COUNT-1];
    logic filter_enable;
    logic default_permit;
    logic rule_match;
    logic rule_permit_hit;
    logic frame_permitted;
    integer byte_index;

    // V4 token-bucket rate limiter state. The bucket starts empty; tokens are
    // replenished only while rate_enable is set and never exceed rate_burst.
    logic rate_enable;
    logic [31:0] rate_limit;
    logic [31:0] rate_burst;
    logic [31:0] available_tokens;
    logic [REFILL_COUNTER_WIDTH-1:0] refill_counter;
    logic [31:0] effective_limit;
    logic [31:0] effective_burst;
    logic [32:0] replenished_tokens;
    logic [31:0] next_tokens;
    logic frame_eligible;
    logic consume_token;

    always_comb begin
        ether_type_offset = LENGTH_WIDTH'(12);
        if (frame_memory[12] == vlan_ethertype[15:8]
            && frame_memory[13] == vlan_ethertype[7:0]) begin
            ether_type_offset = LENGTH_WIDTH'(16);
        end
    end

    always_comb begin
        rule_match = 1'b0;
        rule_permit_hit = 1'b0;
        for (int unsigned index = 0; index < RULE_COUNT; ++index) begin
            if (rule_valid[index]
                && rule_mac_hi[index] == {frame_memory[0], frame_memory[1],
                                          frame_memory[2], frame_memory[3]}
                && rule_mac_lo[index] == {frame_memory[4], frame_memory[5]}) begin
                rule_match = 1'b1;
                rule_permit_hit = rule_permit[index];
            end
        end
    end

    always_comb begin
        frame_permitted = default_permit;
        if (rule_match) begin
            frame_permitted = rule_permit_hit;
        end
    end

    // V0/V1/V2 checks, evaluated before the rate check. The filter decision
    // therefore takes precedence: a filtered frame never consumes a token.
    always_comb begin
        frame_eligible = !overflow
            && frame_length < MAX_FRAME_LENGTH
            && (frame_length + LENGTH_WIDTH'(1)) >= MIN_FRAME_LENGTH
            && control_enable
            && (!filter_enable || frame_permitted)
            && frame_memory[ether_type_offset] == allowed_ethertype[15:8]
            && frame_memory[ether_type_offset + 1'b1] == allowed_ethertype[7:0];
    end

    // Writes take effect on the next clock edge, so a write in the current
    // cycle is already visible to the token bookkeeping for that edge.
    always_comb begin
        effective_limit = rate_limit;
        effective_burst = rate_burst;
        replenished_tokens = '0;
        if (cfg_valid && cfg_write && cfg_addr == 6'h2c) begin
            effective_limit = cfg_wdata;
        end
        if (cfg_valid && cfg_write && cfg_addr == 6'h30) begin
            effective_burst = cfg_wdata;
        end

        consume_token = (state == RECEIVE) && s_axis_tvalid && s_axis_tready
            && s_axis_tlast && frame_eligible && rate_enable
            && (available_tokens != 32'b0);

        next_tokens = available_tokens;
        if (next_tokens > effective_burst) begin
            next_tokens = effective_burst;
        end
        if (rate_enable && refill_counter == RATE_REFILL_TERMINAL) begin
            replenished_tokens = {1'b0, next_tokens} + {1'b0, effective_limit};
            next_tokens = (replenished_tokens > {1'b0, effective_burst})
                ? effective_burst : replenished_tokens[31:0];
        end
        if (consume_token) begin
            next_tokens = next_tokens - 32'd1;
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
            rule_sel <= 2'b0;
            for (int unsigned index = 0; index < RULE_COUNT; ++index) begin
                rule_mac_hi[index] <= 32'b0;
                rule_mac_lo[index] <= 16'b0;
                rule_valid[index] <= 1'b0;
                rule_permit[index] <= 1'b0;
            end
            filter_enable <= 1'b1;
            default_permit <= 1'b1;
            rate_enable <= 1'b0;
            rate_limit <= 32'd16;
            rate_burst <= 32'd64;
            available_tokens <= 32'b0;
            refill_counter <= '0;
            cfg_rvalid <= 1'b0;
            cfg_rdata <= 32'b0;
        end else begin
            cfg_rvalid <= 1'b0;
            if (cfg_valid && cfg_ready) begin
                cfg_rvalid <= !cfg_write;
                if (cfg_write) begin
                    cfg_rdata <= cfg_wdata;
                    case (cfg_addr)
                        6'h00: control_enable <= cfg_wdata[0];
                        6'h04: allowed_ethertype <= cfg_wdata[15:0];
                        6'h08: vlan_ethertype <= cfg_wdata[15:0];
                        6'h14: rule_sel <= cfg_wdata[1:0];
                        6'h18: rule_mac_hi[rule_sel] <= cfg_wdata[31:0];
                        6'h1c: rule_mac_lo[rule_sel] <= cfg_wdata[15:0];
                        6'h20: begin
                            rule_valid[rule_sel] <= cfg_wdata[0];
                            rule_permit[rule_sel] <= cfg_wdata[1];
                        end
                        6'h24: begin
                            filter_enable <= cfg_wdata[0];
                            default_permit <= cfg_wdata[1];
                        end
                        6'h28: rate_enable <= cfg_wdata[0];
                        6'h2c: rate_limit <= cfg_wdata;
                        6'h30: rate_burst <= cfg_wdata;
                        default: begin end
                    endcase
                end else begin
                    case (cfg_addr)
                        6'h00: cfg_rdata <= {31'b0, control_enable};
                        6'h04: cfg_rdata <= {16'b0, allowed_ethertype};
                        6'h08: cfg_rdata <= {16'b0, vlan_ethertype};
                        6'h0c: cfg_rdata <= accepted_count;
                        6'h10: cfg_rdata <= dropped_count;
                        6'h14: cfg_rdata <= {30'b0, rule_sel};
                        6'h18: cfg_rdata <= rule_mac_hi[rule_sel];
                        6'h1c: cfg_rdata <= {16'b0, rule_mac_lo[rule_sel]};
                        6'h20: cfg_rdata <= {30'b0, rule_permit[rule_sel],
                                             rule_valid[rule_sel]};
                        6'h24: cfg_rdata <= {30'b0, default_permit,
                                             filter_enable};
                        6'h28: cfg_rdata <= {31'b0, rate_enable};
                        6'h2c: cfg_rdata <= rate_limit;
                        6'h30: cfg_rdata <= rate_burst;
                        default: cfg_rdata <= 32'b0;
                    endcase
                end
            end
            available_tokens <= next_tokens;
            if (rate_enable) begin
                if (refill_counter == RATE_REFILL_TERMINAL) begin
                    refill_counter <= '0;
                end else begin
                    refill_counter <= refill_counter + 1'b1;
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
                            // Filter checks precede the rate check, and token
                            // consumption is handled by next_tokens above.
                            if (frame_eligible
                                && (!rate_enable || available_tokens != 32'b0)) begin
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

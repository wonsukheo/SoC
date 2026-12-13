
`timescale 1ns / 1ps
//////////////////////////////////////////////////////////////////////////////////
// Company: UTA
// Engineer: Brian Heo
// Create Date: 10/08/2026 12:35:58 PM
// Module Name: fifo_fsm
// Project Name: SoC
// Target Devices: Xillinx Blackboard
//////////////////////////////////////////////////////////////////////////////////

module fifo_fsm(
    input wire resetn, clk,       // from AXI
    input wire baud_tick,      	 // from brd
    input wire miso,             // from spi
    input wire[31:0] data_in_TX, // from TX_fifo
    input wire TXFE, RXFF,       // from STATUS_wired

    // from CONTROL_reg				 
    input wire enable, cs_auto, cs_enable,                          
    input wire[1:0] cs_mode, cs_sel,
    input wire[4:0] word_size,
    
    // Outputs
    output logic[2:0] fsm_state,  // debug STATUS[16:14]
    output reg spi_clk,           // spi_clk
    output reg[3:0] spi_cs,       // spi_cs
    output reg mosi,              // data_out
    
    output reg rd_req_out,	      // to TX_fifo
    output reg wr_req_out,        // to RX_fifo
    output reg[31:0] data_out_RX  // to RX_fifo
);

    localparam[2:0] IDLE = 3'b000, LOAD = 3'b001, DRIVE = 3'b010, EDGE1 = 3'b011, EDGE2 = 3'b100, DONE =3'b101; 
    
    reg[2:0] state, nextstate;
    reg[4:0] bit_count;
    reg[31:0] tx_shift_reg, rx_shift_reg;
    wire[31:0] aligned_tx_data = data_in_TX << (5'd31 - word_size);
    assign fsm_state = state;
    
    // 1. state update block: resetn and state update
    always_ff @(posedge clk) begin
        if (!resetn) state <= IDLE;
        else state <= nextstate;
    end
    
    // 2. combinational logic: decide next state
    always_comb begin
        nextstate = state;          // default value && avoid latch h/w
        case (state)
            IDLE: if (enable && ~TXFE) nextstate = LOAD;
            LOAD: nextstate = DRIVE;
            DRIVE: if (baud_tick) nextstate = EDGE1;
            EDGE1: if (baud_tick) nextstate = EDGE2;
            EDGE2: if (baud_tick) begin
                       if (bit_count == word_size) nextstate = DONE;
                       else nextstate = EDGE1;
                   end
            DONE: if (baud_tick) nextstate = IDLE;  
            default: nextstate = IDLE;       
        endcase
    end
    
    // 3. Sequential Datapath logic
    always_ff @(posedge clk) begin
        rd_req_out <= 1'b0;         // will get overwritten in case(state)
        wr_req_out <= 1'b0;
            
        if (!resetn) begin
            spi_cs <= 4'b1111;      // Active-low cs
            spi_clk <= 1'b0;
            mosi <= 1'b0;
            bit_count <= 5'd0;
            tx_shift_reg <= 32'b0;
            rx_shift_reg <= 32'b0;
            data_out_RX  <= 32'b0;
        end 
        else begin
            case (state)
                IDLE: begin
                    if (!cs_auto && cs_enable) begin    // Manual
                        case (cs_sel)                   
                            2'b00: spi_cs <= 4'b1110;   
                            2'b01: spi_cs <= 4'b1101;
                            2'b10: spi_cs <= 4'b1011;
                            2'b11: spi_cs <= 4'b0111;
                        endcase
                    end else spi_cs <= 4'b1111;         // Default
                    spi_clk <= cs_mode[1];              // Drive Idle by Polarity
                end
                LOAD: begin
                    rd_req_out <= 1'b1;                 // to TX_fifo
                    bit_count <= 5'd0;             
                end
                DRIVE: begin
                    if (cs_auto) begin                 // Auto
                        case (cs_sel)
                            2'b00: spi_cs <= 4'b1110;
                            2'b01: spi_cs <= 4'b1101;
                            2'b10: spi_cs <= 4'b1011;
                            2'b11: spi_cs <= 4'b0111;
                        endcase
                    end
                                                  
                    if (cs_mode[0] == 1'b0) begin       // Phase(0): Latch data on MOSI(data out) 
                        mosi <= aligned_tx_data[31];	//           Read data into fsm register for shifting   
                        tx_shift_reg <= aligned_tx_data << 1;
                    end                                 // Phase(1): wait for edge1
                    else tx_shift_reg <= aligned_tx_data; 
                end    
                EDGE1: begin
                    if (baud_tick) begin
                        spi_clk <= ~spi_clk;            // Leading Edge
                                                                                         
                        if (cs_mode[0] == 1'b0) begin   // Phase(0): Read MISO and place in fsm register for shifting
                            rx_shift_reg <= {rx_shift_reg[30:0], miso}; 
                        end else begin
                            mosi <= tx_shift_reg[31];   // Phase(1): Latch data on MOSI(data out) 
                            tx_shift_reg <= tx_shift_reg << 1;
                        end
                    end
                end
                EDGE2: begin
                    if (baud_tick) begin
                        spi_clk <= ~spi_clk;            // spi_clk inactive
                        bit_count <= bit_count + 1'b1;
                                                               
                        if (cs_mode[0] == 1'b0) begin   // Phase(0): Latch data on MOSI(data out)
                            mosi <= tx_shift_reg[31];            
                            tx_shift_reg <= tx_shift_reg << 1;
                        end 				        	// Phase(1): Read MISO and place in fsm register for shifting
                        else rx_shift_reg <= {rx_shift_reg[30:0], miso};                                      
                    end 
                end   
                DONE: begin
                    if (baud_tick) begin
                        data_out_RX <= rx_shift_reg;
                        wr_req_out <= 1'b1;
                        spi_clk     <= cs_mode[1];           // Restore resting clock level
                        if (cs_auto == 1) spi_cs <= 4'b1111; // Auto: Assert cs
                    end
                end
            endcase
            
        end     // if(!reset) else begin
    end         // always_ff
endmodule

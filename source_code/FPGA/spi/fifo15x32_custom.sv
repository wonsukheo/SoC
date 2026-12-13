
`timescale 1ns / 1ps
//////////////////////////////////////////////////////////////////////////////////
// Company: UTA
// Engineer: Brian Heo
// Create Date: 10/08/2026 12:35:58 PM
// Module Name: fifo15x32
// Project Name: SoC
// Target Devices: Xillinx Blackboard
//////////////////////////////////////////////////////////////////////////////////

module fifo15x32_custom (
    input logic clk, resetn, wr_req, rd_req, clear_of,
    input logic[31:0] wr_data,
    
    output logic empty, full, of,
    output logic[3:0] watermark,
    output logic[31:0] rd_data
);
    logic[31:0] buffer[15:0];
    logic[3:0] wr_index, rd_index;
    
    assign watermark = wr_index - rd_index;
    assign empty = (watermark == 4'b0000);
    assign full = (watermark == 4'b1111);
    
    always_ff @(posedge clk) begin
        // reset: highest priority
        if (!resetn) begin
            wr_index <= '0;
            rd_index <= '0;
            of <= 1'b0;
            rd_data <= '0;
            // don't have to reset buffer, since next write overwrite [0]
        end 
        // Parallel Operation for WR & RD 
        else begin
            if (clear_of) of <= 1'b0;
            else if (wr_req && full) of <= 1'b1;
     
            if (wr_req && !full) begin
                buffer[wr_index] <= wr_data;
                wr_index <= wr_index + 1'b1;
            end
            
            if (rd_req && !empty) begin
                rd_data <= buffer[rd_index];
                rd_index <= rd_index + 1'b1;
            end    
        end
    end
endmodule

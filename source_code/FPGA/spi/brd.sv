
`timescale 1ns / 1ps
//////////////////////////////////////////////////////////////////////////////////
// Company: UTA
// Engineer: Brian Heo
// Create Date: 10/08/2026 12:35:58 PM
// Last Modified: 11/27/26
// Module Name: brd
// Project Name: SoC
// Target Devices: Xillinx Blackboard
//////////////////////////////////////////////////////////////////////////////////

module brd(
    input logic clk, enable, resetn,
    input logic[25:0] ibrd,
    input logic[5:0] fbrd,
    
    output logic out
);
    logic[25:0] count;
    logic[5:0] accumulator;
    logic carry;
    
    // square wave clock
    always_ff @(posedge clk) begin
        if (!resetn) begin
            count <= '0;
            accumulator <= '0;
            carry <= 1'b0;
            out <= 1'b0;
        end
        else if (enable) begin
            // count >= ibrd + carry
            // counting starts from zero, -16'd1
            if (count >= (ibrd - 26'd1 + {25'd0, carry})) begin
                count <= '0;
                out <= ~out;
                {carry, accumulator} <= accumulator + fbrd;
            end 
            else count <= count + 26'd1;
        end
    end
    
endmodule

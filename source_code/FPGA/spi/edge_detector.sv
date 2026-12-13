
`timescale 1ns / 1ps
//////////////////////////////////////////////////////////////////////////////////
// Company: UTA
// Engineer: Brian Heo
// Create Date: 10/08/2026 12:35:58 PM
// Module Name: edge_detector
// Project Name: SoC
// Target Devices: Xillinx Blackboard
//////////////////////////////////////////////////////////////////////////////////

module edge_detector(
    input logic clk, signal_in,
    output logic signal_out
);
    logic signal_prev;
    // ff delays input 1 cycle, signal_prev has value signal_in of prev clock
    always_ff @(posedge clk) signal_prev <= signal_in;

    assign signal_out = signal_in & ~signal_prev;
    // clk #, signal_prev, signal_in, signal_out
    //     0,           0,         0,  0 & 0 = 0 
    //     1,           0,         1, 1 & ~0 = 1   Rising Edge   
    //     2,           1,         1, 1 & ~1 = 0
    //     3,           1,         0, 0 & ~1 = 0   Falling Edge
endmodule

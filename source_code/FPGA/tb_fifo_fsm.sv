`timescale 1ns / 1ps

module tb_fifo_fsm;

    logic clk = 1'b0;
    logic resetn = 1'b0;
    logic baud_tick = 1'b0;
    logic miso;
    logic [31:0] data_in_TX = 32'd0;
    logic TXFE = 1'b1;
    logic RXFF = 1'b0;

    logic enable = 1'b1;
    logic cs_auto = 1'b1;
    logic cs_enable = 1'b0;
    logic [1:0] cs_mode = 2'b00;
    logic [1:0] cs_sel = 2'b00;
    logic [4:0] word_size = 5'd23;

    logic [2:0] fsm_state;
    logic spi_clk;
    logic [3:0] spi_cs;
    logic mosi;
    logic rd_req_out;
    logic wr_req_out;
    logic [31:0] data_out_RX;

    logic [5:0] tick_cnt = 6'd0;

    assign miso = mosi;

    fifo_fsm dut (
        .resetn(resetn),
        .clk(clk),
        .baud_tick(baud_tick),
        .miso(miso),
        .data_in_TX(data_in_TX),
        .TXFE(TXFE),
        .RXFF(RXFF),
        .enable(enable),
        .cs_auto(cs_auto),
        .cs_enable(cs_enable),
        .cs_mode(cs_mode),
        .cs_sel(cs_sel),
        .word_size(word_size),
        .fsm_state(fsm_state),
        .spi_clk(spi_clk),
        .spi_cs(spi_cs),
        .mosi(mosi),
        .rd_req_out(rd_req_out),
        .wr_req_out(wr_req_out),
        .data_out_RX(data_out_RX)
    );

    always #5 clk = ~clk;

    always_ff @(posedge clk) begin
        if (tick_cnt == 6'd49) begin
            tick_cnt <= 6'd0;
            baud_tick <= 1'b1;
        end else begin
            tick_cnt <= tick_cnt + 6'd1;
            baud_tick <= 1'b0;
        end
    end

    task automatic send_word(
        input logic [1:0] mode_in,
        input logic [1:0] cs_in,
        input logic [4:0] wsize_in,
        input logic [31:0] data_in
    );
        begin
            @(posedge clk);
            cs_mode = mode_in;
            cs_sel = cs_in;
            word_size = wsize_in;
            data_in_TX = data_in;
            repeat (2) @(posedge baud_tick);
            @(posedge clk);
            TXFE = 1'b0;
            @(posedge rd_req_out);
            @(posedge clk);
            TXFE = 1'b1;
            @(posedge wr_req_out);
            repeat (2) @(posedge baud_tick);
        end
    endtask

    initial begin
        #25;
        resetn = 1'b1;

        send_word(2'b00, 2'b00, 5'd23, 32'h00400A80);
        send_word(2'b11, 2'b01, 5'd23, 32'h00400A40);
        send_word(2'b01, 2'b10, 5'd7,  32'h000000A5);
        send_word(2'b10, 2'b11, 5'd7,  32'h0000005A);

        #1000;
        $finish;
    end

endmodule

`timescale 1 ns / 1 ps

	module axi_spi_master #
	(
		// Parameters of Axi Slave Bus Interface fifo_AXI
		parameter integer C_fifo_AXI_DATA_WIDTH	= 32,
		parameter integer C_fifo_AXI_ADDR_WIDTH	= 4
	)
	(
		// Users to add ports here
		output wire spi_clk, MOSI,
		output wire[3:0] spi_cs,
		output wire[2:0] fsm_state,
		input wire MISO,
		// User ports ends

		// Ports of Axi Slave Bus Interface axi_spi_master
		input wire  fifo_axi_aclk,
		input wire  fifo_axi_aresetn,
		input wire [C_fifo_AXI_ADDR_WIDTH-1 : 0] fifo_axi_awaddr,
		input wire [2 : 0] fifo_axi_awprot,
		input wire  fifo_axi_awvalid,
		output wire  fifo_axi_awready,
		input wire [C_fifo_AXI_DATA_WIDTH-1 : 0] fifo_axi_wdata,
		input wire [(C_fifo_AXI_DATA_WIDTH/8)-1 : 0] fifo_axi_wstrb,
		input wire  fifo_axi_wvalid,
		output wire  fifo_axi_wready,
		output wire [1 : 0] fifo_axi_bresp,
		output wire  fifo_axi_bvalid,
		input wire  fifo_axi_bready,
		input wire [C_fifo_AXI_ADDR_WIDTH-1 : 0] fifo_axi_araddr,
		input wire [2 : 0] fifo_axi_arprot,
		input wire  fifo_axi_arvalid,
		output wire  fifo_axi_arready,
		output wire [C_fifo_AXI_DATA_WIDTH-1 : 0] fifo_axi_rdata,
		output wire [1 : 0] fifo_axi_rresp,
		output wire  fifo_axi_rvalid,
		input wire  fifo_axi_rready
	);
    // Instantiation of Axi Bus Interface axi_spi_master
	axi_spi_master_slave_lite_v1_0_fifo_AXI # ( 
		.C_S_AXI_DATA_WIDTH(C_fifo_AXI_DATA_WIDTH),
		.C_S_AXI_ADDR_WIDTH(C_fifo_AXI_ADDR_WIDTH)
	) axi_spi_master_slave_lite_v1_0_fifo_AXI_inst (
        .spi_clk(spi_clk),
        .spi_cs(spi_cs),
        .MISO(MISO),
        .MOSI(MOSI),
        .fsm_state(fsm_state),
        //.baud_tick_out(baud_tick_out_0),
        
		.S_AXI_ACLK(fifo_axi_aclk),
		.S_AXI_ARESETN(fifo_axi_aresetn),
		.S_AXI_AWADDR(fifo_axi_awaddr),
		.S_AXI_AWPROT(fifo_axi_awprot),
		.S_AXI_AWVALID(fifo_axi_awvalid),
		.S_AXI_AWREADY(fifo_axi_awready),
		.S_AXI_WDATA(fifo_axi_wdata),
		.S_AXI_WSTRB(fifo_axi_wstrb),
		.S_AXI_WVALID(fifo_axi_wvalid),
		.S_AXI_WREADY(fifo_axi_wready),
		.S_AXI_BRESP(fifo_axi_bresp),
		.S_AXI_BVALID(fifo_axi_bvalid),
		.S_AXI_BREADY(fifo_axi_bready),
		.S_AXI_ARADDR(fifo_axi_araddr),
		.S_AXI_ARPROT(fifo_axi_arprot),
		.S_AXI_ARVALID(fifo_axi_arvalid),
		.S_AXI_ARREADY(fifo_axi_arready),
		.S_AXI_RDATA(fifo_axi_rdata),
		.S_AXI_RRESP(fifo_axi_rresp),
		.S_AXI_RVALID(fifo_axi_rvalid),
		.S_AXI_RREADY(fifo_axi_rready)
	);

	// Add user logic here

	// User logic ends

	endmodule

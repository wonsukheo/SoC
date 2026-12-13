
`timescale 1 ns / 1 ps

	module axi_spi_master_slave_lite_v1_0_fifo_AXI #
	(
		parameter integer C_S_AXI_DATA_WIDTH	= 32,
		parameter integer C_S_AXI_ADDR_WIDTH	= 4
	)
	(
		// Ports to top level module
		input wire MISO,                    // spi dev -> miso
        output wire spi_clk, MOSI,          // fsm -> spi
        output wire[3:0] spi_cs,            // fsm -> spi
        output wire[2:0] fsm_state,         // debug STATUS[14:16]
		// AXI clock and reset 
		input wire  S_AXI_ACLK,
		input wire  S_AXI_ARESETN,
		
		// AXI write channel
		input wire [C_S_AXI_ADDR_WIDTH-1 : 0] S_AXI_AWADDR,
		input wire [2 : 0] S_AXI_AWPROT,
		input wire  S_AXI_AWVALID,
		output wire  S_AXI_AWREADY,
		input wire [C_S_AXI_DATA_WIDTH-1 : 0] S_AXI_WDATA,
		input wire [(C_S_AXI_DATA_WIDTH/8)-1 : 0] S_AXI_WSTRB,
		input wire  S_AXI_WVALID,
		output wire  S_AXI_WREADY,
		// Write response
		output wire [1 : 0] S_AXI_BRESP,
		output wire  S_AXI_BVALID,
		input wire  S_AXI_BREADY,
		
		// AXI read channel
		input wire [C_S_AXI_ADDR_WIDTH-1 : 0] S_AXI_ARADDR,
		input wire [2 : 0] S_AXI_ARPROT,
		input wire  S_AXI_ARVALID,
		output wire  S_AXI_ARREADY,
		
		output wire [C_S_AXI_DATA_WIDTH-1 : 0] S_AXI_RDATA,
		output wire [1 : 0] S_AXI_RRESP,
		output wire  S_AXI_RVALID,
		input wire  S_AXI_RREADY
	);

	// friendly clock, reset, and bus signals from master
	reg [C_S_AXI_ADDR_WIDTH-1 : 0] 	axi_awaddr;
	reg  	axi_awready;
	reg  	axi_wready;
	reg [1 : 0] 	axi_bresp;
	reg  	axi_bvalid;
	reg [C_S_AXI_ADDR_WIDTH-1 : 0] 	axi_araddr;
	reg  	axi_arready;
	reg [1 : 0] 	axi_rresp;
	reg  	axi_rvalid;

	// local parameter for addressing 32 bit / 64 bit C_S_AXI_DATA_WIDTH
	localparam integer ADDR_LSB = (C_S_AXI_DATA_WIDTH/32) + 1;
	localparam integer OPT_MEM_ADDR_BITS = 1;
	
	//----------------------------------------------
	//-- Signals for user logic register space
	//------------------------------------------------
	//-- Number of Slave Registers 4
	reg [C_S_AXI_DATA_WIDTH-1:0]	DATA;     // dummy flip-flop 0x00
	reg [C_S_AXI_DATA_WIDTH-1:0]	STATUS;   // dummy flip-flop 0x04
	reg [C_S_AXI_DATA_WIDTH-1:0]	CONTROL;  // 0x08
	reg [C_S_AXI_DATA_WIDTH-1:0]	BRD;      // 0x0C
	integer	 byte_index;

	// assign bus signals to master to internal reg names
	assign S_AXI_AWREADY = axi_awready;
	assign S_AXI_WREADY	= axi_wready;
	assign S_AXI_BRESP	= axi_bresp;
	assign S_AXI_BVALID	= axi_bvalid;
	assign S_AXI_ARREADY = axi_arready;
	assign S_AXI_RRESP	= axi_rresp;
	assign S_AXI_RVALID	= axi_rvalid;
	
    //----------------------------------------------
	//-- AXI Write Channel Handshake Logic
	//----------------------------------------------
	reg aw_en;

	always @(posedge S_AXI_ACLK) begin
	    if (S_AXI_ARESETN == 1'b0) begin
	        axi_awready <= 1'b0;
	        aw_en <= 1'b1;
	    end else begin
	        if (~axi_awready && S_AXI_AWVALID && S_AXI_WVALID && aw_en) begin
	            axi_awready <= 1'b1;
	            aw_en <= 1'b0;
	        end else if (S_AXI_BREADY && axi_bvalid) begin
	            aw_en <= 1'b1;
	            axi_awready <= 1'b0;
	        end else begin
	            axi_awready <= 1'b0;
	        end
	    end
	end

	always @(posedge S_AXI_ACLK) begin
	    if (S_AXI_ARESETN == 1'b0) begin
	        axi_awaddr <= 0;
	    end else if (~axi_awready && S_AXI_AWVALID && S_AXI_WVALID && aw_en) begin
	        axi_awaddr <= S_AXI_AWADDR;
	    end
	end

	always @(posedge S_AXI_ACLK) begin
	    if (S_AXI_ARESETN == 1'b0) begin
	        axi_wready <= 1'b0;
	    end else if (~axi_wready && S_AXI_WVALID && S_AXI_AWVALID && aw_en) begin
	        axi_wready <= 1'b1;
	    end else begin
	        axi_wready <= 1'b0;
	    end
	end

	always @(posedge S_AXI_ACLK) begin
	    if (S_AXI_ARESETN == 1'b0) begin
	        axi_bvalid <= 1'b0;
	        axi_bresp <= 2'b00;
	    end else if (axi_awready && S_AXI_AWVALID && axi_wready && S_AXI_WVALID && ~axi_bvalid) begin
	        axi_bvalid <= 1'b1;
	        axi_bresp <= 2'b00;
	    end else if (S_AXI_BREADY && axi_bvalid) begin
	        axi_bvalid <= 1'b0;
	    end
	end

	//----------------------------------------------
	//-- Memory Mapped Register Write Logic
	//----------------------------------------------
	wire slv_reg_wren = axi_wready && S_AXI_WVALID && axi_awready && S_AXI_AWVALID;

	always @(posedge S_AXI_ACLK) begin
	  if (S_AXI_ARESETN == 1'b0) begin
	      DATA <= 0;
	      STATUS <= 0;
	      CONTROL <= 0;
	      BRD <= 0;
	  end else begin
	    if (CONTROL[24])
	       CONTROL[24] <= 1'b0;
	       
	    if (slv_reg_wren) begin
	        case ( (S_AXI_AWVALID) ? S_AXI_AWADDR[ADDR_LSB+OPT_MEM_ADDR_BITS:ADDR_LSB] : axi_awaddr[ADDR_LSB+OPT_MEM_ADDR_BITS:ADDR_LSB] )
	          2'h0:
	            for ( byte_index = 0; byte_index <= (C_S_AXI_DATA_WIDTH/8)-1; byte_index = byte_index+1 )
	              if ( S_AXI_WSTRB[byte_index] == 1 ) begin
	                DATA[(byte_index*8) +: 8] <= S_AXI_WDATA[(byte_index*8) +: 8];
	              end  
	          2'h1:
	            for ( byte_index = 0; byte_index <= (C_S_AXI_DATA_WIDTH/8)-1; byte_index = byte_index+1 )
	              if ( S_AXI_WSTRB[byte_index] == 1 ) begin
	                STATUS[(byte_index*8) +: 8] <= S_AXI_WDATA[(byte_index*8) +: 8];
	              end  
	          2'h2:
	            for ( byte_index = 0; byte_index <= (C_S_AXI_DATA_WIDTH/8)-1; byte_index = byte_index+1 )
	              if ( S_AXI_WSTRB[byte_index] == 1 ) begin
	                CONTROL[(byte_index*8) +: 8] <= S_AXI_WDATA[(byte_index*8) +: 8];
	              end  
	          2'h3:
	            for ( byte_index = 0; byte_index <= (C_S_AXI_DATA_WIDTH/8)-1; byte_index = byte_index+1 )
	              if ( S_AXI_WSTRB[byte_index] == 1 ) begin
	                BRD[(byte_index*8) +: 8] <= S_AXI_WDATA[(byte_index*8) +: 8];
	              end  
	          default : begin
	                      DATA <= DATA;
	                      STATUS <= STATUS;
	                      CONTROL <= CONTROL;
	                      BRD <= BRD;
	                    end
	        endcase
	      end
	  end
	end    

	//----------------------------------------------
	//-- AXI Read Channel Handshake Logic
	//----------------------------------------------
	always @(posedge S_AXI_ACLK) begin
	    if (S_AXI_ARESETN == 1'b0) begin
	        axi_arready <= 1'b0;
	        axi_araddr <= 0;
	    end else begin
	        if (~axi_arready && S_AXI_ARVALID) begin
	            axi_arready <= 1'b1;
	            axi_araddr <= S_AXI_ARADDR;
	        end else begin
	            axi_arready <= 1'b0;
	        end
	    end
	end

	always @(posedge S_AXI_ACLK) begin
	    if (S_AXI_ARESETN == 1'b0) begin
	        axi_rvalid <= 1'b0;
	        axi_rresp <= 2'b00;
	    end else begin
	        if (axi_arready && S_AXI_ARVALID && ~axi_rvalid) begin
	            axi_rvalid <= 1'b1;
	            axi_rresp <= 2'b00;
	        end else if (axi_rvalid && S_AXI_RREADY) begin
	            axi_rvalid <= 1'b0;
	        end
	    end
	end

	//----------------------------------------------
	//-- Custom User Logic
	//----------------------------------------------
    localparam[1:0] DATA_REG = 2'b00;
    localparam[1:0] STATUS_REG = 2'b01;
    localparam[1:0] CONTROL_REG = 2'b10;
    localparam[1:0] BRD_REG = 2'b11;
    
    // FIFO
    wire axi_clk = S_AXI_ACLK;
    wire wr_add_data_valid = S_AXI_AWVALID && S_AXI_WVALID;
    wire wr = wr_add_data_valid && axi_awready && axi_wready;
    wire rd = S_AXI_ARVALID && axi_arready && ~axi_rvalid;
    wire[1:0] wr_reg_idx = (S_AXI_AWVALID) ? S_AXI_AWADDR[ADDR_LSB+OPT_MEM_ADDR_BITS:ADDR_LSB] : axi_awaddr[ADDR_LSB+OPT_MEM_ADDR_BITS:ADDR_LSB];
    wire[1:0] rd_reg_idx = (S_AXI_ARVALID) ? S_AXI_ARADDR[ADDR_LSB+OPT_MEM_ADDR_BITS:ADDR_LSB] : axi_araddr[ADDR_LSB+OPT_MEM_ADDR_BITS:ADDR_LSB];
    wire wr_fifo_raw = wr && (wr_reg_idx == DATA_REG);
    wire rd_fifo_raw = rd && (rd_reg_idx == DATA_REG);   
    // STATUS
    wire [31:0] status_reg;    
    wire TXFE, RXFE, TXFF, RXFF, TXFO, RXFO;    // FIFO -> STATUS wired
    wire[3:0] TX_WATERMARK, RX_WATERMARK;       // FIFO -> STATUS wired 
    wire clear_rx_of = wr && (wr_reg_idx == STATUS_REG) && S_AXI_WSTRB[0] && S_AXI_WDATA[0];
    wire clear_tx_of = wr && (wr_reg_idx == STATUS_REG) && S_AXI_WSTRB[0] && S_AXI_WDATA[3];
    // FSM
    wire[31:0] TX_to_fsm, fsm_to_RX, rd_data;   // FIFO <-> fsm + fifo -> axi
    wire wr_req, rd_req, rd_req_to_TX, wr_req_to_RX;    // FIFO <-> fsm
    wire cs_auto, cs_enable;                    // CONTROL reg -> fsm
    wire[1:0] cs_mode;                          // CONTROL reg -> fsm
    // BRD
    wire baud_tick;                             // brd -> fsm
    wire baud_tick_edge;
    
    assign cs_auto = (CONTROL[14:13] == 2'b00) ? CONTROL[5] :
                     (CONTROL[14:13] == 2'b01) ? CONTROL[6] :
                     (CONTROL[14:13] == 2'b10) ? CONTROL[7] :
                     (CONTROL[14:13] == 2'b11) ? CONTROL[8] : 1'b0;
                     
    assign cs_enable = (CONTROL[14:13] == 2'b00) ? CONTROL[9] :
                       (CONTROL[14:13] == 2'b01) ? CONTROL[10] :
                       (CONTROL[14:13] == 2'b10) ? CONTROL[11] :
                       (CONTROL[14:13] == 2'b11) ? CONTROL[12] : 1'b0;
                       
    assign cs_mode = (CONTROL[14:13] == 2'b00) ? CONTROL[17:16] :
                     (CONTROL[14:13] == 2'b01) ? CONTROL[19:18] :
                     (CONTROL[14:13] == 2'b10) ? CONTROL[21:20] :
                     (CONTROL[14:13] == 2'b11) ? CONTROL[23:22] : 2'b00;
    
	// on READ: FIFO module status wire, not ff value in reg.
	assign status_reg = {15'b0, fsm_state, TX_WATERMARK, RX_WATERMARK, TXFE, TXFF, TXFO, RXFE, RXFF, RXFO};
	
    assign S_AXI_RDATA = (rd_reg_idx == DATA_REG)   ? rd_data :
                         (rd_reg_idx == STATUS_REG) ? status_reg :
                         (rd_reg_idx == CONTROL_REG) ? CONTROL :
                         (rd_reg_idx == BRD_REG) ? BRD : 32'd0;
                                    
    edge_detector wr_edge (
        .clk(axi_clk),
        .signal_in(wr_fifo_raw),
        .signal_out(wr_req)
    );
    
    edge_detector rd_edge (
        .clk(axi_clk),
        .signal_in(rd_fifo_raw),
        .signal_out(rd_req)
    );
	
	edge_detector baud_edge (
        .clk(axi_clk),
        .signal_in(baud_tick),
 
        .signal_out(baud_tick_edge)
    );
 
	brd baud_gen (
	    .clk(axi_clk),             
	    .enable(CONTROL[15]),  
	    .ibrd(BRD[31:6]),
	    .fbrd(BRD[5:0]),
	    .resetn(S_AXI_ARESETN & !CONTROL[24]),
	    
	    .out(baud_tick)            // axi_clk / 2
	);
                         
    fifo15x32_custom TX_fifo (
        .clk(axi_clk),
        .resetn(S_AXI_ARESETN & !CONTROL[24]),
        .wr_data(S_AXI_WDATA),      // from AXI
        .wr_req(wr_req),            // from AXI
        .rd_data(TX_to_fsm),        // to fsm
        .rd_req(rd_req_to_TX),      // from fsm
        
        .empty(TXFE),   
        .full(TXFF),
        .of(TXFO),
        .clear_of(clear_tx_of),
        .watermark(TX_WATERMARK)
    );
    
    fifo15x32_custom RX_fifo (
        .clk(axi_clk),
        .resetn(S_AXI_ARESETN & !CONTROL[24]),
        .wr_data(fsm_to_RX),        // from fsm
        .wr_req(wr_req_to_RX),      // from fsm
        .rd_data(rd_data),          // to AXI
        .rd_req(rd_req),            // from AXI
        
        .empty(RXFE),  
        .full(RXFF),
        .of(RXFO),
        .clear_of(clear_rx_of),
        .watermark(RX_WATERMARK)
    );
    
    reg read_miso;
    reg pre_read_miso;
    always @(posedge axi_clk) begin
        if (!S_AXI_ARESETN | CONTROL[24]) begin
            pre_read_miso <= 1'b0;
            read_miso <= 1'b0;
        end else begin
        pre_read_miso <= MISO;
        read_miso <= pre_read_miso;
        end
    end
    
    fifo_fsm SPI_FIFO_FSM (
        // inputs
        .resetn(S_AXI_ARESETN & !CONTROL[24]),     // from AXI
        .clk(axi_clk),              // 100 MHZ
        .baud_tick(baud_tick_edge), // from brd
        .miso(read_miso),                // from spi
        .data_in_TX(TX_to_fsm),     // from TX_fifo
        .TXFE(TXFE),                // from STATUS_wired
        .RXFF(RXFF),                
        
        .enable(CONTROL[15]),       // from CONTROL_reg
        .cs_auto(cs_auto),
        .cs_enable(cs_enable),
        .cs_mode(cs_mode),
        .cs_sel(CONTROL[14:13]),
        .word_size(CONTROL[4:0]),
        
        // Outputs
        .fsm_state(fsm_state),
        .spi_clk(spi_clk),          // axi_clk / 4
        .spi_cs(spi_cs),            // spi_cs
        .mosi(MOSI),                // data_out
        .rd_req_out(rd_req_to_TX),  // to TX_fifo
        .wr_req_out(wr_req_to_RX),  // to RX_fifo
        .data_out_RX(fsm_to_RX)     // to RX_fifo
    );

	endmodule

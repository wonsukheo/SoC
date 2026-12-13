// SPI Shell Command
// WonSuk(Brian) Heo referencing Prof.Losh's work

//-----------------------------------------------------------------------------
// Hardware Target
//-----------------------------------------------------------------------------

// Target Platform: Xilinx XUP Blackboard

// Hardware configuration:
//
// AXI4-Lite interface: 
//   Mapped to offset of 2'0000, 0x43C2_0000
//   
// Clock interface:
//   100 MHZ
//-----------------------------------------------------------------------------
/*
 * sudo ./spi clk <hz>               (Set SPI clock frequency in Hz)
 * sudo ./spi size <0..31>           (Set word size: bit count - 1)
 * sudo ./spi cs_sel <0..3>          (Select active CS channel)
 * sudo ./spi mode <dev> <0..3>      (Set CPOL/CPHA mode for device 0..3)
 * sudo ./spi cs_auto <dev> <1|0>    (Enable/disable auto CS for device 0..3)
 * sudo ./spi cs_en <dev> <1|0>      (Toggle manual CS for device 0..3)
 * sudo ./spi control [ENABLE]       (Print CONTROL reg or toggle SPI enable)
 * sudo ./spi status                 (Print STATUS reg: flags, watermarks, FSM)
 * sudo ./spi push <value>           (Write 32-bit hex/dec value to TX FIFO)
 * sudo ./spi pop                    (Read 32-bit value from RX FIFO)
 * sudo ./spi clearOF [rx|tx|all]    (Clear W1C overflow flags, default: all)
 * sudo ./spi reset                  (Trigger CONTROL[24] software reset)
 * sudo ./spi device led1hz5sec      (Flash MCP23S08 GP7 LED at 1 Hz for 5 s)
 * sudo ./spi device stopGo          (Toggle Red/Green LEDs on PB trigger)
 */
 
#include <stdint.h>          // C99 integer types -- uint32_t
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>         // bool
#include <string.h>	         // strcmp
#include <fcntl.h>           // open
#include <sys/mman.h>        // mmap
#include <unistd.h>          // close, usleep
#include "../address_map.h"  // address map

#include "spi_regs.h"        // registers

//-----------------------------------------------------------------------------
// Global variables
//-----------------------------------------------------------------------------
volatile uint32_t *base = NULL;

//-----------------------------------------------------------------------------
// Subroutines
//-----------------------------------------------------------------------------
bool spiOpen()
{
    int file = open("/dev/mem", O_RDWR | O_SYNC);
    bool bOK = (file >= 0);
    
    if (bOK)
    {
        base = mmap(NULL, SPAN_IN_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED,
                    file, AXI4_LITE_BASE + SPI_BASE_OFFSET);

        bOK = (base != MAP_FAILED);
        close(file);
    }
    return bOK;
}

// MCP23S08 GPIO Expander write function
void writeExpander(uint8_t reg_addr, uint8_t data)
{
    // Opcode: 0100'0(A1)(A2)(R/W0),
    //       : 0100'0  0   0   0
    //       : 0x40
    uint32_t dataPacket = (0x40 << 16) | (reg_addr << 8) | data;
    *(base + OFS_DATA) = dataPacket;
    while (*(base + OFS_STATUS) & (1 << 2));   // wait for RXFE (1->0)
    (void)*(base + OFS_DATA);                  // discard read data

    printf("Pushed: 0x%08X\n", dataPacket);
}

// MCP23S08 GPIO Expander read function
uint8_t readExpander(uint8_t reg_addr)
{
    // Opcode: 0100'0(A1)(A2)(R/W0),
    //       : 0100'0  0   0   1
    //       : 0x41
    uint32_t dataPacket = (0x41 << 16) | (reg_addr << 8);
    // trigger read by writing
    *(base + OFS_DATA) = dataPacket;
    // while (RXFE == 1)
    while (*(base + OFS_STATUS) & (1 << 2));    // wait for RXFE (1->0)

    uint32_t rxdata = *(base + OFS_DATA);
    return (uint8_t)(rxdata & 0xFF);
}

void print_binary(uint32_t val, int num_bits) {
    for (int i = num_bits - 1; i >= 0; i--) {
        printf("%u", (val >> i) & 1);
    }
}

void flashLED1Hz()
{
    // CONFIG SPI DEVICE GP7 output, GP0-6 input
    // 0x 40 00 7F
    // 0x 40 IODIR 0111'1111
    writeExpander(0x00, 0x7F);
    printf("GP7 configured as output. Flashing at 1 Hz for 5 seconds...\n");

    // 2. Loop 5 times (5 seconds total)
    for (int i = 0; i < 5; i++) {
        writeExpander(0x0A, 0x80); // GP7 High (LED ON)
        usleep(500000);            // Sleep 500,000 microseconds (500 ms)
        
        writeExpander(0x0A, 0x00); // GP7 Low (LED OFF)
        usleep(500000);            // Sleep 500 ms
    }
    
    printf("Flashing complete.\n");
}

void stopGo(void)
{
    // flush RX FIFO
    while ((*(base + OFS_STATUS) & (1 << 2)) == 0) {
        (void)*(base + OFS_DATA);
    }

    // CONFIG SPI DEVICE (RED)GP7 output, (GREEN)GP6 output, (PB)GP5 input      
    // 0x OPcode register data
    // 0x   40      00     001 11111  
    writeExpander(0x00, 0x3F);
    printf("GP7, 6 as Output and GP5 as input setted...\n");

    // 0x   40      0A     1000'0000
    writeExpander(0x0A, 0x80);			// default stop GP7(1), GP6(0), GP5(1)
    writeExpander(0x06, 0x20);
    bool prev = 1;
    bool curr;
    bool isGo = 0;

    while(true) 
    {
        curr = (readExpander(0x09) & 0x20) ? 1 : 0;
        // falling edge
        if (prev && !curr) {
            usleep(25000);
            if ((readExpander(0x09) & 0x20) == 0) {   // not a noise
                isGo = !isGo;
                if (isGo) {
                    writeExpander(0x0A, 0x40); // Green ON
                    printf("Green means GO!\n");
                } else {
                    writeExpander(0x0A, 0x80); // Red ON
                    printf("Red means STOP!\n");
                }
                // wait for release
                while ((readExpander(0x09) & 0x20) == 0) {
                    usleep(10000);
                }
                printf("button released\n");
                usleep(20000); // Release debounce
                curr = 1;
            }   
        } 
        prev = curr;
        usleep(20000);
    }
}

//-----------------------------------------------------------------------------
// BRD(R/W), offset:0x0C
//-----------------------------------------------------------------------------

// 25 MHz is hardware limit. AXI_Clk == x2 baud_tick == x4 spi_clk pulse
void setClockRate(int clockRate)
{
    // boundary check
    if (clockRate < 1 || clockRate > 25000000) {
        printf("Error: clockRate allowed (100 kHz ~ 25 MHz)\n");
        return;
    }
    
    // FIXED POINT FLOATING
    // if (clockRate == 30 Mhz) then Divisor = 3.333...
    // (100      + 30/2) / 30 = 3 integer
    // (100 << 6 + 30/2) / 30 = 213.333 
    //                        == 011 010101 
    uint64_t numerator = 6400000000ULL;		
    uint32_t divisor = (uint32_t)((numerator + (clockRate / 2)) / clockRate);
						
    uint32_t ibrd = divisor >> 6;
    uint32_t fbrd = divisor & 0x3F;

    *(base + OFS_BRD) = (ibrd << 6) | fbrd;
}

//-----------------------------------------------------------------------------
// CONTROL(R/W), offset:0x08, reset to 0
//-----------------------------------------------------------------------------

// EXPECTED VALUE device:{0, 1, 2, 3}, mode:{0, 1, 2, 3}
void setMode(uint8_t device, uint8_t mode) 
{
    // boundary check
    if (device > 3 || mode > 3) {
        printf("Error: expected value {0, 1, 2, 3}\n");
        return;
    }

    volatile uint32_t* control_p = (base + OFS_CONTROL);
    uint32_t shift = 16U + (device * 2U);

    *control_p &= ~(3U << shift);
    *control_p |= ((uint32_t)mode << shift);
}

void setEnable(bool enable) 
{
    volatile uint32_t* control_p = (base + OFS_CONTROL);

    if (enable) {
        *control_p |= 1 << 15; 
    } else {
        *control_p &= ~(1 << 15);
    }
}

// EXPECTED VALUE device: { 0, 1, 2, 3}
void setCS_SELECT(uint8_t device)
{
    // boundary check
    if (device > 3) {
        printf("Error: expected value {0, 1, 2, 3}\n");
        return;
    } 

    volatile uint32_t* control_p = (base + OFS_CONTROL);
    *control_p &= ~(3 << 13);        // CLEAR AND WRITE
    *control_p |= (device << 13);    // CTRL[13:14]
}

// Auto OnOff
void setCSn_AUTO(uint8_t device, bool onOff)
{
    // boundary check
    if (device > 3) {
        printf("Error: expected value {0, 1, 2, 3}\n");
        return;
    } 

    volatile uint32_t* control_p = (base + OFS_CONTROL);
    uint32_t bit = 5U + device;

    if (onOff) *control_p |= (1U << bit);
    else       *control_p &= ~(1U << bit);
}

// Manual OnOff
void setCSn_Enable(uint8_t device, bool onOff)
{
    // boundary check
    if (device > 3) {
        printf("Error: expected value {0, 1, 2, 3}\n");
        return;
    } 

    volatile uint32_t* control_p = (base + OFS_CONTROL);
    uint32_t bit = 9U + device;

    if (onOff) *control_p |= (1U << bit);
    else       *control_p &= ~(1U << bit);
}

// Number of bits in the data bytes - 1 (31 = 32bits)
void setWordSize(uint8_t size)
{
    // boundary check
    if (size > 31) {
        printf("Error: expected value [0:31]\n");
        return;
    } 

    volatile uint32_t* control_p = (base + OFS_CONTROL); 
    *control_p &= ~0x1F;        // CLEAR AND WRITE
    *control_p |= size;	        // CTRL[0:4]
}

//-----------------------------------------------------------------------------
// STATUS(R/W1C), offset:0x04
//-----------------------------------------------------------------------------

void getStatus(void)
{
    uint32_t status = *(base + OFS_STATUS);
        
    printf("Status Raw   : 0x%08X\n", status);
    printf("  RXFO       : %u\n", (status & 0x01));                 // Bit 0
    printf("  RXFF       : %u\n", ((status >> 1) & 0x01));          // Bit 1
    printf("  RXFE       : %u\n", ((status >> 2) & 0x01));          // Bit 2
    printf("  TXFO       : %u\n", ((status >> 3) & 0x01));          // Bit 3
    printf("  TXFF       : %u\n", ((status >> 4) & 0x01));          // Bit 4
    printf("  TXFE       : %u\n", ((status >> 5) & 0x01));          // Bit 5
    printf("  RX_WATERMARK: %u\n", ((status >> 6) & 0x0F));         // bit 6
    printf("  TX_WATERMARK: %u\n", ((status >> 10) & 0x0F));        // bit 10
    printf("  FSM_STATE  : %u\n", ((status >> 14) & 0x07));         // bit 14
}

void getControl(void)
{
    uint32_t control = *(base + OFS_CONTROL);

    printf("Control Raw : 0x%08X\n", control);
    printf("  word_size : %u\n", (control & 0x1F));               // Bits 0-4

    printf("  CSn_auto  : ");
    print_binary((control >> 5) & 0x0F, 4);                       // Bits 5-8 
    printf("\n");

    printf("  CSn_en    : ");
    print_binary((control >> 9) & 0x0F, 4);                       // Bits 9-12
    printf("\n");

    printf("  CS_select : ");
    print_binary((control >> 13) & 0x03, 2);                      // Bits 13-14
    printf("\n");

    printf("  Enable    : %u\n", ((control >> 15) & 0x01));       // Bit 15
    
    printf("  Modes     : ");
    print_binary((control >> 16) & 0xFF, 8);                      // Bits 16-23
    printf("\n");
}

void clearStatusOF(const char* target)
{
    uint32_t mask = 0;
    if (target == NULL || strcmp(target, "all") == 0) {
        mask = (1U << 0) | (1U << 3);   // RXFO(bit 0), TXFO(bit 3)
    } else if (strcmp(target, "rx") == 0) {
        mask = (1U << 0);
    } else if (strcmp(target, "tx") == 0) {
        mask = (1U << 3);
    } else {
        printf("Error: expected 'rx', 'tx', or 'all'\n");
        return;
    }

    *(base + OFS_STATUS) = mask;
    printf("Overflow flag cleared.\n");
}

void resetSPI(void)
{
    *(base + OFS_CONTROL) = (1U << 24); // Self-clearing core reset pulse
    *(base + OFS_CONTROL) = 0;          // Clear configuration bits
    *(base + OFS_BRD)     = 0;          // Clear baud divider
    printf("SPI core and registers reset.\n");
}

//-----------------------------------------------------------------------------
// Main
//-----------------------------------------------------------------------------
int main(int argc, char* argv[])
{
    if (argc < 2 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)
    {
        printf("  usage:\n");
        // BRD
        printf("  spi clk <freq>                 - Set SPI clock rate\n");
        // CTRL
        printf("  spi control ENABLE             - Set CONTROL EN (1)\n");
        printf("  spi control DISABLE            - Set CONTROL EN (0)\n");
        printf("  spi mode <device> <mode>       - Set CPOL/CPHA mode (0-3)\n");
        printf("  spi cs_sel <device>            - Select manual target CS (0-3)\n");
        printf("  spi cs_auto <device> <1|0>     - Toggle Auto CS\n");
        printf("  spi cs_en <device> <1|0>       - Toggle Manual CS\n");
        printf("  spi size <size>                - Set word size (0-31)\n");
        printf("  spi control                    - Print CONTROL register\n");
        // FIFO
        printf("  spi push <value>               - Write 32-bit hex/dec to TX DATA\n");
        printf("  spi pop                        - Read RX DATA\n");
        // STATUS
        printf("  spi status                     - Print STATUS register\n");
        printf("  spi clearOF [rx|tx|all]        - Clear Overflow flag (default: all)\n");
        printf("  spi reset                      - Reset SPI core and registers\n");
        // SPI DEVICE
        printf("  spi device led1hz5sec          - Flash GP7 LED at 1Hz for 5s\n");
        printf("  spi device stopGo              - Upon PB trigger, Red/Green (0/1 <-> 1/0)");
        printf("\n");
        return 0;
    }

    if (!spiOpen())
    {
        printf("Error: Failed to open /dev/mem. sudo?\n");
        return EXIT_FAILURE;
    }
    // ---------------------------------------------------------
    // 4 Arguments: spi <command> <arg1> <arg2>
    // ---------------------------------------------------------
    if (argc == 4) 
    {
        if (strcmp(argv[1], "mode") == 0) {
            uint8_t dev = atoi(argv[2]);
            uint8_t mode = atoi(argv[3]);
            setMode(dev, mode);
            printf("Device %u mode set to %u.\n", dev, mode);
        }
        else if (strcmp(argv[1], "cs_auto") == 0) {
            uint8_t dev = atoi(argv[2]);
            bool onOff = atoi(argv[3]);
            setCSn_AUTO(dev, onOff);
            printf("Device %u CS_AUTO set to %d.\n", dev, onOff);
        }
        else if (strcmp(argv[1], "cs_en") == 0) {
            uint8_t dev = atoi(argv[2]);
            bool onOff = atoi(argv[3]);
            setCSn_Enable(dev, onOff);
            printf("Device %u CS_Enable set to %d.\n", dev, onOff);
        }
        else {
            printf("Command not understood. Use 'spi --help' for usage.\n");
            return -1;
        }
    }
    // ---------------------------------------------------------
    // 3 Arguments: spi <command> <arg1>
    // ---------------------------------------------------------
    else if (argc == 3) 
    {
        if (strcmp(argv[1], "clk") == 0) {            
            int freq = atoi(argv[2]);
            setClockRate(freq);
            printf("Clock set to %d Hz.\n", freq);
        }
        else if (strcmp(argv[1], "control") == 0) {
            if (strcmp(argv[2], "ENABLE") == 0) {
                setEnable(1);
                printf("SPI enabled.\n");
            } else {
                setEnable(0);
                printf("SPI disabled.\n");
            }
        }
        else if (strcmp(argv[1], "cs_sel") == 0) {
            uint8_t dev = atoi(argv[2]);
            setCS_SELECT(dev);
            printf("CS Select set to device %u.\n", dev);
        }
        else if (strcmp(argv[1], "size") == 0) {
            uint8_t size = atoi(argv[2]);
            setWordSize(size);
            printf("Word size set to %u.\n", size);
        }
        else if (strcmp(argv[1], "push") == 0) {
            uint32_t val = (uint32_t)strtoul(argv[2], NULL, 0);
            *(base + OFS_DATA) = val;
            printf("SPI Pushed: 0x%08X\n", val);
        }
        else if (strcmp(argv[1], "device") == 0) {
            if (strcmp(argv[2], "led1hz5sec") == 0) {
                flashLED1Hz();
            } else if (strcmp(argv[2], "stopGo") == 0) {
                stopGo();
            } else {
                printf("Command not understood. Use 'spi --help' for usage.\n");
                return -1;
            }
        } 
        else if (strcmp(argv[1], "clearOF") == 0) {
            clearStatusOF(argv[2]);
        }
        else {
            printf("Command not understood. Use 'spi --help' for usage.\n");
            return -1;
        }
    }
    // ---------------------------------------------------------
    // 2 Arguments: spi <command>
    // ---------------------------------------------------------
    else if (argc == 2) 
    {
        if (strcmp(argv[1], "pop") == 0) {
            uint32_t d = *(base + OFS_DATA);
            printf("RX Popped: 0x%08X\n", d);
        }
        else if (strcmp(argv[1], "status") == 0) {
            getStatus();
        }
        else if (strcmp(argv[1], "control") == 0) {
            getControl();
        }
        else if (strcmp(argv[1], "clearOF") == 0) {
            clearStatusOF("all");
        }
        else if (strcmp(argv[1], "reset") == 0) {
            resetSPI();
        }
        else {
            printf("Command not understood. Use 'spi --help' for usage.\n");
            return -1;
        }
    }
    // ---------------------------------------------------------
    // INVALID
    // ---------------------------------------------------------
    else 
    {
        printf("Command not understood. Use 'spi --help' for usage.\n");
        return -1;
    }

    munmap((void *)base, SPAN_IN_BYTES);
    return 0;
}

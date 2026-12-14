# SoC, System On Chip, 26Fall UTA, instructor Dr. Losh

# Zynq-7000 AXI4-Lite SPI Master IP & Linux Kernel Drivers

**Tech Stack:** `Zynq-7000 SoC` · `SystemVerilog` · `AXI4-Lite` · `Embedded Linux` · `Linux Kernel Modules (sysfs)` · `C` · `Vivado ILA`

Custom AXI4-Lite SPI Master IP core designed from scratch in SystemVerilog on the Xilinx XUP Blackboard (Zynq-7000 SoC), paired with a layered Linux kernel driver stack (`spi_driver.ko`, `spi_expander.ko`) and user-space C application to control an external MCP23S08 8-bit GPIO expander.

> **[Full Project Report (PDF)](./project_report_Brian(WonSuk) Heo.docx)** · **[Hardware Demo Video (Stop/Go LED + Pushbutton)](([https://youtu.be/iiW40gCkOPM]))**

---

## Hardware Demo & Architecture

![Circuit Setup — XUP Blackboard wired to MCP23S08 GPIO Expander](./documents/gpio_expander_circuit.png)

```text
User Space (Bash / spi_expander_app)
  └──► sysfs (/sys/kernel/spi & /sys/kernel/spi_expander)
         └──► spi_expander.ko ──► spi_driver.ko (AXI4-Lite @ 0x43c20000)
                                    └──► Custom SPI Master IP (PL) ──► MCP23S08
```

*Demo video above shows the MCP23S08 running the `stopGo` application through Linux `sysfs` kernel drivers—toggling Red (`GP7`) and Green (`GP6`) LEDs on an active-low pushbutton (`GP5` with internal pull-up).*

---

## What I Learned

### Programmable Logic (FPGA / PL)
* **Why FPGA + Processor (SoC):** Learned when to offload work from a CPU to programmable logic—using physical hardware gates for true parallelism, cycle-accurate deterministic timing free from OS jitter, and custom peripherals rather than being limited to fixed MCU blocks.
* **Custom IP Design & AXI4-Lite Integration:** Built a full-featured SPI Master from scratch (all 4 CPOL/CPHA modes, 4 auto/manual CS lines, up to 32-bit configurable word sizes, fixed-point baud rate divider, 15-word TX/RX FIFOs, and `CONTROL[24]` software reset) and mapped its registers to the ARM processor over AXI4-Lite.
* **Hardware Verification:** Verified RTL behavior in simulation across all SPI modes and chip-select channels, then confirmed live PS → AXI4-Lite → PL signaling on hardware using Vivado ILA.

### Processor Side (ARM / PS & Embedded Linux)
* **Moving from `/dev/mem` to Linux Kernel Modules:** Understood why `/dev/mem` (`mmap`) is only for early bring-up—it exposes raw physical memory to user space and requires root privileges—and transitioned to proper kernel drivers using `ioremap()`, `kobject`/`sysfs`, and `mutex` locking.
* **Layered Driver Abstraction:** Separated bus control (`spi_driver.ko`) from peripheral logic (`spi_expander.ko`) via `EXPORT_SYMBOL`, with automatic SPI register save/restore so multiple devices can safely share the bus.
* **User-Space Integration:** Exposed hardware controls as standard `sysfs` files so any Bash script or C application (`spi_expander_app.c`) can control FPGA hardware through standard file I/O without knowing physical register addresses or SPI opcodes.

---

## Key Challenges & Troubleshooting

* **SPI Mode 3 `tCSH` Hold-Time Violation:** During hardware bring-up, Mode 3 (`CPOL=1, CPHA=1`) failed on the MCP23S08 because `spi_cs` deasserted 10 ns after the final clock edge, violating the chip's 50 ns `tCSH` requirement. **Fix:** Added a half-clock `baud_tick` hold in the FSM `DONE` state, verified in RTL simulation and live Vivado ILA captures.
* **Asynchronous Inputs & Pulse Glitches:** Prevented clock-domain metastability on external `MISO` using a two-stage flip-flop synchronizer and added edge detectors to generate clean single-cycle control pulses.
* **Floating Pin & Hardware Pull-Resistor Stability:** Resolved unreliable external switch/button readings by enabling internal pull-down/pull-up constraints in the `.xdc` file and verifying clean common-ground/pull-up paths on the MCP23S08 breadboard circuit.

---

## Repository Structure

```text
├── project_report_Brian(...).pdf   # Full technical report (RTL sims, ILA captures, Lab 7 tests)
├── documents/                      # Diagrams, photos, and supporting documentation
└── source_code/
    ├── FPGA/                       # SystemVerilog RTL (SPI Master IP, FIFOs, top-level, .xdc)
    ├── Processor/                  # /dev/mem CLI (spi.c), kernel modules (.c/.h), user-space app
    ├── spi_system_top.bit          # Compiled Zynq-7000 PL bitstream
    ├── system.bd                   # Vivado block design
    └── system_ila.pdf              # Vivado ILA block/probe reference
```

---

## Quick Start (On Blackboard)

```bash
sudo insmod spi_driver.ko
sudo insmod spi_expander.ko
echo 400000 | sudo tee /sys/kernel/spi/clock_rate
sudo ./spi_expander_app status
sudo ./spi_expander_app stopGo
```

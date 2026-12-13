// shared interface between 'spi_driver.ko' and 'spi_expander.ko' (device driver)

#ifndef SPI_DRIVER_H
#define SPI_DRIVER_H

#include <linux/types.h>        // u32, u8

// Uses the current cs_select, mode, and baud_rate configured in /sys/kernel/spi/.
// Temporarily applies `word_bits` and Auto-CS for the selected device, then restores CONTROL.
int spi_ip_transfer(u8 word_bits, u32 tx_word, u32 *rx_word);

#endif
// MCP23S08 User-Space Control App (via /sys/kernel/spi_expander sysfs)
// WonSuk (Brian) Heo
//
// Compile: gcc -Wall -O2 spi_expander_app.c -o spi_expander_app
// Usage:   sudo ./spi_expander_app status
//          sudo ./spi_expander_app led1hz5sec
//          sudo ./spi_expander_app stopGo

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>     // usleep

#define SYSFS_EXPANDER_BASE "/sys/kernel/spi_expander"
#define NUM_PINS            8

//-----------------------------------------------------------------------------
// Low-Level sysfs Helpers (replaces `echo` and `cat`)
//-----------------------------------------------------------------------------

// Equivalent to: echo "<value>" > <path>
static int sysfs_write(const char *path, const char *value)
{
    FILE *fp = fopen(path, "w");
    if (!fp) {
        perror(path);   // Prints exact OS error (e.g., Permission denied, No such file)
        return -1;
    }

    // Write string + newline; fclose() flushes the buffer and triggers kernel store()
    if (fprintf(fp, "%s\n", value) < 0) {
        perror("fprintf");
        fclose(fp);
        return -1;
    }

    if (fclose(fp) != 0) {
        perror("fclose");
        return -1;
    }
    return 0;
}

// Equivalent to: cat <path>
static int sysfs_read(const char *path, char *buf, size_t buf_size)
{
    FILE *fp = fopen(path, "r");
    if (!fp) {
        perror(path);
        return -1;
    }

    if (!fgets(buf, (int)buf_size, fp)) {
        perror("fgets");
        fclose(fp);
        return -1;
    }
    fclose(fp);

    // Strip trailing '\n' so strings print cleanly (e.g., "out\n" -> "out")
    buf[strcspn(buf, "\r\n")] = '\0';
    return 0;
}

//-----------------------------------------------------------------------------
// Pin-Level Expander Helpers
//-----------------------------------------------------------------------------

static int expander_set_dir(int pin, const char *dir)
{
    char path[64];
    snprintf(path, sizeof(path), "%s/%d/dir", SYSFS_EXPANDER_BASE, pin);
    return sysfs_write(path, dir);
}

static int expander_set_pullup(int pin, bool enable)
{
    char path[64];
    snprintf(path, sizeof(path), "%s/%d/pullup", SYSFS_EXPANDER_BASE, pin);
    return sysfs_write(path, enable ? "true" : "false");
}

static int expander_write_pin(int pin, int level)
{
    char path[64];
    snprintf(path, sizeof(path), "%s/%d/data", SYSFS_EXPANDER_BASE, pin);
    return sysfs_write(path, level ? "1" : "0");
}

static int expander_read_pin(int pin)
{
    char path[64];
    char buf[16];
    snprintf(path, sizeof(path), "%s/%d/data", SYSFS_EXPANDER_BASE, pin);

    if (sysfs_read(path, buf, sizeof(buf)) < 0)
        return -1;

    return atoi(buf);   // Converts "0" or "1" to integer 0 or 1
}

//-----------------------------------------------------------------------------
// Demo Functions
//-----------------------------------------------------------------------------

// Displays dir, pullup, and live data for all 8 pins (GP0..GP7)
static void printExpanderStatus(void)
{
    char path[64];
    char dir_buf[16];
    char pullup_buf[16];
    char data_buf[16];

    printf("Pin | Dir | Pullup | Data\n");
    printf("----+-----+--------+-----\n");

    for (int pin = 0; pin < NUM_PINS; pin++) {
        snprintf(path, sizeof(path), "%s/%d/dir", SYSFS_EXPANDER_BASE, pin);
        if (sysfs_read(path, dir_buf, sizeof(dir_buf)) < 0) return;

        snprintf(path, sizeof(path), "%s/%d/pullup", SYSFS_EXPANDER_BASE, pin);
        if (sysfs_read(path, pullup_buf, sizeof(pullup_buf)) < 0) return;

        snprintf(path, sizeof(path), "%s/%d/data", SYSFS_EXPANDER_BASE, pin);
        if (sysfs_read(path, data_buf, sizeof(data_buf)) < 0) return;

        printf("GP%d | %-3s | %-6s | %s\n", pin, dir_buf, pullup_buf, data_buf);
    }
}

// Flash GP7 LED at 1 Hz for 5 seconds
static void flashLED1Hz(void)
{
    if (expander_set_dir(7, "out") < 0)
        return;

    printf("GP7 configured as output. Flashing at 1 Hz for 5 seconds...\n");

    for (int i = 0; i < 5; i++) {
        expander_write_pin(7, 1);   // LED ON
        usleep(500000);

        expander_write_pin(7, 0);   // LED OFF
        usleep(500000);
    }

    printf("Flashing complete.\n");
}

// GP7 = Red LED, GP6 = Green LED, GP5 = Pushbutton (active-low with pull-up)
static void stopGo(void)
{
    if (expander_set_dir(7, "out") < 0) return;
    if (expander_set_dir(6, "out") < 0) return;
    if (expander_set_dir(5, "in") < 0)  return;
    if (expander_set_pullup(5, true) < 0) return;

    // Default state: Red ON (STOP), Green OFF
    expander_write_pin(7, 1);
    expander_write_pin(6, 0);
    printf("StopGo running (Ctrl+C to quit). Red means STOP!\n");

    int prev = 1;
    bool isGo = false;

    while (true) {
        int curr = expander_read_pin(5);
        if (curr < 0)
            break;

        // Detect falling edge (1 -> 0 when pushbutton is pressed)
        if (prev == 1 && curr == 0) {
            usleep(25000);  // Press debounce
            if (expander_read_pin(5) == 0) {
                isGo = !isGo;
                if (isGo) {
                    expander_write_pin(7, 0); // Red OFF
                    expander_write_pin(6, 1); // Green ON
                    printf("Green means GO!\n");
                } else {
                    expander_write_pin(6, 0); // Green OFF
                    expander_write_pin(7, 1); // Red ON
                    printf("Red means STOP!\n");
                }

                // Wait for button release
                while (expander_read_pin(5) == 0) {
                    usleep(10000);
                }
                printf("Button released.\n");
                usleep(20000);  // Release debounce
                curr = 1;
            }
        }
        prev = curr;
        usleep(20000);
    }
}

//-----------------------------------------------------------------------------
// Main
//-----------------------------------------------------------------------------
int main(int argc, char *argv[])
{
    if (argc < 2 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        printf("Usage:\n");
        printf("  %s status                 - Display dir/pullup/data for GP0..GP7\n", argv[0]);
        printf("  %s led1hz5sec             - Flash GP7 LED at 1 Hz for 5 seconds\n", argv[0]);
        printf("  %s stopGo                 - Toggle Red(GP7)/Green(GP6) via PB(GP5)\n", argv[0]);
        printf("  %s set <pin> <0|1>        - Set output pin level\n", argv[0]);
        printf("  %s get <pin>              - Read live pin level\n", argv[0]);
        return 0;
    }

    if (strcmp(argv[1], "status") == 0) {
        printExpanderStatus();
    } else if (strcmp(argv[1], "led1hz5sec") == 0) {
        flashLED1Hz();
    } else if (strcmp(argv[1], "stopGo") == 0) {
        stopGo();
    } else if (strcmp(argv[1], "set") == 0 && argc == 4) {
        int pin = atoi(argv[2]);
        int val = atoi(argv[3]);
        if (pin < 0 || pin >= NUM_PINS) {
            printf("Error: pin must be 0..7\n");
            return 1;
        }
        if (expander_write_pin(pin, val) == 0)
            printf("GP%d set to %d\n", pin, val ? 1 : 0);
    } else if (strcmp(argv[1], "get") == 0 && argc == 3) {
        int pin = atoi(argv[2]);
        if (pin < 0 || pin >= NUM_PINS) {
            printf("Error: pin must be 0..7\n");
            return 1;
        }
        int val = expander_read_pin(pin);
        if (val >= 0)
            printf("GP%d = %d\n", pin, val);
    } else {
        printf("Unknown command. Run '%s --help' for usage.\n", argv[0]);
        return 1;
    }

    return 0;
}

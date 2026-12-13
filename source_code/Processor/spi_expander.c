// MCP23S08 SPI Bus Expander Kernel Driver (Layered on spi_driver.ko)
// WonSuk (Brian) Heo -Following Jaosn Losh's driver structure
//
// Target Platform: Xilinx XUP Blackboard (Zynq-7000 ARMv7)
// Peripheral:      Microchip MCP23S08 (8-bit SPI GPIO Expander on CS0)
// Dependency:      Requires 'spi_driver.ko' to be loaded first (provides spi_ip_transfer)
//
// Sysfs Interface:
//   /sys/kernel/spi_expander/<0..7>/dir     (R/W: "in"/"out" or "1"/"0")
//   /sys/kernel/spi_expander/<0..7>/pullup  (R/W: "true"/"false" or "1"/"0")
//   /sys/kernel/spi_expander/<0..7>/data    (W: output level, R: live pin level)

#include <linux/module.h>     // MODULE_* macros, module_init(), module_exit()
#include <linux/kernel.h>     // pr_info(), pr_err(), u8, u32, ssize_t
#include <linux/init.h>       // __init and __exit section markers
#include <linux/kobject.h>    // struct kobject (represents directories in /sys)
#include <linux/sysfs.h>      // struct kobj_attribute, __ATTR, sysfs_emit()
#include <linux/mutex.h>
#include <linux/string.h>     // sysfs_streq() for newline-safe string comparison

#include "spi_driver.h"

//-----------------------------------------------------------------------------
// Kernel Module Metadata
//-----------------------------------------------------------------------------
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Brian Heo");
MODULE_DESCRIPTION("CSE4356 MCP23S08 SPI Bus Expander sysfs kernel module");

//-----------------------------------------------------------------------------
// MCP23S08 Hardware & Protocol Constants
//-----------------------------------------------------------------------------
#define MCP_NUM_PINS        8
#define MCP_WORD_BITS       24

#define MCP_OPCODE_WRITE    0x40U
#define MCP_OPCODE_READ     0x41U

#define MCP_REG_IODIR       0x00U
#define MCP_REG_GPPU        0x06U
#define MCP_REG_GPIO        0x09U
#define MCP_REG_OLAT        0x0AU

//-----------------------------------------------------------------------------
// Global Driver State
//-----------------------------------------------------------------------------
// Root directory kobject representing `/sys/kernel/spi_expander`
static struct kobject *expander_kobj = NULL;
static DEFINE_MUTEX(expander_lock);
static u8 iodir_cache = 0xFF;
static u8 gppu_cache  = 0x00;
static u8 olat_cache  = 0x00;

//-----------------------------------------------------------------------------
// MCP23S08 SPI Register Helpers (calls into spi_driver.ko)
//-----------------------------------------------------------------------------
// Writes one 8-bit register on the MCP23S08 using current /sys/kernel/spi settings.
// Caller must hold 'expander_lock'.
static int mcp23s08_write_reg_locked(u8 reg_addr, u8 value)
{
    u32 packet = (MCP_OPCODE_WRITE << 16) | ((u32)reg_addr << 8) | (u32)value;
    u32 dummy_rx = 0;
    return spi_ip_transfer(MCP_WORD_BITS, packet, &dummy_rx);
}

// Reads one 8-bit register from the MCP23S08 using current /sys/kernel/spi settings.
// Caller must hold 'expander_lock'.
static int mcp23s08_read_reg_locked(u8 reg_addr, u8 *value)
{
    u32 packet = (MCP_OPCODE_READ << 16) | ((u32)reg_addr << 8);
    u32 rx_word = 0;
    int ret;

    ret = spi_ip_transfer(MCP_WORD_BITS, packet, &rx_word);
    if (ret)
        return ret;

    *value = (u8)(rx_word & 0xFFU);
    return 0;
}

//-----------------------------------------------------------------------------
// Per-Pin Subdirectory Representation (/sys/kernel/spi_expander/0 .. 7)
//-----------------------------------------------------------------------------
struct expander_pin_node {
    u8 pin;                 // using 'container_of()' to find which pin was accessed.
    struct kobject kobj;    // sysfs directory '/sys/kernel/spi_expander/<pin>'
};

static struct expander_pin_node expander_pins[MCP_NUM_PINS];
static bool expander_pins_added[MCP_NUM_PINS];

// Called automatically when a kobject's reference count reaches 0
static void expander_pin_release(struct kobject* kobj)
{
    (void)kobj;
}
static const struct kobj_type expander_pin_ktype = {
    .sysfs_ops = &kobj_sysfs_ops,
    .release = expander_pin_release,
};

//-----------------------------------------------------------------------------
// Sysfs Callbacks: /sys/kernel/spi_expander/<0..7>/dir
//-----------------------------------------------------------------------------
static ssize_t pin_dir_show(struct kobject* kobj, struct kobj_attribute* attr, char* buffer)
{
    struct expander_pin_node* node = container_of(kobj, struct expander_pin_node, kobj);
    bool is_input;

    mutex_lock(&expander_lock);
    is_input = (iodir_cache >> node->pin) & 1U;
    mutex_unlock(&expander_lock);
    return sysfs_emit(buffer, "%s\n", is_input ? "in" : "out");
}
static ssize_t pin_dir_store(struct kobject* kobj, struct kobj_attribute* attr, const char* buffer, size_t count)
{
    struct expander_pin_node* node = container_of(kobj, struct expander_pin_node, kobj);
    bool is_input;
    u8 next_iodir;
    int ret;

    // sysfs_streq() ignores trailing '\n' added by 'echo'
    if (sysfs_streq(buffer, "in") || sysfs_streq(buffer, "input") || sysfs_streq(buffer, "1")) {
        is_input = true;
    } else if (sysfs_streq(buffer, "out") || sysfs_streq(buffer, "output") || sysfs_streq(buffer, "0")) {
        is_input = false;
    } else {
        return -EINVAL;
    }

    mutex_lock(&expander_lock);
    next_iodir = iodir_cache;
    if (is_input)
        next_iodir |= (u8)(1U << node->pin);
    else 
        next_iodir &= (u8)~(1U << node->pin);

    // Only update cache if the SPI write succeeded
    ret = mcp23s08_write_reg_locked(MCP_REG_IODIR, next_iodir);
    if (ret == 0)
        iodir_cache = next_iodir;
    mutex_unlock(&expander_lock);

    return (ret == 0) ? count : ret;
}

//-----------------------------------------------------------------------------
// Sysfs Callbacks: `/sys/kernel/spi_expander/<0..7>/pullup`
//-----------------------------------------------------------------------------
static ssize_t pin_pullup_show(struct kobject* kobj, struct kobj_attribute* attr, char* buffer)
{
    struct expander_pin_node* node = container_of(kobj, struct expander_pin_node, kobj);
    bool enabled;

    mutex_lock(&expander_lock);
    enabled = (gppu_cache >> node->pin) & 1U;
    mutex_unlock(&expander_lock);
    return sysfs_emit(buffer, "%s\n", enabled ? "true" : "false");
}
static ssize_t pin_pullup_store(struct kobject* kobj, struct kobj_attribute* attr, const char* buffer, size_t count)
{
    struct expander_pin_node* node = container_of(kobj, struct expander_pin_node, kobj);
    bool enabled;
    u8 next_gppu;
    int ret;

    if (kstrtobool(buffer, &enabled) != 0)
        return -EINVAL;

    mutex_lock(&expander_lock);
    next_gppu = gppu_cache;
    if (enabled)
        next_gppu |= (u8)(1U << node->pin);
    else 
        next_gppu &= (u8)~(1U << node->pin);

    // Only update cache if the SPI write succeeded
    ret = mcp23s08_write_reg_locked(MCP_REG_GPPU, next_gppu);
    if (ret == 0)
        gppu_cache = next_gppu;
    mutex_unlock(&expander_lock);

    return (ret == 0) ? count : ret;
}

//-----------------------------------------------------------------------------
// Sysfs Callbacks: `/sys/kernel/spi_expander/<0..7>/data`
//-----------------------------------------------------------------------------
// Reading `data` performs a live SPI read of MCP23S08 GPIO (0x09) so input pin
static ssize_t pin_data_show(struct kobject* kobj, struct kobj_attribute* attr, char* buffer)
{
    struct expander_pin_node* node = container_of(kobj, struct expander_pin_node, kobj);
    u8 gpio_val = 0;
    u8 bit_val;
    int ret;

    mutex_lock(&expander_lock);
    ret = mcp23s08_read_reg_locked(MCP_REG_GPIO, &gpio_val);
    mutex_unlock(&expander_lock);

    if (ret)
        return ret;

    bit_val = (gpio_val >> node->pin) & 1U;
    return sysfs_emit(buffer, "%u\n", bit_val);
}
// Writing `data` updates the MCP23S08 output latch OLAT (0x0A) for this pin.
static ssize_t pin_data_store(struct kobject* kobj, struct kobj_attribute* attr, const char* buffer, size_t count)
{
    struct expander_pin_node* node = container_of(kobj, struct expander_pin_node, kobj);
    bool level;
    u8 next_olat;
    int ret;

    if (kstrtobool(buffer, &level) != 0)
        return -EINVAL;

    mutex_lock(&expander_lock);
    next_olat = olat_cache;
    if (level)
        next_olat |= (u8)(1U << node->pin);
    else 
        next_olat &= (u8)~(1U << node->pin);

    ret = mcp23s08_write_reg_locked(MCP_REG_OLAT, next_olat);
    if (ret == 0)
        olat_cache = next_olat;
    mutex_unlock(&expander_lock);

    return (ret == 0) ? count : ret;
}

//-----------------------------------------------------------------------------
// Sysfs Attributes & Group (attached to each directory 0..7)
//-----------------------------------------------------------------------------
static struct kobj_attribute pin_dir_attr    = __ATTR(dir,    0664, pin_dir_show,    pin_dir_store);
static struct kobj_attribute pin_pullup_attr = __ATTR(pullup, 0664, pin_pullup_show, pin_pullup_store);
static struct kobj_attribute pin_data_attr   = __ATTR(data,   0664, pin_data_show,   pin_data_store);

static struct attribute* expander_pin_attrs[] = {&pin_dir_attr.attr, &pin_pullup_attr.attr, &pin_data_attr.attr, NULL, };
static const struct attribute_group expander_pin_group = {.attrs = expander_pin_attrs, };

//-----------------------------------------------------------------------------
// Initialization `insmod` and Exit `rmmod`
//-----------------------------------------------------------------------------
static int __init spi_expander_init(void)
{
    int ret;
    int i;

    // 1. Sync MCP23S08 hardware registers to our known software defaults via spi_driver.ko
    mutex_lock(&expander_lock);
    ret = mcp23s08_write_reg_locked(MCP_REG_IODIR, iodir_cache);
    if (ret == 0)
        ret = mcp23s08_write_reg_locked(MCP_REG_GPPU, gppu_cache);
    if (ret == 0)
        ret = mcp23s08_write_reg_locked(MCP_REG_OLAT, olat_cache);
    mutex_unlock(&expander_lock);

    if (ret) {
        pr_err("spi_expander: initial SPI transfer failed (%d)\n", ret);
        return ret;
    }

    // 2. Create `/sys/kernel/spi_expander`
    expander_kobj = kobject_create_and_add("spi_expander", kernel_kobj);
    if (!expander_kobj) {
        pr_err("spi_expander: failed to create /sys/kernel/spi_expander\n");
        return -ENOMEM;
    }

    // 3. Create pin subdirectories `/sys/kernel/spi_expander/0` .. `/sys/kernel/spi_expander/7`
    for (i = 0; i < MCP_NUM_PINS; i++) {
        expander_pins[i].pin = (u8)i;
        kobject_init(&expander_pins[i].kobj, &expander_pin_ktype);

        ret = kobject_add(&expander_pins[i].kobj, expander_kobj, "%d", i);
        if (ret) {
            kobject_put(&expander_pins[i].kobj);
            goto err_cleanup_pins;
        }
        expander_pins_added[i] = true;

        ret = sysfs_create_group(&expander_pins[i].kobj, &expander_pin_group);
        if (ret)
            goto err_cleanup_pins;
    }

    pr_info("spi_expander: MCP23S08 ready under /sys/kernel/spi_expander\n");
    return 0;

err_cleanup_pins:
    for (i = MCP_NUM_PINS - 1; i >= 0; i--) {
        if (expander_pins_added[i]) {
            sysfs_remove_group(&expander_pins[i].kobj, &expander_pin_group);
            kobject_put(&expander_pins[i].kobj);
            expander_pins_added[i] = false;
        }
    }
    kobject_put(expander_kobj);
    return ret;

}
static void __exit spi_expander_exit(void)
{
    int i;

    // Return MCP23S08 pins to safe input state; leave SPI IP itself untouched
    mutex_lock(&expander_lock);
    (void)mcp23s08_write_reg_locked(MCP_REG_OLAT, 0x00);
    (void)mcp23s08_write_reg_locked(MCP_REG_IODIR, 0xFF);
    mutex_unlock(&expander_lock);

    for (i = MCP_NUM_PINS - 1; i >= 0; i--) {
        if (expander_pins_added[i]) {
            sysfs_remove_group(&expander_pins[i].kobj, &expander_pin_group);
            kobject_put(&expander_pins[i].kobj);
            expander_pins_added[i] = false;
        }
    }
    kobject_put(expander_kobj);
    pr_info("spi_expander: exited\n");
}
module_init(spi_expander_init);
module_exit(spi_expander_exit);
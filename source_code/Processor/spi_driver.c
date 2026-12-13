// SPI IP Kernel Driver (sysfs interface)
// WonSuk (Brian) Heo - Following Jason Losh's driver structure
//
// Target Platform: Xilinx XUP Blackboard
// Hardware Interface:
//   AXI4-Lite slave mapped at AXI4_LITE_BASE + SPI_BASE_OFFSET (0x43C20000)
//   Exposes /sys/kernel/spi/ for control and data transfer
/*
 * /sys/kernel/spi/clock_rate    (R/W: SPI clock rate in Hz)
 * /sys/kernel/spi/word_size     (R/W: transfer word size in bits, 1..32)
 * /sys/kernel/spi/cs_select     (R/W: active CS device, "0".."3")
 * /sys/kernel/spi/<0..3>/mode   (R/W: SPI mode per CS, "0".."3")
 * /sys/kernel/spi/tx_data       (W: push TX data and start transfer)
 * /sys/kernel/spi/rx_data       (R: read received data from RX FIFO)
 */
 
#include <linux/module.h>   // Kernel module macros (MODULE_*, module_init/exit) 
#include <linux/kernel.h>   // kernel logging (pr_info, pr_err) and standard kernel data types (u32, ssize_t)
#include <linux/init.h>     // __init and __exit macros (free init memory after module loads)
#include <linux/kobject.h>  // struct kobject (represent directories in /sys)
#include <linux/sysfs.h>    // struct kobj_attribute, __ATTR, sysfs_create_group, sysfs_emit 
#include <linux/io.h>       // memory mapped i/o functions for hd registers
#include <linux/mutex.h>    // rtos!!
#include <linux/math64.h>   // div_u64() - req for 64-bit division on 32-bit ARM kernels
#include <linux/delay.h>    // udelay() for bounded microsecond hardware polling

#include "../address_map.h" // AXI4_LITE_BASE, SPI_BASE_OFFSET, SPAN_IN_BYTES
#include "spi_regs.h"       // Word offsets
#include "spi_driver.h"

//-----------------------------------------------------------------------------
// Kernel module information
//-----------------------------------------------------------------------------
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Brian Heo");
MODULE_DESCRIPTION("CSE4356 SPI IP sysfs kernel module");

//-----------------------------------------------------------------------------
// Hardware Bit Masks (matching Verilog register map)
//-----------------------------------------------------------------------------
#define STATUS_RX_EMPTY_MASK    (1U << 2)   // STATUS[2]: 1 = RX FIFO is empty
#define STATUS_TX_EMPTY_MASK    (1U << 5)   // STATUS[5]: 1 = TX FIFO is empty
#define STATUS_TX_FULL_MASK     (1U << 4)   // STATUS[4]: 1 = TX FIFO is full
#define CONTROL_ENABLE_MASK     (1U << 15)  // CONTROL[15]: 1 = Enable SPI controller & baud generator

#define NUM_SPI_DEVICES         4           // Hardware supports 4 chip-select lines (0..3)
#define SPI_XFER_TIMEOUT_US     5000        // 5 ms safety timeout (never hang the kernel)

//-----------------------------------------------------------------------------
// Global Driver State
//-----------------------------------------------------------------------------
static u32 __iomem *spi_base = NULL;        // iomem tell kernel that this ptr is for memory-mapped h/w reg
static struct kobject *spi_kobj = NULL;     // Root directory kobject representing `/sys/kernel/spi`
static DEFINE_MUTEX(spi_lock);              // protects Read-Modify-Write sequences on hardware registers and cached variables

static u32 current_clock_rate = 100000;      // Cached shadow values for write-only or formatted readback attributes
static u32 current_word_size = 8;       
static u32 current_cs_select = 0;       

//-----------------------------------------------------------------------------
// Low-Level Hardware Register Helpers
//-----------------------------------------------------------------------------
static inline u32 spi_read_reg(u32 offset)
{
    return ioread32(spi_base + offset);
}

static inline void spi_write_reg(u32 offset, u32 value)
{
    iowrite32(value, spi_base + offset);
}

// Helper to calculate IBRD (bits 31:6) and FBRD (bits 5:0) and write to BRD register.
// Caller must hold `spi_lock`.
static void spi_set_baud_locked(u32 rate)
{
    u32 divisor;
    u32 ibrd;
    u32 fbrd;

    // On 32-bit ARM (Zynq-7000), using `/` on a 64-bit integer fails at module load time
    // with an undefined `__aeabi_uldivmod` symbol. Always use `div_u64()` in kernel code.
    divisor = (u32)div_u64(6400000000ULL + (rate / 2U), rate);
    ibrd = divisor >> 6;
    fbrd = divisor & 0x3FU;

    spi_write_reg(OFS_BRD, (ibrd << 6) | fbrd);
    current_clock_rate = rate;
}

//-----------------------------------------------------------------------------
// Exported Bus API (Called by child modules such as spi_expander.ko)
//-----------------------------------------------------------------------------
int spi_ip_transfer(u8 word_bits, u32 tx_word, u32* rx_word)
{
    u32 saved_ctrl;
    u32 active_cs;
    u32 temp_ctrl;
    int timeout;
    int ret = 0;

    // Validate caller parameters before access h/w
    if (!rx_word || word_bits < 1 || word_bits > 32)
        return -EINVAL;
    if (!spi_base)
        return -ENODEV;

    mutex_lock(&spi_lock);

    // 1. Save current CONTROL register (contains cs_select, all 4 modes, etc.)
    saved_ctrl = spi_read_reg(OFS_CONTROL);

    // 2. If SPI is enabled and a previous TX is still running, wait for TX FIFO to drain
    if (saved_ctrl & CONTROL_ENABLE_MASK) {
        timeout = SPI_XFER_TIMEOUT_US;
        while (!(spi_read_reg(OFS_STATUS) & STATUS_TX_EMPTY_MASK)) {
            if (--timeout <= 0) {
                ret = -ETIMEDOUT;
                goto out_unlock;
            }
            udelay(1);
        }
    }

    // 3. Temporarily configure hardware for the caller's device (Auto CS, selected mode/width/baud)
    active_cs = (saved_ctrl >> 13) & 0x3U;
    temp_ctrl = (saved_ctrl & ~0x1FU) | ((u32)(word_bits - 1U) & 0x1FU) |
                (1U << (5U + active_cs)) | CONTROL_ENABLE_MASK;
    spi_write_reg(OFS_CONTROL, temp_ctrl);

    // 4. Flush any stale words sitting in RX FIFO (bounded to 16 reads)
    for (timeout = 0; timeout < 16; timeout++) {
        if (spi_read_reg(OFS_STATUS) & STATUS_RX_EMPTY_MASK)
            break;
        (void)spi_read_reg(OFS_DATA);
    }

    // 5. Push TX word into FIFO
    timeout = SPI_XFER_TIMEOUT_US;
    while (spi_read_reg(OFS_STATUS) & STATUS_TX_FULL_MASK) {
        if (--timeout <= 0) {
            ret = -ETIMEDOUT;
            goto out_restore;
        }
        udelay(1);
    }
    spi_write_reg(OFS_DATA, tx_word);

    // 6. Wait for FSM to complete transfer and place response into RX FIFO
    timeout = SPI_XFER_TIMEOUT_US;
    while (spi_read_reg(OFS_STATUS) & STATUS_RX_EMPTY_MASK) {
        if (--timeout <= 0) {
            ret = -ETIMEDOUT;
            goto out_restore;
        }
        udelay(1);
    }
    // 7. Read received word from RX FIFO
    *rx_word = spi_read_reg(OFS_DATA);

out_restore:
    // 8. Restore previous /sys/kernel/spi settings so both modules stay consistent
    spi_write_reg(OFS_CONTROL, saved_ctrl);
out_unlock:
    mutex_unlock(&spi_lock);
    return ret;        
}
// EXPORT_SYMBOL registers `spi_ip_transfer` in the kernel's global symbol table.
// Now `spi_expander.ko` can call it directly (and the kernel prevents `rmmod spi_driver`
// while `spi_expander` is still loaded and using it).
EXPORT_SYMBOL(spi_ip_transfer);

//-----------------------------------------------------------------------------
// Per-Device Subdirectory Representation (`/sys/kernel/spi/0` .. `3`)
//-----------------------------------------------------------------------------
// In C (no class/inheritance), Linux kernel has 'struct kobject'
// sysfs pass '&dev->kobj' to callback, 
// 'container_of()' - offset of '.kobj' to access child 'spi_device_node* '
struct spi_device_node {
    int id;                 //  0~3
    u32 mode;               //  0~3       
    bool cs_auto;
    bool cs_enable;
    struct kobject kobj;    // sys/kernel/spi/<id>, Kernel object
};

static struct spi_device_node spi_devices[NUM_SPI_DEVICES]; // kernel module data/bss
static bool spi_devices_added[NUM_SPI_DEVICES];

// Required by kobject lifecycle rules: called when a kobject's reference count hits 0.
// Because `spi_devices[]` is a static array (not allocated with kmalloc), nothing needs freeing.
static void spi_device_release(struct kobject* kobj)
{
    (void)kobj;
}

// Tells sysfs how to route reads/writes on files inside `/sys/kernel/spi/<id>/`
static const struct kobj_type spi_device_ktype = {
    .sysfs_ops = &kobj_sysfs_ops,
    .release   = spi_device_release,
};

static void apply_device_control_locked(struct spi_device_node* device)
{
    u32 ctrl = spi_read_reg(OFS_CONTROL);
    u32 auto_bit = 5U + (u32)device->id;            // CTRL[5:8], 5 + id(0~3) 
    u32 en_bit = 9U + (u32)device->id;              // CTRL[9:12]
    u32 mode_bit = 16U + (2U * (u32)device->id);    // CTRL[16:23]

    // Clear target bit, then set if true
    ctrl &= ~(1U << auto_bit);
    if (device->cs_auto) 
        ctrl |= (1U << auto_bit);

    ctrl &= ~(1U << en_bit);
    if (device->cs_enable)
        ctrl |= (1U << en_bit);

    ctrl = (ctrl & ~(0b11U << mode_bit)) | ((device->mode & 0b11U) << mode_bit);

    spi_write_reg(OFS_CONTROL, ctrl);
}

//-----------------------------------------------------------------------------
// Sysfs Callbacks: Per-Device Attributes (`/sys/kernel/spi/<0..3>/...`)
//-----------------------------------------------------------------------------
// `show()` runs when user-space reads a sysfs file (e.g., `cat /sys/kernel/spi/0/mode`).
// `sysfs_emit()` safely formats text into the 4096-byte kernel page buffer and returns byte count.
static ssize_t device_mode_show(struct kobject *kobj, struct kobj_attribute* attr, char* buffer)
{
    struct spi_device_node* device = container_of(kobj, struct spi_device_node, kobj);
    u32 value;

    mutex_lock(&spi_lock);
    value = device->mode;
    mutex_unlock(&spi_lock);

    return sysfs_emit(buffer, "%u\n", value); 
}
// `store()` runs when user-space writes to a sysfs file (e.g., `echo 2 > /sys/kernel/spi/0/mode`).
// Returns `count` (number of bytes consumed) on success, or a negative error code like `-EINVAL`.
static ssize_t device_mode_store(struct kobject* kobj, struct kobj_attribute* attr, const char* buffer, size_t count)
{
    struct spi_device_node* device = container_of(kobj, struct spi_device_node, kobj);
    u32 value;
    // kstrtou32 parses a base-10 unsigned int and ignores trailing '\n'
    if (kstrtou32(buffer, 10, &value) != 0 || value > 3)
        return -EINVAL;

    mutex_lock(&spi_lock);
    device->mode = value;
    apply_device_control_locked(device);
    mutex_unlock(&spi_lock);

    return count; 
}

static ssize_t device_cs_auto_show(struct kobject *kobj, struct kobj_attribute* attr, char* buffer)
{
    struct spi_device_node* device = container_of(kobj, struct spi_device_node, kobj);
    bool value;

    mutex_lock(&spi_lock);
    value = device->cs_auto;
    mutex_unlock(&spi_lock);

    return sysfs_emit(buffer, "%u\n", value ? 1U : 0U); 
}

static ssize_t device_cs_auto_store(struct kobject* kobj, struct kobj_attribute* attr, const char* buffer, size_t count)
{
    struct spi_device_node* device = container_of(kobj, struct spi_device_node, kobj);
    bool value;

    // `kstrtobool()` accepts "true"/"false", "1"/"0", "y"/"n", "on"/"off" (with or without '\n')
    if (kstrtobool(buffer, &value) != 0)
        return -EINVAL;

    mutex_lock(&spi_lock);
    device->cs_auto = value;
    apply_device_control_locked(device);
    mutex_unlock(&spi_lock);

    return count; 
}

static ssize_t device_cs_enable_show(struct kobject *kobj, struct kobj_attribute* attr, char* buffer)
{
    struct spi_device_node* device = container_of(kobj, struct spi_device_node, kobj);
    bool value;

    mutex_lock(&spi_lock);
    value = device->cs_enable;
    mutex_unlock(&spi_lock);

    return sysfs_emit(buffer, "%u\n", value ? 1U : 0U); 
}

static ssize_t device_cs_enable_store(struct kobject* kobj, struct kobj_attribute* attr, const char* buffer, size_t count)
{
    struct spi_device_node* device = container_of(kobj, struct spi_device_node, kobj);
    bool value;

    if (kstrtobool(buffer, &value) != 0)
        return -EINVAL;

    mutex_lock(&spi_lock);
    device->cs_enable = value;
    apply_device_control_locked(device);
    mutex_unlock(&spi_lock);

    return count;
}

//-----------------------------------------------------------------------------
// Sysfs Callbacks: Root Attributes (`/sys/kernel/spi/...`)
//-----------------------------------------------------------------------------
static ssize_t clock_rate_show(struct kobject* kobj, struct kobj_attribute* attr, char* buffer)
{
    u32 value;

    mutex_lock(&spi_lock);
    value = current_clock_rate;
    mutex_unlock(&spi_lock);

    return sysfs_emit(buffer, "%u\n", value);   // snprintf() for sysfs 
}

static ssize_t clock_rate_store(struct kobject* kobj, struct kobj_attribute* attr, const char* buffer, size_t count)
{
    u32 rate;
    
    if (kstrtou32(buffer, 10, &rate) != 0)
        return -EINVAL;
    if (rate < 1 || rate > 25000000)
        return -EINVAL;
    
    mutex_lock(&spi_lock);
    spi_set_baud_locked(rate);
    mutex_unlock(&spi_lock);

    return count;
}

// updates CONTROL[4:0]: wordsize 
static ssize_t word_size_show(struct kobject* kobj, struct kobj_attribute* attr, char* buffer)
{
    u32 value;
    mutex_lock(&spi_lock);
    value = current_word_size;
    mutex_unlock(&spi_lock);

    return sysfs_emit(buffer, "%u\n", value);
} 

static ssize_t word_size_store(struct kobject* kobj, struct kobj_attribute* attr, const char* buffer, size_t count)
{
    u32 bits;
    u32 ctrl;

    if (kstrtou32(buffer, 10, &bits) != 0)  // 10 shows base10 (decimal) 
        return -EINVAL;
    if (bits < 1 || bits > 32)
        return -EINVAL;

    mutex_lock(&spi_lock);
    ctrl = spi_read_reg(OFS_CONTROL);
    ctrl = (ctrl & ~0b11111U) | ((bits - 1U) & 0b11111U);  // CTRL[4:0] 
    spi_write_reg(OFS_CONTROL, ctrl);
    current_word_size = bits;
    mutex_unlock(&spi_lock);
    
    return count;
}

static ssize_t cs_select_show(struct kobject* kobj, struct kobj_attribute *attr, char* buffer)
{
    u32 value;
    mutex_lock(&spi_lock);
    value = current_cs_select;
    mutex_unlock(&spi_lock);
    return sysfs_emit(buffer, "%u\n", value);
}

static ssize_t cs_select_store(struct kobject* kobj, struct kobj_attribute *attr, const char* buffer, size_t count)
{
    u32 cs;
    u32 ctrl;
    
    if (kstrtou32(buffer, 10, &cs) != 0)
        return -EINVAL;
    if (cs > 3)
        return -EINVAL;

    mutex_lock(&spi_lock);
    ctrl = spi_read_reg(OFS_CONTROL);
    ctrl = (ctrl & ~(0b11 << 13)) | ((cs & 0b11) << 13);  // CTRL[13:14] 
    spi_write_reg(OFS_CONTROL, ctrl);
    current_cs_select = cs;
    mutex_unlock(&spi_lock);
    
    return count;
}

// Write-only attribute: pushes a 32-bit word into TX FIFO
static ssize_t tx_data_store(struct kobject* kobj, struct kobj_attribute* attr, const char* buffer, size_t count)
{
    u32 val, status;
    
    if (kstrtou32(buffer, 0, &val) != 0)    // Base `0` lets kstrtou32 auto-detect hex ("0x40007F") or decimal ("4194431")
        return -EINVAL;
    
    mutex_lock(&spi_lock);
    status = spi_read_reg(OFS_STATUS);
    if (status & STATUS_TX_FULL_MASK) {
        mutex_unlock(&spi_lock);
        return -EAGAIN;                      // Standard errno meaning "resource temporarily full, try again"
    }

    spi_write_reg(OFS_DATA, val);
    mutex_unlock(&spi_lock);
    
    return count;
}

// Read-only attribute: pops one word from RX FIFO, or returns "-1" if RX FIFO is empty
static ssize_t rx_data_show(struct kobject* kobj, struct kobj_attribute* attr, char* buffer)
{
    u32 status;
    u32 word;

    mutex_lock(&spi_lock);
    status = spi_read_reg(OFS_STATUS);
    if (status & STATUS_RX_EMPTY_MASK) {
        mutex_unlock(&spi_lock);
        return sysfs_emit(buffer, "-1\n");
    }
    
    word = spi_read_reg(OFS_DATA);
    mutex_unlock(&spi_lock);
    return sysfs_emit(buffer, "%u\n", word);
}


//-----------------------------------------------------------------------------
// Sysfs Attribute Definitions & Groups
//----------------------------------------------------------------------------
// `__ATTR(name, octal_permissions, show_fn, store_fn)` binds a filename to C callbacks.
// Permissions: 0664 = rw-rw-r--, 0200 = -w------- (write-only), 0444 = r--r--r-- (read-only).
//    CONTROL REG                       
static struct kobj_attribute clock_rate_attr = __ATTR(clock_rate, 0664, clock_rate_show, clock_rate_store);
static struct kobj_attribute word_size_attr = __ATTR(word_size, 0664, word_size_show, word_size_store);
static struct kobj_attribute cs_select_attr = __ATTR(cs_select, 0664, cs_select_show, cs_select_store);
//    STATUS REG                       
static struct kobj_attribute tx_data_attr = __ATTR(tx_data, 0200, NULL, tx_data_store);
static struct kobj_attribute rx_data_attr = __ATTR(rx_data, 0444, rx_data_show, NULL);
//    SPI_DEVICE 
static struct kobj_attribute device_mode_attr = __ATTR(mode, 0664, device_mode_show, device_mode_store);
static struct kobj_attribute device_cs_auto_attr = __ATTR(cs_auto, 0664, device_cs_auto_show, device_cs_auto_store);
static struct kobj_attribute device_cs_enable_attr = __ATTR(cs_enable, 0664, device_cs_enable_show, device_cs_enable_store);

// Attribute arrays MUST end with a NULL sentinel so the kernel knows where the list stops.
static struct attribute* spi_root_attrs[] = {
    &clock_rate_attr.attr, &word_size_attr.attr, &cs_select_attr.attr, &tx_data_attr.attr, &rx_data_attr.attr, NULL, };
static struct attribute* spi_device_attrs[] = {
    &device_mode_attr.attr, &device_cs_auto_attr.attr, &device_cs_enable_attr.attr, NULL, };

static const struct attribute_group spi_root_group = {.attrs = spi_root_attrs, };
static const struct attribute_group spi_device_group = {.attrs = spi_device_attrs, };

//-----------------------------------------------------------------------------
// Initialization and Exit
//-----------------------------------------------------------------------------
static int __init spi_module_init(void)
{
    int ret;
    int i;
    u32 ctrl;

    // 1. Map physical AXI-Lite address into kernel virtual address space
    spi_base = ioremap(AXI4_LITE_BASE + SPI_BASE_OFFSET, SPAN_IN_BYTES);       // valid until ko exit 
    if (!spi_base) {
        pr_err("spi_module: ioremap failed at 0x%lx\n", AXI4_LITE_BASE + SPI_BASE_OFFSET);
        return -ENOMEM; // Error: No memory  
    }
    // 2. Initialize hardware registers to known defaults and enable SPI core
    mutex_lock(&spi_lock);
    spi_set_baud_locked(current_clock_rate);
    ctrl = ((current_word_size - 1U) & 0x1FU) | 
           ((current_cs_select & 0x3U) << 13) |  
           CONTROL_ENABLE_MASK;
    spi_write_reg(OFS_CONTROL, ctrl);
    mutex_unlock(&spi_lock);

    // 3. Create `/sys/kernel/spi` directory (`kernel_kobj` points to `/sys/kernel`)
    spi_kobj = kobject_create_and_add("spi", kernel_kobj); // /sys/kernel/spi  
    if (!spi_kobj) {
        pr_err("spi_module: failed to create /sys/kernel/spi \n");
        ret = -ENOMEM;
        goto err_unmap;
    }

    // 4. Populate root files (`clock_rate`, `word_size`, `cs_select`, `tx_data`, `rx_data`)
    ret = sysfs_create_group(spi_kobj, &spi_root_group);
    if (ret) {
        pr_err("spi_module: failed to create sysfs group (%d)\n", ret);
        goto err_put_kobj;
    }

    // 5. Create device subdirectories `/sys/kernel/spi/0` .. `/sys/kernel/spi/3`
    for (i = 0; i < NUM_SPI_DEVICES; i++) {
        spi_devices[i].id        = i;
        spi_devices[i].mode      = 0;
        spi_devices[i].cs_auto   = false;
        spi_devices[i].cs_enable = false;

        kobject_init(&spi_devices[i].kobj, &spi_device_ktype);
        ret = kobject_add(&spi_devices[i].kobj, spi_kobj, "%d", i);
        if (ret) {
            kobject_put(&spi_devices[i].kobj);
            goto err_cleanup_devices;
        }
        spi_devices_added[i] = true;

        ret = sysfs_create_group(&spi_devices[i].kobj, &spi_device_group);
        if (ret) {
            goto err_cleanup_devices;
        }
    }

    pr_info("spi_driver: initialized at 0x%lx\n",
            (unsigned long)(AXI4_LITE_BASE + SPI_BASE_OFFSET));
    return 0;

    // Standard Linux kernel error-unwinding ladder (cleans up in reverse order on failure)
err_cleanup_devices:
    for (i = NUM_SPI_DEVICES - 1; i >= 0; i--) {    // lifo
        if (spi_devices_added[i]) {
            sysfs_remove_group(&spi_devices[i].kobj, &spi_device_group);
            kobject_put(&spi_devices[i].kobj);
            spi_devices_added[i] = false;
        }
    }
    sysfs_remove_group(spi_kobj, &spi_root_group);
err_put_kobj:
    kobject_put(spi_kobj);
err_unmap:
    iounmap(spi_base);
    spi_base = NULL;
    return ret;
}

static void __exit spi_module_exit(void)
{
    int i;

    // Disable SPI hardware before tearing down sysfs
    mutex_lock(&spi_lock);
    spi_write_reg(OFS_CONTROL, 0);
    mutex_unlock(&spi_lock);

    // Tear down in exact reverse order of `spi_module_init`
    for (i = NUM_SPI_DEVICES - 1; i >= 0; i--) {
        if (spi_devices_added[i]) {
            sysfs_remove_group(&spi_devices[i].kobj, &spi_device_group);
            kobject_put(&spi_devices[i].kobj);
            spi_devices_added[i] = false;
        }
    }

    sysfs_remove_group(spi_kobj, &spi_root_group);
    kobject_put(spi_kobj);  // decrement kobject's reference count 
    iounmap(spi_base);      // when dropped to 0, free and rm entry 
    spi_base = NULL;
    pr_info("spi_module: exited \n");
}

module_init(spi_module_init);
module_exit(spi_module_exit);
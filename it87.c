// SPDX-License-Identifier: GPL-2.0-or-later
/*
 *  it87.c - Part of lm_sensors, Linux kernel modules for hardware
 *           monitoring.
 *
 *  The IT8705F is an LPC-based Super I/O part that contains UARTs, a
 *  parallel port, an IR port, a MIDI port, a floppy controller, etc., in
 *  addition to an Environment Controller (Enhanced Hardware Monitor and
 *  Fan Controller)
 *
 *  This driver supports only the Environment Controller in the IT8705F and
 *  similar parts.  The other devices are supported by different drivers.
 *
 *  Supports: IT8603E  Super I/O chip w/LPC interface
 *            IT8606E  Super I/O chip w/LPC interface
 *            IT8607E  Super I/O chip w/LPC interface
 *            IT8613E  Super I/O chip w/LPC interface
 *            IT8620E  Super I/O chip w/LPC interface
 *            IT8622E  Super I/O chip w/LPC interface
 *            IT8623E  Super I/O chip w/LPC interface
 *            IT8625E  Super I/O chip w/LPC interface
 *            IT8628E  Super I/O chip w/LPC interface
 *            IT8655E  Super I/O chip w/LPC interface
 *            IT8665E  Super I/O chip w/LPC interface
 *            IT8686E  Super I/O chip w/LPC interface
 *            IT8688E  Super I/O chip w/LPC interface
 *            IT8689E  Super I/O chip w/LPC interface
 *            IT8696E  Super I/O chip w/LPC interface
 *            IT8698E  Super I/O chip w/LPC interface
 *            IT8705F  Super I/O chip w/LPC interface
 *            IT8712F  Super I/O chip w/LPC interface
 *            IT8716F  Super I/O chip w/LPC interface
 *            IT8718F  Super I/O chip w/LPC interface
 *            IT8720F  Super I/O chip w/LPC interface
 *            IT8721F  Super I/O chip w/LPC interface
 *            IT8726F  Super I/O chip w/LPC interface
 *            IT8728F  Super I/O chip w/LPC interface
 *            IT8732F  Super I/O chip w/LPC interface
 *            IT8736F  Super I/O chip w/LPC interface
 *            IT8738E  Super I/O chip w/LPC interface
 *            IT8758E  Super I/O chip w/LPC interface
 *            IT8771E  Super I/O chip w/LPC interface
 *            IT8772E  Super I/O chip w/LPC interface
 *            IT8781F  Super I/O chip w/LPC interface
 *            IT8782F  Super I/O chip w/LPC interface
 *            IT8783E/F Super I/O chip w/LPC interface
 *            IT8785E  Super I/O chip w/LPC interface
 *            IT8786E  Super I/O chip w/LPC interface
 *            IT8790E  Super I/O chip w/LPC interface
 *            IT8792E  Super I/O chip w/LPC interface
 *            IT87952E  Super I/O chip w/LPC interface
 *            Sis950   A clone of the IT8705F
 *
 *  Copyright (C) 2001 Chris Gauthron
 *  Copyright (C) 2005-2010 Jean Delvare <jdelvare@suse.de>
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/bitops.h>
#include <linux/log2.h>
#include <linux/types.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/jiffies.h>
#include <linux/delay.h>
#include <linux/platform_device.h>
#include <linux/hwmon.h>
#include <linux/hwmon-sysfs.h>
#include <linux/hwmon-vid.h>
#include <linux/errno.h>
#include <linux/err.h>
#include <linux/mutex.h>
#include <linux/preempt.h>
#include <linux/sysfs.h>
#include <linux/string.h>
#include <linux/dmi.h>
#include <linux/pci.h>
#include <asm/processor.h>
#include <asm/intel-family.h>
#include <asm/irqflags.h>
#include <linux/acpi.h>
#include <linux/io.h>
#include "compat.h"

/* Defines fallbacks for processor models */
#ifndef INTEL_SKYLAKE_L_MODEL
#define INTEL_SKYLAKE_L_MODEL  0x4E
#endif
#ifndef INTEL_SKYLAKE_MODEL
#define INTEL_SKYLAKE_MODEL    0x5E
#endif
#ifndef INTEL_SKYLAKE_X_MODEL
#define INTEL_SKYLAKE_X_MODEL  0x55
#endif
#ifndef INTEL_KABYLAKE_L_MODEL
#define INTEL_KABYLAKE_L_MODEL 0x8E
#endif
#ifndef INTEL_KABYLAKE_MODEL
#define INTEL_KABYLAKE_MODEL   0x9E
#endif

#ifndef IT87_DRIVER_VERSION
#define IT87_DRIVER_VERSION  "<not provided>"
#endif

#define DRVNAME "it87"

#define IT87_ACPI_LOCK_TIMEOUT	1000	/* milliseconds */

enum chips { it87, it8712, it8716, it8718, it8720, it8721, it8728, it8732,
    it8736, it8738, it8771, it8772, it8781, it8782, it8783, it8785,
    it8786, it8790, it8792, it8603, it8606, it8607, it8613, it8620,
    it8622, it8625, it8628, it8655, it8665, it8686, it8688, it8689,
    it87952, it8696, it8698 };

static struct platform_device *it87_pdev[2];

/* Manual override for ACPI resource conflicts and missing firmware mutexes. */
static bool ignore_resource_conflict;

#define GIGABYTE_SMI_PORT        0xB2
#define GIGABYTE_SMI_CMD_SIV_ID  0xB364
#define GIGABYTE_SMI_CMD_LED_ID  0xB464

#define	REG_2E	0x2e	/* The register to read/write */
#define	REG_4E	0x4e	/* Secondary register to read/write */

#define	DEV	  0x07	/* Register: Logical device select */
#define	PME	  0x04	/* The device with the fan registers in it */
#define H2RAM 0x0f   /* The device with the H2RAM registers in it */

/* The device with the IT8718F/IT8720F VID value in it */
#define	GPIO	0x07

/* Hybrid window access definitions */
#define H2RAM_LOW_BOUND 0x800   /* Lower boundary for H2RAM window */
#define H2RAM_HI_BOUND  0xfff   /* Upper boundary for H2RAM window*/

/* Normal MMIO window upper boundary */
#define MMIO_HI_BOUND   0x3ff   /* Normal MMIO upper boundary */

/* Logical device F (SMFI/H2RAM) registers (IT8790E, IT8792E, IT87952E) */
#define IT87_SMFI_ENABLE	0x30  /* SMFI enable Register (H2RAM support) */
#define IT87_SMFI_BASE_LOW  0xf5  /* SMFI address low address & feat support */
#define IT87_SMFI_BASE_HI   0xf6  /* SMFI address high byte */
#define IT87_SMFI_BASE_EX   0xfc  /* SMFI register for 24 bit SMFI addresses */

/* Defines ECIO port access for ECIO */
#define EXT_ECIO_EXTENT     5 /* Defines Port Range Reserved for ECIO*/
#define ECIO_DATA       0x3f0 /* Data port for ECIO */
#define ECIO_CMD_STAT   0x3f4 /* Command and status port for ECIO */
#define ECIO_CMD_READ   0xb0  /* Command for reading data */
#define ECIO_CMD_WRITE  0xb1  /* Command for writing data */
#define ECIO_CMD_OBF    0x01  /* Status bit mask for output buffer is full */
#define ECIO_CMD_IBF    0x02  /* Status bit mask for input buffer is full */
#define ECIO_Burst_MASK 0x10  /* Status bit mask for burst tranfers */

/* Timeouts and retries */
#define ECIO_STEP_TIMEOUT   (HZ)  /* ~1 second per wait */

/* Hidden window offsets by Intel PCH generation */
#define IT87_HIDDEN_OFS_SKYLAKE         0x00EF2700u
#define IT87_HIDDEN_OFS_Z390            0x00882700u
/* Z390 fixed hidden base fallback used when 00:1f.1 BAR0 is unavailable */
#define IT87_HIDDEN_BASE_Z390_FALLBACK  0xFD882700u

/* Global ECIO lock: serialize all EC-IO access */
static DEFINE_MUTEX(it87_ecio_lock);
/* Global MMIO mutex lock (serializes access to the bridge) */
static DEFINE_MUTEX(mmio_lock);

/* Defines vendor ID's for PCI to ISA bridges */
#define IT87_H2_VENDOR_AMD     0x1022
#define IT87_H2_VENDOR_INTEL   0x8086

#define	DEVID	0x20	/* Register: Device ID */
#define	DEVREV	0x22	/* Register: Device Revision */

static inline void __superio_enter(int ioreg)
{
	outb(0x87, ioreg);
	outb(0x01, ioreg);
	outb(0x55, ioreg);
	outb(ioreg == REG_4E ? 0xaa : 0x55, ioreg);
}

static inline int superio_inb(int ioreg, int reg)
{
	int val;

	outb(reg, ioreg);
	val = inb(ioreg + 1);

	return val;
}

static inline void superio_outb(int ioreg, int reg, int val)
{
	outb(reg, ioreg);
	outb(val, ioreg + 1);
}

static int superio_inw(int ioreg, int reg)
{
	return (superio_inb(ioreg, reg) << 8) | superio_inb(ioreg, reg + 1);
}

static inline void superio_select(int ioreg, int ldn)
{
	outb(DEV, ioreg);
	outb(ldn, ioreg + 1);
}

#ifdef CONFIG_ACPI
/*
 * Gigabyte AML may use several independent mutexes for the same Super I/O
 * configuration ports. These paths describe firmware interfaces, not
 * motherboard models. The DSDT MUT0 uses the SP1O configuration base;
 * GSWApp SIOK/DBS3 and the GAWD watchdog use the 0x2e configuration pair.
 */
#define IT87_MAX_SIO_MUTEXES	8

struct it87_sio_mutex {
	acpi_handle handle;
	const char *name;
};

static struct it87_sio_mutex it87_sio_mutexes[2][IT87_MAX_SIO_MUTEXES];
static unsigned int it87_sio_mutex_count[2];
static bool it87_acpi_sio_enabled;

static void it87_acpi_sio_release(unsigned int slot, unsigned int count)
{
	struct it87_sio_mutex *locks = it87_sio_mutexes[slot];
	acpi_status status;

	while (count) {
		count--;
		status = acpi_release_mutex(locks[count].handle, NULL);
		if (ACPI_FAILURE(status))
			pr_warn_ratelimited("ACPI SIO mutex %s release failed: %s\n",
					    locks[count].name,
					    acpi_format_exception(status));
	}
}

static bool it87_acpi_sio_managed(void)
{
	return it87_acpi_sio_enabled;
}

static int it87_acpi_sio_lock(int ioreg)
{
	unsigned int slot = ioreg == REG_4E;
	struct it87_sio_mutex *locks = it87_sio_mutexes[slot];
	unsigned int i;
	acpi_status status;

	/*
	 * An unused configuration pair needs no AML mutex. Refuse a
	 * firmware-owned pair with no known mutex unless explicitly overridden.
	 */
	if (it87_acpi_sio_enabled && !it87_sio_mutex_count[slot] &&
	    acpi_check_address_range(ACPI_ADR_SPACE_SYSTEM_IO, ioreg, 2, false)) {
		if (!ignore_resource_conflict) {
			pr_err_ratelimited("ACPI Super I/O conflict at 0x%x without a firmware mutex\n",
					   ioreg);
			return -EACCES;
		}
		pr_warn_ratelimited("Ignoring ACPI Super I/O conflict at 0x%x without a firmware mutex at user request\n",
				    ioreg);
	}

	for (i = 0; i < it87_sio_mutex_count[slot]; i++) {
		status = acpi_acquire_mutex(locks[i].handle, NULL,
					    IT87_ACPI_LOCK_TIMEOUT);
		if (ACPI_FAILURE(status)) {
			pr_warn_ratelimited("ACPI SIO mutex %s acquisition failed: %s\n",
					    locks[i].name,
					    acpi_format_exception(status));
			it87_acpi_sio_release(slot, i);
			return status == AE_TIME ? -ETIMEDOUT : -EIO;
		}
	}

	return 0;
}

static void it87_acpi_sio_unlock(int ioreg)
{
	unsigned int slot = ioreg == REG_4E;

	it87_acpi_sio_release(slot, it87_sio_mutex_count[slot]);
}

/* An explicit override allows discovery to continue with the remaining locks. */
static int __init it87_acpi_sio_discovery_error(void)
{
	if (!ignore_resource_conflict)
		return -ENODEV;

	pr_warn("Ignoring unavailable ACPI Super I/O synchronization at user request\n");
	return 0;
}

static bool __init it87_acpi_has_object(acpi_handle parent, acpi_string name,
				       acpi_object_type type)
{
	acpi_handle handle;
	acpi_object_type actual;

	return ACPI_SUCCESS(acpi_get_handle(parent, name, &handle)) &&
	       ACPI_SUCCESS(acpi_get_type(handle, &actual)) && actual == type;
}

static int __init it87_acpi_add_sio_mutex(int ioreg, acpi_handle parent,
					acpi_string name, const char *label)
{
	unsigned int slot = ioreg == REG_4E;
	struct it87_sio_mutex *locks = it87_sio_mutexes[slot];
	unsigned int *count = &it87_sio_mutex_count[slot];
	acpi_handle handle;
	acpi_object_type type;
	unsigned int i;

	if (ACPI_FAILURE(acpi_get_handle(parent, name, &handle)) ||
	    ACPI_FAILURE(acpi_get_type(handle, &type)) ||
	    type != ACPI_TYPE_MUTEX) {
		pr_err("Required ACPI Super I/O mutex %s unavailable\n", label);
		return it87_acpi_sio_discovery_error();
	}

	for (i = 0; i < *count; i++)
		if (locks[i].handle == handle)
			return 0;

	if (WARN_ON(*count >= IT87_MAX_SIO_MUTEXES))
		return -ENOSPC;

	locks[*count].handle = handle;
	locks[*count].name = label;
	(*count)++;

	pr_info("Using ACPI Super I/O mutex %s for 0x%x\n", label, ioreg);

	return 0;
}

/* Return zero for absent interfaces or explicitly overridden discovery errors. */
static int __init it87_acpi_sio_interface(acpi_string path, acpi_handle *scope,
					 acpi_string enter, acpi_string exit,
					 acpi_string region)
{
	acpi_string names[] = { enter, exit, region };
	acpi_object_type types[] = {
		ACPI_TYPE_METHOD, ACPI_TYPE_METHOD, ACPI_TYPE_REGION
	};
	acpi_handle handle;
	acpi_object_type type;
	acpi_status status;
	unsigned int i, found = 0;

	status = acpi_get_handle(NULL, path, scope);
	if (status == AE_NOT_FOUND)
		return 0;
	if (ACPI_FAILURE(status))
		goto invalid;

	for (i = 0; i < ARRAY_SIZE(names); i++) {
		status = acpi_get_handle(*scope, names[i], &handle);
		if (status == AE_NOT_FOUND)
			continue;
		if (ACPI_FAILURE(status) ||
		    ACPI_FAILURE(acpi_get_type(handle, &type)) ||
		    type != types[i])
			goto invalid;
		found++;
	}

	if (!found)
		return 0;
	if (found == ARRAY_SIZE(names))
		return 1;

invalid:
	pr_err("Incomplete ACPI Super I/O interface %s (%s/%s/%s)\n",
	       path, enter, exit, region);
	return it87_acpi_sio_discovery_error();
}

static int __init it87_acpi_sio_init(bool gigabyte)
{
	static const struct {
		acpi_string scope;
		acpi_string base;
		const char *label;
	} dsdt_sio[] = {
		{ "\\_SB.PCI0.SBRG.SIO1", "\\SP1O", "\\_SB.PCI0.SBRG.SIO1.MUT0" },
		{ "\\_SB.PCI0.LPCB.SIO1", "\\SP1O", "\\_SB.PCI0.LPCB.SIO1.MUT0" },
		{ "\\_SB.PCI0.LPC0.SIO1", "\\SP1O", "\\_SB.PCI0.LPC0.SIO1.MUT0" },
		{ "\\_SB.PC00.LPC0.SIO1", "\\SP1O", "\\_SB.PC00.LPC0.SIO1.MUT0" },
		{ "\\_SB.PC00.LPCB.SIO1", "\\SP1O", "\\_SB.PC00.LPCB.SIO1.MUT0" },
		/* Separate secondary Super I/O configuration interface. */
		{ "\\_SB.PCI0.LPCB.SIO2", "\\SP2O", "\\_SB.PCI0.LPCB.SIO2.MUT0" },
	};
	unsigned long long port;
	acpi_handle scope;
	unsigned int i;
	int err;

	if (!gigabyte || acpi_disabled)
		return 0;

	it87_acpi_sio_enabled = true;

	/* The DSDT's PnP configuration methods use SP1O or SP2O. */
	for (i = 0; i < ARRAY_SIZE(dsdt_sio); i++) {
		err = it87_acpi_sio_interface(dsdt_sio[i].scope, &scope,
					     "ENFG", "EXFG", "IOID");
		if (err < 0)
			return err;
		if (!err)
			continue;

		if (ACPI_FAILURE(acpi_evaluate_integer(NULL, dsdt_sio[i].base, NULL, &port)) ||
		    (port != REG_2E && port != REG_4E)) {
			pr_err("Unable to resolve ACPI Super I/O configuration base %s\n",
			       dsdt_sio[i].base);
			err = it87_acpi_sio_discovery_error();
			if (err)
				return err;
			continue;
		}
		err = it87_acpi_add_sio_mutex(port, scope, "MUT0", dsdt_sio[i].label);
		if (err)
			return err;
	}

	err = it87_acpi_sio_interface("\\GSA1", &scope, "SIOL", "SIOM", "SIOH");
	if (err < 0)
		return err;
	if (err) {
		err = it87_acpi_add_sio_mutex(REG_2E, scope, "SIOK", "\\GSA1.SIOK");
		if (err)
			return err;
	}

	err = it87_acpi_sio_interface("\\GSA1", &scope, "DBS5", "DBS6", "DBS0");
	if (err < 0)
		return err;
	if (err) {
		err = it87_acpi_add_sio_mutex(REG_2E, scope, "DBS3", "\\GSA1.DBS3");
		if (err)
			return err;
	}

	/*
	 * Some Intel GSWApp tables contain a separate watchdog interface.
	 * Its methods hold the root MUT0 before accessing Lock fields.
	 */
	err = it87_acpi_sio_interface("\\WMI0", &scope, "ENFG", "EXFG", "IOID");
	if (err <= 0)
		return err;

	if (!it87_acpi_has_object(scope, "WDEN", ACPI_TYPE_METHOD)) {
		pr_err("Unrecognized ACPI Super I/O interface in WMI0\n");
		return it87_acpi_sio_discovery_error();
	}

	return it87_acpi_add_sio_mutex(REG_2E, NULL, "\\MUT0", "\\MUT0");
}
#else
static inline bool it87_acpi_sio_managed(void)
{
	return false;
}

static inline int it87_acpi_sio_lock(int ioreg)
{
	return 0;
}

static inline void it87_acpi_sio_unlock(int ioreg)
{
}

static inline int it87_acpi_sio_init(bool gigabyte)
{
	return 0;
}
#endif

static inline int superio_claim(int ioreg)
{
	int err;

	if (!request_muxed_region(ioreg, 2, DRVNAME))
		return -EBUSY;

	err = it87_acpi_sio_lock(ioreg);
	if (err)
		release_region(ioreg, 2);

	return err;
}

static inline void superio_release(int ioreg)
{
	it87_acpi_sio_unlock(ioreg);
	release_region(ioreg, 2);
}

static inline void __superio_exit(int ioreg)
{
	outb(0x02, ioreg);
	outb(0x02, ioreg + 1);
}

static inline int superio_enter(int ioreg, bool noentry)
{
	int err = superio_claim(ioreg);

	if (err)
		return err;
	if (!noentry)
		__superio_enter(ioreg);
	return 0;
}

static inline void superio_exit(int ioreg, bool noexit)
{
	if (!noexit)
		__superio_exit(ioreg);
	superio_release(ioreg);
}

/* PCI Read Routine */
static inline int pci_reg_read(struct pci_dev *d, u16 off, u32 *v)
{
	return pcibios_err_to_errno(pci_read_config_dword(d, off, v));
}

/* PCI Write Routine */
static inline int pci_reg_write(struct pci_dev *d, u16 off, u32 v)
{
	return pcibios_err_to_errno(pci_write_config_dword(d, off, v));
}

/* Logical device 4 registers */
#define IT8712F_DEVID 0x8712
#define IT8705F_DEVID 0x8705
#define IT8716F_DEVID 0x8716
#define IT8718F_DEVID 0x8718
#define IT8720F_DEVID 0x8720
#define IT8721F_DEVID 0x8721
#define IT8726F_DEVID 0x8726
#define IT8728F_DEVID 0x8728
#define IT8732F_DEVID 0x8732
#define IT8736F_DEVID 0x8736
#define IT8738E_DEVID 0x8738
#define IT8792E_DEVID 0x8733
#define IT8771E_DEVID 0x8771
#define IT8772E_DEVID 0x8772
#define IT8781F_DEVID 0x8781
#define IT8782F_DEVID 0x8782
#define IT8783E_DEVID 0x8783
#define IT8785E_DEVID 0x8785
#define IT8786E_DEVID 0x8786
#define IT8790E_DEVID 0x8790
#define IT8603E_DEVID 0x8603
#define IT8606E_DEVID 0x8606
#define IT8607E_DEVID 0x8607
#define IT8613E_DEVID 0x8613
#define IT8620E_DEVID 0x8620
#define IT8622E_DEVID 0x8622
#define IT8623E_DEVID 0x8623
#define IT8625E_DEVID 0x8625
#define IT8628E_DEVID 0x8628
#define IT8655E_DEVID 0x8655
#define IT8665E_DEVID 0x8665
#define IT8686E_DEVID 0x8686
#define IT8688E_DEVID 0x8688
#define IT8689E_DEVID 0x8689
#define IT87952E_DEVID 0x8695
#define IT8696E_DEVID 0x8696
#define IT8698E_DEVID 0x8698

/* IT8883 eSPI-to-LPC bridge */
#define IT8883_DEVID 0x8883
#define IT8883_CONTROL_REG 0x22
#define IT8883_TRANSPARENT 0x80

/* Logical device 4 (Environmental Monitor) registers */
#define IT87_ACT_REG  0x30
#define IT87_BASE_REG 0x60
#define IT87_SPECIAL_CFG_REG	0xf3	/* special configuration register */

/* Global configuration registers (IT8712F and later) */
#define IT87_EC_HWM_MIO_REG	0x24	/* MMIO configuration register */
#define IT87_SIO_GPIO1_REG	0x25
#define IT87_SIO_GPIO2_REG	0x26
#define IT87_SIO_GPIO3_REG	0x27
#define IT87_SIO_GPIO4_REG	0x28
#define IT87_SIO_GPIO5_REG	0x29
#define IT87_SIO_GPIO9_REG	0xd3
#define IT87_SIO_PINX1_REG	0x2a	/* Pin selection */
#define IT87_SIO_PINX2_REG	0x2c	/* Pin selection */
#define IT87_SIO_PINX4_REG	0x2d	/* Pin selection */

/*
 * Gigabyte IT879x noise meter: GPIO LDN7 PINX2 bit 0 selects the
 * internal VIN3 divider. Clear it to route the external VIN3 pin.
 */
#define IT87_GIGABYTE_NOISE_INTERNAL_BIT	BIT(0)
#define IT87_GIGABYTE_NOISE_VIN		3
#define IT87_GIGABYTE_NOISE_ADC_MV	11
#define IT87_GIGABYTE_NOISE_CUTOFF_MV	100

/* Logical device 7 (GPIO) registers (IT8712F and later) */
#define IT87_SIO_SPI_REG	0xef	/* SPI function pin select */
#define IT87_SIO_VID_REG	0xfc	/* VID value */
#define IT87_SIO_BEEP_PIN_REG	0xf6	/* Beep pin mapping */

/* Force chip IDs to specified values. Should only be used for testing */
static unsigned short force_id[2];
static unsigned int force_id_cnt;

/* Sets MMIO to true by default. Can be overridden by mmio=off */
static bool mmio = true;

/* Update battery voltage after every reading if true */
static bool update_vbat;

/* Not all BIOSes properly configure the PWM registers */
static bool fix_pwm_polarity;

/* Many IT87 constants specified below */

/* Length of ISA address segment */
#define IT87_EXTENT 8

/* Length of ISA address segment for Environmental Controller */
#define IT87_EC_EXTENT 2

/* Offset of EC registers from ISA base address */
#define IT87_EC_OFFSET 5

/* Where are the ISA address/data registers relative to the EC base address */
#define IT87_ADDR_REG_OFFSET 0
#define IT87_DATA_REG_OFFSET 1

/*----- The IT87 registers -----*/

#define IT87_REG_CONFIG        0x00

#define IT87_REG_ALARM1        0x01
#define IT87_REG_ALARM2        0x02
#define IT87_REG_ALARM3        0x03

#define IT87_REG_BANK          0x06

/*
 * The IT8718F and IT8720F have the VID value in a different register, in
 * Super-I/O configuration space.
 */
#define IT87_REG_VID           0x0a

/* Interface Selection register on other chips */
#define IT87_REG_IFSEL         0x0a

/*
 * The IT8705F and IT8712F earlier than revision 0x08 use register 0x0b
 * for fan divisors. Later IT8712F revisions must use 16-bit tachometer
 * mode.
 */
#define IT87_REG_FAN_DIV       0x0b
#define IT87_REG_FAN_16BIT     0x0c

/*
 * Monitors:
 * - up to 13 voltage (0 to 7, battery, avcc, 10 to 12)
 * - up to 6 temp (1 to 6)
 * - up to 6 fan (1 to 6)
 */

static const u8 IT87_REG_FAN[]         = { 0x0d, 0x0e, 0x0f, 0x80, 0x82, 0x4c };
static const u8 IT87_REG_FAN_MIN[]     = { 0x10, 0x11, 0x12, 0x84, 0x86, 0x4e };
static const u8 IT87_REG_FANX[]        = { 0x18, 0x19, 0x1a, 0x81, 0x83, 0x4d };
static const u8 IT87_REG_FANX_MIN[]    = { 0x1b, 0x1c, 0x1d, 0x85, 0x87, 0x4f };

static const u8 IT87_REG_FAN_8665[]    = { 0x0d, 0x0e, 0x0f, 0x80, 0x82, 0x93 };
static const u8 IT87_REG_FAN_MIN_8665[] = {
					   0x10, 0x11, 0x12, 0x84, 0x86, 0xb2 };
static const u8 IT87_REG_FANX_8665[]   = { 0x18, 0x19, 0x1a, 0x81, 0x83, 0x94 };
static const u8 IT87_REG_FANX_MIN_8665[] = {
					   0x1b, 0x1c, 0x1d, 0x85, 0x87, 0xb3 };

static const u8 IT87_REG_TEMP_OFFSET[] = { 0x56, 0x57, 0x59, 0x5a, 0x90, 0x91 };

static const u8 IT87_REG_TEMP_OFFSET_8686[] = {
					   0x56, 0x57, 0x59, 0x90, 0x91, 0x92 };

#define IT87_REG_FAN_MAIN_CTRL 0x13
#define IT87_REG_FAN_CTL       0x14

static const u8 IT87_REG_PWM[]         = { 0x15, 0x16, 0x17, 0x7f, 0xa7, 0xaf };
static const u8 IT87_REG_PWM_8665[]    = { 0x15, 0x16, 0x17, 0x1e, 0x1f, 0x92 };

static const u8 IT87_REG_PWM_DUTY[]    = { 0x63, 0x6b, 0x73, 0x7b, 0xa3, 0xab };

static const u8 IT87_REG_VIN[]	= { 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26,
				    0x27, 0x28, 0x2f, 0x2c, 0x2d, 0x2e };

/*
 * Chips with FEAT_10BIT_ADC have two more bits per voltage: in0 to in3 in the
 * first register, in4 to in6 and in8 in the second. in7 has none.
 */
static const u16 IT87_REG_VIN_LOW[]	= { 0x22d, 0x22e };

#define IT87_REG_TEMP(nr)      (0x29 + (nr))

#define IT87_REG_VIN_MAX(nr)   (0x30 + (nr) * 2)
#define IT87_REG_VIN_MIN(nr)   (0x31 + (nr) * 2)

static const u8 IT87_REG_TEMP_HIGH[]   = { 0x40, 0x42, 0x44, 0x46, 0xb4, 0xb6 };
static const u8 IT87_REG_TEMP_LOW[]    = { 0x41, 0x43, 0x45, 0x47, 0xb5, 0xb7 };

static const u8 IT87_REG_TEMP_HIGH_8686[] = {
					   0x40, 0x42, 0x44, 0xb4, 0xb6, 0xb8 };
static const u8 IT87_REG_TEMP_LOW_8686[] = {
					   0x41, 0x43, 0x45, 0xb5, 0xb7, 0xb9 };

#define IT87_REG_VIN_ENABLE   0x50
#define IT87_REG_TEMP_ENABLE  0x51
#define IT87_REG_TEMP_EXTRA   0x55
#define IT87_REG_BEEP_ENABLE  0x5c

#define IT87_REG_CHIPID       0x58
/* SmartFan enable byte shared by IT879x G3 and its IT57xx extensions. */
#define IT87_SMARTFAN_ENABLE  0x947

/* IT879x H2RAM SmartFan version bytes. */
#define IT87_H2RAM_G23_MAJOR  0x900
#define IT87_H2RAM_G23_MINOR  0x901
#define IT87_H2RAM_G1_MAJOR   0xa00
#define IT87_H2RAM_G1_MINOR   0xa01

/* IT57xx extension version bytes.  IT57xx exists only with IT879x G3. */
#define IT87_IT57XX_MAJOR     0xc00
#define IT87_IT57XX_MINOR     0xc01

#define IT87_H2RAM_BASE_FANS  3
#define IT87_H2RAM_MAX_FANS   7
#define IT87_H2RAM_MAX_EXTRA_VECTORS 9
#define IT87_H2RAM_G2_VECTOR_SIZE 12
#define IT87_H2RAM_G3_VECTOR_SIZE 43
#define IT87_H2RAM_MANUAL_TEMP 25

enum it87_h2ram_smartfan_gen {
	IT87_H2RAM_SF_NONE = 0,
	IT87_H2RAM_SF_G1,
	IT87_H2RAM_SF_G2,
	IT87_H2RAM_SF_G3,
};

/* H2RAM PWM feedback bytes for the three IT879x base channels. */
static const u16 IT87_H2RAM_G23_PWM[] = { 0x911, 0x912, 0x913 };
static const u16 IT87_H2RAM_G2_V1_PWM[] = { 0x921, 0x922, 0x923 };

/* G3 tachometers are authoritative in H2RAM. */
static const u16 IT87_H2RAM_G3_TACH_LSB[] = { 0x916, 0x918, 0x91a };
static const u16 IT87_H2RAM_G3_TACH_MSB[] = { 0x917, 0x919, 0x91b };

/* Primary-vector base addresses for the three IT879x base channels. */
static const u16 IT87_H2RAM_G2_VECTOR[] = { 0x950, 0x960, 0x970 };
static const u16 IT87_H2RAM_G3_VECTOR[] = { 0x950, 0x980, 0x9b0 };

/*
 * IT57xx is an extension of IT879x G3, not a separate SmartFan controller.
 * Version 1.0 exposes two extra channels.  Version 2.0 exposes four, except
 * that AMD ECIO systems can access only the first two.
 */
static const u16 IT87_IT57XX_VECTOR[] = { 0xc30, 0xc60, 0xc90, 0xcc0 };
static const u16 IT87_IT57XX_V1_TACH_LSB[] = { 0xc0a, 0xc0c };
static const u16 IT87_IT57XX_V1_TACH_MSB[] = { 0xc0b, 0xc0d };
static const u16 IT87_IT57XX_V2_TACH_LSB[] = { 0xc10, 0xc12, 0xc14, 0xc16 };
static const u16 IT87_IT57XX_V2_TACH_MSB[] = { 0xc11, 0xc13, 0xc15, 0xc17 };

/*
 * IT8688 rev.2 / IT8689 extra-vector enable locations.
 * Vectors 1..3 use bit 7 in three separate bank-2 bytes.  Vectors 4..9
 * share bits 0..5 in one bank-3 byte.
 */
#define IT87_EXTVEC_B2_ENABLE(nr, vec) \
	(0x212 + (nr) * 0x10 + (vec) * 4)
#define IT87_EXTVEC_B3_ENABLE(nr) \
	(0x31c + (nr) * 0x10)

static const u8 IT87_REG_AUTO_BASE[] = { 0x60, 0x68, 0x70, 0x78, 0xa0, 0xa8 };

#define IT87_REG_AUTO_TEMP(nr, i) (IT87_REG_AUTO_BASE[nr] + (i))
#define IT87_REG_AUTO_PWM(nr, i)  (IT87_REG_AUTO_BASE[nr] + 5 + (i))

#define IT87_REG_TEMP456_ENABLE	0x77

static const u16 IT87_REG_TEMP_SRC1[] = { 0x21d, 0x21e, 0x21f };
#define IT87_REG_TEMP_SRC2	0x23d

#define NUM_VIN			    ARRAY_SIZE(IT87_REG_VIN)
#define NUM_VIN_LIMIT		8
#define NUM_TEMP		    6
#define NUM_FAN			    IT87_H2RAM_MAX_FANS
#define NUM_FAN_DIV		    3
#define NUM_PWM			    IT87_H2RAM_MAX_FANS
#define NUM_AUTO_PWM	    ARRAY_SIZE(IT87_REG_PWM)

/* A channel has at most 43 H2RAM or 55 native curve bytes. */
#define IT87_CURVE_MAX_REGS 64
#define IT87_CURVE_MAX_POINTS 10

struct it87_curve_byte {
	u16 reg;
	u8 mask;
	u8 value;
	u8 enable;
};

struct it87_curve_image {
	struct it87_curve_byte byte[IT87_CURVE_MAX_REGS];
	u8 count;
	u8 fan_ctl;
	u8 fan_main;
};

struct it87_curve_points {
	int temp[IT87_CURVE_MAX_POINTS];
	u8 pwm[IT87_CURVE_MAX_POINTS];
	u16 have_temp, have_pwm;
	u8 count;
};

struct it87_devices {
	const char *name;
	const char * const model;
	u64 features;
	u8 num_temp_limit;
	u8 num_temp_offset;
	u8 num_temp_map;	/* Number of temperature sources for pwm */
	u8 peci_mask;
	u8 old_peci_mask;
	u8 smbus_bitmap;	/* SMBus enable bits in extra config register */
	u8 ec_special_config;
};

#define FEAT_12MV_ADC		BIT(0)
#define FEAT_NEWER_AUTOPWM	BIT(1)
#define FEAT_OLD_AUTOPWM	BIT(2)
#define FEAT_16BIT_FANS		BIT(3)
/* #define FEAT_TEMP_OFFSET	BIT(4)	*//* No longer used */
#define FEAT_TEMP_PECI		BIT(5)
#define FEAT_TEMP_OLD_PECI	BIT(6)
#define FEAT_FAN16_CONFIG	BIT(7)	/* Need to enable 16-bit fans */
#define FEAT_FIVE_FANS		BIT(8)	/* Supports five fans */
#define FEAT_VID		BIT(9)	/* Set if chip supports VID */
#define FEAT_IN7_INTERNAL	BIT(10)	/* Set if in7 is internal */
#define FEAT_SIX_FANS		BIT(11)	/* Supports six fans */
#define FEAT_10_9MV_ADC		BIT(12)
#define FEAT_AVCC3		BIT(13)	/* Chip supports in9/AVCC3 */
#define FEAT_FIVE_PWM		BIT(14)	/* Chip supports 5 pwm chn */
#define FEAT_SIX_PWM		BIT(15)	/* Chip supports 6 pwm chn */
#define FEAT_PWM_FREQ2		BIT(16)	/* Separate pwm freq 2 */
#define FEAT_SIX_TEMP		BIT(17)	/* Up to 6 temp sensors */
#define FEAT_VIN3_5V		BIT(18)	/* VIN3 connected to +5V */
/*
 * Disabling configuration mode on some chips can result in system
 * hang-ups and access failures to the Super-IO chip at the
 * second SIO address. Never exit configuration mode on these
 * chips to avoid the problem.
 */
#define FEAT_NOCONF		BIT(19)	/* Chip conf mode enabled on startup */
#define FEAT_FOUR_FANS		BIT(20)	/* Supports four fans */
#define FEAT_FOUR_PWM		BIT(21)	/* Supports four fan controls */
#define FEAT_FOUR_TEMP		BIT(22)
#define FEAT_FANCTL_ONOFF	BIT(23)	/* chip has FAN_CTL ON/OFF */
#define FEAT_NEW_TEMPMAP	BIT(24)	/* PWM uses extended temp map */
#define FEAT_11MV_ADC		BIT(25)
#define FEAT_BANK_SEL		BIT(26)	/* Chip has multi-bank support */
/*
 * MMIO access on chips seem to come in three flavors
 * MMIO (FEAT_MMIO) Accesses a preconfigured memory space.
 * (Initialized on Startup)
 * MMIO (FEAT_BRIDGE_MMIO) with the mapping initialized on startup
 * (Version supported by prior versions of it87)
 * MMIO with a PCI to ISA bridge.
 * (This requires us to configure the PCI to ISA bridges
 * present in the system to allow access).
 * MMIO (FEAT_MMIO_H2RAM) Device has H2RAM based MMIO Access.
 * (H2RAM MMIO composes the base address differently than normal MMIO access).
*/
#define FEAT_MMIO		BIT(27)	/* Chip supports MMIO */
#define FEAT_BRIDGE_MMIO	BIT(28)	/* Chip Supports PCI bridge based MMIO */
#define FEAT_MMIO_H2RAM		BIT(29)	/* Chip Supports H2RAM MMIO access */
#define FEAT_H2RAM_EX_ADDR	BIT(30)	/* Chip supports 24 bit H2RAM address */
/*
 * ECIO (FEAT_ECIO). Some chip configurations use a special I/O port pair
 * to access H2RAM on AMD systems.
 * Usually by checking if the SMFI_Enable Register is set to 0x00.
*/
#define FEAT_ECIO_H2RAM		BIT(31)	/* Chip Supports H2RAM access via ECIO */
#define FEAT_H2RAM_DIRECT	BIT_ULL(32) /* H2RAM MMIO needs no ISA bridge */
#define FEAT_10BIT_ADC		BIT_ULL(33) /* Two more bits per voltage */

static const struct it87_devices it87_devices[] = {
	[it87] = {
		.name = "it87",
		.model = "IT87F",
		.features = FEAT_OLD_AUTOPWM | FEAT_FANCTL_ONOFF,
		/* may need to overwrite */
		.num_temp_limit = 3,
		.num_temp_offset = 0,
		.num_temp_map = 3,
	},
	[it8712] = {
		.name = "it8712",
		.model = "IT8712F",
		.features = FEAT_OLD_AUTOPWM | FEAT_VID | FEAT_FANCTL_ONOFF,
		/* may need to overwrite */
		.num_temp_limit = 3,
		.num_temp_offset = 0,
		.num_temp_map = 3,
	},
	[it8716] = {
		.name = "it8716",
		.model = "IT8716F",
		.features = FEAT_16BIT_FANS | FEAT_VID
		  | FEAT_FAN16_CONFIG | FEAT_FIVE_FANS | FEAT_PWM_FREQ2
		  | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
	},
	[it8718] = {
		.name = "it8718",
		.model = "IT8718F",
		.features = FEAT_16BIT_FANS | FEAT_VID
		  | FEAT_TEMP_OLD_PECI | FEAT_FAN16_CONFIG | FEAT_FIVE_FANS
		  | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.old_peci_mask = 0x4,
	},
	[it8720] = {
		.name = "it8720",
		.model = "IT8720F",
		.features = FEAT_16BIT_FANS | FEAT_VID
		  | FEAT_TEMP_OLD_PECI | FEAT_FAN16_CONFIG | FEAT_FIVE_FANS
		  | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.old_peci_mask = 0x4,
	},
	[it8721] = {
		.name = "it8721",
		.model = "IT8721F",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_OLD_PECI | FEAT_TEMP_PECI
		  | FEAT_FAN16_CONFIG | FEAT_FIVE_FANS | FEAT_IN7_INTERNAL
		  | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x05,
		.old_peci_mask = 0x02,  /* Actually reports PCH */
	},
	[it8728] = {
		.name = "it8728",
		.model = "IT8728F",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_FIVE_FANS
		  | FEAT_IN7_INTERNAL | FEAT_PWM_FREQ2
		  | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 6,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8732] = {
		.name = "it8732",
		.model = "IT8732F",
		.features = FEAT_NEWER_AUTOPWM | FEAT_16BIT_FANS
		  | FEAT_TEMP_OLD_PECI | FEAT_TEMP_PECI
		  | FEAT_10_9MV_ADC | FEAT_IN7_INTERNAL | FEAT_FOUR_FANS
		  | FEAT_FOUR_PWM | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
		.old_peci_mask = 0x02,	/* Actually reports PCH */
	},
	[it8736] = {
		.name = "it8736",
		.model = "IT8736F",
		.features = FEAT_16BIT_FANS
		  | FEAT_TEMP_OLD_PECI | FEAT_TEMP_PECI
		  | FEAT_10_9MV_ADC | FEAT_IN7_INTERNAL | FEAT_FOUR_FANS
		  | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
		.old_peci_mask = 0x02,	/* Actually reports PCH */
	},
	[it8738] = {
		.name = "it8738",
		.model = "IT8738E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_16BIT_FANS
		  | FEAT_TEMP_OLD_PECI | FEAT_TEMP_PECI
		  | FEAT_10_9MV_ADC | FEAT_IN7_INTERNAL
		  | FEAT_FANCTL_ONOFF
		  | FEAT_AVCC3,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
		.old_peci_mask = 0x02,
	},
	[it8771] = {
		.name = "it8771",
		.model = "IT8771E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_IN7_INTERNAL
		  | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF,
				/* PECI: guesswork */
				/* 12mV ADC (OHM) */
				/* 16 bit fans (OHM) */
				/* three fans, always 16 bit (guesswork) */
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8772] = {
		.name = "it8772",
		.model = "IT8772E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_IN7_INTERNAL
		  | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF,
				/* PECI (coreboot) */
				/* 12mV ADC (HWSensors4, OHM) */
				/* 16 bit fans (HWSensors4, OHM) */
				/* three fans, always 16 bit (datasheet) */
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8781] = {
		.name = "it8781",
		.model = "IT8781F",
		.features = FEAT_16BIT_FANS
		  | FEAT_TEMP_OLD_PECI | FEAT_FAN16_CONFIG | FEAT_PWM_FREQ2
		  | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.old_peci_mask = 0x4,
	},
	[it8782] = {
		.name = "it8782",
		.model = "IT8782F",
		.features = FEAT_16BIT_FANS
		  | FEAT_TEMP_OLD_PECI | FEAT_FAN16_CONFIG | FEAT_PWM_FREQ2
		  | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.old_peci_mask = 0x4,
	},
	[it8783] = {
		.name = "it8783",
		.model = "IT8783E/F",
		.features = FEAT_16BIT_FANS
		  | FEAT_TEMP_OLD_PECI | FEAT_FAN16_CONFIG | FEAT_PWM_FREQ2
		  | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.old_peci_mask = 0x4,
	},
	[it8785] = {
		.name = "it8785",
		.model = "IT8785E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_IN7_INTERNAL
		  | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8786] = {
		.name = "it8786",
		.model = "IT8786E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_IN7_INTERNAL
		  | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8790] = {
		.name = "it8790",
		.model = "IT8790E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_10_9MV_ADC
		  | FEAT_16BIT_FANS | FEAT_TEMP_PECI
		  | FEAT_IN7_INTERNAL | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF
		  | FEAT_NOCONF | FEAT_MMIO_H2RAM,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8792] = {
		.name = "it8792",
		.model = "IT8792E/IT8795E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_11MV_ADC
		  | FEAT_16BIT_FANS | FEAT_TEMP_PECI
		  | FEAT_IN7_INTERNAL | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF
		  | FEAT_NOCONF | FEAT_MMIO_H2RAM | FEAT_ECIO_H2RAM,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8603] = {
		.name = "it8603",
		.model = "IT8603E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_IN7_INTERNAL
		  | FEAT_AVCC3 | FEAT_PWM_FREQ2,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 4,
		.peci_mask = 0x07,
	},
	[it8606] = {
		.name = "it8606",
		.model = "IT8606E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_IN7_INTERNAL
		  | FEAT_AVCC3 | FEAT_PWM_FREQ2,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8607] = {
		.name = "it8607",
		.model = "IT8607E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_IN7_INTERNAL | FEAT_NEW_TEMPMAP
		  | FEAT_AVCC3 | FEAT_PWM_FREQ2
		  | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 6,
		.peci_mask = 0x07,
	},
	[it8613] = {
		.name = "it8613",
		.model = "IT8613E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_11MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_FIVE_FANS
		  | FEAT_FIVE_PWM | FEAT_IN7_INTERNAL | FEAT_PWM_FREQ2
		  | FEAT_AVCC3 | FEAT_NEW_TEMPMAP,
		.num_temp_limit = 6,
		.num_temp_offset = 6,
		.num_temp_map = 6,
		.peci_mask = 0x07,
	},
	[it8620] = {
		.name = "it8620",
		.model = "IT8620E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_SIX_FANS
		  | FEAT_IN7_INTERNAL | FEAT_SIX_PWM | FEAT_PWM_FREQ2
		  | FEAT_SIX_TEMP | FEAT_VIN3_5V | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8622] = {
		.name = "it8622",
		.model = "IT8622E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_FIVE_FANS | FEAT_FOUR_TEMP
		  | FEAT_FIVE_PWM | FEAT_IN7_INTERNAL | FEAT_PWM_FREQ2
		  | FEAT_AVCC3 | FEAT_VIN3_5V,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 4,
		.peci_mask = 0x0f,
		.smbus_bitmap = BIT(1) | BIT(2),
	},
	[it8625] = {
		.name = "it8625",
		.model = "IT8625E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_16BIT_FANS
		  | FEAT_AVCC3 | FEAT_NEW_TEMPMAP
		  | FEAT_11MV_ADC | FEAT_IN7_INTERNAL | FEAT_SIX_FANS
		  | FEAT_SIX_PWM | FEAT_BANK_SEL,
		.num_temp_limit = 6,
		.num_temp_offset = 6,
		.num_temp_map = 6,
		.smbus_bitmap = BIT(1) | BIT(2),
	},
	[it8628] = {
		.name = "it8628",
		.model = "IT8628E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_TEMP_PECI | FEAT_SIX_FANS
		  | FEAT_IN7_INTERNAL | FEAT_SIX_PWM | FEAT_PWM_FREQ2
		  | FEAT_SIX_TEMP | FEAT_AVCC3
		  | FEAT_FANCTL_ONOFF,
		.num_temp_limit = 6,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8655] = {
		.name = "it8655",
		.model = "IT8655E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_16BIT_FANS
		  | FEAT_AVCC3 | FEAT_NEW_TEMPMAP
		  | FEAT_10_9MV_ADC | FEAT_IN7_INTERNAL | FEAT_BANK_SEL
		  | FEAT_SIX_TEMP,
		.num_temp_limit = 6,
		.num_temp_offset = 6,
		.num_temp_map = 6,
		.smbus_bitmap = BIT(2),
	},
	[it8665] = {
		.name = "it8665",
		.model = "IT8665E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_16BIT_FANS
		  | FEAT_AVCC3 | FEAT_NEW_TEMPMAP
		  | FEAT_10_9MV_ADC | FEAT_IN7_INTERNAL | FEAT_SIX_FANS
		  | FEAT_SIX_PWM | FEAT_BANK_SEL | FEAT_SIX_TEMP,
		.num_temp_limit = 6,
		.num_temp_offset = 6,
		.num_temp_map = 6,
		.smbus_bitmap = BIT(2),
	},
	[it8686] = {
		.name = "it8686",
		.model = "IT8686E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC
		  | FEAT_16BIT_FANS | FEAT_SIX_FANS | FEAT_NEW_TEMPMAP
		  | FEAT_IN7_INTERNAL | FEAT_SIX_PWM | FEAT_PWM_FREQ2
		  | FEAT_SIX_TEMP | FEAT_BANK_SEL | FEAT_AVCC3,
		.num_temp_limit = 6,
		.num_temp_offset = 6,
		.num_temp_map = 7,
		.smbus_bitmap = BIT(1) | BIT(2),
	},
	[it8688] = {
		.name = "it8688",
		.model = "IT8688E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_SIX_FANS | FEAT_NEW_TEMPMAP
		  | FEAT_IN7_INTERNAL | FEAT_SIX_PWM | FEAT_PWM_FREQ2
		  | FEAT_SIX_TEMP | FEAT_BANK_SEL | FEAT_AVCC3 | FEAT_BRIDGE_MMIO,
		.num_temp_limit = 6,
		.num_temp_offset = 6,
		.num_temp_map = 7,
		.smbus_bitmap = BIT(1) | BIT(2),
	},
	[it8689] = {
		.name = "it8689",
		.model = "IT8689E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_SIX_FANS | FEAT_NEW_TEMPMAP
		  | FEAT_IN7_INTERNAL | FEAT_SIX_PWM | FEAT_PWM_FREQ2
		  | FEAT_SIX_TEMP | FEAT_BANK_SEL | FEAT_AVCC3 | FEAT_MMIO
		  | FEAT_10BIT_ADC,
		.num_temp_limit = 6,
		.num_temp_offset = 6,
		.num_temp_map = 7,
		.smbus_bitmap = BIT(1) | BIT(2),
	},
	[it87952] = {
		.name = "it87952",
		.model = "IT87952E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_11MV_ADC
		  | FEAT_16BIT_FANS | FEAT_TEMP_PECI
		  | FEAT_IN7_INTERNAL | FEAT_PWM_FREQ2 | FEAT_FANCTL_ONOFF
		  | FEAT_NOCONF | FEAT_MMIO_H2RAM | FEAT_H2RAM_EX_ADDR
		  | FEAT_H2RAM_DIRECT,
		.num_temp_limit = 3,
		.num_temp_offset = 3,
		.num_temp_map = 3,
		.peci_mask = 0x07,
	},
	[it8696] = {
		.name = "it8696",
		.model = "IT8696E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_SIX_FANS | FEAT_NEW_TEMPMAP
		  | FEAT_IN7_INTERNAL | FEAT_SIX_PWM | FEAT_PWM_FREQ2
		  | FEAT_SIX_TEMP | FEAT_BANK_SEL | FEAT_AVCC3 | FEAT_MMIO
		  | FEAT_10BIT_ADC,
		.num_temp_limit = 6,
		.num_temp_offset = 6,
		.num_temp_map = 7,
		.smbus_bitmap = BIT(1) | BIT(2),
	},
	[it8698] = {
		.name = "it8698",
		.model = "IT8698E",
		.features = FEAT_NEWER_AUTOPWM | FEAT_12MV_ADC | FEAT_16BIT_FANS
		  | FEAT_SIX_FANS | FEAT_NEW_TEMPMAP
		  | FEAT_IN7_INTERNAL | FEAT_SIX_PWM | FEAT_PWM_FREQ2
		  | FEAT_SIX_TEMP | FEAT_BANK_SEL | FEAT_AVCC3 | FEAT_MMIO
		  | FEAT_10BIT_ADC,
		.num_temp_limit = 6,
		.num_temp_offset = 6,
		.num_temp_map = 7,
		.smbus_bitmap = BIT(1) | BIT(2),
	},
};

#define has_16bit_fans(data)	((data)->features & FEAT_16BIT_FANS)
#define has_12mv_adc(data)	((data)->features & FEAT_12MV_ADC)
#define has_10bit_adc(data)	((data)->features & FEAT_10BIT_ADC)
#define has_10_9mv_adc(data)	((data)->features & FEAT_10_9MV_ADC)
#define has_11mv_adc(data)	((data)->features & FEAT_11MV_ADC)
#define has_newer_autopwm(data)	((data)->features & FEAT_NEWER_AUTOPWM)
#define has_old_autopwm(data)	((data)->features & FEAT_OLD_AUTOPWM)
#define has_temp_peci(data, nr)	(((data)->features & FEAT_TEMP_PECI) && \
				 ((data)->peci_mask & BIT(nr)))
#define has_temp_old_peci(data, nr) \
				(((data)->features & FEAT_TEMP_OLD_PECI) && \
				 ((data)->old_peci_mask & BIT(nr)))
#define has_fan16_config(data)	((data)->features & FEAT_FAN16_CONFIG)
#define has_four_fans(data)	((data)->features & (FEAT_FOUR_FANS | \
						     FEAT_FIVE_FANS | \
						     FEAT_SIX_FANS))
#define has_five_fans(data)	((data)->features & (FEAT_FIVE_FANS | \
						     FEAT_SIX_FANS))
#define has_six_fans(data)	((data)->features & FEAT_SIX_FANS)
#define has_vid(data)		((data)->features & FEAT_VID)
#define has_in7_internal(data)	((data)->features & FEAT_IN7_INTERNAL)
#define has_avcc3(data)		((data)->features & FEAT_AVCC3)
#define has_four_pwm(data)	((data)->features & (FEAT_FOUR_PWM | \
						     FEAT_FIVE_PWM | \
						     FEAT_SIX_PWM))
#define has_five_pwm(data)	((data)->features & (FEAT_FIVE_PWM | \
						     FEAT_SIX_PWM))
#define has_six_pwm(data)	((data)->features & FEAT_SIX_PWM)
#define has_pwm_freq2(data)	((data)->features & FEAT_PWM_FREQ2)
#define has_four_temp(data)	((data)->features & FEAT_FOUR_TEMP)
#define has_six_temp(data)	((data)->features & FEAT_SIX_TEMP)
#define has_vin3_5v(data)	((data)->features & FEAT_VIN3_5V)
#define has_noconf(data)	((data)->features & FEAT_NOCONF)
#define has_scaling(data)	((data)->features & (FEAT_12MV_ADC | \
						     FEAT_10_9MV_ADC | \
						     FEAT_11MV_ADC))
#define has_fanctl_onoff(data)	((data)->features & FEAT_FANCTL_ONOFF)
#define has_new_tempmap(data)	((data)->features & FEAT_NEW_TEMPMAP)
#define has_bank_sel(data)	((data)->features & FEAT_BANK_SEL)
#define has_mmio(data)		((data)->features & FEAT_MMIO)
#define has_bridge_mmio(data)   ((data)->features & FEAT_BRIDGE_MMIO)
#define has_h2ram_mmio(data)    ((data)->features & FEAT_MMIO_H2RAM)
#define has_h2ram_ex_addr(data) ((data)->features & FEAT_H2RAM_EX_ADDR)
#define has_h2ram_ecio(data)    ((data)->features & FEAT_ECIO_H2RAM)
#define has_h2ram_direct(data)  ((data)->features & FEAT_H2RAM_DIRECT)

struct it87_sio_data {
	enum chips type;
	u8 sioaddr;
	/* Values read from Super-I/O config space */
	u8 revision;
	u8 vid_value;
	u8 beep_pin;
	u8 internal;	/* Internal sensors can be labeled */
	bool need_in7_reroute;
	/* Features skipped based on config or DMI */
	u16 skip_in;
	u8 skip_vid;
	u8 skip_fan;
	u8 skip_pwm;
	u8 skip_temp;
	u8 smbus_bitmap;
	u8 ec_special_config;
	/* mmio/ecio configuration flags */
	bool mmio;
	bool mmio_h2ram;
	bool ecio_h2ram;
	bool mmio_bridge;
	int probe_access_error;
};

/*
 * For each registered chip, we need to keep some data in memory.
 * The structure is dynamically allocated.
 */
struct it87_data {
	const struct attribute_group *groups[9];
	enum chips type;
	u64 features;
	u8 revision;
	u8 peci_mask;
	u8 old_peci_mask;

	u8 smbus_bitmap;	/* !=0 if indexed I/O needs SMBus disabled */
	u8 saved_bank;		/* saved bank register value */
	bool use_acpi_global_lock;
	u32 acpi_global_lock_handle;
	u8 ec_special_config;	/* EC special config register restore value */
	u8 sioaddr;		/* SIO port address */

	void __iomem *mmio;	/* MMIO address if available */
	bool mmio_bridge;   /* ISA bridge MMIO without hybrid Access */
	bool mmio_h2ram;    /* ISA bridge MMIO with hybrid access */
	bool ecio_h2ram;    /* Extended ECIO ports with hybrid access. */

	/* IT879x H2RAM SmartFan state. */
	enum it87_h2ram_smartfan_gen h2ram_sf_gen;
	int g1_smartfan;	/* Cached G1 SmartFan enable byte */
	u8 h2ram_smartfan_orig;
	u8 h2ram_g2_minor;
	bool h2ram_smartfan_orig_valid;
	u8 siv_fan_count;
	u8 it57xx_version;
	u8 it57xx_fans;
	u8 h2ram_pwm_mode[IT87_H2RAM_MAX_FANS];
	bool h2ram_vector_saved[IT87_H2RAM_MAX_FANS];
	bool h2ram_manual_flat[IT87_H2RAM_MAX_FANS];
	/* Exact curve records and the private temperature byte, if used. */
	u8 h2ram_curve_saved[IT87_H2RAM_MAX_FANS][IT87_H2RAM_G3_VECTOR_SIZE];
	u8 h2ram_temp_saved[IT87_H2RAM_MAX_FANS];

	/* IT8688r2/IT8689 extra-vector enable state. */
	bool extvec_enable_saved[NUM_PWM];
	u8 extvec_saved[NUM_PWM][4];

	/*
	 * Exact pre-takeover state for conventional PWM channels.  The shared
	 * FAN_CTL/FAN_MAIN_CTRL bytes are restored one bit at a time so one fan
	 * returning to firmware control cannot disturb another fan.
	 */
	bool pwm_state_saved[NUM_PWM];
	u8 pwm_ctrl_saved[NUM_PWM];
	u8 pwm_duty_saved[NUM_PWM];
	u8 pwm_modified[NUM_PWM];
	u8 pwm_ctrl_override[NUM_PWM];
	u8 fan_ctl_saved_bits;
	u8 fan_main_ctrl_saved_bits;
	u8 fan_ctl_override_bits;
	u8 fan_main_ctrl_override_bits;

	/* Software ownership survives suspend while hardware is put back safe. */
	u8 pwm_override_mask;
	u8 pwm_override_mode[NUM_PWM];
	u8 pwm_override_duty[NUM_PWM];
	bool suspend_defaults_restored;
	struct it87_curve_image curve_pending[NUM_PWM];
	struct it87_curve_image curve_recovery[NUM_PWM];
	struct it87_curve_points curve_points[NUM_PWM];

	int (*read)(struct it87_data *, u16);
	void (*write)(struct it87_data *, u16, u8);

	const u8 *REG_FAN;
	const u8 *REG_FANX;
	const u8 *REG_FAN_MIN;
	const u8 *REG_FANX_MIN;

	const u8 *REG_PWM;

	const u8 *REG_TEMP_OFFSET;
	const u8 *REG_TEMP_LOW;
	const u8 *REG_TEMP_HIGH;

	unsigned short addr;
	struct mutex update_lock;
	bool valid;		/* true if following fields are valid */
	u64 last_updated;	/* In jiffies */

	u16 in_scaled;		/* Internal voltage sensors are scaled */
	u16 in_internal;	/* Bitfield, internal sensors (for labels) */
	u16 has_in;		/* Bitfield, voltage sensors enabled */
	u8 in[NUM_VIN][3];	/* [nr][0]=in, [1]=min, [2]=max */
	u8 in_low[NUM_VIN];	/* Two lowest bits of in, or 0 */
	bool need_in7_reroute;
	u8 has_fan;		/* Bitfield, fans enabled */
	u16 fan[NUM_FAN][2];	/* Register values, [nr][0]=fan, [1]=min */
	u8 has_temp;		/* Bitfield, temp sensors enabled */
	s8 temp[NUM_TEMP][4];	/* [nr][0]=temp, [1]=min, [2]=max, [3]=offset */
	u8 num_temp_limit;	/* Number of temperature limit registers */
	u8 num_temp_offset;	/* Number of temperature offset registers */
	u8 temp_src[4];		/* Up to 4 temperature source registers */
	u8 sensor;		/* Register value (IT87_REG_TEMP_ENABLE) */
	u8 extra;		/* Register value (IT87_REG_TEMP_EXTRA) */
	u8 fan_div[NUM_FAN_DIV];/* Register encoding, shifted right */
	bool has_vid;		/* True if VID supported */
	u8 vid;			/* Register encoding, combined */
	u8 vrm;
	u32 alarms;		/* Register encoding, combined */
	bool has_beep;		/* true if beep supported */
	u8 beeps;		/* Register encoding */
	u8 fan_main_ctrl;	/* Register value */
	u8 fan_ctl;		/* Register value */

	/*
	 * The following 3 arrays correspond to the same registers up to
	 * the IT8720F. The meaning of bits 6-0 depends on the value of bit
	 * 7, and we want to preserve settings on mode changes, so we have
	 * to track all values separately.
	 * Starting with the IT8721F, the manual PWM duty cycles are stored
	 * in separate registers (8-bit values), so the separate tracking
	 * is no longer needed, but it is still done to keep the driver
	 * simple.
	 */
	u8 has_pwm;		/* Bitfield, pwm control enabled */
	u8 pwm_ctrl[NUM_PWM];	/* Register value */
	u8 pwm_duty[NUM_PWM];	/* Manual PWM value set by user */
	u8 pwm_temp_map[NUM_PWM];/* PWM to temp. chan. mapping (bits 1-0) */
	u8 pwm_temp_map_mask;	/* 0x03 for old, 0x07 for new temp map */
	u8 pwm_temp_map_shift;	/* 0 for old, 3 for new temp map */
	u8 pwm_num_temp_map;	/* from config data, 3..7 depending on chip */

	/* Automatic fan speed control registers */
	u8 auto_pwm[NUM_AUTO_PWM][4];	/* [nr][3] is hard-coded */
	s8 auto_temp[NUM_AUTO_PWM][5];	/* [nr][0] is point1_temp_hyst */

	/* Gigabyte IT879x VIN3 noise meter state. */
	bool has_noise;
	bool noise_pin_saved;
	u8 noise_pin_reg;
};

struct gigabyte_smi_regs {
	u64 rax;
	u64 rbx;
	u64 rcx;
	u64 rdx;
	u64 rsi;
	u64 rdi;
};

static DEFINE_MUTEX(gigabyte_smi_lock);

static u64 gigabyte_siv;
static u64 gigabyte_lid;
static bool gigabyte_siv_valid;
static bool gigabyte_lid_valid;
static bool gigabyte_dmi_valid;
static struct class *gigabyte_class;
static struct device *gigabyte_dev;

static const struct dmi_system_id gigabyte_dmi_table[] = {
	{
		.matches = {
			DMI_MATCH(DMI_BOARD_VENDOR,
				  "Gigabyte Technology Co., Ltd."),
		},
	},
	{ }
};

/* Parsed SIV description */
struct gbw_siv_info {
	u32 siv;          /* raw 32-bit SIV (low 32 bits) */
	u8  platform;     /* bits 31:28 */
	u8  special;      /* bits 27:24 */
	u8  fan_count;    /* bits 20:16 */
	u8  temp_count;   /* bits 12:8  */
	u8  volt_count;   /* bits 4:0   */
	bool supported;   /* platform != 0 and siv != 0 */
};

static int gigabyte_smi_call(struct gigabyte_smi_regs *regs)
{
	unsigned long flags;
	u64 cmd;
	u64 status;

	if (!regs)
		return -EINVAL;

	cmd = regs->rax;

	mutex_lock(&gigabyte_smi_lock);
	preempt_disable();
	local_irq_save(flags);

	asm volatile(
		"outb %%al, %%dx\n\t"
		"outb %%al, $0xeb\n\t"
		"outb %%al, $0xeb\n\t"
		: "+a"(regs->rax), "+b"(regs->rbx), "+c"(regs->rcx),
		  "+d"(regs->rdx), "+S"(regs->rsi), "+D"(regs->rdi)
		:
		: "memory"
	);

	local_irq_restore(flags);
	preempt_enable();
	status = regs->rax;
	mutex_unlock(&gigabyte_smi_lock);

	if (status != 0) {
		pr_err("Gigabyte SMI call failed, cmd=0x%04llX status=0x%016llX\n",
		       cmd & 0xffffULL, status);
		return -EIO;
	}

	return 0;
}

static int gigabyte_read_id(u16 cmd, u64 *id)
{
	struct gigabyte_smi_regs regs = {
		.rax = cmd,
		.rdx = GIGABYTE_SMI_PORT,
	};
	int ret;

	if (!id)
		return -EINVAL;

	ret = gigabyte_smi_call(&regs);
	if (ret)
		return ret;

	*id = regs.rbx;
	return 0;
}

static int gbw_siv(u32 *siv)
{
	if (!siv)
		return -EINVAL;
	if (!gigabyte_siv_valid)
		return -ENODEV;

	*siv = (u32)gigabyte_siv;
	return 0;
}

/* Parse low 32-bit SIV into fields */
static int gbw_parse_siv(u32 siv, struct gbw_siv_info *out)
{
	if (!out)
		return -EINVAL;

	memset(out, 0, sizeof(*out));
	out->siv = siv;
	if (siv == 0)
		return -ENODEV;

	out->platform = (siv >> 28) & 0xF;
	if (out->platform == 0)
		return -ENODEV;

	out->special    = (siv >> 24) & 0xF;
	out->fan_count  = (siv >> 16) & 0x1F;
	out->temp_count = (siv >>  8) & 0x1F;
	out->volt_count =  siv         & 0x1F;
	out->supported  = true;
	return 0;
}

/* Read the cached SIV and parse it. */
static int gbw_read_siv_info(struct gbw_siv_info *out)
{
	u32 siv;
	int ret = gbw_siv(&siv);
	if (ret)
		return ret;
	return gbw_parse_siv(siv, out);
}

/*
 * All Gigabyte-specific MMIO bridge, H2RAM and firmware-control workarounds
 * require both a Gigabyte DMI match and a successfully read, parseable SIV.
 * Native IT87 MMIO support is intentionally not covered by this predicate.
 */
static bool gigabyte_platform_valid(void)
{
	struct gbw_siv_info info;

	return gigabyte_dmi_valid && !gbw_read_siv_info(&info) && info.supported;
}

/*
 * Gigabyte board-placement data explicitly marks the SIVs below as having
 * one "Noise Level" input routed through IT879x VIN3. Keep the AMD and Intel
 * sets separate because some numeric SIVs occur in both vendor families.
 */
static bool gigabyte_noise_siv_supported(u32 siv)
{
	if (boot_cpu_data.x86_vendor == X86_VENDOR_AMD) {
		switch (siv) {
		case 0x4308090b:
		case 0x4208090b:
		case 0x4108090b:
		case 0x4008090a:
		case 0x6108090b:
		case 0x800a090a:
		case 0x8108090a:
		case 0x5108090b:
		case 0x5208090b:
		case 0x5308090a:
		case 0x9a0a0908:
		case 0x9a0b0908:
		case 0x910a0909:
		case 0x900a0909:
		case 0x90090909:
		case 0x90080909:
		case 0xa00c090a:
		case 0xa00c0908:
		case 0xa00b090a:
		case 0xa00a090a:
		case 0xa10a090a:
		case 0xa20a090a:
		case 0xa00a0908:
		case 0xa008090a:
		case 0xa108090a:
		case 0xa208090a:
		case 0xa308090a:
		case 0xa0080908:
		case 0xa3080908:
			return true;
		default:
			return false;
		}
	}

	if (boot_cpu_data.x86_vendor == X86_VENDOR_INTEL) {
		switch (siv) {
		case 0x5008090a:
		case 0x5108090a:
		case 0x6108090a:
		case 0x6208090b:
		case 0x6508090b:
		case 0x710a090a:
		case 0x710a090b:
		case 0x720a090b:
		case 0x730a090b:
		case 0x7108090b:
		case 0x7208090b:
		case 0x7308090b:
		case 0x7106090b:
		case 0x800a0909:
		case 0x800a090a:
		case 0x810a090a:
		case 0x8008090a:
		case 0x8108090a:
		case 0x8008090b:
		case 0x900a0909:
		case 0x910a090a:
		case 0x900a090a:
		case 0x9108090a:
		case 0x9008090a:
		case 0x9008090b:
		case 0xa00b090b:
		case 0xa00a090b:
		case 0xa10a090b:
		case 0xa009090b:
		case 0xa008090b:
		case 0xa108090b:
		case 0xa00a080b:
			return true;
		default:
			return false;
		}
	}

	return false;
}

static bool it87_gigabyte_noise_supported(const struct it87_data *data)
{
	u32 siv;

	/* Reject unsupported boards before any noise-specific Super I/O work. */
	if (!gigabyte_dmi_valid || !gigabyte_siv_valid)
		return false;

	siv = (u32)gigabyte_siv;
	if (!gigabyte_noise_siv_supported(siv))
		return false;

	if (data->sioaddr != REG_4E)
		return false;

	switch (data->type) {
	case it8790:
	case it8792:
	case it87952:
		return true;
	default:
		return false;
	}
}

static int it87_configure_gigabyte_noise_input(struct it87_data *data)
{
	u8 reg;
	int err;

	if (!data->has_noise)
		return 0;

	err = superio_enter(data->sioaddr, has_noconf(data));
	if (err)
		return err;

	superio_select(data->sioaddr, GPIO);
	reg = superio_inb(data->sioaddr, IT87_SIO_PINX2_REG);

	if (!data->noise_pin_saved) {
		data->noise_pin_reg = reg;
		data->noise_pin_saved = true;
	}

	/* Clear bit 0: VIN3 external-voltage input, matching the vendor meter. */
	if (reg & IT87_GIGABYTE_NOISE_INTERNAL_BIT)
		superio_outb(data->sioaddr, IT87_SIO_PINX2_REG,
			     reg & ~IT87_GIGABYTE_NOISE_INTERNAL_BIT);

	superio_exit(data->sioaddr, has_noconf(data));
	return 0;
}

static int it87_restore_gigabyte_noise_input(struct it87_data *data)
{
	u8 reg, restored;
	int err;

	if (!data->noise_pin_saved)
		return 0;

	err = superio_enter(data->sioaddr, has_noconf(data));
	if (err)
		return err;

	superio_select(data->sioaddr, GPIO);
	reg = superio_inb(data->sioaddr, IT87_SIO_PINX2_REG);
	restored = (reg & ~IT87_GIGABYTE_NOISE_INTERNAL_BIT) |
		   (data->noise_pin_reg & IT87_GIGABYTE_NOISE_INTERNAL_BIT);

	if (restored != reg)
		superio_outb(data->sioaddr, IT87_SIO_PINX2_REG, restored);

	superio_exit(data->sioaddr, has_noconf(data));
	data->noise_pin_saved = false;
	return 0;
}

/* Convenience getters for individual SIV fields */
static int gbw_siv_platform_id(u8 *platform)
{
	struct gbw_siv_info info;
	int ret = gbw_read_siv_info(&info);
	if (ret)
		return ret;
	*platform = info.platform;
	return 0;
}

static int gbw_siv_fan_count(u8 *count)
{
	struct gbw_siv_info info;
	int ret = gbw_read_siv_info(&info);
	if (ret)
		return ret;
	*count = info.fan_count;
	return 0;
}

#ifdef IT87_FUTURE_USE
static int gbw_siv_temp_count(u8 *count)
{
	struct gbw_siv_info info;
	int ret = gbw_read_siv_info(&info);
	if (ret)
		return ret;
	*count = info.temp_count;
	return 0;
}
#endif

#ifdef IT87_FUTURE_USE
static int gbw_siv_volt_count(u8 *count)
{
	struct gbw_siv_info info;
	int ret = gbw_read_siv_info(&info);
	if (ret)
		return ret;
	*count = info.volt_count;
	return 0;
}
#endif
/* End of Gigabyte SIV/LID retrieval routines */

/* Board specific settings from DMI matching */
struct it87_dmi_data {
	u8 skip_pwm;		/* pwm channels to skip for this board  */
	u16 unused_hwm_port;	/* audited unused HWM index/data pair */
};

/* Global for results from DMI matching, if needed */
static struct it87_dmi_data *dmi_data;

/* MMIO PCI to ISA Bridge management struct */
struct it87_h2ram_handle
{
	struct pci_dev *bridge;
	bool            is_amd;
	bool            is_intel;
	bool            intel_espi;
	u8  		    intel_isabridge_type; /* General/z390/skylake */
	/* Saved dwords we modify (captured once, restored in quiesce/release) */
	u32 or48, or60, or6c;     	/* AMD: 0x48 MMIO port enable, 0x60 range, 0x6C ROM range 2 */
	u32 ord8, or98;          	/* Intel: 0xD8 Bridge enable address, 0x98 MMIO Base address */
	u32 hidden_orig_0x44; 	/* Original mirror D8 at hidden_base+0x44 */
	u32 hidden_orig_0x40; 	/* Original mirror 98 at hidden_base+0x40 */
	bool saved;				/* original PCI bridge registers are valid */
	bool hidden_saved;		/* original Intel hidden mirror is valid */
	bool hidden_fallback;

	/* Per-slot requested windows (idx 0=2E, 1=4E), 64KiB aligned */
	u32 base[2];
	/* AMD per slot precalculated registers */
	u32 r48[2];
	u32 r60[2];
	u32 r6c[2];
	/* Intel per slot precalculated registers */
	u32 rd8[2];
	u32 r98[2];
	bool have[2];
	bool switch_mmio[2];

	u32 hidden_base;   		/* hidden base address for z390/skylake bridges */
	bool hidden_ready;       /* hidden window ready/available */
	/* 0: no active slot; 1: 2E; 2: 4E */
	u8 current_slot;
	u8 suspended_slots;
};

/* Global MMIO bridge state tracking */
static struct it87_h2ram_handle it87_h2_global;
static bool                    it87_h2_global_ready;
/* Only call it87_h2_global_init() once from sm_it87_init() */
static bool                    it87_h2_global_inited;

/*
 * Intel ISA bridge types:
 * - Z390 bridge when Gigabyte platform id (SIV) == 4 or 6
 * - Else Skylake ISA bridge for Intel Skylake/Kaby/Coffee families
 * - Else generic Intel ISA bridge
 */
enum it87_isabridge_type {
	IT87_ISA_UNKNOWN       = 0,
	IT87_ISA_INTEL_GENERIC = 1,
	IT87_ISA_INTEL_SKYLAKE = 2,
	IT87_ISA_INTEL_Z390    = 3,
};

/* ==== BEGIN: Global H2RAM / ISA-bridge MMIO manager and hybrid accessors ==== */

/* checks for compatible skylake bridges */
static bool cpu_is_skl_kbl_cfl_family(void)
{
	const struct cpuinfo_x86 *c = &boot_cpu_data;

	if (c->x86_vendor != X86_VENDOR_INTEL) {
		return false;
	}

	if (c->x86 != 6) {
		return false;
	}

	switch (c->x86_model) {
	case INTEL_SKYLAKE_L_MODEL:
	case INTEL_SKYLAKE_MODEL:
	case INTEL_SKYLAKE_X_MODEL:    /* 0x55 bucket */
	case INTEL_KABYLAKE_L_MODEL:   /* includes Coffee Lake client buckets */
	case INTEL_KABYLAKE_MODEL:     /* includes Coffee Lake client buckets */
		return true;

	default:
		return false;
	}
}

/* Detect platform and compute/capture hidden base and
 * originals, unlocking E1=0x10 as needed. Caches kind and base into
 * 'h'. PCR discovery is optional unless the selected bridge requires it. */
static int it87_intel_init_hidden(struct it87_h2ram_handle *h,
				  bool switch_mmio)
{
	struct pci_bus *bus;
	unsigned int pch_f1 = PCI_DEVFN(0x1f, 1);
	u32 bar0 = 0;
	u8 e1 = 0;
	bool e1_changed = false;
	int ret = 0;
	u32 hidden_ofs = 0;
	u8 platform = 0;
	int siv_ret;

	if (!h)
		return -EINVAL;

	h->hidden_ready = false;
	h->hidden_base = 0;
	h->hidden_fallback = false;

	/* Switched MMIO uses the P2SB DMI PCR port.  The legacy
	 * shared-memory path uses the platform-selected PCR port. */
	siv_ret = gbw_siv_platform_id(&platform);
	if (siv_ret == 0 && (platform == 4 || platform == 6))
		h->intel_isabridge_type = IT87_ISA_INTEL_Z390;
	else if (cpu_is_skl_kbl_cfl_family())
		h->intel_isabridge_type = IT87_ISA_INTEL_SKYLAKE;
	else
		h->intel_isabridge_type = IT87_ISA_INTEL_GENERIC;

	if (switch_mmio)
		hidden_ofs = IT87_HIDDEN_OFS_SKYLAKE;
	else if (h->intel_isabridge_type == IT87_ISA_INTEL_Z390)
		hidden_ofs = IT87_HIDDEN_OFS_Z390;
	else if (h->intel_isabridge_type == IT87_ISA_INTEL_SKYLAKE)
		hidden_ofs = IT87_HIDDEN_OFS_SKYLAKE;
	else
		return 0;

	/*
	 * Address P2SB through the root bus config-space operations.  P2SB is
	 * normally hidden before PCI enumeration, so looking it up as a normal
	 * pci_dev would fail even though its configuration space still responds.
	 */
	bus = pci_find_bus(0, 0);
	if (!bus)
		goto fallback;

	/* Prevent PCI enumeration while P2SB is temporarily visible. */
	pci_lock_rescan_remove();
	/* Save the function-hide control so visibility can be restored exactly. */
	ret = pci_bus_read_config_byte(bus, pch_f1, 0xE1, &e1);
	if (ret) {
		pci_unlock_rescan_remove();
		goto fallback;
	}
	if (e1 != 0x10) {
		/* Clear the hide state while retaining the required control bits. */
		ret = pci_bus_write_config_byte(bus, pch_f1, 0xE1, 0x10);
		if (ret) {
			pci_unlock_rescan_remove();
			return -EIO;
		}
		usleep_range(1000, 2000);
		e1_changed = true;
	}

	/* BAR0 supplies the base of the PCH private sideband register aperture. */
	ret = pci_bus_read_config_dword(bus, pch_f1, 0x10, &bar0);
	if (ret) {
		ret = -EIO;
		goto restore_e1;
	}
	if (!bar0 || bar0 == 0xFFFFFFFFu) {
		if (h->intel_isabridge_type == IT87_ISA_INTEL_Z390) {
			h->hidden_base = IT87_HIDDEN_BASE_Z390_FALLBACK;
			h->hidden_ready = true;
			h->hidden_fallback = true;
			goto restore_e1;
		}
		ret = switch_mmio &&
		      h->intel_isabridge_type == IT87_ISA_INTEL_GENERIC ?
		      0 : -ENODEV;
		goto restore_e1;
	}
	if (bar0 & PCI_BASE_ADDRESS_SPACE_IO) {
		ret = -EINVAL;
		goto restore_e1;
	}
	if ((bar0 & PCI_BASE_ADDRESS_MEM_TYPE_MASK) ==
	    PCI_BASE_ADDRESS_MEM_TYPE_64) {
		u32 bar1;

		ret = pci_bus_read_config_dword(bus, pch_f1,
						PCI_BASE_ADDRESS_1, &bar1);
		if (ret) {
			ret = -EIO;
			goto restore_e1;
		}
		if (bar1) {
			ret = -ERANGE;
			goto restore_e1;
		}
	} else if ((bar0 & PCI_BASE_ADDRESS_MEM_TYPE_MASK) !=
		   PCI_BASE_ADDRESS_MEM_TYPE_32) {
		ret = -EINVAL;
		goto restore_e1;
	}
	/* Add the generation-specific DMI PCR port and register-block offset. */
	h->hidden_base = (bar0 & 0xFF000000u) + hidden_ofs;
	h->hidden_ready = true;

restore_e1:
	/* Return P2SB to the exact visibility state observed on entry. */
	if (e1_changed) {
		if (pci_bus_write_config_byte(bus, pch_f1, 0xE1, e1)) {
			h->hidden_base = 0;
			h->hidden_ready = false;
			ret = -EIO;
		} else {
			usleep_range(1000, 2000);
		}
	}
	pci_unlock_rescan_remove();
	return ret;

fallback:
	/* Only use the fixed fallback where the platform identifies that port. */
	if (h->intel_isabridge_type == IT87_ISA_INTEL_Z390) {
		h->hidden_base = IT87_HIDDEN_BASE_Z390_FALLBACK;
		h->hidden_ready = true;
		h->hidden_fallback = true;
		return 0;
	}
	return switch_mmio &&
	       h->intel_isabridge_type == IT87_ISA_INTEL_GENERIC ?
	       0 : -ENODEV;
}

/* ----- Intel BIOS Data/Feature mask helpers ----- */

static u16 _intel_bios_mask_for_data_space(u32 base)
{
	if ((base & ~0xFFFFF) == 0xFF400000) return 0x0001;
	if ((base & ~0xFFFFF) == 0xFF500000) return 0x0002;
	if ((base & ~0xFFFFF) == 0xFF600000) return 0x0004;
	if ((base & ~0xFFFFF) == 0xFF700000) return 0x0008;
	if ((base & ~0xFFFF)  == 0x000E0000) return 0x0040;
	if ((base & ~0xFFFF)  == 0x000F0000) return 0x0080;
	if ((base & ~0x7FFFF) == 0xFFC00000) return 0x0100;
	if ((base & ~0x7FFFF) == 0xFFC80000) return 0x0200;
	if ((base & ~0x7FFFF) == 0xFFD00000) return 0x0400;
	if ((base & ~0x7FFFF) == 0xFFD80000) return 0x0800;
	if ((base & ~0x7FFFF) == 0xFFE00000) return 0x1000;
	if ((base & ~0x7FFFF) == 0xFFE80000) return 0x2000;
	if ((base & ~0x7FFFF) == 0xFFF00000) return 0x4000;
	if ((base & ~0x7FFFF) == 0xFFF80000) return 0x8000;
	return 0;
}

static u16 _intel_bios_mask_for_feat_space(u32 base)
{
	if ((base & ~0xFFFFF) == 0xFF000000) return 0x0001;
	if ((base & ~0xFFFFF) == 0xFF100000) return 0x0002;
	if ((base & ~0xFFFFF) == 0xFF200000) return 0x0004;
	if ((base & ~0xFFFFF) == 0xFF300000) return 0x0008;
	if ((base & ~0x7FFFF) == 0xFF800000) return 0x0100;
	if ((base & ~0x7FFFF) == 0xFF880000) return 0x0200;
	if ((base & ~0x7FFFF) == 0xFF900000) return 0x0400;
	if ((base & ~0x7FFFF) == 0xFF980000) return 0x0800;
	if ((base & ~0x7FFFF) == 0xFFA00000) return 0x1000;
	if ((base & ~0x7FFFF) == 0xFFA80000) return 0x2000;
	if ((base & ~0x7FFFF) == 0xFFB00000) return 0x4000;
	if ((base & ~0x7FFFF) == 0xFFB80000) return 0x8000;
	return 0;
}

static u16 it87_intel_slot_mask(int idx, u32 base)
{
	u16 mask;

	if (!idx)
		return BIT(0);
	mask = _intel_bios_mask_for_data_space(base);
	if (!mask)
		mask = _intel_bios_mask_for_feat_space(base);
	return mask;
}

/* The generic memory window uses D8 bit 0 set.  BIOS decode windows
 * use their selected active-low bit, including when addressed by 2E. */
static bool it87_intel_primary_generic(u32 base)
{
	return !_intel_bios_mask_for_data_space(base) &&
	       !_intel_bios_mask_for_feat_space(base);
}

static u32 it87_intel_active_mask(const struct it87_h2ram_handle *h,
				  int idx)
{
	if (!h->switch_mmio[idx])
		return BIT(0);
	return it87_intel_slot_mask(idx, h->base[idx]);
}

static u32 it87_intel_owned_decode_mask(const struct it87_h2ram_handle *h)
{
	u32 mask = 0;

	if (h->have[0])
		mask |= it87_intel_active_mask(h, 0);
	if (h->have[1])
		mask |= it87_intel_active_mask(h, 1);
	return mask;
}

/* ----- internal save/restore of original bridge state ----- */

static int _save_regs(struct it87_h2ram_handle *h)
{
	int ret;
	u16 v;

	if (!h || !h->bridge)
		return -EINVAL;
	if (h->saved)
		return 0;

	v = h->bridge->vendor;
	if (v == IT87_H2_VENDOR_AMD) {
		ret = pci_reg_read(h->bridge, 0x48, &h->or48);
		if (ret)
			return ret;
		ret = pci_reg_read(h->bridge, 0x60, &h->or60);
		if (ret)
			return ret;
		ret = pci_reg_read(h->bridge, 0x6C, &h->or6c);
		if (ret)
			return ret;
	} else if (v == IT87_H2_VENDOR_INTEL) {
		ret = pci_reg_read(h->bridge, 0xD8, &h->ord8);
		if (ret)
			return ret;
		ret = pci_reg_read(h->bridge, 0x98, &h->or98);
		if (ret)
			return ret;
	} else {
		return -ENODEV;
	}

	h->saved = true;
	return 0;
}


/* A single PCR snapshot follows the currently selected bridge window. */
static int it87_intel_restore_hidden(struct it87_h2ram_handle *h)
{
	void __iomem *hb;
	u32 current40, current44, value40, value44, changed, mask;
	int ret = 0;

	if (!h->hidden_saved)
		return 0;

	hb = ioremap(h->hidden_base, 0x200);
	if (!hb)
		return -ENOMEM;

	current40 = readl(hb + 0x40);
	current44 = readl(hb + 0x44);
	if (current40 == U32_MAX && current44 == U32_MAX) {
		iounmap(hb);
		return -EIO;
	}

	mask = it87_intel_owned_decode_mask(h);
	value40 = h->hidden_orig_0x40;
	value44 = h->hidden_orig_0x44;
	if (h->current_slot) {
		int idx = h->current_slot - 1;

		changed = (current40 ^ h->r98[idx]) & ~0xffff0001u;
		value40 = (value40 & ~changed) | (current40 & changed);
		changed = (current44 ^ h->rd8[idx]) & ~mask;
		value44 = (value44 & ~changed) | (current44 & changed);
	}
	/* Both APIs own only their selected decode mask. */
	value44 = (current44 & ~mask) | (value44 & mask);

	writel(value40, hb + 0x40);
	writel(value44, hb + 0x44);
	if (readl(hb + 0x40) != value40 ||
	    readl(hb + 0x44) != value44)
		ret = -EIO;
	iounmap(hb);
	if (!ret)
		h->hidden_saved = false;
	return ret;
}

static int _restore_regs(struct it87_h2ram_handle *h);

static int it87_intel_select_hidden(struct it87_h2ram_handle *h, int idx)
{
	u32 offset, base;
	int ret;

	if (!h->hidden_ready || h->hidden_fallback)
		return 0;

	offset = h->switch_mmio[idx] ||
		 h->intel_isabridge_type == IT87_ISA_INTEL_SKYLAKE ?
		 IT87_HIDDEN_OFS_SKYLAKE : IT87_HIDDEN_OFS_Z390;
	base = (h->hidden_base & 0xFF000000u) + offset;
	if (base == h->hidden_base)
		return 0;

	if (h->hidden_saved && h->current_slot &&
	    h->switch_mmio[h->current_slot - 1])
		ret = _restore_regs(h);
	else
		ret = it87_intel_restore_hidden(h);
	if (ret)
		return ret;
	h->hidden_base = base;
	h->current_slot = 0;
	return 0;
}

static int _restore_regs(struct it87_h2ram_handle *h)
{
	int ret, err = 0;
	u32 value, target, verify, mask;
	u16 v;

	if (!h || !h->bridge || !h->saved)
		return 0;

	v = h->bridge->vendor;
	if (v == IT87_H2_VENDOR_AMD) {
		ret = pci_reg_read(h->bridge, 0x48, &value);
		if (!ret)
			ret = pci_reg_write(h->bridge, 0x48,
				(value & ~BIT(5)) | (h->or48 & BIT(5)));
		if (ret) {
			pr_warn("failed to restore AMD bridge register 0x48: %d\n", ret);
			err = ret;
		}
		ret = pci_reg_write(h->bridge, 0x60, h->or60);
		if (ret) {
			pr_warn("failed to restore AMD bridge register 0x60: %d\n", ret);
			if (!err)
				err = ret;
		}
		ret = pci_reg_write(h->bridge, 0x6C, h->or6c);
		if (ret) {
			pr_warn("failed to restore AMD bridge register 0x6c: %d\n", ret);
			if (!err)
				err = ret;
		}
	} else if (v == IT87_H2_VENDOR_INTEL) {
		mask = it87_intel_owned_decode_mask(h);
		ret = it87_intel_restore_hidden(h);
		if (ret) {
			pr_warn("failed to restore Intel PCR: %d\n", ret);
			err = ret;
		}
		ret = pci_reg_read(h->bridge, 0xD8, &value);
		if (!ret) {
			target = (value & ~mask) | (h->ord8 & mask);
			ret = pci_reg_write(h->bridge, 0xD8, target);
			if (!ret) {
				ret = pci_reg_read(h->bridge, 0xD8, &verify);
				if (!ret && ((verify ^ target) & mask))
					ret = -EIO;
			}
		}
		if (ret) {
			pr_warn("failed to restore/verify Intel PCI 0xd8: %d\n", ret);
			if (!err)
				err = ret;
		}
		ret = pci_reg_read(h->bridge, 0x98, &value);
		if (!ret) {
			target = (value & ~0xffff0001u) |
				 (h->or98 & 0xffff0001u);
			ret = pci_reg_write(h->bridge, 0x98, target);
			if (!ret) {
				ret = pci_reg_read(h->bridge, 0x98, &verify);
				if (!ret && ((verify ^ target) & 0xffff0001u))
					ret = -EIO;
			}
		}
		if (ret) {
			pr_warn("failed to restore/verify Intel PCI 0x98: %d\n", ret);
			if (!err)
				err = ret;
		}

	}

	if (!err)
		h->current_slot = 0;
	return err > 0 ? -EIO : err;
}


/* ----- discrete per-slot programming ----- */

/* AMD:
 *  slot 0 (2E): START=(base>>16)&0xFF00; END=START+1;
 *               0x60=(END<<16)|START
 *               0x6C=0xFFFFFF00
 *               0x48: set bit5
 *  slot 1 (4E): START=(base>>16)&0xFFFF; END=START+1;
 *               0x60=(END<<16)|START
 *               0x6C=(0xFFFF0000 | END)
 *               0x48: set bit5
 */
static int _amd_enable_slot(struct it87_h2ram_handle *h, int idx)
{
	int ret;

	if (!h || !h->bridge)
		return -ENODEV;
	if (idx < 0 || idx > 1 || !h->have[idx])
		return -EINVAL;

	ret = pci_reg_read(h->bridge, 0x48, &h->r48[idx]);
	if (ret)
		return ret;
	h->r48[idx] |= BIT(5);
	ret = pci_reg_write(h->bridge, 0x60, h->r60[idx]);
	if (ret)
		goto rollback;
	ret = pci_reg_write(h->bridge, 0x6C, h->r6c[idx]);
	if (ret)
		goto rollback;
	ret = pci_reg_write(h->bridge, 0x48, h->r48[idx]);
	if (ret)
		goto rollback;

	h->current_slot = idx + 1;
	return 0;

rollback:
	_restore_regs(h);
	return ret;
}


/* Intel:
 *  0x98: generic memory range (START<<16)|1
 *  0xD8: generic range uses bit0 set; BIOS decode windows select their
 *        address-derived active-low bit.  Legacy H2RAM preserves PCI 0x98.
 */
static int _intel_enable_slot(struct it87_h2ram_handle *h, int idx)
{
	void __iomem *hb = NULL;
	u32 verify, value40 = 0, value44 = 0, target44;
	u32 mask = it87_intel_owned_decode_mask(h);
	int ret;

	if (!h || !h->bridge)
		return -ENODEV;
	if (idx < 0 || idx > 1 || !h->have[idx])
		return -EINVAL;

	if (h->hidden_ready) {
		hb = ioremap(h->hidden_base, 0x200);
		if (!hb)
			return -ENOMEM;
		value40 = readl(hb + 0x40);
		value44 = readl(hb + 0x44);
		if (value40 == U32_MAX && value44 == U32_MAX) {
			ret = -EIO;
			goto unmap;
		}
		if (!h->hidden_saved) {
			h->hidden_orig_0x40 = value40;
			h->hidden_orig_0x44 = value44;
			h->hidden_saved = true;
		}
	}

	/* This is the transport to use if an intervening write fails. */
	h->current_slot = idx + 1;
	if (h->hidden_ready) {
		/* Retain the original bridge's PCR-first update order;
		 * preserve all decode bits outside our selected masks. */
		target44 = (value44 & ~mask) | (h->rd8[idx] & mask);
		writel(h->r98[idx], hb + 0x40);
		writel(target44, hb + 0x44);
	}

	ret = pci_reg_write(h->bridge, 0xD8, h->rd8[idx]);
	if (ret)
		goto rollback;
	ret = pci_reg_write(h->bridge, 0x98, h->r98[idx]);
	if (ret)
		goto rollback;

	if (h->hidden_ready) {
		value40 = readl(hb + 0x40);
		value44 = readl(hb + 0x44);
		if (value40 != h->r98[idx] ||
		    ((value44 ^ h->rd8[idx]) & mask)) {
			ret = -EIO;
			goto rollback;
		}
	}
	ret = pci_reg_read(h->bridge, 0xD8, &verify);
	if (ret || ((verify ^ h->rd8[idx]) & mask)) {
		ret = ret ? ret : -EIO;
		goto rollback;
	}
	ret = pci_reg_read(h->bridge, 0x98, &verify);
	if (ret || ((verify ^ h->r98[idx]) & 0xffff0001u)) {
		ret = ret ? ret : -EIO;
		goto rollback;
	}
	if (hb)
		iounmap(hb);
	return 0;

rollback:
	if (hb)
		iounmap(hb);
	if (_restore_regs(h))
		pr_warn("Intel bridge rollback failed after activation error %d\n", ret);
	return ret;
unmap:
	iounmap(hb);
	return ret;
}


static int _enable_slot(struct it87_h2ram_handle *h, int idx)
{
	u16 v;

	if (!h || !h->bridge)return -ENODEV;
	v = h->bridge->vendor;
	if (v==IT87_H2_VENDOR_AMD)return 	_amd_enable_slot(h, idx);
	if (v==IT87_H2_VENDOR_INTEL)return 	_intel_enable_slot(h, idx);
	return -ENODEV;
}

/* ----- compact internal API (per-bridge handle) ----- */

static int it87_h2_init(struct it87_h2ram_handle *h)
{
	struct pci_dev *pdev;
	unsigned int devfn;
	u16 vendor;
	int ret;

	if (!h)
		return -EINVAL;

	memset(h, 0, sizeof(*h));

	switch (boot_cpu_data.x86_vendor) {
	case X86_VENDOR_INTEL:
		vendor = IT87_H2_VENDOR_INTEL;
		devfn = PCI_DEVFN(0x1f, 0);
		break;
	case X86_VENDOR_AMD:
		vendor = IT87_H2_VENDOR_AMD;
		devfn = PCI_DEVFN(0x14, 3);
		break;
	default:
		return -ENODEV;
	}

	pdev = pci_get_domain_bus_and_slot(0, 0, devfn);
	if (!pdev)
		return -ENODEV;
	if (pdev->vendor != vendor) {
		pci_dev_put(pdev);
		return -ENODEV;
	}

	h->bridge = pdev;
	ret = pci_enable_device(h->bridge);
	if (ret)
		goto err_put_bridge;

	h->is_amd = h->bridge->vendor == IT87_H2_VENDOR_AMD;
	h->is_intel = h->bridge->vendor == IT87_H2_VENDOR_INTEL;

	if (h->is_intel) {
		u32 interface;

		/* D31:F0 0xdc bit 2 selects eSPI instead of LPC. */
		if (!pci_reg_read(h->bridge, 0xdc, &interface))
			h->intel_espi = !!(interface & BIT(2));

	}

	ret = _save_regs(h);
	if (ret)
		goto err_disable_bridge;

	return 0;

err_disable_bridge:
	pci_disable_device(h->bridge);
err_put_bridge:
	pci_dev_put(h->bridge);
	h->bridge = NULL;
	return ret;
}

/* Set up MMIO bridge register values */
static int it87_h2_set_slot(struct it87_h2ram_handle *h, int idx, u64 mmio_base,
			    bool switch_mmio)
{
	u32 base32;
	u16 mask;
	int ret;

	if (!h || !h->bridge)return -ENODEV;
	if (idx<0 || idx>1)return -EINVAL;
	if (mmio_base==0)return -EINVAL;
	if (mmio_base > 0xFFFFFFFFull)return -ERANGE;

	if (h->is_intel) {
		/* One bridge API applies to a discovered controller configuration.
		 * A mixed API would require independent PCR baselines; reject it
		 * rather than using a snapshot from the wrong register block. */
		if (h->have[idx ^ 1] &&
		    h->switch_mmio[idx ^ 1] != switch_mmio)
			return -EOPNOTSUPP;
		if (!h->have[0] && !h->have[1] && !h->hidden_ready) {
			ret = it87_intel_init_hidden(h, switch_mmio);
			if (ret)
				return ret;
		}
	}

	/* The bridge window is encoded at 64 KiB granularity. */
	base32 = (u32)mmio_base;
	base32 &= ~0xFFFFu;                        /* 64KiB align down */

	/* If bridge is amd calculate the register values for the bridge window of idx */
	if (h->bridge->vendor == IT87_H2_VENDOR_AMD) {
		if (idx == 1) {
			h->r60[idx] = ((((base32 >> 16) & 0xFFFFu) + 1u) << 16) | ((base32 >> 16) & 0xFFFFu);
			h->r6c[idx] = 0xFFFF0000u | (((base32 >> 16) & 0xFFFFu) + 1u);
		} else {
			h->r60[idx] = (((base32 >> 16) & 0xFF00u) + 1u) << 16 | ((base32 >> 16) & 0xFF00u);
			h->r6c[idx] = 0xFFFFFF00u;
		}
	/* If bridge is intel calculate the register values for the bridge window of idx */
	} else if (h->bridge->vendor == IT87_H2_VENDOR_INTEL) {
		/*
		 * The primary 2E/2F controller always uses decode bit 0.  The
		 * secondary 4E/4F controller selects an active-low BIOS-range bit
		 * from its physical address.
		 */
		/* The MMIO switch uses address-selected BIOS decode masks.
		 * Legacy shared memory only gates the existing generic range. */
		mask = !switch_mmio || idx == 0 ? BIT(0) :
			_intel_bios_mask_for_data_space(base32);
		if (!mask && switch_mmio && idx == 1)
			mask = _intel_bios_mask_for_feat_space(base32);
		if (!mask)
			return -EINVAL;
		h->r98[idx] = base32 | 1u;
	} else {
		return -ENODEV;
	}

	/* Commit the slot only after every vendor-specific value is valid. */
	h->base[idx] = base32;
	h->have[idx] = true;
	h->switch_mmio[idx] = switch_mmio;

	return 0;
}

static int it87_h2_slot_matches(struct it87_h2ram_handle *h, int idx,
				bool *matches)
{
	void __iomem *hb;
	u32 value;
	int ret;

	*matches = false;
	if (h->is_amd) {
		ret = pci_reg_read(h->bridge, 0x48, &value);
		if (ret || !(value & BIT(5)))
			return ret;
		ret = pci_reg_read(h->bridge, 0x60, &value);
		if (ret || value != h->r60[idx])
			return ret;
		ret = pci_reg_read(h->bridge, 0x6C, &value);
		if (ret || value != h->r6c[idx])
			return ret;
	} else if (h->is_intel) {
		ret = pci_reg_read(h->bridge, 0xD8, &value);
		if (ret || ((value ^ h->rd8[idx]) &
			    it87_intel_owned_decode_mask(h)))
			return ret;
		ret = pci_reg_read(h->bridge, 0x98, &value);
		if (ret || ((value ^ h->r98[idx]) & 0xffff0001u))
			return ret;
		/* The legacy shared-memory API checks public PCI D8[0]/98[0]
		 * only; an already enabled window must not be disturbed simply
		 * because a private PCR mirror differs. */
		if (h->hidden_ready && h->switch_mmio[idx]) {
			hb = ioremap(h->hidden_base, 0x200);
			if (!hb)
				return -ENOMEM;
			if (!((readl(hb + 0x40) ^ h->r98[idx]) &
			       0xffff0001u) &&
			    !((readl(hb + 0x44) ^ h->rd8[idx]) &
			      it87_intel_owned_decode_mask(h)))
				*matches = true;
			iounmap(hb);
			return 0;
		}
	}
	*matches = true;
	return 0;
}

static int it87_h2_use_slot(struct it87_h2ram_handle *h, int idx)
{
	bool matches;
	u32 value;
	u16 mask;
	int ret;

	if (!h || !h->bridge)
		return -ENODEV;
	if (idx < 0 || idx > 1)
		return -EINVAL;
	if (!h->have[idx])
		return -ENOENT;
	if (!h->saved || (h->suspended_slots & BIT(idx)))
		return -EBUSY;

	if (h->is_intel) {
		ret = it87_intel_select_hidden(h, idx);
		if (ret)
			return ret;
		ret = pci_reg_read(h->bridge, 0xD8, &value);
		if (ret)
			return ret;
		if (!h->switch_mmio[idx]) {
			/* Legacy shared memory toggles D8[0] and
			 * 98[0], retaining the firmware-programmed 98 base. */
			h->rd8[idx] = value & ~BIT(0);
			ret = pci_reg_read(h->bridge, 0x98, &value);
			if (ret)
				return ret;
			/* No existing generic range: do not enable a zero address. */
			if (!(value & 0xffff0000u))
				return -ENODEV;
			h->r98[idx] = value | BIT(0);
		} else {
			mask = h->have[idx ^ 1] ?
				it87_intel_active_mask(h, idx ^ 1) : 0;
			value |= mask;
			mask = it87_intel_active_mask(h, idx);
			if (!idx && it87_intel_primary_generic(h->base[idx]))
				h->rd8[idx] = value | mask;
			else
				h->rd8[idx] = value & ~mask;
		}
	}

	ret = it87_h2_slot_matches(h, idx, &matches);
	if (ret)
		return ret;
	if (matches) {
		h->current_slot = idx + 1;
		return 0;
	}

	ret = _enable_slot(h, idx);
	if (ret)
		return ret;
	ret = it87_h2_slot_matches(h, idx, &matches);
	if (ret || !matches) {
		if (_restore_regs(h))
			pr_warn("bridge state could not be restored after verification failure\n");
		return ret ? ret : -EIO;
	}
	return 0;
}


static void it87_h2_release(struct it87_h2ram_handle *h)
{
	int ret;

	if (!h || !h->bridge)
		return;

	ret = _restore_regs(h);
	if (ret)
		pr_warn("bridge restore failed during release (%d); hardware state may remain modified\n",
			ret);
	pci_disable_device(h->bridge);
	pci_dev_put(h->bridge);
	memset(h, 0, sizeof(*h));
}

/* ----- Global, locked API for shared MMIO bridge ----- */

/* Called once from sm_it87_init(), after at least one it87_find()
 * reported a valid mmio_address + mmio_bridge/mmio_h2ram.
 */
static int it87_h2_global_init(void)
{
	int ret;
	ret = it87_h2_init(&it87_h2_global);
	if (!ret)
		it87_h2_global_ready = true;
	return ret;
}

/* Configure a slot (just updates state, does not touch PCI yet) */
static int it87_h2_global_set_slot(int idx, u64 mmio_base,
				   bool switch_mmio)
{
	int ret;

	mutex_lock(&mmio_lock);
	if (!it87_h2_global_ready)
		ret = -ENODEV;
	else
		ret = it87_h2_set_slot(&it87_h2_global, idx, mmio_base,
					      switch_mmio);
	mutex_unlock(&mmio_lock);

	return ret;
}

/* Ensure a specific slot is active (AMD may reprogram bridge) */
static int it87_h2_global_use_slot(int idx)
{
	int ret;
	if (!it87_h2_global_ready) {
		return -ENODEV;
	}
	ret = it87_h2_use_slot(&it87_h2_global, idx);
	return ret;
}

/* Keep the shared bridge active until the last bound controller suspends. */
static int it87_h2_global_suspend(int idx)
{
	struct it87_h2ram_handle *h = &it87_h2_global;
	u8 slots = 0;
	int ret = 0;
	int i;

	if (idx < 0 || idx > 1)
		return -EINVAL;
	mutex_lock(&mmio_lock);
	if (!it87_h2_global_ready || !h->have[idx]) {
		ret = -ENODEV;
		goto out;
	}

	for (i = 0; i < 2; i++) {
		/* device_is_bound() is only exported since Linux 6.12. */
		if (h->have[i] && it87_pdev[i] &&
		    platform_get_drvdata(it87_pdev[i]))
			slots |= BIT(i);
	}
	h->suspended_slots |= BIT(idx);
	if (h->suspended_slots == slots) {
		ret = _restore_regs(h);
		if (!ret)
			h->saved = false;
		else
			h->suspended_slots &= ~BIT(idx);
	}

out:
	mutex_unlock(&mmio_lock);
	return ret;
}

static int it87_h2_global_resume(int idx)
{
	struct it87_h2ram_handle *h = &it87_h2_global;
	int ret = 0;

	if (idx < 0 || idx > 1)
		return -EINVAL;
	mutex_lock(&mmio_lock);
	if (!it87_h2_global_ready || !h->have[idx]) {
		ret = -ENODEV;
		goto out;
	}

	if (!h->saved) {
		if (h->is_intel) {
			u32 interface;

			ret = pci_reg_read(h->bridge, 0xDC, &interface);
			if (ret)
				goto out;
			h->intel_espi = !!(interface & BIT(2));
			ret = it87_intel_init_hidden(h,
					h->switch_mmio[0] || h->switch_mmio[1]);
			if (ret)
				goto out;
		}

		ret = _save_regs(h);
		if (ret)
			goto out;
	}

	h->current_slot = 0;
	h->suspended_slots &= ~BIT(idx);

out:
	mutex_unlock(&mmio_lock);
	return ret;
}

/* Fully release: restore PCI config, disable the bridge, and drop its ref. */
static void it87_h2_global_release(void)
{
	mutex_lock(&mmio_lock);
	if (it87_h2_global.bridge)
		it87_h2_release(&it87_h2_global);

	it87_h2_global_ready  = false;
	it87_h2_global_inited = false;
	mutex_unlock(&mmio_lock);
}

/* ==== END: Global H2RAM / ISA-bridge MMIO manager and hybrid accessors ==== */

/* ECIO H2RAM Access manager */

/* ------------------------------------------------------------
 * ECIO low-level I/O helpers with debug logging
 * ------------------------------------------------------------ */

static inline u8 it87_ecio_inb(u16 port)
{
	u8 value = inb(port);

	pr_debug("ECIO inb  [0x%04x] -> 0x%02x\n",
	     port, value);

	return value;
}

static inline void it87_ecio_outb(u8 value, u16 port)
{
	pr_debug("ECIO outb [0x%04x] <- 0x%02x\n",
	     port, value);

	outb(value, port);
}
/* ------------------------------------------------------------
 * Low-level wait helpers (bus busy handling)
 * ------------------------------------------------------------ */

/*
 * Wait for IBF == 0 (input buffer empty, EC ready to accept a byte).
 * Returns 0 on success, -ETIMEDOUT on timeout.
 */
static int it87_ecio_wait_ibe(void)
{
	unsigned long deadline = jiffies + ECIO_STEP_TIMEOUT;

	while(time_before(jiffies, deadline)) {
		u8 status = it87_ecio_inb(ECIO_CMD_STAT);

		/* IBF clear => we can write next byte */
		if (!(status & ECIO_CMD_IBF))
			return 0;

		cpu_relax();
		udelay(10);
	}

	return -ETIMEDOUT;
}

/*
 * Wait for OBF == 1 (output buffer full, data ready to read).
 * Returns 0 on success, -ETIMEDOUT on timeout.
 */
static int it87_ecio_wait_obf(void)
{
	unsigned long deadline = jiffies + ECIO_STEP_TIMEOUT;

	while(time_before(jiffies, deadline)) {
		u8 status = it87_ecio_inb(ECIO_CMD_STAT);

		/* OBF set => data available in ECIO_DATA */
		if (status & ECIO_CMD_OBF)
			return 0;

		cpu_relax();
		udelay(10);
	}

	return -ETIMEDOUT;
}

/* ------------------------------------------------------------
 * Single-attempt EC-IO transactions (no mutex here)
 * ------------------------------------------------------------ */

/*
 * Core read:
 *   CMD_READ -> off_hi -> off_lo -> (wait OBF) -> read data
 *
 * offset must be >= 0x0100 (high byte non-zero).
 *
 *   - WaitIBE before every write
 *   - WaitIBE after every write
 *   - WaitOBF before reading data
 */
static int it87_ecio_read_once(u16 offset, u8 *value)
{
	int err;
	u8 off_hi;
	u8 off_lo;

	if (!value)
		return -EINVAL;

	off_hi = (offset >> 8) & 0xFF;
	off_lo = offset & 0xFF;

	if (off_hi == 0)
		return -EINVAL;

	/* CMD_READ (0xB0) */
	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	it87_ecio_outb(ECIO_CMD_READ, ECIO_CMD_STAT);

	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	/* off_hi */
	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	it87_ecio_outb(off_hi, ECIO_DATA);

	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	/* off_lo */
	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	it87_ecio_outb(off_lo, ECIO_DATA);

	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	/* wait for data to appear */
	err = it87_ecio_wait_obf();
	if (err)
		return err;

	*value = it87_ecio_inb(ECIO_DATA);
	return 0;
}

/*
 * Core write:
 *   CMD_WRITE -> off_hi -> off_lo -> data
 *
 * offset must be >= 0x0100 (high byte non-zero).
 *
 *   - WaitIBE before every write
 *   - WaitIBE after every write (including the data byte)
 */
static int it87_ecio_write_once(u16 offset, u8 value)
{
	int err;
	u8 off_hi;
	u8 off_lo;

	off_hi = (offset >> 8) & 0xFF;
	off_lo = offset & 0xFF;

	if (off_hi == 0)
		return -EINVAL;

	/* CMD_WRITE (0xB1) */
	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	it87_ecio_outb(ECIO_CMD_WRITE, ECIO_CMD_STAT);

	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	/* off_hi */
	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	it87_ecio_outb(off_hi, ECIO_DATA);

	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	/* off_lo */
	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	it87_ecio_outb(off_lo, ECIO_DATA);

	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	/* data */
	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	it87_ecio_outb(value, ECIO_DATA);

	err = it87_ecio_wait_ibe();
	if (err)
		return err;

	return 0;
}

/* ------------------------------------------------------------
 * Main Accessors
 * ------------------------------------------------------------ */

/*
 * it87_ecio_read
 *
 *  - reg is the EC offset (0x0100..0xFFFF)
 *  - Returns 0..255 (byte) on success
 *
 */
static int _it87_ecio_read(struct it87_data *data, u16 reg)
{
	int err;
	u8 value = 0;

	(void)data;

	mutex_lock(&it87_ecio_lock);

	err = it87_ecio_read_once(reg, &value);

	mutex_unlock(&it87_ecio_lock);

	if (err) {
		pr_debug("ECIO read failed at offset 0x%04x (err=%d)\n",
		 reg, err);
	} else {
		pr_debug("ECIO read 0x%02x from offset 0x%04x\n",
		 value, reg);
	}

	return value;
}

/*
 * it87_ecio_write
 *
 *  - reg is the EC offset (0x0100..0xFFFF)
 *  - value is the byte to write
 *  - Errors are logged; no errno is returned to caller.
 *
 */
static void _it87_ecio_write(struct it87_data *data, u16 reg, u8 value)
{
	int err;

	(void)data;

	mutex_lock(&it87_ecio_lock);

	err = it87_ecio_write_once(reg, value);

	mutex_unlock(&it87_ecio_lock);

	if (err) {
		pr_debug("ECIO write failed at offset 0x%04x "
		 "(value=0x%02x, err=%d)\n",
		 reg, value, err);
	}
}
/* End of ECIO H2RAM access manager */

static int adc_lsb(const struct it87_data *data, int nr)
{
	int lsb;

	if (has_12mv_adc(data))
		lsb = 120;
	else if (has_10_9mv_adc(data))
		lsb = 109;
	else if (has_11mv_adc(data))
		lsb = 110;
	else
		lsb = 160;
	if (data->in_scaled & BIT(nr))
		lsb <<= 1;
	return lsb;
}

static u8 in_to_reg(const struct it87_data *data, int nr, unsigned long val)
{
	int lsb = adc_lsb(data, nr);

	val = min(val, 255UL * lsb / 10);
	return DIV_ROUND_CLOSEST(val * 10, lsb);
}

static int in_from_reg(const struct it87_data *data, int nr, int val)
{
	return DIV_ROUND_CLOSEST(val * adc_lsb(data, nr), 10);
}

static inline u8 FAN_TO_REG(long rpm, int div)
{
	if (rpm == 0)
		return 255;
	rpm = clamp_val(rpm, 1, 1000000);
	return clamp_val((1350000 + rpm * div / 2) / (rpm * div), 1, 254);
}

static inline u16 FAN16_TO_REG(long rpm)
{
	if (rpm == 0)
		return 0xffff;
	rpm = clamp_val(rpm, 1, 1000000);
	return clamp_val((1350000 + rpm) / (rpm * 2), 1, 0xfffe);
}

#define FAN_FROM_REG(val, div) ((val) == 0 ? -1 : (val) == 255 ? 0 : \
				1350000 / ((val) * (div)))
/* The divider is fixed to 2 in 16-bit mode */
#define FAN16_FROM_REG(val) ((val) == 0 ? -1 : (val) == 0xffff ? 0 : \
			     1350000 / ((val) * 2))

static inline int TEMP_TO_REG(long val)
{
	return DIV_ROUND_CLOSEST(clamp_val(val, -128000, 127000), 1000);
}

#define TEMP_FROM_REG(val) ((val) * 1000)

static u8 pwm_to_reg(const struct it87_data *data, long val)
{
	if (has_newer_autopwm(data))
		return val;
	else
		return val >> 1;
}

static int pwm_from_reg(const struct it87_data *data, u8 reg)
{
	if (has_newer_autopwm(data))
		return reg;
	else
		return (reg & 0x7f) << 1;
}

static int DIV_TO_REG(int val)
{
	int answer = 0;

	while (answer < 7 && (val >>= 1))
		answer++;
	return answer;
}

#define DIV_FROM_REG(val) BIT(val)

static u8 temp_map_from_reg(const struct it87_data *data, u8 reg)
{
	u8 map;

	map = (reg >> data->pwm_temp_map_shift) & data->pwm_temp_map_mask;
	if (map >= data->pwm_num_temp_map)  /* map is 0-based */
		map = 0;

	return map;
}

static u8 temp_map_to_reg(const struct it87_data *data, int nr, u8 map)
{
	u8 ctrl = data->pwm_ctrl[nr];

	return (ctrl & ~(data->pwm_temp_map_mask << data->pwm_temp_map_shift)) |
		(map << data->pwm_temp_map_shift);
}

/*
 * PWM base frequencies. The frequency has to be divided by either 128 or 256,
 * depending on the chip type, to calculate the actual PWM frequency.
 *
 * Some of the chip datasheets suggest a base frequency of 51 kHz instead
 * of 750 kHz for the slowest base frequency, resulting in a PWM frequency
 * of 200 Hz. Sometimes both PWM frequency select registers are affected,
 * sometimes just one. It is unknown if this is a datasheet error or real,
 * so this is ignored for now.
 */
static const unsigned int pwm_freq[8] = {
	48000000,
	24000000,
	12000000,
	8000000,
	6000000,
	3000000,
	1500000,
	750000,
};

static int _it87_io_read(struct it87_data *data, u16 reg)
{
	outb_p(reg, data->addr + IT87_ADDR_REG_OFFSET);
	return inb_p(data->addr + IT87_DATA_REG_OFFSET);
}

static void _it87_io_write(struct it87_data *data, u16 reg, u8 value)
{
	outb_p(reg, data->addr + IT87_ADDR_REG_OFFSET);
	outb_p(value, data->addr + IT87_DATA_REG_OFFSET);
}

/*
 * Field/IndexField Lock rules in Gigabyte GSWApp use the ACPI Global
 * Lock. Hold it over the complete HWM transaction, not individual port
 * accesses (which would allow another user to change the bank/index).
 */
static int it87_acpi_global_lock(struct it87_data *data)
{
#ifdef CONFIG_ACPI
	acpi_status status;

	if (data->use_acpi_global_lock) {
		status = acpi_acquire_global_lock(IT87_ACPI_LOCK_TIMEOUT,
						&data->acpi_global_lock_handle);
		if (ACPI_FAILURE(status)) {
			pr_warn_ratelimited("ACPI Global Lock acquisition failed: %s\n",
					    acpi_format_exception(status));
			return status == AE_TIME ? -ETIMEDOUT : -EIO;
		}
	}
#endif
	return 0;
}

static void it87_acpi_global_unlock(struct it87_data *data)
{
#ifdef CONFIG_ACPI
	acpi_status status;

	if (data->use_acpi_global_lock) {
		status = acpi_release_global_lock(data->acpi_global_lock_handle);
		if (ACPI_FAILURE(status))
			pr_warn_ratelimited("ACPI Global Lock release failed: %s\n",
					    acpi_format_exception(status));
	}
#endif
}

/*
 * Called with the configuration port reservation and any firmware
 * configuration mutexes already held.  Only reopen configuration mode
 * when necessary, without dropping the reservation.
 */
static void it87_smbus_config(struct it87_data *data, bool enable)
{
	if (!has_noconf(data))
		__superio_enter(data->sioaddr);

	superio_select(data->sioaddr, PME);
	superio_outb(data->sioaddr, IT87_SPECIAL_CFG_REG,
		     enable ? data->ec_special_config :
		     data->ec_special_config & ~data->smbus_bitmap);

	if (!has_noconf(data))
		__superio_exit(data->sioaddr);
}

/*
 * Hold the configuration port reservation across SMBus disable and restore.
 * Otherwise a second claim could fail and leave SMBus shadowing disabled.
 * Take any configuration AML mutexes before the Global Lock, since AML
 * may acquire them in that order. Claim everything before changing hardware.
 */
static int it87_access_begin(struct it87_data *data)
{
	int err;

	if (data->smbus_bitmap) {
		err = superio_claim(data->sioaddr);
		if (err)
			return err;
	}

	err = it87_acpi_global_lock(data);
	if (err) {
		if (data->smbus_bitmap)
			superio_release(data->sioaddr);
		return err;
	}

	if (data->smbus_bitmap) {
		it87_smbus_config(data, false);
		if (has_bank_sel(data))
			data->saved_bank = _it87_io_read(data, IT87_REG_BANK);
	}

	return 0;
}

static void it87_access_end(struct it87_data *data)
{
	if (data->smbus_bitmap) {
		if (has_bank_sel(data))
			_it87_io_write(data, IT87_REG_BANK, data->saved_bank);

		it87_smbus_config(data, true);
	}

	it87_acpi_global_unlock(data);
	if (data->smbus_bitmap)
		superio_release(data->sioaddr);
}

static u8 it87_io_set_bank(struct it87_data *data, u8 bank)
{
	u8 _bank = bank;

	if (has_bank_sel(data)) {
		u8 breg = _it87_io_read(data, IT87_REG_BANK);

		_bank = breg >> 5;
		if (bank != _bank) {
			breg &= 0x1f;
			breg |= (bank << 5);
			_it87_io_write(data, IT87_REG_BANK, breg);
		}
	}
	return _bank;
}

/*
 * Must be called with data->update_lock held, except during initialization.
 * Must be called with SMBus accesses disabled.
 * We ignore the IT87 BUSY flag at this moment - it could lead to deadlocks,
 * would slow down the IT87 access and should not be necessary.
 */
static int it87_io_read(struct it87_data *data, u16 reg)
{
	u8 bank;
	int val;

	bank = it87_io_set_bank(data, reg >> 8);
	val = _it87_io_read(data, reg & 0xff);
	it87_io_set_bank(data, bank);

	return val;
}

/*
 * Must be called with data->update_lock held, except during initialization.
 * Must be called with SMBus accesses disabled.
 * We ignore the IT87 BUSY flag at this moment - it could lead to deadlocks,
 * would slow down the IT87 access and should not be necessary.
 */
static void it87_io_write(struct it87_data *data, u16 reg, u8 value)
{
	u8 bank;

	bank = it87_io_set_bank(data, reg >> 8);
	_it87_io_write(data, reg & 0xff, value);
	it87_io_set_bank(data, bank);
}

/* ----- MMIO / hybrid backends ----- */

/* Raw MMIO Accessors */
static int it87_mmio_read(struct it87_data *data, u16 reg)
{
	return readb(data->mmio + reg);
}

static void it87_mmio_write(struct it87_data *data, u16 reg, u8 value)
{
	writeb(value, data->mmio + reg);
}

/* Legacy IT8688 eSPI MMIO writes require the bank selector to match. */
static void it87_espi_mmio_write(struct it87_data *data, u16 reg, u8 value)
{
	u8 bank_reg;
	u8 bank;
	u8 current_bank;

	if (reg == IT87_REG_BANK) {
		it87_mmio_write(data, reg, value);
		return;
	}

	bank = (reg >> 8) & 0x03;
	bank_reg = it87_mmio_read(data, IT87_REG_BANK);
	current_bank = (bank_reg >> 5) & 0x03;
	if (current_bank != bank)
		it87_mmio_write(data, IT87_REG_BANK,
				  (bank_reg & ~0x60) | (bank << 5));

	it87_mmio_write(data, reg, value);
	if (current_bank != bank)
		it87_mmio_write(data, IT87_REG_BANK, bank_reg);
}

/* ISA bridge MMIO accessors */
static int it87_bridge_read(struct it87_data *data, u16 reg)
{
	if (data->mmio &&
		!(data->features & FEAT_MMIO) &&
		(data->mmio_bridge || data->mmio_h2ram)) {
		int slot = (data->sioaddr==REG_4E) ? 1 : 0;
		int val = 0;
		int ret;

		mutex_lock(&mmio_lock);

		ret = it87_h2_global_use_slot(slot);
		if (ret)
			pr_warn_ratelimited("bridge slot %d read 0x%04x failed: %d\n",
					    slot, reg, ret);
		else
			val = it87_mmio_read(data, reg);

		mutex_unlock(&mmio_lock);
		return val;
	}
	return 0;
}

static void it87_bridge_write(struct it87_data *data, u16 reg, u8 value)
{
	if (data->mmio &&
		!(data->features & FEAT_MMIO) &&
		(data->mmio_bridge || data->mmio_h2ram)) {
		int slot = (data->sioaddr==REG_4E) ? 1 : 0;
		int ret;

		mutex_lock(&mmio_lock);

		ret = it87_h2_global_use_slot(slot);
		if (ret)
			pr_warn_ratelimited("bridge slot %d write 0x%04x failed: %d\n",
					    slot, reg, ret);
		else if (data->type == it8688 && it87_h2_global.intel_espi)
			it87_espi_mmio_write(data, reg, value);
		else
			it87_mmio_write(data, reg, value);

		mutex_unlock(&mmio_lock);
	}
}

/* Hybrid H2RAM access:
 *   0x000–0x7FF : legacy EC I/O (banked)
 *   0x800–0xFFF : MMIO via H2RAM window
 */
static int it87_h2ram_read(struct it87_data *data, u16 reg)
{
	if (reg >= H2RAM_LOW_BOUND && reg <= H2RAM_HI_BOUND) {
		/* High region: go through MMIO window */
		if (has_h2ram_direct(data))
			return it87_mmio_read(data, reg);
		return it87_bridge_read(data, reg);
	}
	/* Low region: conventional EC I/O path */
	return _it87_io_read(data, reg);
}

static void it87_h2ram_write(struct it87_data *data, u16 reg, u8 value)
{
	if (reg >= H2RAM_LOW_BOUND && reg <= H2RAM_HI_BOUND) {
		/* High region: go through MMIO window */
		if (has_h2ram_direct(data)) {
			it87_mmio_write(data, reg, value);
			return;
		}
		it87_bridge_write(data, reg, value);
		return;
	}
	/* Low region: conventional EC I/O path */
	_it87_io_write(data, reg, value);
}

/* ECIO + Conventional I/O path */
static int it87_ecio_read(struct it87_data *data, u16 reg)
{
	/* High region: go through ECIO window if hybrid ECIO is active */
	if(reg>=H2RAM_LOW_BOUND && reg<=H2RAM_HI_BOUND && data->ecio_h2ram) {
		return _it87_ecio_read(data, reg);
	}

	/* Low region (or no ECIO hybrid): conventional EC I/O path */
	return _it87_io_read(data, reg);
}

static void it87_ecio_write(struct it87_data *data, u16 reg, u8 value)
{
	/* High region: go through ECIO window if hybrid ECIO is active */
	if(reg>=H2RAM_LOW_BOUND && reg<=H2RAM_HI_BOUND && data->ecio_h2ram) {
		_it87_ecio_write(data, reg, value);
		return;
	}

	/* Low region (or no ECIO hybrid): conventional EC I/O path */
	_it87_io_write(data, reg, value);
}

static int it87_h2ram_channel_count(const struct it87_data *data)
{
	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G3)
		return IT87_H2RAM_BASE_FANS + data->it57xx_fans;
	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G2)
		return IT87_H2RAM_BASE_FANS;
	return 0;
}

static bool it87_is_it57xx_channel(const struct it87_data *data, int nr)
{
	return data->h2ram_sf_gen == IT87_H2RAM_SF_G3 &&
	       nr >= IT87_H2RAM_BASE_FANS &&
	       nr < IT87_H2RAM_BASE_FANS + data->it57xx_fans;
}

static bool it87_uses_h2ram_vectors(const struct it87_data *data, int nr)
{
	return nr >= 0 && nr < it87_h2ram_channel_count(data);
}

static bool it87_needs_extra_vector_disable(const struct it87_data *data)
{
	return gigabyte_platform_valid() &&
	       (data->type == it8689 ||
	        (data->type == it8688 && data->revision >= 0x02));
}

static u16 it87_h2ram_vector_base(const struct it87_data *data, int nr)
{
	if (it87_is_it57xx_channel(data, nr))
		return IT87_IT57XX_VECTOR[nr - IT87_H2RAM_BASE_FANS];

	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G2)
		return IT87_H2RAM_G2_VECTOR[nr];

	return IT87_H2RAM_G3_VECTOR[nr];
}

static bool it87_h2ram_tach_regs(const struct it87_data *data, int nr,
				 u16 *lsb, u16 *msb)
{
	int ext;

	if (data->h2ram_sf_gen != IT87_H2RAM_SF_G3)
		return false;

	if (nr < IT87_H2RAM_BASE_FANS) {
		*lsb = IT87_H2RAM_G3_TACH_LSB[nr];
		*msb = IT87_H2RAM_G3_TACH_MSB[nr];
		return true;
	}

	if (!it87_is_it57xx_channel(data, nr))
		return false;

	ext = nr - IT87_H2RAM_BASE_FANS;
	if (data->it57xx_version == 1) {
		*lsb = IT87_IT57XX_V1_TACH_LSB[ext];
		*msb = IT87_IT57XX_V1_TACH_MSB[ext];
	} else {
		*lsb = IT87_IT57XX_V2_TACH_LSB[ext];
		*msb = IT87_IT57XX_V2_TACH_MSB[ext];
	}

	return true;
}

static bool it87_h2ram_tach_channel(const struct it87_data *data, int nr)
{
	u16 lsb, msb;

	return it87_h2ram_tach_regs(data, nr, &lsb, &msb);
}

static int it87_h2ram_write_checked(struct it87_data *data, u16 reg, u8 val)
{
	int cur = data->read(data, reg);

	if (cur < 0)
		return cur;
	if (cur == val)
		return 0;
	data->write(data, reg, val);
	cur = data->read(data, reg);
	if (cur < 0)
		return cur;
	return cur == val ? 0 : -EIO;
}

static int it87_h2ram_set_smartfan(struct it87_data *data, bool enable)
{
	int cur = data->read(data, IT87_SMARTFAN_ENABLE);
	u8 val;

	if (cur < 0)
		return cur;

	val = enable ? cur | BIT(0) : cur & ~BIT(0);
	return it87_h2ram_write_checked(data, IT87_SMARTFAN_ENABLE, val);
}

static u8 it87_h2ram_override_mask(const struct it87_data *data)
{
	int channels;

	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G1)
		return data->pwm_override_mask & GENMASK(IT87_H2RAM_BASE_FANS - 1, 0);

	channels = it87_h2ram_channel_count(data);
	if (!channels)
		return 0;

	return data->pwm_override_mask & (BIT(channels) - 1);
}

/* Save the shared SmartFan byte only when software first takes ownership. */
static int it87_h2ram_take_control(struct it87_data *data)
{
	int val;

	if (data->h2ram_sf_gen == IT87_H2RAM_SF_NONE)
		return 0;

	if (!data->h2ram_smartfan_orig_valid) {
		val = data->read(data, IT87_SMARTFAN_ENABLE);
		if (val < 0)
			return val;
		data->h2ram_smartfan_orig = val;
		data->h2ram_smartfan_orig_valid = true;
	}

	/* G1 hands control to the conventional EC; G2/G3 keep SmartFan active. */
	return it87_h2ram_set_smartfan(data, data->h2ram_sf_gen != IT87_H2RAM_SF_G1);
}

static int it87_h2ram_restore_global_snapshot(struct it87_data *data,
					      bool release)
{
	int err;

	if (!data->h2ram_smartfan_orig_valid)
		return 0;

	err = it87_h2ram_write_checked(data, IT87_SMARTFAN_ENABLE,
				     data->h2ram_smartfan_orig);
	if (!err && release)
		data->h2ram_smartfan_orig_valid = false;
	return err;
}

static int it87_h2ram_release_control_if_idle(struct it87_data *data)
{
	if (!it87_h2ram_override_mask(data))
		return it87_h2ram_restore_global_snapshot(data, true);
	return 0;
}

/*
 * Track only fields actually written during a temporary override. Legacy
 * controllers have no separate manual-duty/Start PWM register.
 */
#define IT87_PWM_MOD_CTRL	BIT(0)
#define IT87_PWM_MOD_DUTY	BIT(1)
#define IT87_PWM_MOD_FAN_CTL	BIT(2)
#define IT87_PWM_MOD_FAN_MAIN	BIT(3)

static bool it87_uses_conventional_override(const struct it87_data *data,
					     int nr)
{
	if (nr < 0 || nr >= ARRAY_SIZE(IT87_REG_PWM) ||
	    !(data->has_pwm & BIT(nr)))
		return false;

	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G1)
		return nr < IT87_H2RAM_BASE_FANS;

	return data->h2ram_sf_gen == IT87_H2RAM_SF_NONE;
}

static bool it87_has_shared_fan_ctl(const struct it87_data *data, int nr)
{
	return nr < 3 && has_fanctl_onoff(data);
}

static bool it87_conventional_is_auto(const struct it87_data *data, int nr,
					     u8 ctrl, u8 main_ctrl)
{
	return (ctrl & BIT(7)) &&
	       (!it87_has_shared_fan_ctl(data, nr) || (main_ctrl & BIT(nr)));
}

static void it87_save_conventional_pwm(struct it87_data *data, int nr)
{
	u8 reg;

	if (data->pwm_state_saved[nr])
		return;

	data->pwm_ctrl_saved[nr] = data->read(data, data->REG_PWM[nr]);
	if (has_newer_autopwm(data))
		data->pwm_duty_saved[nr] =
			data->read(data, IT87_REG_PWM_DUTY[nr]);

	if (it87_has_shared_fan_ctl(data, nr)) {
		reg = data->read(data, IT87_REG_FAN_CTL);
		data->fan_ctl_saved_bits &= ~BIT(nr);
		data->fan_ctl_saved_bits |= reg & BIT(nr);

		reg = data->read(data, IT87_REG_FAN_MAIN_CTRL);
		data->fan_main_ctrl_saved_bits &= ~BIT(nr);
		data->fan_main_ctrl_saved_bits |= reg & BIT(nr);
	}

	data->pwm_modified[nr] = 0;
	data->pwm_state_saved[nr] = true;
}

static void it87_write_shared_pwm_bit(struct it87_data *data, int nr,
					    u8 reg, u8 bits)
{
	u8 val = data->read(data, reg);

	val &= ~BIT(nr);
	val |= bits & BIT(nr);
	data->write(data, reg, val);

	if (reg == IT87_REG_FAN_CTL)
		data->fan_ctl = val;
	else
		data->fan_main_ctrl = val;
}

static void it87_override_shared_pwm_bit(struct it87_data *data, int nr,
					       u8 reg, bool set)
{
	u8 *bits;
	u8 flag;

	if (reg == IT87_REG_FAN_CTL) {
		bits = &data->fan_ctl_override_bits;
		flag = IT87_PWM_MOD_FAN_CTL;
	} else {
		bits = &data->fan_main_ctrl_override_bits;
		flag = IT87_PWM_MOD_FAN_MAIN;
	}

	*bits &= ~BIT(nr);
	if (set)
		*bits |= BIT(nr);

	it87_write_shared_pwm_bit(data, nr, reg, *bits);
	data->pwm_modified[nr] |= flag;
}

static void it87_override_pwm_ctrl(struct it87_data *data, int nr, u8 ctrl)
{
	data->write(data, data->REG_PWM[nr], ctrl);
	data->pwm_ctrl[nr] = ctrl;
	data->pwm_ctrl_override[nr] = ctrl;
	data->pwm_modified[nr] |= IT87_PWM_MOD_CTRL;
}

static void it87_override_pwm_duty(struct it87_data *data, int nr, u8 duty)
{
	if (has_newer_autopwm(data)) {
		data->write(data, IT87_REG_PWM_DUTY[nr], duty);
		data->pwm_modified[nr] |= IT87_PWM_MOD_DUTY;
	} else {
		it87_override_pwm_ctrl(data, nr, duty);
	}

	data->pwm_duty[nr] = duty;
	data->pwm_override_duty[nr] = duty;
}

/*
 * Restore or replay exactly the fields changed by the override. For an
 * on/off-mode target, switch to on/off before writing the PWM registers.
 * Otherwise prepare Start PWM and the control byte before the shared mode
 * bit. Always preserve the other channels and unrelated shared bits.
 */
static void it87_write_conventional_state(struct it87_data *data, int nr,
					 u8 ctrl, u8 duty, u8 fan_ctl,
					 u8 fan_main)
{
	u8 changed = data->pwm_modified[nr];
	bool onoff = (changed & IT87_PWM_MOD_FAN_MAIN) &&
		     !(fan_main & BIT(nr));

	if (onoff) {
		if (changed & IT87_PWM_MOD_FAN_CTL)
			it87_write_shared_pwm_bit(data, nr, IT87_REG_FAN_CTL,
						  fan_ctl);
		it87_write_shared_pwm_bit(data, nr, IT87_REG_FAN_MAIN_CTRL,
					  fan_main);
	}

	if (changed & IT87_PWM_MOD_DUTY) {
		data->write(data, IT87_REG_PWM_DUTY[nr], duty);
		data->pwm_duty[nr] = duty;
		/* The manual-duty register also holds automatic Start PWM. */
		data->auto_pwm[nr][0] = duty;
	}
	if (changed & IT87_PWM_MOD_CTRL) {
		data->write(data, data->REG_PWM[nr], ctrl);
		data->pwm_ctrl[nr] = ctrl;
		if (has_newer_autopwm(data) || (ctrl & BIT(7)))
			data->pwm_temp_map[nr] = temp_map_from_reg(data, ctrl);
		else
			data->pwm_duty[nr] = ctrl & 0x7f;
	}

	if (!onoff) {
		if (changed & IT87_PWM_MOD_FAN_CTL)
			it87_write_shared_pwm_bit(data, nr, IT87_REG_FAN_CTL,
						  fan_ctl);
		if (changed & IT87_PWM_MOD_FAN_MAIN)
			it87_write_shared_pwm_bit(data, nr, IT87_REG_FAN_MAIN_CTRL,
						  fan_main);
	}

	data->valid = false;
}

static void it87_restore_conventional_pwm(struct it87_data *data, int nr,
						   bool release)
{
	if (!data->pwm_state_saved[nr])
		return;

	it87_write_conventional_state(data, nr, data->pwm_ctrl_saved[nr],
				     data->pwm_duty_saved[nr],
				     data->fan_ctl_saved_bits,
				     data->fan_main_ctrl_saved_bits);
	if (release) {
		data->pwm_state_saved[nr] = false;
		data->pwm_modified[nr] = 0;
	}
}

static void it87_reapply_conventional_pwm(struct it87_data *data, int nr)
{
	it87_write_conventional_state(data, nr, data->pwm_ctrl_override[nr],
				     data->pwm_override_duty[nr],
				     data->fan_ctl_override_bits,
				     data->fan_main_ctrl_override_bits);
}

static void it87_apply_conventional_override(struct it87_data *data, int nr,
					     u8 mode, u8 pwm)
{
	if (mode == 0 && it87_has_shared_fan_ctl(data, nr)) {
		it87_override_shared_pwm_bit(data, nr, IT87_REG_FAN_CTL, true);
		it87_override_shared_pwm_bit(data, nr, IT87_REG_FAN_MAIN_CTRL,
					    false);
		return;
	}

	if (mode == 0)
		pwm = pwm_to_reg(data, 0xff);

	it87_override_pwm_duty(data, nr, pwm);
	if (has_newer_autopwm(data))
		it87_override_pwm_ctrl(data, nr,
				       data->pwm_ctrl_saved[nr] & ~BIT(7));

	if (it87_has_shared_fan_ctl(data, nr))
		it87_override_shared_pwm_bit(data, nr, IT87_REG_FAN_MAIN_CTRL,
					    true);
}

/* An explicit request for automatic mode, not a temporary software override. */
static void it87_enable_conventional_auto(struct it87_data *data, int nr)
{
	u8 ctrl = data->pwm_ctrl[nr];

	if (!(ctrl & BIT(7))) {
		if (has_newer_autopwm(data))
			ctrl = temp_map_to_reg(data, nr, data->pwm_temp_map[nr]);
		else
			ctrl = (data->pwm_temp_map[nr] & data->pwm_temp_map_mask)
				<< data->pwm_temp_map_shift;

		ctrl |= BIT(7);
		data->write(data, data->REG_PWM[nr], ctrl);
		data->pwm_ctrl[nr] = ctrl;
	}

	if (it87_has_shared_fan_ctl(data, nr))
		it87_write_shared_pwm_bit(data, nr, IT87_REG_FAN_MAIN_CTRL,
					  BIT(nr));

	data->valid = false;
}

static u16 it87_h2ram_pwm_feedback(const struct it87_data *data, int nr)
{
	return data->h2ram_g2_minor == 1 ?
	       IT87_H2RAM_G2_V1_PWM[nr] : IT87_H2RAM_G23_PWM[nr];
}

static int it87_h2ram_curve_size(const struct it87_data *data)
{
	return data->h2ram_sf_gen == IT87_H2RAM_SF_G2 ?
	       IT87_H2RAM_G2_VECTOR_SIZE : IT87_H2RAM_G3_VECTOR_SIZE;
}

/*
 * Source 15 uses a private per-channel temperature. A fixed positive
 * temperature makes the flat manual curve independent of missing sensors,
 * without changing any shared temperature input or affecting another fan.
 * IT57xx v1/v2 use one private byte per extension channel at 0xc04 onward.
 */
static u16 it87_h2ram_private_temp(const struct it87_data *data, int nr)
{
	if (!it87_is_it57xx_channel(data, nr))
		return 0x90b + nr;
	if (data->it57xx_version == 1 || data->it57xx_version == 2)
		return 0xc04 + nr - IT87_H2RAM_BASE_FANS;
	return 0;
}

static int it87_h2ram_read_curve(struct it87_data *data, int nr, u8 *curve)
{
	u16 base = it87_h2ram_vector_base(data, nr);
	int i, val;

	for (i = 0; i < it87_h2ram_curve_size(data); i++) {
		val = data->read(data, base + i);
		if (val < 0)
			return val;
		curve[i] = val;
	}
	return 0;
}

/* Write the source/hysteresis byte last; never touch allocation padding. */
static int it87_h2ram_write_curve(struct it87_data *data, int nr,
				  const u8 *curve)
{
	u16 base = it87_h2ram_vector_base(data, nr);
	int i, err;

	for (i = 1; i < it87_h2ram_curve_size(data); i++) {
		err = it87_h2ram_write_checked(data, base + i, curve[i]);
		if (err)
			return err;
	}
	return it87_h2ram_write_checked(data, base, curve[0]);
}

/* Fallback when the detected engine has no private temperature mapping. */
static int it87_h2ram_physical_source(struct it87_data *data, u8 original)
{
	int i, val;

	original &= 0x0f;
	if (original < 9) {
		val = data->read(data, 0x902 + original);
		if (val > 0 && val < 127)
			return original;
	}
	for (i = 0; i < 9; i++) {
		val = data->read(data, 0x902 + i);
		if (val > 0 && val < 127)
			return i;
	}
	return -ENODATA;
}

static void it87_h2ram_flat_curve(const struct it87_data *data, u8 *curve,
				 u8 pwm, u8 source)
{
	int i, off;

	curve[0] = source; /* also clear shared hysteresis */
	curve[1] = 0;      /* Fan Stop: both G2 and G3 */
	curve[2] = 0;
	curve[3] = 127;
	curve[4] = pwm;
	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G2) {
		curve[5] &= BIT(7);
		for (i = 0; i < 3; i++) {
			off = 6 + i * 2;
			curve[off] = 127;
			curve[off + 1] = 0;
		}
	} else {
		curve[5] = 0;
		curve[6] &= ~GENMASK(2, 0);
		for (i = 0; i < IT87_H2RAM_MAX_EXTRA_VECTORS; i++) {
			off = 7 + i * 4;
			curve[off] = 127;
			curve[off + 1] = pwm;
			curve[off + 2] = 0;
			curve[off + 3] &= ~GENMASK(3, 0);
		}
	}
}

/*
 * Retain the first snapshot across manual/full transitions, duty updates
 * and sleep. On a failed update, put back the immediate pre-write image,
 * not the potentially different original firmware state.
 */
static int it87_h2ram_set_manual(struct it87_data *data, int nr, u8 pwm)
{
	u8 before[IT87_H2RAM_G3_VECTOR_SIZE], curve[IT87_H2RAM_G3_VECTOR_SIZE];
	u16 temp = it87_h2ram_private_temp(data, nr);
	bool saved = data->h2ram_vector_saved[nr];
	int source, old_temp = 0, err, rollback;

	data->h2ram_manual_flat[nr] = false;
	err = it87_h2ram_read_curve(data, nr, before);
	if (err)
		return err;
	if (temp) {
		old_temp = data->read(data, temp);
		if (old_temp < 0)
			return old_temp;
		source = 15;
	} else {
		source = it87_h2ram_physical_source(data, before[0]);
		if (source < 0)
			return source;
	}
	if (!saved) {
		memcpy(data->h2ram_curve_saved[nr], before,
		       it87_h2ram_curve_size(data));
		data->h2ram_temp_saved[nr] = old_temp;
		data->h2ram_vector_saved[nr] = true;
	}
	memcpy(curve, before, it87_h2ram_curve_size(data));
	it87_h2ram_flat_curve(data, curve, pwm, source);

	if (temp) {
		err = it87_h2ram_write_checked(data, temp, IT87_H2RAM_MANUAL_TEMP);
		if (err)
			goto rollback;
	}
	err = it87_h2ram_write_curve(data, nr, curve);
	if (err)
		goto rollback;

	data->h2ram_manual_flat[nr] = !!temp;
	data->pwm_duty[nr] = pwm;
	return 0;

rollback:
	rollback = it87_h2ram_write_curve(data, nr, before);
	if (temp && it87_h2ram_write_checked(data, temp, old_temp))
		rollback = -EIO;
	if (rollback)
		pr_warn("PWM%d H2RAM rollback failed; snapshot retained\n", nr + 1);
	else if (!saved)
		data->h2ram_vector_saved[nr] = false;
	return err;
}

/*
 * A software-owned flat curve with source 15 fixed at 25 C never reaches
 * its extra points at 127 C. Only Start PWM needs to change. Keep the
 * full programming path for acquisition, resume and physical sources.
 */
static int it87_h2ram_update_manual_duty(struct it87_data *data, int nr,
					u8 pwm)
{
	u16 base = it87_h2ram_vector_base(data, nr);
	u16 temp = it87_h2ram_private_temp(data, nr);
	int val, old;

	if (!temp || !data->h2ram_manual_flat[nr])
		return it87_h2ram_set_manual(data, nr, pwm);

	val = data->read(data, base);
	if (val < 0)
		return val;
	if (val != 15)
		return it87_h2ram_set_manual(data, nr, pwm);

	val = data->read(data, temp);
	if (val < 0)
		return val;
	if (val != IT87_H2RAM_MANUAL_TEMP)
		return it87_h2ram_set_manual(data, nr, pwm);

	old = data->read(data, base + 4);
	if (old < 0)
		return old;
	if (old != pwm) {
		data->write(data, base + 4, pwm);
		val = data->read(data, base + 4);
		if (val != pwm) {
			if (it87_h2ram_write_checked(data, base + 4, old)) {
				data->h2ram_manual_flat[nr] = false;
				pr_warn("PWM%d H2RAM duty rollback failed; snapshot retained\n",
					nr + 1);
			}
			return val < 0 ? val : -EIO;
		}
	}
	data->pwm_duty[nr] = pwm;
	return 0;
}

static int it87_h2ram_restore_vector(struct it87_data *data, int nr,
				      bool release)
{
	u16 temp = it87_h2ram_private_temp(data, nr);
	const u8 *curve = data->h2ram_curve_saved[nr];
	int err;

	data->h2ram_manual_flat[nr] = false;
	if (!data->h2ram_vector_saved[nr])
		return 0;

	/* Reconnect an original private source only after restoring its value. */
	if (temp && (curve[0] & 0x0f) == 15) {
		err = it87_h2ram_write_checked(data, temp, data->h2ram_temp_saved[nr]);
		if (err)
			return err;
	}
	err = it87_h2ram_write_curve(data, nr, curve);
	if (err)
		return err;
	/* Otherwise disconnect source 15 before giving its byte back. */
	if (temp && (curve[0] & 0x0f) != 15) {
		err = it87_h2ram_write_checked(data, temp, data->h2ram_temp_saved[nr]);
		if (err)
			return err;
	}
	if (release)
		data->h2ram_vector_saved[nr] = false;
	return 0;
}

static void it87_disable_extra_vectors(struct it87_data *data, int nr)
{
	u16 reg;
	int i;

	if (!it87_needs_extra_vector_disable(data))
		return;

	if (!data->extvec_enable_saved[nr]) {
		for (i = 0; i < 3; i++)
			data->extvec_saved[nr][i] = data->read(data,
					IT87_EXTVEC_B2_ENABLE(nr, i));
		data->extvec_saved[nr][3] =
			data->read(data, IT87_EXTVEC_B3_ENABLE(nr));
		data->extvec_enable_saved[nr] = true;
	}

	for (i = 0; i < 3; i++) {
		reg = IT87_EXTVEC_B2_ENABLE(nr, i);
		data->write(data, reg, data->read(data, reg) & ~BIT(7));
	}

	reg = IT87_EXTVEC_B3_ENABLE(nr);
	data->write(data, reg, data->read(data, reg) & ~GENMASK(5, 0));
}

static void it87_restore_extra_vectors(struct it87_data *data, int nr,
						bool release)
{
	int i;

	if (!data->extvec_enable_saved[nr])
		return;

	for (i = 0; i < 3; i++)
		data->write(data, IT87_EXTVEC_B2_ENABLE(nr, i),
			    data->extvec_saved[nr][i]);
	data->write(data, IT87_EXTVEC_B3_ENABLE(nr),
		    data->extvec_saved[nr][3]);
	if (release)
		data->extvec_enable_saved[nr] = false;
}

static int it87_curve_recover_native(struct it87_data *data, int nr);
static int it87_curve_commit(struct it87_data *data, int nr);

/* Put active software-owned channels back on their exact firmware snapshots. */
static int it87_restore_overrides_to_firmware(struct it87_data *data,
						bool release)
{
	u8 mask = data->pwm_override_mask;
	int i, err, ret = 0;

	for (i = 0; i < NUM_PWM; i++) {
		if (!(mask & BIT(i)))
			continue;

		if (it87_uses_h2ram_vectors(data, i)) {
			err = it87_h2ram_restore_vector(data, i, release);
			if (err) {
				pr_warn("PWM%d H2RAM restore failed: %d\n", i + 1, err);
				ret = err;
				continue;
			}
		} else if (data->pwm_state_saved[i]) {
			err = it87_curve_recover_native(data, i);
			if (err) {
				ret = err;
				continue;
			}
			it87_restore_conventional_pwm(data, i, release);
			it87_restore_extra_vectors(data, i, release);
		}
		if (release) {
			data->pwm_override_mask &= ~BIT(i);
			data->curve_pending[i].count = 0;
			data->curve_points[i].count = 0;
		}
	}

	/* Do not hand back the shared controller if a channel could not restore. */
	if (ret)
		return ret;
	return it87_h2ram_restore_global_snapshot(data, release);
}

/* Re-assert the exact software override after a successful system resume. */
static int it87_reapply_overrides(struct it87_data *data)
{
	u8 mask = data->pwm_override_mask;
	int i, err;

	if (!mask)
		return 0;

	for (i = 0; i < NUM_PWM; i++) {
		if (!(mask & BIT(i)))
			continue;

		if (it87_uses_h2ram_vectors(data, i)) {
			err = it87_h2ram_set_manual(data, i, data->pwm_override_duty[i]);
			if (err)
				return err;
			data->h2ram_pwm_mode[i] = data->pwm_override_mode[i];
		} else if (data->pwm_state_saved[i]) {
			err = it87_curve_recover_native(data, i);
			if (err)
				return err;
			it87_disable_extra_vectors(data, i);
			it87_reapply_conventional_pwm(data, i);
		}
	}

	/* Change shared ownership after the channel registers are ready. */
	if (it87_h2ram_override_mask(data))
		return it87_h2ram_take_control(data);
	return 0;
}

static void it87_update_pwm_ctrl(struct it87_data *data, int nr)
{
	u8 ctrl;

	if (it87_uses_h2ram_vectors(data, nr)) {
		/*
		 * While software owns a G2/G3/IT57xx channel, the authoritative
		 * manual duty is the Start PWM byte in the flattened vector.
		 *
		 * Read the duty feedback register for base G2/G3 channels in
		 * automatic mode. For IT57xx extensions leave pwm_duty unchanged;
		 * show_pwm() returns -ENODATA while the channel is
		 * firmware-controlled.
		 *
		 * Read the value back from hardware rather than merely returning
		 * the cached requested duty.
		 */
		if (data->pwm_override_mask & BIT(nr))
			data->pwm_duty[nr] =
				data->read(data, it87_h2ram_vector_base(data, nr) + 4);
		else if (!it87_is_it57xx_channel(data, nr))
			data->pwm_duty[nr] =
				data->read(data, it87_h2ram_pwm_feedback(data, nr));
		return;
	}

	ctrl = data->read(data, data->REG_PWM[nr]);
	data->pwm_ctrl[nr] = ctrl;
	if (has_newer_autopwm(data)) {
		data->pwm_temp_map[nr] = temp_map_from_reg(data, ctrl);
		data->pwm_duty[nr] = data->read(data, IT87_REG_PWM_DUTY[nr]);
	} else {
		if (ctrl & 0x80)	/* Automatic mode */
			data->pwm_temp_map[nr] = temp_map_from_reg(data, ctrl);
		else				/* Manual mode */
			data->pwm_duty[nr] = ctrl & 0x7f;
	}

	if (has_old_autopwm(data)) {
		int i;

		for (i = 0; i < 5 ; i++)
			data->auto_temp[nr][i] = data->read(data,
						IT87_REG_AUTO_TEMP(nr, i));
		for (i = 0; i < 3 ; i++)
			data->auto_pwm[nr][i] = data->read(data,
						IT87_REG_AUTO_PWM(nr, i));
	} else if (has_newer_autopwm(data)) {
		int i;

		/*
		 * 0: temperature hysteresis (base + 5)
		 * 1: fan off temperature (base + 0)
		 * 2: fan start temperature (base + 1)
		 * 3: fan max temperature (base + 2)
		 */
		data->auto_temp[nr][0] =
			data->read(data, IT87_REG_AUTO_TEMP(nr, 5));

		for (i = 0; i < 3 ; i++)
			data->auto_temp[nr][i + 1] =
				data->read(data, IT87_REG_AUTO_TEMP(nr, i));
		/*
		 * 0: start pwm value (base + 3)
		 * 1: pwm slope (base + 4, 1/8th pwm)
		 */
		data->auto_pwm[nr][0] =
			data->read(data, IT87_REG_AUTO_TEMP(nr, 3));
		data->auto_pwm[nr][1] =
			data->read(data, IT87_REG_AUTO_TEMP(nr, 4));
	}
}

static int it87_lock(struct it87_data *data)
{
	int err;

	mutex_lock(&data->update_lock);
	err = it87_access_begin(data);
	if (err)
		mutex_unlock(&data->update_lock);
	return err;
}

static void it87_unlock(struct it87_data *data)
{
	it87_access_end(data);
	mutex_unlock(&data->update_lock);
}

/*
 * Device-managed teardown runs while the register backend and shared MMIO
 * bridge are still alive.  Restore every software-owned fan channel to the
 * exact state captured before takeover.
 */
static void it87_restore_firmware_state(void *arg)
{
	struct it87_data *data = arg;
	int err;

	if (data->pwm_override_mask || data->h2ram_smartfan_orig_valid) {
		err = it87_lock(data);
		if (err) {
			pr_warn("unable to restore firmware fan state during teardown: %d\n",
				err);
		} else {
			err = it87_restore_overrides_to_firmware(data, true);
			if (err)
				pr_warn("firmware fan state restore failed: %d\n", err);
			data->suspend_defaults_restored = false;
			it87_unlock(data);
		}
	}

	err = it87_restore_gigabyte_noise_input(data);
	if (err)
		pr_warn("unable to restore Gigabyte noise input routing during teardown: %d\n",
			err);
}

static void it87_update_in_low(struct it87_data *data)
{
	u8 low = data->read(data, IT87_REG_VIN_LOW[0]);
	u8 high = data->read(data, IT87_REG_VIN_LOW[1]);
	int i;

	for (i = 0; i < 4; i++)
		data->in_low[i] = (low >> (i * 2)) & 0x03;
	for (i = 0; i < 3; i++)
		data->in_low[4 + i] = (high >> (i * 2)) & 0x03;
	data->in_low[8] = high >> 6;
}

static struct it87_data *it87_update_device(struct device *dev)
{
	struct it87_data *data = dev_get_drvdata(dev);
	struct it87_data *ret = data;
	u16 tach_lsb, tach_msb;
	int err;
	int i;

	mutex_lock(&data->update_lock);

	if (time_after64(get_jiffies_64(), data->last_updated + HZ + HZ / 2) ||
		         !data->valid) {
		err = it87_access_begin(data);
		if (err) {
			ret = ERR_PTR(err);
			goto unlock;
		}
		if (update_vbat) {
			/*
			 * Cleared after each update, so reenable.  Value
			 * returned by this read will be previous value
			 */
			data->write(data, IT87_REG_CONFIG,
				    data->read(data, IT87_REG_CONFIG) | 0x40);
		}
		for (i = 0; i < NUM_VIN; i++) {
			if (!(data->has_in & BIT(i)))
				continue;

			data->in[i][0] = data->read(data, IT87_REG_VIN[i]);

			/* VBAT and AVCC don't have limit registers */
			if (i >= NUM_VIN_LIMIT)
				continue;

			data->in[i][1] = data->read(data, IT87_REG_VIN_MIN(i));
			data->in[i][2] = data->read(data, IT87_REG_VIN_MAX(i));
		}
		if (has_10bit_adc(data))
			it87_update_in_low(data);

		for (i = 0; i < NUM_FAN; i++) {
			/* Skip disabled fans */
			if (!(data->has_fan & BIT(i)))
				continue;

			/*
			 * IT879x G3 and IT57xx tachometers live in H2RAM.  Handle
			 * them before the legacy register arrays; fan7 has no legacy
			 * EC register slot at all.  Only fanN_input is meaningful for
			 * these channels; the legacy EC min/alarm/beep/divisor state
			 * does not describe the H2RAM tachometer path.
			 */
			if (it87_h2ram_tach_regs(data, i, &tach_lsb, &tach_msb)) {
				data->fan[i][0] = data->read(data, tach_lsb);
				data->fan[i][0] |= data->read(data, tach_msb) << 8;
				continue;
			}

			data->fan[i][1] = data->read(data,
					data->REG_FAN_MIN[i]);
			data->fan[i][0] = data->read(data, data->REG_FAN[i]);
			/* Add high byte if in 16-bit mode */
			if (has_16bit_fans(data)) {
				data->fan[i][0] |= data->read(data,
						data->REG_FANX[i]) << 8;
				data->fan[i][1] |= data->read(data,
						data->REG_FANX_MIN[i]) << 8;
			}
		}
		for (i = 0; i < NUM_TEMP; i++) {
			if (!(data->has_temp & BIT(i)))
				continue;
			data->temp[i][0] =
				data->read(data, IT87_REG_TEMP(i));

			if (i >= data->num_temp_limit)
				continue;

			if (i < data->num_temp_offset)
				data->temp[i][3] =
				  data->read(data, data->REG_TEMP_OFFSET[i]);

			data->temp[i][1] =
				data->read(data, data->REG_TEMP_LOW[i]);
			data->temp[i][2] =
				data->read(data, data->REG_TEMP_HIGH[i]);
		}

		/* Newer chips don't have clock dividers */
		if ((data->has_fan & 0x07) && !has_16bit_fans(data)) {
			i = data->read(data, IT87_REG_FAN_DIV);
			data->fan_div[0] = i & 0x07;
			data->fan_div[1] = (i >> 3) & 0x07;
			data->fan_div[2] = (i & 0x40) ? 3 : 1;
		}

		data->alarms =
			data->read(data, IT87_REG_ALARM1) |
			(data->read(data, IT87_REG_ALARM2) << 8) |
			(data->read(data, IT87_REG_ALARM3) << 16);
		data->beeps = data->read(data, IT87_REG_BEEP_ENABLE);

		data->fan_main_ctrl = data->read(data, IT87_REG_FAN_MAIN_CTRL);
		data->fan_ctl = data->read(data, IT87_REG_FAN_CTL);
		if (data->h2ram_sf_gen == IT87_H2RAM_SF_G1)
			data->g1_smartfan = data->read(data, IT87_SMARTFAN_ENABLE);
		for (i = 0; i < NUM_PWM; i++) {
			if (!(data->has_pwm & BIT(i)))
				continue;
			it87_update_pwm_ctrl(data, i);
		}

		data->sensor = data->read(data, IT87_REG_TEMP_ENABLE);
		data->extra = data->read(data, IT87_REG_TEMP_EXTRA);
		/*
		 * The IT8705F does not have VID capability.
		 * The IT8718F and later don't use IT87_REG_VID for the
		 * same purpose.
		 */
		if (data->type == it8712 || data->type == it8716) {
			data->vid = data->read(data, IT87_REG_VID);
			/*
			 * The older IT8712F revisions had only 5 VID pins,
			 * but we assume it is always safe to read 6 bits.
			 */
			data->vid &= 0x3f;
		}
		data->last_updated = get_jiffies_64();
		data->valid = true;
		it87_access_end(data);
	}
unlock:
	mutex_unlock(&data->update_lock);
	return ret;
}

static ssize_t show_in(struct device *dev, struct device_attribute *attr,
		       char *buf)
{
	struct sensor_device_attribute_2 *sattr = to_sensor_dev_attr_2(attr);
	struct it87_data *data = it87_update_device(dev);
	int index = sattr->index;
	int nr = sattr->nr;

	if (IS_ERR(data))
		return PTR_ERR(data);

	if (index == 0) {
		int val = data->in[nr][0] * 4 + data->in_low[nr];

		return sprintf(buf, "%d\n",
			       DIV_ROUND_CLOSEST(val * adc_lsb(data, nr), 40));
	}

	return sprintf(buf, "%d\n", in_from_reg(data, nr, data->in[nr][index]));
}

static ssize_t set_in(struct device *dev, struct device_attribute *attr,
		      const char *buf, size_t count)
{
	struct sensor_device_attribute_2 *sattr = to_sensor_dev_attr_2(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	int index = sattr->index;
	int nr = sattr->nr;
	unsigned long val;
	int err;

	if (kstrtoul(buf, 10, &val) < 0)
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	data->in[nr][index] = in_to_reg(data, nr, val);
	data->write(data, index == 1 ? IT87_REG_VIN_MIN(nr)
				     : IT87_REG_VIN_MAX(nr),
		    data->in[nr][index]);
	it87_unlock(data);
	return count;
}

static SENSOR_DEVICE_ATTR_2(in0_input, S_IRUGO, show_in, NULL, 0, 0);
static SENSOR_DEVICE_ATTR_2(in0_min, S_IRUGO | S_IWUSR, show_in, set_in, 0, 1);
static SENSOR_DEVICE_ATTR_2(in0_max, S_IRUGO | S_IWUSR, show_in, set_in, 0, 2);

static SENSOR_DEVICE_ATTR_2(in1_input, S_IRUGO, show_in, NULL, 1, 0);
static SENSOR_DEVICE_ATTR_2(in1_min, S_IRUGO | S_IWUSR, show_in, set_in, 1, 1);
static SENSOR_DEVICE_ATTR_2(in1_max, S_IRUGO | S_IWUSR, show_in, set_in, 1, 2);

static SENSOR_DEVICE_ATTR_2(in2_input, S_IRUGO, show_in, NULL, 2, 0);
static SENSOR_DEVICE_ATTR_2(in2_min, S_IRUGO | S_IWUSR, show_in, set_in, 2, 1);
static SENSOR_DEVICE_ATTR_2(in2_max, S_IRUGO | S_IWUSR, show_in, set_in, 2, 2);

static SENSOR_DEVICE_ATTR_2(in3_input, S_IRUGO, show_in, NULL, 3, 0);
static SENSOR_DEVICE_ATTR_2(in3_min, S_IRUGO | S_IWUSR, show_in, set_in, 3, 1);
static SENSOR_DEVICE_ATTR_2(in3_max, S_IRUGO | S_IWUSR, show_in, set_in, 3, 2);

static SENSOR_DEVICE_ATTR_2(in4_input, S_IRUGO, show_in, NULL, 4, 0);
static SENSOR_DEVICE_ATTR_2(in4_min, S_IRUGO | S_IWUSR, show_in, set_in, 4, 1);
static SENSOR_DEVICE_ATTR_2(in4_max, S_IRUGO | S_IWUSR, show_in, set_in, 4, 2);

static SENSOR_DEVICE_ATTR_2(in5_input, S_IRUGO, show_in, NULL, 5, 0);
static SENSOR_DEVICE_ATTR_2(in5_min, S_IRUGO | S_IWUSR, show_in, set_in, 5, 1);
static SENSOR_DEVICE_ATTR_2(in5_max, S_IRUGO | S_IWUSR, show_in, set_in, 5, 2);

static SENSOR_DEVICE_ATTR_2(in6_input, S_IRUGO, show_in, NULL, 6, 0);
static SENSOR_DEVICE_ATTR_2(in6_min, S_IRUGO | S_IWUSR, show_in, set_in, 6, 1);
static SENSOR_DEVICE_ATTR_2(in6_max, S_IRUGO | S_IWUSR, show_in, set_in, 6, 2);

static SENSOR_DEVICE_ATTR_2(in7_input, S_IRUGO, show_in, NULL, 7, 0);
static SENSOR_DEVICE_ATTR_2(in7_min, S_IRUGO | S_IWUSR, show_in, set_in, 7, 1);
static SENSOR_DEVICE_ATTR_2(in7_max, S_IRUGO | S_IWUSR, show_in, set_in, 7, 2);

static SENSOR_DEVICE_ATTR_2(in8_input, S_IRUGO, show_in, NULL, 8, 0);
static SENSOR_DEVICE_ATTR_2(in9_input, S_IRUGO, show_in, NULL, 9, 0);
static SENSOR_DEVICE_ATTR_2(in10_input, S_IRUGO, show_in, NULL, 10, 0);
static SENSOR_DEVICE_ATTR_2(in11_input, S_IRUGO, show_in, NULL, 11, 0);
static SENSOR_DEVICE_ATTR_2(in12_input, S_IRUGO, show_in, NULL, 12, 0);

/*
 * Gigabyte's BIOSes set the high limit for the voltage regulator to 129 to
 * 150 degrees C on boards with these chips and turn its alarm on, so the
 * limit must be an unsigned number.
 */
static bool it87_temp_max_unsigned(const struct it87_data *data)
{
	switch (data->type) {
	case it8686:
	case it8688:
	case it8689:
	case it8696:
	case it8698:
		return true;
	default:
		return false;
	}
}

/* Up to 6 temperatures */
static ssize_t show_temp(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct sensor_device_attribute_2 *sattr = to_sensor_dev_attr_2(attr);
	int nr = sattr->nr;
	int index = sattr->index;
	struct it87_data *data = it87_update_device(dev);
	int reg;

	if (IS_ERR(data))
		return PTR_ERR(data);

	reg = data->temp[nr][index];
	if (index == 2 && it87_temp_max_unsigned(data))
		reg = (u8)reg;

	return sprintf(buf, "%d\n", TEMP_FROM_REG(reg));
}

static ssize_t set_temp(struct device *dev, struct device_attribute *attr,
			const char *buf, size_t count)
{
	struct sensor_device_attribute_2 *sattr = to_sensor_dev_attr_2(attr);
	int nr = sattr->nr;
	int index = sattr->index;
	struct it87_data *data = dev_get_drvdata(dev);
	long val;
	u8 reg, regval;
	int err;

	if (kstrtol(buf, 10, &val) < 0)
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	switch (index) {
	default:
	case 1:
		reg = data->REG_TEMP_LOW[nr];
		break;
	case 2:
		reg = data->REG_TEMP_HIGH[nr];
		break;
	case 3:
		regval = data->read(data, IT87_REG_BEEP_ENABLE);
		if (!(regval & 0x80)) {
			regval |= 0x80;
			data->write(data, IT87_REG_BEEP_ENABLE, regval);
		}
		data->valid = false;
		reg = data->REG_TEMP_OFFSET[nr];
		break;
	}

	if (index == 2 && it87_temp_max_unsigned(data))
		data->temp[nr][index] =
			DIV_ROUND_CLOSEST(clamp_val(val, 0, 255000), 1000);
	else
		data->temp[nr][index] = TEMP_TO_REG(val);
	data->write(data, reg, data->temp[nr][index]);
	it87_unlock(data);
	return count;
}

static SENSOR_DEVICE_ATTR_2(temp1_input, S_IRUGO, show_temp, NULL, 0, 0);
static SENSOR_DEVICE_ATTR_2(temp1_min, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    0, 1);
static SENSOR_DEVICE_ATTR_2(temp1_max, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    0, 2);
static SENSOR_DEVICE_ATTR_2(temp1_offset, S_IRUGO | S_IWUSR, show_temp,
			    set_temp, 0, 3);
static SENSOR_DEVICE_ATTR_2(temp2_input, S_IRUGO, show_temp, NULL, 1, 0);
static SENSOR_DEVICE_ATTR_2(temp2_min, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    1, 1);
static SENSOR_DEVICE_ATTR_2(temp2_max, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    1, 2);
static SENSOR_DEVICE_ATTR_2(temp2_offset, S_IRUGO | S_IWUSR, show_temp,
			    set_temp, 1, 3);
static SENSOR_DEVICE_ATTR_2(temp3_input, S_IRUGO, show_temp, NULL, 2, 0);
static SENSOR_DEVICE_ATTR_2(temp3_min, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    2, 1);
static SENSOR_DEVICE_ATTR_2(temp3_max, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    2, 2);
static SENSOR_DEVICE_ATTR_2(temp3_offset, S_IRUGO | S_IWUSR, show_temp,
			    set_temp, 2, 3);
static SENSOR_DEVICE_ATTR_2(temp4_input, S_IRUGO, show_temp, NULL, 3, 0);
static SENSOR_DEVICE_ATTR_2(temp4_min, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    3, 1);
static SENSOR_DEVICE_ATTR_2(temp4_max, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    3, 2);
static SENSOR_DEVICE_ATTR_2(temp4_offset, S_IRUGO | S_IWUSR, show_temp,
			    set_temp, 3, 3);
static SENSOR_DEVICE_ATTR_2(temp5_input, S_IRUGO, show_temp, NULL, 4, 0);
static SENSOR_DEVICE_ATTR_2(temp5_min, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    4, 1);
static SENSOR_DEVICE_ATTR_2(temp5_max, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    4, 2);
static SENSOR_DEVICE_ATTR_2(temp5_offset, S_IRUGO | S_IWUSR, show_temp,
			    set_temp, 4, 3);
static SENSOR_DEVICE_ATTR_2(temp6_input, S_IRUGO, show_temp, NULL, 5, 0);
static SENSOR_DEVICE_ATTR_2(temp6_min, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    5, 1);
static SENSOR_DEVICE_ATTR_2(temp6_max, S_IRUGO | S_IWUSR, show_temp, set_temp,
			    5, 2);
static SENSOR_DEVICE_ATTR_2(temp6_offset, S_IRUGO | S_IWUSR, show_temp,
			    set_temp, 5, 3);

static const u8 temp_types_8686[NUM_TEMP][9] = {
	{ 0, 8, 8, 8, 8, 8, 8, 8, 7 },
	{ 0, 6, 8, 8, 6, 0, 0, 0, 7 },
	{ 0, 6, 5, 8, 6, 0, 0, 0, 7 },
	{ 4, 8, 8, 8, 8, 8, 8, 8, 7 },
	{ 4, 6, 8, 8, 6, 0, 0, 0, 7 },
	{ 4, 6, 5, 8, 6, 0, 0, 0, 7 },
};

static int get_temp_type(struct it87_data *data, int index)
{
	u8 reg, extra;
	int ttype, type = 0;

	if (has_bank_sel(data)) {
		u8 src1, src2;

		src1 = (data->temp_src[index / 2] >> ((index % 2) * 4)) & 0x0f;

		switch (data->type) {
		case it8686:
		case it8688:
		case it8689:
		case it8696:
		case it8698:
			if (src1 < 9)
				type = temp_types_8686[index][src1];
			break;
		case it8625:
			if (index < 3)
				break;
			fallthrough; /* special Linux kernel function */
		case it8655:
		case it8665:
			if (src1 < 3) {
				index = src1;
				break;
			}
			src2 = data->temp_src[3];
			switch (src1) {
			case 3:
				type = (src2 & BIT(index)) ? 6 : 5;
				break;
			case 4 ... 8:
				type = (src2 & BIT(index)) ? 4 : 6;
				break;
			case 9:
				type = (src2 & BIT(index)) ? 5 : 0;
				break;
			default:
				break;
			}
			return type;
		default:
			return 0;
		}
	}
	if (type)
		return type;

	/* Dectect PECI vs. AMDTSI */
	ttype = 6;
	if ((has_temp_peci(data, index)) || data->type == it8721 ||
			data->type == it8720) {
		extra = data->read(data, IT87_REG_IFSEL);
		if ((extra & 0x70) == 0x40)
			ttype = 5;
	}

	reg = data->read(data, IT87_REG_TEMP_ENABLE);

	/* Per chip special detection */
	switch (data->type) {
	case it8622:
		if (!(reg & 0xc0) && index == 3)
			type = ttype;
		break;
	default:
		break;
	}

	if (type || index >= 3)
		return type;

	extra = data->read(data, IT87_REG_TEMP_EXTRA);

	if ((has_temp_peci(data, index) && (reg >> 6 == index + 1)) ||
			(has_temp_old_peci(data, index) && (extra & 0x80)))
		type = ttype;	/* Intel PECI or AMDTSI */
	else if (reg & BIT(index))
		type = 3;	/* thermal diode */
	else if (reg & BIT(index + 3))
		type = 4;	/* thermistor */

	return type;
}

static ssize_t show_temp_type(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	int type, err;

	err = it87_lock(data);
	if (err)
		return err;
	type = get_temp_type(data, sensor_attr->index);
	it87_unlock(data);

	return sprintf(buf, "%d\n", type);
}

static ssize_t set_temp_type(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	int nr = sensor_attr->index;

	struct it87_data *data = dev_get_drvdata(dev);
	long val;
	u8 reg, extra;
	int err;

	if (kstrtol(buf, 10, &val) < 0)
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	reg = data->read(data, IT87_REG_TEMP_ENABLE);
	reg &= ~(1 << nr);
	reg &= ~(8 << nr);
	if (has_temp_peci(data, nr) && (reg >> 6 == nr + 1 || val == 6))
		reg &= 0x3f;
	extra = data->read(data, IT87_REG_TEMP_EXTRA);
	if (has_temp_old_peci(data, nr) && ((extra & 0x80) || val == 6))
		extra &= 0x7f;
	if (val == 2) {	/* backwards compatibility */
		dev_warn(dev,
			 "Sensor type 2 is deprecated, please use 4 instead\n");
		val = 4;
	}
	/* 3 = thermal diode; 4 = thermistor; 6 = Intel PECI; 0 = disabled */
	if (val == 3)
		reg |= 1 << nr;
	else if (val == 4)
		reg |= 8 << nr;
	else if (has_temp_peci(data, nr) && val == 6)
		reg |= (nr + 1) << 6;
	else if (has_temp_old_peci(data, nr) && val == 6)
		extra |= 0x80;
	else if (val != 0) {
		count = -EINVAL;
		goto unlock;
	}

	data->sensor = reg;
	data->extra = extra;
	data->write(data, IT87_REG_TEMP_ENABLE, data->sensor);
	if (has_temp_old_peci(data, nr))
		data->write(data, IT87_REG_TEMP_EXTRA, data->extra);
	data->valid = false;	/* Force cache refresh */
unlock:
	it87_unlock(data);
	return count;
}

static SENSOR_DEVICE_ATTR(temp1_type, S_IRUGO | S_IWUSR, show_temp_type,
			  set_temp_type, 0);
static SENSOR_DEVICE_ATTR(temp2_type, S_IRUGO | S_IWUSR, show_temp_type,
			  set_temp_type, 1);
static SENSOR_DEVICE_ATTR(temp3_type, S_IRUGO | S_IWUSR, show_temp_type,
			  set_temp_type, 2);
static SENSOR_DEVICE_ATTR(temp4_type, S_IRUGO | S_IWUSR, show_temp_type,
			  set_temp_type, 3);
static SENSOR_DEVICE_ATTR(temp5_type, S_IRUGO | S_IWUSR, show_temp_type,
			  set_temp_type, 4);
static SENSOR_DEVICE_ATTR(temp6_type, S_IRUGO | S_IWUSR, show_temp_type,
			  set_temp_type, 5);

/* 6 Fans */

static int pwm_mode(const struct it87_data *data, int nr)
{
	if (it87_uses_h2ram_vectors(data, nr))
		return data->h2ram_pwm_mode[nr];
	if (data->pwm_override_mask & BIT(nr))
		return data->pwm_override_mode[nr];

	/* G1 firmware can drive the EC in manual mode under SmartFan. */
	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G1 &&
	    nr < IT87_H2RAM_BASE_FANS) {
		if (data->g1_smartfan < 0)
			return data->g1_smartfan;
		if (data->g1_smartfan & BIT(0))
			return 2;
	}

	if (has_fanctl_onoff(data) && nr < 3 &&
	    !(data->fan_main_ctrl & BIT(nr)))
		return 0;			/* Full speed */
	if (data->pwm_ctrl[nr] & 0x80)
		return 2;			/* Automatic mode */
	if ((!has_fanctl_onoff(data) || nr >= 3) &&
	    data->pwm_duty[nr] == pwm_to_reg(data, 0xff))
		return 0;			/* Full speed */

	return 1;				/* Manual mode */
}

static ssize_t show_fan(struct device *dev, struct device_attribute *attr,
			char *buf)
{
	struct sensor_device_attribute_2 *sattr = to_sensor_dev_attr_2(attr);
	int nr = sattr->nr;
	int index = sattr->index;
	int speed;
	struct it87_data *data = it87_update_device(dev);

	if (IS_ERR(data))
		return PTR_ERR(data);

	if (index == 0 && it87_h2ram_tach_channel(data, nr)) {
		/* G3/IT57xx H2RAM stores the fan speed directly in RPM. */
		speed = data->fan[nr][0];
		if (speed == 0xffff)
			speed = 0;
	} else {
		speed = has_16bit_fans(data) ?
			FAN16_FROM_REG(data->fan[nr][index]) :
			FAN_FROM_REG(data->fan[nr][index],
				     DIV_FROM_REG(data->fan_div[nr]));
	}
	return sprintf(buf, "%d\n", speed);
}

static ssize_t show_fan_div(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = it87_update_device(dev);
	int nr = sensor_attr->index;

	if (IS_ERR(data))
		return PTR_ERR(data);

	return sprintf(buf, "%lu\n", DIV_FROM_REG(data->fan_div[nr]));
}

static ssize_t show_pwm_enable(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = it87_update_device(dev);
	int nr = sensor_attr->index;
	int mode;

	if (IS_ERR(data))
		return PTR_ERR(data);

	mode = pwm_mode(data, nr);
	if (mode < 0)
		return mode;

	return sprintf(buf, "%d\n", mode);
}

static ssize_t show_pwm(struct device *dev, struct device_attribute *attr,
			char *buf)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = it87_update_device(dev);
	int nr = sensor_attr->index;
	int mode;

	if (IS_ERR(data))
		return PTR_ERR(data);

	mode = pwm_mode(data, nr);
	if (mode < 0)
		return mode;

	/* Full speed is a logical override, regardless of the duty register. */
	if (mode == 0)
		return sprintf(buf, "%d\n", 255);

	/*
	 * Return live duty feedback in automatic mode for base G2/G3
	 * channels only. Other controllers return -ENODATA in automatic
	 * mode. IT57xx extensions report Start PWM in manual mode only
	 * while software owns the flattened curve.
	 */
	if (mode == 2 && !it87_uses_h2ram_vectors(data, nr))
		return -ENODATA;
	if (it87_is_it57xx_channel(data, nr) &&
	    (mode == 2 || !(data->pwm_override_mask & BIT(nr))))
		return -ENODATA;

	return sprintf(buf, "%d\n", it87_uses_h2ram_vectors(data, nr) ?
		       data->pwm_duty[nr] : pwm_from_reg(data, data->pwm_duty[nr]));
}

static ssize_t show_pwm_freq(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = it87_update_device(dev);
	int nr = sensor_attr->index;
	unsigned int freq;
	int index;

	if (IS_ERR(data))
		return PTR_ERR(data);

	if (has_pwm_freq2(data) && nr == 1)
		index = (data->extra >> 4) & 0x07;
	else
		index = (data->fan_ctl >> 4) & 0x07;

	freq = pwm_freq[index] / (has_newer_autopwm(data) ? 256 : 128);

	return sprintf(buf, "%u\n", freq);
}

static ssize_t set_fan(struct device *dev, struct device_attribute *attr,
		       const char *buf, size_t count)
{
	struct sensor_device_attribute_2 *sattr = to_sensor_dev_attr_2(attr);
	int nr = sattr->nr;
	int index = sattr->index;

	struct it87_data *data = dev_get_drvdata(dev);
	long val;
	int err;
	u8 reg;

	if (kstrtol(buf, 10, &val) < 0)
		return -EINVAL;

	if (val < 0)
		val = 0;

	err = it87_lock(data);
	if (err)
		return err;

	if (has_16bit_fans(data)) {
		data->fan[nr][index] = FAN16_TO_REG(val);
		data->write(data, data->REG_FAN_MIN[nr],
			    data->fan[nr][index] & 0xff);
		data->write(data, data->REG_FANX_MIN[nr],
			    data->fan[nr][index] >> 8);
	} else {
		reg = data->read(data, IT87_REG_FAN_DIV);
		switch (nr) {
		case 0:
			data->fan_div[nr] = reg & 0x07;
			break;
		case 1:
			data->fan_div[nr] = (reg >> 3) & 0x07;
			break;
		case 2:
			data->fan_div[nr] = (reg & 0x40) ? 3 : 1;
			break;
		}
		data->fan[nr][index] =
		  FAN_TO_REG(val, DIV_FROM_REG(data->fan_div[nr]));
		data->write(data, data->REG_FAN_MIN[nr], data->fan[nr][index]);
	}
	it87_unlock(data);
	return count;
}

static ssize_t set_fan_div(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	int nr = sensor_attr->index;
	unsigned long val;
	int min, err;
	u8 old;

	if (kstrtoul(buf, 10, &val) < 0)
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	old = data->read(data, IT87_REG_FAN_DIV);

	/* Save fan min limit */
	min = FAN_FROM_REG(data->fan[nr][1], DIV_FROM_REG(data->fan_div[nr]));

	switch (nr) {
	case 0:
	case 1:
		data->fan_div[nr] = DIV_TO_REG(val);
		break;
	case 2:
		if (val < 8)
			data->fan_div[nr] = 1;
		else
			data->fan_div[nr] = 3;
	}
	val = old & 0x80;
	val |= (data->fan_div[0] & 0x07);
	val |= (data->fan_div[1] & 0x07) << 3;
	if (data->fan_div[2] == 3)
		val |= 0x1 << 6;
	data->write(data, IT87_REG_FAN_DIV, val);

	/* Restore fan min limit */
	data->fan[nr][1] = FAN_TO_REG(min, DIV_FROM_REG(data->fan_div[nr]));
	data->write(data, data->REG_FAN_MIN[nr], data->fan[nr][1]);
	it87_unlock(data);
	return count;
}

/* Returns 0 if OK, -EINVAL otherwise */
static int check_trip_points(struct device *dev, int nr)
{
	const struct it87_data *data = dev_get_drvdata(dev);
	int i, err = 0;

	if (has_old_autopwm(data)) {
		for (i = 0; i < 3; i++) {
			if (data->auto_temp[nr][i] > data->auto_temp[nr][i + 1])
				err = -EINVAL;
		}
		for (i = 0; i < 2; i++) {
			if (data->auto_pwm[nr][i] > data->auto_pwm[nr][i + 1])
				err = -EINVAL;
		}
	} else if (has_newer_autopwm(data)) {
		for (i = 1; i < 3; i++) {
			if (data->auto_temp[nr][i] > data->auto_temp[nr][i + 1])
				err = -EINVAL;
		}
	}

	if (err) {
		dev_err(dev,
			"Inconsistent trip points, not switching to automatic mode\n");
		dev_err(dev, "Adjust the trip points and try again\n");
	}
	return err;
}

static ssize_t set_pwm_enable(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	int nr = sensor_attr->index;
	long val;
	int err;
	u8 pwm;

	if (kstrtol(buf, 10, &val) < 0 || val < 0 || val > 2)
		return -EINVAL;

	if (!it87_uses_h2ram_vectors(data, nr) &&
	    !it87_uses_conventional_override(data, nr))
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	if (data->suspend_defaults_restored) {
		err = -EBUSY;
		goto unlock_error;
	}

	it87_update_pwm_ctrl(data, nr);

	if (data->curve_recovery[nr].count) {
		err = it87_curve_recover_native(data, nr);
		if (err)
			goto unlock_error;
		it87_update_pwm_ctrl(data, nr);
	}
	if (val == 2 && (data->curve_pending[nr].count ||
			 data->curve_points[nr].count)) {
		err = it87_curve_commit(data, nr);
		if (err)
			goto unlock_error;
		goto unlock_enable;
	}

	if (it87_uses_h2ram_vectors(data, nr)) {
		if (val == 2) {
			err = it87_h2ram_restore_vector(data, nr, true);
			if (err)
				goto unlock_error;
			data->h2ram_pwm_mode[nr] = 2;
			data->pwm_override_mask &= ~BIT(nr);
			err = it87_h2ram_release_control_if_idle(data);
			if (err)
				goto unlock_error;
		} else {
			if (val == 0) {
				pwm = 255;
			} else if (!(data->pwm_override_mask & BIT(nr))) {
				int duty;

				/* Use Start PWM when entering manual mode on IT57xx. */
				if (it87_is_it57xx_channel(data, nr))
					duty = data->read(data,
						it87_h2ram_vector_base(data, nr) + 4);
				else
					duty = data->read(data, it87_h2ram_pwm_feedback(data, nr));
				if (duty < 0) {
					err = duty;
					goto unlock_error;
				}
				pwm = duty;
			} else {
				pwm = data->pwm_override_duty[nr];
			}
			err = it87_h2ram_set_manual(data, nr, pwm);
			if (err) {
				/* A failed rollback must remain recoverable via mode 2. */
				if (data->h2ram_vector_saved[nr] &&
				    !(data->pwm_override_mask & BIT(nr))) {
					data->pwm_override_mask |= BIT(nr);
					data->pwm_override_mode[nr] = 0;
					data->pwm_override_duty[nr] = 255;
				}
				goto unlock_error;
			}
			data->pwm_override_mask |= BIT(nr);
			err = it87_h2ram_take_control(data);
			if (err) {
				if (!it87_h2ram_restore_vector(data, nr, true)) {
					data->pwm_override_mask &= ~BIT(nr);
					data->h2ram_pwm_mode[nr] = 2;
					if (it87_h2ram_release_control_if_idle(data))
						pr_warn("SmartFan restore failed\n");
				} else {
					data->pwm_override_mode[nr] = 0;
					data->pwm_override_duty[nr] = 255;
				}
				goto unlock_error;
			}
			data->pwm_override_mode[nr] = val;
			data->pwm_override_duty[nr] = pwm;
			data->h2ram_pwm_mode[nr] = val;
		}
		it87_unlock(data);
		return count;
	}

	if (val == 2) {
		bool have_snapshot = data->pwm_state_saved[nr];
		bool saved_auto = have_snapshot &&
			it87_conventional_is_auto(data, nr,
						  data->pwm_ctrl_saved[nr],
						  data->fan_main_ctrl_saved_bits);
		bool h2ram_g1 = data->h2ram_sf_gen == IT87_H2RAM_SF_G1;

		if (it87_has_shared_fan_ctl(data, nr))
			data->fan_main_ctrl =
				data->read(data, IT87_REG_FAN_MAIN_CTRL);

		/* No takeover to undo; leave an already-automatic channel alone. */
		if (!have_snapshot && !h2ram_g1 &&
		    it87_conventional_is_auto(data, nr, data->pwm_ctrl[nr],
					      data->fan_main_ctrl))
			goto unlock_enable;

		/*
		 * Reinstating a saved automatic configuration needs no rebuilt
		 * curve. An explicit transition from a previously nonautomatic
		 * state must still validate its trip points.
		 */
		if (!saved_auto && !h2ram_g1 && check_trip_points(dev, nr) < 0) {
			err = -EINVAL;
			goto unlock_error;
		}

		it87_restore_conventional_pwm(data, nr, true);
		if (!h2ram_g1 &&
		    !it87_conventional_is_auto(data, nr, data->pwm_ctrl[nr],
					      data->fan_main_ctrl))
			it87_enable_conventional_auto(data, nr);

		/* Extra vectors are enabled only after the primary state is safe. */
		it87_restore_extra_vectors(data, nr, true);
		data->pwm_override_mask &= ~BIT(nr);

		if (h2ram_g1) {
			err = it87_h2ram_release_control_if_idle(data);
			if (err)
				goto unlock_error;
		}
	} else {
		it87_save_conventional_pwm(data, nr);
		it87_disable_extra_vectors(data, nr);

		pwm = val == 0 ? pwm_to_reg(data, 0xff) : data->pwm_duty[nr];
		data->pwm_override_mask |= BIT(nr);
		data->pwm_override_mode[nr] = val;
		it87_apply_conventional_override(data, nr, val, pwm);

		/* G1 changes 0x947 only after its EC override is programmed. */
		if (data->h2ram_sf_gen == IT87_H2RAM_SF_G1) {
			err = it87_h2ram_take_control(data);
			if (err)
				goto unlock_error;
		}
		data->valid = false;
	}

unlock_enable:
	it87_unlock(data);
	return count;

unlock_error:
	it87_unlock(data);
	return err;
}

static ssize_t set_pwm(struct device *dev, struct device_attribute *attr,
		       const char *buf, size_t count)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	int nr = sensor_attr->index;
	long val;
	int err;

	if (kstrtol(buf, 10, &val) < 0 || val < 0 || val > 255)
		return -EINVAL;

	if (!it87_uses_h2ram_vectors(data, nr) &&
	    !it87_uses_conventional_override(data, nr))
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	if (data->suspend_defaults_restored || data->curve_recovery[nr].count) {
		count = -EBUSY;
		goto unlock;
	}

	if (it87_uses_h2ram_vectors(data, nr)) {
		if (data->h2ram_pwm_mode[nr] != 1) {
			count = -EBUSY;
			goto unlock;
		}

		if (!(data->pwm_override_mask & BIT(nr))) {
			count = -EBUSY;
			goto unlock;
		}
		err = it87_h2ram_update_manual_duty(data, nr, val);
		if (err) {
			count = err;
			goto unlock;
		}
		data->pwm_override_duty[nr] = val;
		goto unlock;
	}

	if (data->pwm_override_mask & BIT(nr)) {
		if (data->pwm_override_mode[nr] != 1) {
			count = -EBUSY;
			goto unlock;
		}

		/* Do not overwrite Start PWM if firmware has retaken control. */
		if (data->read(data, data->REG_PWM[nr]) & BIT(7)) {
			count = -EBUSY;
			goto unlock;
		}
		if (it87_has_shared_fan_ctl(data, nr) &&
		    !(data->read(data, IT87_REG_FAN_MAIN_CTRL) & BIT(nr))) {
			count = -EBUSY;
			goto unlock;
		}

		it87_override_pwm_duty(data, nr, pwm_to_reg(data, val));
		goto unlock;
	}

	it87_update_pwm_ctrl(data, nr);
	if (data->pwm_ctrl[nr] & BIT(7)) {
		/*
		 * Legacy controllers allow staging a duty in software before
		 * selecting manual mode. No register is modified in that case.
		 */
		if (has_newer_autopwm(data))
			count = -EBUSY;
		else
			data->pwm_duty[nr] = pwm_to_reg(data, val);
		goto unlock;
	}

	/*
	 * A channel may already be in manual mode at probe. Snapshot before
	 * the first direct write and retain its manual-mode state for resume.
	 */
	if (it87_has_shared_fan_ctl(data, nr) &&
	    !(data->read(data, IT87_REG_FAN_MAIN_CTRL) & BIT(nr))) {
		count = -EBUSY;
		goto unlock;
	}

	it87_save_conventional_pwm(data, nr);
	it87_disable_extra_vectors(data, nr);
	data->pwm_override_mask |= BIT(nr);
	data->pwm_override_mode[nr] = 1;
	it87_apply_conventional_override(data, nr, 1, pwm_to_reg(data, val));
	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G1) {
		err = it87_h2ram_take_control(data);
		if (err) {
			count = err;
			goto unlock;
		}
	}
	data->valid = false;
unlock:
	it87_unlock(data);
	return count;
}

static ssize_t set_pwm_freq(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	int nr = sensor_attr->index;
	unsigned long val;
	int err;
	int i;

	if (kstrtoul(buf, 10, &val) < 0)
		return -EINVAL;

	val = clamp_val(val, 0, 1000000);
	val *= has_newer_autopwm(data) ? 256 : 128;

	/* Search for the nearest available frequency */
	for (i = 0; i < ARRAY_SIZE(pwm_freq) - 1; i++) {
		if (val > (pwm_freq[i] + pwm_freq[i + 1]) / 2)
			break;
	}

	err = it87_lock(data);
	if (err)
		return err;

	if (nr == 0) {
		data->fan_ctl = data->read(data, IT87_REG_FAN_CTL) & 0x8f;
		data->fan_ctl |= i << 4;
		data->write(data, IT87_REG_FAN_CTL, data->fan_ctl);
	} else {
		data->extra = data->read(data, IT87_REG_TEMP_EXTRA) & 0x8f;
		data->extra |= i << 4;
		data->write(data, IT87_REG_TEMP_EXTRA, data->extra);
	}
	it87_unlock(data);
	return count;
}

static ssize_t show_pwm_temp_map(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = it87_update_device(dev);
	int nr = sensor_attr->index;

	if (IS_ERR(data))
		return PTR_ERR(data);

	if (data->pwm_temp_map[nr] >= NUM_TEMP ||
	    !(data->has_temp & BIT(data->pwm_temp_map[nr])))
		return -ENODATA;
	return sprintf(buf, "%lu\n", BIT(data->pwm_temp_map[nr]));
}

static ssize_t set_pwm_temp_map(struct device *dev,
				struct device_attribute *attr, const char *buf,
				size_t count)
{
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	int nr = sensor_attr->index;
	unsigned long val;
	int err;
	u8 map;

	if (kstrtoul(buf, 10, &val) < 0)
		return -EINVAL;

	if (!val || !is_power_of_2(val) || val >= BIT(NUM_TEMP))
		return -EINVAL;

	map = __ffs(val);
	if (map >= data->pwm_num_temp_map || !(data->has_temp & BIT(map)))
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	if (data->suspend_defaults_restored) {
		it87_unlock(data);
		return -EBUSY;
	}

	it87_update_pwm_ctrl(data, nr);
	data->pwm_temp_map[nr] = map;

	/*
	 * Temperature selection is an explicit configuration change, not
	 * part of the temporary override. Preserve it in the snapshot
	 * whenever that control byte contains a temperature selection.
	 */
	if (data->pwm_state_saved[nr] &&
	    (has_newer_autopwm(data) || (data->pwm_ctrl_saved[nr] & BIT(7)))) {
		data->pwm_ctrl_saved[nr] &=
			~(data->pwm_temp_map_mask << data->pwm_temp_map_shift);
		data->pwm_ctrl_saved[nr] |= map << data->pwm_temp_map_shift;
	}

	/* Legacy manual control uses these bits for duty, not temperature. */
	if ((data->pwm_ctrl[nr] & BIT(7)) ||
	    (data->pwm_state_saved[nr] && has_newer_autopwm(data))) {
		data->pwm_ctrl[nr] = temp_map_to_reg(data, nr, map);
		data->write(data, data->REG_PWM[nr], data->pwm_ctrl[nr]);
		if (data->pwm_modified[nr] & IT87_PWM_MOD_CTRL)
			data->pwm_ctrl_override[nr] = data->pwm_ctrl[nr];
	}
	it87_unlock(data);
	return count;
}

static ssize_t show_auto_pwm(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct it87_data *data = it87_update_device(dev);
	struct sensor_device_attribute_2 *sensor_attr =
			to_sensor_dev_attr_2(attr);
	int nr = sensor_attr->nr;
	int point = sensor_attr->index;

	if (IS_ERR(data))
		return PTR_ERR(data);

	return sprintf(buf, "%d\n",
		       pwm_from_reg(data, data->auto_pwm[nr][point]));
}

static ssize_t set_auto_pwm(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct it87_data *data = dev_get_drvdata(dev);
	struct sensor_device_attribute_2 *sensor_attr =
			to_sensor_dev_attr_2(attr);
	int nr = sensor_attr->nr;
	int point = sensor_attr->index;
	int regaddr;
	long val;
	int err;

	if (kstrtol(buf, 10, &val) < 0 || val < 0 || val > 255)
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	if (data->suspend_defaults_restored) {
		it87_unlock(data);
		return -EBUSY;
	}

	/* Start PWM cannot be edited while its register holds an override. */
	if (has_newer_autopwm(data) &&
	    (data->pwm_modified[nr] & IT87_PWM_MOD_DUTY)) {
		it87_unlock(data);
		return -EBUSY;
	}

	data->auto_pwm[nr][point] = pwm_to_reg(data, val);
	if (has_newer_autopwm(data)) {
		regaddr = IT87_REG_AUTO_TEMP(nr, 3);
		/* An on/off override may have saved but not modified Start PWM. */
		if (data->pwm_state_saved[nr])
			data->pwm_duty_saved[nr] = data->auto_pwm[nr][point];
	} else {
		regaddr = IT87_REG_AUTO_PWM(nr, point);
	}
	data->write(data, regaddr, data->auto_pwm[nr][point]);
	it87_unlock(data);
	return count;
}

static ssize_t show_auto_pwm_slope(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	struct it87_data *data = it87_update_device(dev);
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	int nr = sensor_attr->index;

	if (IS_ERR(data))
		return PTR_ERR(data);

	return sprintf(buf, "%d\n", data->auto_pwm[nr][1] & 0x7f);
}

static ssize_t set_auto_pwm_slope(struct device *dev,
				  struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct it87_data *data = dev_get_drvdata(dev);
	struct sensor_device_attribute *sensor_attr = to_sensor_dev_attr(attr);
	int nr = sensor_attr->index;
	unsigned long val;
	int err;

	if (kstrtoul(buf, 10, &val) < 0 || val > 127)
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	data->auto_pwm[nr][1] = (data->auto_pwm[nr][1] & 0x80) | val;
	data->write(data, IT87_REG_AUTO_TEMP(nr, 4), data->auto_pwm[nr][1]);
	it87_unlock(data);
	return count;
}

static ssize_t show_auto_temp(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct it87_data *data = it87_update_device(dev);
	struct sensor_device_attribute_2 *sensor_attr =
			to_sensor_dev_attr_2(attr);
	int nr = sensor_attr->nr;
	int point = sensor_attr->index;
	int reg;

	if (IS_ERR(data))
		return PTR_ERR(data);

	if (has_old_autopwm(data) || point)
		reg = data->auto_temp[nr][point];
	else
		reg = data->auto_temp[nr][1] - (data->auto_temp[nr][0] & 0x1f);

	return sprintf(buf, "%d\n", TEMP_FROM_REG(reg));
}

static ssize_t set_auto_temp(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct it87_data *data = dev_get_drvdata(dev);
	struct sensor_device_attribute_2 *sensor_attr =
			to_sensor_dev_attr_2(attr);
	int nr = sensor_attr->nr;
	int point = sensor_attr->index;
	long val;
	int reg;
	int err;

	if (kstrtol(buf, 10, &val) < 0 || val < -128000 || val > 127000)
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	if (has_newer_autopwm(data) && !point) {
		reg = data->auto_temp[nr][1] - TEMP_TO_REG(val);
		reg = clamp_val(reg, 0, 0x1f) | (data->auto_temp[nr][0] & 0xe0);
		data->auto_temp[nr][0] = reg;
		data->write(data, IT87_REG_AUTO_TEMP(nr, 5), reg);
	} else {
		reg = TEMP_TO_REG(val);
		data->auto_temp[nr][point] = reg;
		if (has_newer_autopwm(data))
			point--;
		data->write(data, IT87_REG_AUTO_TEMP(nr, point), reg);
	}
	it87_unlock(data);
	return count;
}

static SENSOR_DEVICE_ATTR_2(fan1_input, S_IRUGO, show_fan, NULL, 0, 0);
static SENSOR_DEVICE_ATTR_2(fan1_min, S_IRUGO | S_IWUSR, show_fan, set_fan,
			    0, 1);
static SENSOR_DEVICE_ATTR(fan1_div, S_IRUGO | S_IWUSR, show_fan_div,
			  set_fan_div, 0);

static SENSOR_DEVICE_ATTR_2(fan2_input, S_IRUGO, show_fan, NULL, 1, 0);
static SENSOR_DEVICE_ATTR_2(fan2_min, S_IRUGO | S_IWUSR, show_fan, set_fan,
			    1, 1);
static SENSOR_DEVICE_ATTR(fan2_div, S_IRUGO | S_IWUSR, show_fan_div,
			  set_fan_div, 1);

static SENSOR_DEVICE_ATTR_2(fan3_input, S_IRUGO, show_fan, NULL, 2, 0);
static SENSOR_DEVICE_ATTR_2(fan3_min, S_IRUGO | S_IWUSR, show_fan, set_fan,
			    2, 1);
static SENSOR_DEVICE_ATTR(fan3_div, S_IRUGO | S_IWUSR, show_fan_div,
			  set_fan_div, 2);

static SENSOR_DEVICE_ATTR_2(fan4_input, S_IRUGO, show_fan, NULL, 3, 0);
static SENSOR_DEVICE_ATTR_2(fan4_min, S_IRUGO | S_IWUSR, show_fan, set_fan,
			    3, 1);

static SENSOR_DEVICE_ATTR_2(fan5_input, S_IRUGO, show_fan, NULL, 4, 0);
static SENSOR_DEVICE_ATTR_2(fan5_min, S_IRUGO | S_IWUSR, show_fan, set_fan,
			    4, 1);

static SENSOR_DEVICE_ATTR_2(fan6_input, S_IRUGO, show_fan, NULL, 5, 0);
static SENSOR_DEVICE_ATTR_2(fan6_min, S_IRUGO | S_IWUSR, show_fan, set_fan,
			    5, 1);

/* IT57xx v2 can extend the secondary controller to a seventh fan. */
static SENSOR_DEVICE_ATTR_2(fan7_input, S_IRUGO, show_fan, NULL, 6, 0);

static SENSOR_DEVICE_ATTR(pwm1_enable, S_IRUGO | S_IWUSR,
			  show_pwm_enable, set_pwm_enable, 0);
static SENSOR_DEVICE_ATTR(pwm1, S_IRUGO | S_IWUSR, show_pwm, set_pwm, 0);
static SENSOR_DEVICE_ATTR(pwm1_freq, S_IRUGO | S_IWUSR, show_pwm_freq,
			  set_pwm_freq, 0);
static SENSOR_DEVICE_ATTR(pwm1_auto_channels_temp, S_IRUGO,
			  show_pwm_temp_map, set_pwm_temp_map, 0);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_point1_pwm, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 0, 0);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_point2_pwm, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 0, 1);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_point3_pwm, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 0, 2);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_point4_pwm, S_IRUGO,
			    show_auto_pwm, NULL, 0, 3);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_point1_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 0, 1);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_point1_temp_hyst, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 0, 0);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_point2_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 0, 2);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_point3_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 0, 3);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_point4_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 0, 4);
static SENSOR_DEVICE_ATTR_2(pwm1_auto_start, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 0, 0);
static SENSOR_DEVICE_ATTR(pwm1_auto_slope, S_IRUGO | S_IWUSR,
			  show_auto_pwm_slope, set_auto_pwm_slope, 0);

static SENSOR_DEVICE_ATTR(pwm2_enable, S_IRUGO | S_IWUSR,
			  show_pwm_enable, set_pwm_enable, 1);
static SENSOR_DEVICE_ATTR(pwm2, S_IRUGO | S_IWUSR, show_pwm, set_pwm, 1);
static SENSOR_DEVICE_ATTR(pwm2_freq, S_IRUGO, show_pwm_freq, set_pwm_freq, 1);
static SENSOR_DEVICE_ATTR(pwm2_auto_channels_temp, S_IRUGO,
			  show_pwm_temp_map, set_pwm_temp_map, 1);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_point1_pwm, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 1, 0);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_point2_pwm, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 1, 1);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_point3_pwm, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 1, 2);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_point4_pwm, S_IRUGO,
			    show_auto_pwm, NULL, 1, 3);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_point1_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 1, 1);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_point1_temp_hyst, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 1, 0);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_point2_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 1, 2);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_point3_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 1, 3);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_point4_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 1, 4);
static SENSOR_DEVICE_ATTR_2(pwm2_auto_start, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 1, 0);
static SENSOR_DEVICE_ATTR(pwm2_auto_slope, S_IRUGO | S_IWUSR,
			  show_auto_pwm_slope, set_auto_pwm_slope, 1);

static SENSOR_DEVICE_ATTR(pwm3_enable, S_IRUGO | S_IWUSR,
			  show_pwm_enable, set_pwm_enable, 2);
static SENSOR_DEVICE_ATTR(pwm3, S_IRUGO | S_IWUSR, show_pwm, set_pwm, 2);
static SENSOR_DEVICE_ATTR(pwm3_freq, S_IRUGO, show_pwm_freq, NULL, 2);
static SENSOR_DEVICE_ATTR(pwm3_auto_channels_temp, S_IRUGO,
			  show_pwm_temp_map, set_pwm_temp_map, 2);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_point1_pwm, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 2, 0);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_point2_pwm, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 2, 1);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_point3_pwm, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 2, 2);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_point4_pwm, S_IRUGO,
			    show_auto_pwm, NULL, 2, 3);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_point1_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 2, 1);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_point1_temp_hyst, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 2, 0);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_point2_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 2, 2);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_point3_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 2, 3);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_point4_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 2, 4);
static SENSOR_DEVICE_ATTR_2(pwm3_auto_start, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 2, 0);
static SENSOR_DEVICE_ATTR(pwm3_auto_slope, S_IRUGO | S_IWUSR,
			  show_auto_pwm_slope, set_auto_pwm_slope, 2);

static SENSOR_DEVICE_ATTR(pwm4_enable, S_IRUGO | S_IWUSR,
			  show_pwm_enable, set_pwm_enable, 3);
static SENSOR_DEVICE_ATTR(pwm4, S_IRUGO | S_IWUSR, show_pwm, set_pwm, 3);
static SENSOR_DEVICE_ATTR(pwm4_freq, S_IRUGO, show_pwm_freq, NULL, 3);
static SENSOR_DEVICE_ATTR(pwm4_auto_channels_temp, S_IRUGO,
			  show_pwm_temp_map, set_pwm_temp_map, 3);
static SENSOR_DEVICE_ATTR_2(pwm4_auto_point1_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 3, 1);
static SENSOR_DEVICE_ATTR_2(pwm4_auto_point1_temp_hyst, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 3, 0);
static SENSOR_DEVICE_ATTR_2(pwm4_auto_point2_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 3, 2);
static SENSOR_DEVICE_ATTR_2(pwm4_auto_point3_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 3, 3);
static SENSOR_DEVICE_ATTR_2(pwm4_auto_start, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 3, 0);
static SENSOR_DEVICE_ATTR(pwm4_auto_slope, S_IRUGO | S_IWUSR,
			  show_auto_pwm_slope, set_auto_pwm_slope, 3);

static SENSOR_DEVICE_ATTR(pwm5_enable, S_IRUGO | S_IWUSR,
			  show_pwm_enable, set_pwm_enable, 4);
static SENSOR_DEVICE_ATTR(pwm5, S_IRUGO | S_IWUSR, show_pwm, set_pwm, 4);
static SENSOR_DEVICE_ATTR(pwm5_freq, S_IRUGO, show_pwm_freq, NULL, 4);
static SENSOR_DEVICE_ATTR(pwm5_auto_channels_temp, S_IRUGO,
			  show_pwm_temp_map, set_pwm_temp_map, 4);
static SENSOR_DEVICE_ATTR_2(pwm5_auto_point1_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 4, 1);
static SENSOR_DEVICE_ATTR_2(pwm5_auto_point1_temp_hyst, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 4, 0);
static SENSOR_DEVICE_ATTR_2(pwm5_auto_point2_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 4, 2);
static SENSOR_DEVICE_ATTR_2(pwm5_auto_point3_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 4, 3);
static SENSOR_DEVICE_ATTR_2(pwm5_auto_start, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 4, 0);
static SENSOR_DEVICE_ATTR(pwm5_auto_slope, S_IRUGO | S_IWUSR,
			  show_auto_pwm_slope, set_auto_pwm_slope, 4);

static SENSOR_DEVICE_ATTR(pwm6_enable, S_IRUGO | S_IWUSR,
			  show_pwm_enable, set_pwm_enable, 5);
static SENSOR_DEVICE_ATTR(pwm6, S_IRUGO | S_IWUSR, show_pwm, set_pwm, 5);
static SENSOR_DEVICE_ATTR(pwm6_freq, S_IRUGO, show_pwm_freq, NULL, 5);
static SENSOR_DEVICE_ATTR(pwm6_auto_channels_temp, S_IRUGO,
			  show_pwm_temp_map, set_pwm_temp_map, 5);
static SENSOR_DEVICE_ATTR_2(pwm6_auto_point1_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 5, 1);
static SENSOR_DEVICE_ATTR_2(pwm6_auto_point1_temp_hyst, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 5, 0);
static SENSOR_DEVICE_ATTR_2(pwm6_auto_point2_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 5, 2);
static SENSOR_DEVICE_ATTR_2(pwm6_auto_point3_temp, S_IRUGO | S_IWUSR,
			    show_auto_temp, set_auto_temp, 5, 3);
static SENSOR_DEVICE_ATTR_2(pwm6_auto_start, S_IRUGO | S_IWUSR,
			    show_auto_pwm, set_auto_pwm, 5, 0);
static SENSOR_DEVICE_ATTR(pwm6_auto_slope, S_IRUGO | S_IWUSR,
			  show_auto_pwm_slope, set_auto_pwm_slope, 5);

static SENSOR_DEVICE_ATTR(pwm7_enable, S_IRUGO | S_IWUSR,
			  show_pwm_enable, set_pwm_enable, 6);
static SENSOR_DEVICE_ATTR(pwm7, S_IRUGO | S_IWUSR, show_pwm, set_pwm, 6);

/* Alarms */
static ssize_t show_alarms(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct it87_data *data = it87_update_device(dev);

	if (IS_ERR(data))
		return PTR_ERR(data);

	return sprintf(buf, "%u\n", data->alarms);
}
static DEVICE_ATTR(alarms, S_IRUGO, show_alarms, NULL);

static ssize_t show_alarm(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct it87_data *data = it87_update_device(dev);
	int bitnr = to_sensor_dev_attr(attr)->index;

	if (IS_ERR(data))
		return PTR_ERR(data);

	return sprintf(buf, "%u\n", (data->alarms >> bitnr) & 1);
}

/*
 * The third alarm register only covers temperatures 1 to 5 on the IT8686E and
 * later. The sixth one is reported in the first register, next to the fans.
 */
static ssize_t show_temp6_alarm(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct it87_data *data = it87_update_device(dev);
	int bitnr = to_sensor_dev_attr(attr)->index;

	if (IS_ERR(data))
		return PTR_ERR(data);

	switch (data->type) {
	case it8686:
	case it8688:
	case it8689:
	case it8696:
	case it8698:
		bitnr = 5;
		break;
	default:
		break;
	}

	return sprintf(buf, "%u\n", (data->alarms >> bitnr) & 1);
}

static ssize_t clear_intrusion(struct device *dev,
			       struct device_attribute *attr, const char *buf,
			       size_t count)
{
	struct it87_data *data = dev_get_drvdata(dev);
	int err, config;
	long val;

	if (kstrtol(buf, 10, &val) < 0 || val != 0)
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	config = data->read(data, IT87_REG_CONFIG);
	config |= BIT(5);
	data->write(data, IT87_REG_CONFIG, config);
	/* Invalidate cache to force re-read */
	data->valid = false;
	it87_unlock(data);
	return count;
}

static SENSOR_DEVICE_ATTR(in0_alarm, S_IRUGO, show_alarm, NULL, 8);
static SENSOR_DEVICE_ATTR(in1_alarm, S_IRUGO, show_alarm, NULL, 9);
static SENSOR_DEVICE_ATTR(in2_alarm, S_IRUGO, show_alarm, NULL, 10);
static SENSOR_DEVICE_ATTR(in3_alarm, S_IRUGO, show_alarm, NULL, 11);
static SENSOR_DEVICE_ATTR(in4_alarm, S_IRUGO, show_alarm, NULL, 12);
static SENSOR_DEVICE_ATTR(in5_alarm, S_IRUGO, show_alarm, NULL, 13);
static SENSOR_DEVICE_ATTR(in6_alarm, S_IRUGO, show_alarm, NULL, 14);
static SENSOR_DEVICE_ATTR(in7_alarm, S_IRUGO, show_alarm, NULL, 15);
static SENSOR_DEVICE_ATTR(fan1_alarm, S_IRUGO, show_alarm, NULL, 0);
static SENSOR_DEVICE_ATTR(fan2_alarm, S_IRUGO, show_alarm, NULL, 1);
static SENSOR_DEVICE_ATTR(fan3_alarm, S_IRUGO, show_alarm, NULL, 2);
static SENSOR_DEVICE_ATTR(fan4_alarm, S_IRUGO, show_alarm, NULL, 3);
static SENSOR_DEVICE_ATTR(fan5_alarm, S_IRUGO, show_alarm, NULL, 6);
static SENSOR_DEVICE_ATTR(fan6_alarm, S_IRUGO, show_alarm, NULL, 7);
static SENSOR_DEVICE_ATTR(temp1_alarm, S_IRUGO, show_alarm, NULL, 16);
static SENSOR_DEVICE_ATTR(temp2_alarm, S_IRUGO, show_alarm, NULL, 17);
static SENSOR_DEVICE_ATTR(temp3_alarm, S_IRUGO, show_alarm, NULL, 18);
static SENSOR_DEVICE_ATTR(temp4_alarm, S_IRUGO, show_alarm, NULL, 19);
static SENSOR_DEVICE_ATTR(temp5_alarm, S_IRUGO, show_alarm, NULL, 20);
static SENSOR_DEVICE_ATTR(temp6_alarm, S_IRUGO, show_temp6_alarm, NULL, 21);
static SENSOR_DEVICE_ATTR(intrusion0_alarm, S_IRUGO | S_IWUSR,
			  show_alarm, clear_intrusion, 4);

static ssize_t show_beep(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct it87_data *data = it87_update_device(dev);
	int bitnr = to_sensor_dev_attr(attr)->index;

	if (IS_ERR(data))
		return PTR_ERR(data);

	return sprintf(buf, "%u\n", (data->beeps >> bitnr) & 1);
}

static ssize_t set_beep(struct device *dev, struct device_attribute *attr,
			const char *buf, size_t count)
{
	int bitnr = to_sensor_dev_attr(attr)->index;
	struct it87_data *data = dev_get_drvdata(dev);
	long val;
	int err;

	if (kstrtol(buf, 10, &val) < 0 || (val != 0 && val != 1))
		return -EINVAL;

	err = it87_lock(data);
	if (err)
		return err;

	data->beeps = data->read(data, IT87_REG_BEEP_ENABLE);
	if (val)
		data->beeps |= BIT(bitnr);
	else
		data->beeps &= ~BIT(bitnr);
	data->write(data, IT87_REG_BEEP_ENABLE, data->beeps);
	it87_unlock(data);
	return count;
}

static SENSOR_DEVICE_ATTR(in0_beep, S_IRUGO | S_IWUSR,
			  show_beep, set_beep, 1);
static SENSOR_DEVICE_ATTR(in1_beep, S_IRUGO, show_beep, NULL, 1);
static SENSOR_DEVICE_ATTR(in2_beep, S_IRUGO, show_beep, NULL, 1);
static SENSOR_DEVICE_ATTR(in3_beep, S_IRUGO, show_beep, NULL, 1);
static SENSOR_DEVICE_ATTR(in4_beep, S_IRUGO, show_beep, NULL, 1);
static SENSOR_DEVICE_ATTR(in5_beep, S_IRUGO, show_beep, NULL, 1);
static SENSOR_DEVICE_ATTR(in6_beep, S_IRUGO, show_beep, NULL, 1);
static SENSOR_DEVICE_ATTR(in7_beep, S_IRUGO, show_beep, NULL, 1);
/* fanX_beep writability is set later */
static SENSOR_DEVICE_ATTR(fan1_beep, S_IRUGO, show_beep, set_beep, 0);
static SENSOR_DEVICE_ATTR(fan2_beep, S_IRUGO, show_beep, set_beep, 0);
static SENSOR_DEVICE_ATTR(fan3_beep, S_IRUGO, show_beep, set_beep, 0);
static SENSOR_DEVICE_ATTR(fan4_beep, S_IRUGO, show_beep, set_beep, 0);
static SENSOR_DEVICE_ATTR(fan5_beep, S_IRUGO, show_beep, set_beep, 0);
static SENSOR_DEVICE_ATTR(fan6_beep, S_IRUGO, show_beep, set_beep, 0);
static SENSOR_DEVICE_ATTR(temp1_beep, S_IRUGO | S_IWUSR,
			  show_beep, set_beep, 2);
static SENSOR_DEVICE_ATTR(temp2_beep, S_IRUGO, show_beep, NULL, 2);
static SENSOR_DEVICE_ATTR(temp3_beep, S_IRUGO, show_beep, NULL, 2);
static SENSOR_DEVICE_ATTR(temp4_beep, S_IRUGO, show_beep, NULL, 2);
static SENSOR_DEVICE_ATTR(temp5_beep, S_IRUGO, show_beep, NULL, 2);
static SENSOR_DEVICE_ATTR(temp6_beep, S_IRUGO, show_beep, NULL, 2);

static ssize_t show_vrm_reg(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct it87_data *data = dev_get_drvdata(dev);

	return sprintf(buf, "%u\n", data->vrm);
}

static ssize_t store_vrm_reg(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct it87_data *data = dev_get_drvdata(dev);
	unsigned long val;

	if (kstrtoul(buf, 10, &val) < 0)
		return -EINVAL;

	data->vrm = val;

	return count;
}
static DEVICE_ATTR(vrm, S_IRUGO | S_IWUSR, show_vrm_reg, store_vrm_reg);

static ssize_t show_vid_reg(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct it87_data *data = it87_update_device(dev);

	if (IS_ERR(data))
		return PTR_ERR(data);

	return sprintf(buf, "%ld\n", (long)vid_from_reg(data->vid, data->vrm));
}
static DEVICE_ATTR(cpu0_vid, S_IRUGO, show_vid_reg, NULL);

static ssize_t show_label(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	static const char * const labels[] = {
		"+5V",
		"5VSB",
		"Vbat",
		"AVCC",
	};
	static const char * const labels_it8721[] = {
		"+3.3V",
		"3VSB",
		"Vbat",
		"+3.3V",
	};
	struct it87_data *data = dev_get_drvdata(dev);
	int nr = to_sensor_dev_attr(attr)->index;
	const char *label;

	if (has_vin3_5v(data) && nr == 0)
		label = labels[0];
	else if (has_scaling(data))
		label = labels_it8721[nr];
	else
		label = labels[nr];

	return sprintf(buf, "%s\n", label);
}
static SENSOR_DEVICE_ATTR(in3_label, S_IRUGO, show_label, NULL, 0);
static SENSOR_DEVICE_ATTR(in7_label, S_IRUGO, show_label, NULL, 1);
static SENSOR_DEVICE_ATTR(in8_label, S_IRUGO, show_label, NULL, 2);
/* AVCC3 */
static SENSOR_DEVICE_ATTR(in9_label, S_IRUGO, show_label, NULL, 3);

static ssize_t gigabyte_siv_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	if (!gigabyte_siv_valid)
		return sprintf(buf, "unavailable\n");

	return sprintf(buf, "%08llX\n", (unsigned long long)gigabyte_siv);
}

static ssize_t gigabyte_lid_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	if (!gigabyte_lid_valid)
		return sprintf(buf, "unavailable\n");

	return sprintf(buf, "%08llX\n", (unsigned long long)gigabyte_lid);
}

static DEVICE_ATTR_RO(gigabyte_siv);
static DEVICE_ATTR_RO(gigabyte_lid);

static struct attribute *gigabyte_id_attributes[] = {
	&dev_attr_gigabyte_siv.attr,
	&dev_attr_gigabyte_lid.attr,
	NULL
};

static const struct attribute_group gigabyte_id_group = {
	.attrs = gigabyte_id_attributes,
};

static int __init gigabyte_ids_init(void)
{
	int ret;

	gigabyte_dmi_valid = dmi_check_system(gigabyte_dmi_table);
	if (!gigabyte_dmi_valid)
		return 0;

	gigabyte_siv_valid = !gigabyte_read_id(GIGABYTE_SMI_CMD_SIV_ID,
						       &gigabyte_siv);
	gigabyte_lid_valid = !gigabyte_read_id(GIGABYTE_SMI_CMD_LED_ID,
						       &gigabyte_lid);

	if (gigabyte_siv_valid)
		pr_info("Gigabyte SIV ID = %08llX\n",
			(unsigned long long)gigabyte_siv);
	else
		pr_warn("Failed to read Gigabyte SIV ID\n");

	if (gigabyte_lid_valid)
		pr_info("Gigabyte LID ID = %08llX\n",
			(unsigned long long)gigabyte_lid);
	else
		pr_warn("Failed to read Gigabyte LID ID\n");

	gigabyte_class = class_create("gigabyte");
	if (IS_ERR(gigabyte_class)) {
		ret = PTR_ERR(gigabyte_class);
		gigabyte_class = NULL;
		return ret;
	}

	gigabyte_dev = device_create(gigabyte_class, NULL, MKDEV(0, 0), NULL,
				      "id");
	if (IS_ERR(gigabyte_dev)) {
		ret = PTR_ERR(gigabyte_dev);
		gigabyte_dev = NULL;
		class_destroy(gigabyte_class);
		gigabyte_class = NULL;
		return ret;
	}

	ret = sysfs_create_group(&gigabyte_dev->kobj, &gigabyte_id_group);
	if (ret) {
		device_unregister(gigabyte_dev);
		gigabyte_dev = NULL;
		class_destroy(gigabyte_class);
		gigabyte_class = NULL;
	}

	return ret;
}

static void gigabyte_ids_exit(void)
{
	if (gigabyte_dev) {
		sysfs_remove_group(&gigabyte_dev->kobj, &gigabyte_id_group);
		device_unregister(gigabyte_dev);
		gigabyte_dev = NULL;
	}

	if (gigabyte_class) {
		class_destroy(gigabyte_class);
		gigabyte_class = NULL;
	}

	gigabyte_siv_valid = false;
	gigabyte_lid_valid = false;
	gigabyte_dmi_valid = false;
}

struct it87_noise_point {
	u16 mv;
	u8 db;
};

/*
 * Common Gigabyte noise calibration used by all actively supported AMD and
 * Intel SIVs. The vendor utility performs nearest-neighbor lookup rather
 * than interpolation.
 */
static const struct it87_noise_point it87_gigabyte_noise_curve[] = {
	{  240, 30 }, {  270, 33 }, {  320, 40 }, {  340, 44 },
	{  360, 47 }, {  380, 50 }, {  400, 53 }, {  430, 56 },
	{  460, 60 }, {  500, 62 }, {  540, 65 }, {  580, 68 },
	{  620, 70 }, {  670, 71 }, {  730, 72 }, {  790, 73 },
	{  860, 74 }, {  940, 75 }, { 1040, 76 }, { 1140, 77 },
	{ 1230, 78 }, { 1280, 79 }, { 1330, 80 }, { 1380, 81 },
	{ 1430, 82 }, { 1490, 83 }, { 1540, 84 }, { 1600, 85 },
	{ 1620, 86 }, { 1650, 87 }, { 1680, 88 }, { 1710, 89 },
	{ 1730, 90 },
};

static int it87_gigabyte_noise_from_raw(u8 raw)
{
	int mv = raw * IT87_GIGABYTE_NOISE_ADC_MV;
	int best = 0;
	int best_delta;
	int delta;
	int i;

	if (mv <= IT87_GIGABYTE_NOISE_CUTOFF_MV)
		return 0;

	best_delta = mv > it87_gigabyte_noise_curve[0].mv ?
		     mv - it87_gigabyte_noise_curve[0].mv :
		     it87_gigabyte_noise_curve[0].mv - mv;

	for (i = 1; i < ARRAY_SIZE(it87_gigabyte_noise_curve); i++) {
		delta = mv > it87_gigabyte_noise_curve[i].mv ?
			mv - it87_gigabyte_noise_curve[i].mv :
			it87_gigabyte_noise_curve[i].mv - mv;
		if (delta < best_delta) {
			best = i;
			best_delta = delta;
		}
	}

	return it87_gigabyte_noise_curve[best].db;
}

static ssize_t noise1_input_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	struct it87_data *data = dev_get_drvdata(dev);
	int raw;
	int err;

	if (!data->has_noise)
		return -ENODEV;

	err = it87_lock(data);
	if (err)
		return err;

	raw = data->read(data, IT87_REG_VIN[IT87_GIGABYTE_NOISE_VIN]);
	it87_unlock(data);

	/* Vendor behavior: an individual failed read becomes 0 V -> 0 dB. */
	if (raw < 0)
		raw = 0;

	return sprintf(buf, "%d\n",
		       it87_gigabyte_noise_from_raw((u8)raw));
}

static ssize_t noise1_label_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "Noise Level\n");
}

static DEVICE_ATTR_RO(noise1_input);
static DEVICE_ATTR_RO(noise1_label);

static struct attribute *it87_attributes_noise[] = {
	&dev_attr_noise1_input.attr,
	&dev_attr_noise1_label.attr,
	NULL
};

static const struct attribute_group it87_group_noise = {
	.attrs = it87_attributes_noise,
};

static umode_t it87_in_is_visible(struct kobject *kobj,
				  struct attribute *attr, int index)
{
	struct device *dev = kobj_to_dev(kobj);
	struct it87_data *data = dev_get_drvdata(dev);
	int i = index / 5;	/* voltage index */
	int a = index % 5;	/* attribute index */

	if (index >= 40) {	/* in8 and higher only have input attributes */
		i = index - 40 + 8;
		a = 0;
	}

	if (!(data->has_in & BIT(i)))
		return 0;

	if (a == 4 && !data->has_beep)
		return 0;

	return attr->mode;
}

static struct attribute *it87_attributes_in[] = {
	&sensor_dev_attr_in0_input.dev_attr.attr,
	&sensor_dev_attr_in0_min.dev_attr.attr,
	&sensor_dev_attr_in0_max.dev_attr.attr,
	&sensor_dev_attr_in0_alarm.dev_attr.attr,
	&sensor_dev_attr_in0_beep.dev_attr.attr,	/* 4 */

	&sensor_dev_attr_in1_input.dev_attr.attr,
	&sensor_dev_attr_in1_min.dev_attr.attr,
	&sensor_dev_attr_in1_max.dev_attr.attr,
	&sensor_dev_attr_in1_alarm.dev_attr.attr,
	&sensor_dev_attr_in1_beep.dev_attr.attr,	/* 9 */

	&sensor_dev_attr_in2_input.dev_attr.attr,
	&sensor_dev_attr_in2_min.dev_attr.attr,
	&sensor_dev_attr_in2_max.dev_attr.attr,
	&sensor_dev_attr_in2_alarm.dev_attr.attr,
	&sensor_dev_attr_in2_beep.dev_attr.attr,	/* 14 */

	&sensor_dev_attr_in3_input.dev_attr.attr,
	&sensor_dev_attr_in3_min.dev_attr.attr,
	&sensor_dev_attr_in3_max.dev_attr.attr,
	&sensor_dev_attr_in3_alarm.dev_attr.attr,
	&sensor_dev_attr_in3_beep.dev_attr.attr,	/* 19 */

	&sensor_dev_attr_in4_input.dev_attr.attr,
	&sensor_dev_attr_in4_min.dev_attr.attr,
	&sensor_dev_attr_in4_max.dev_attr.attr,
	&sensor_dev_attr_in4_alarm.dev_attr.attr,
	&sensor_dev_attr_in4_beep.dev_attr.attr,	/* 24 */

	&sensor_dev_attr_in5_input.dev_attr.attr,
	&sensor_dev_attr_in5_min.dev_attr.attr,
	&sensor_dev_attr_in5_max.dev_attr.attr,
	&sensor_dev_attr_in5_alarm.dev_attr.attr,
	&sensor_dev_attr_in5_beep.dev_attr.attr,	/* 29 */

	&sensor_dev_attr_in6_input.dev_attr.attr,
	&sensor_dev_attr_in6_min.dev_attr.attr,
	&sensor_dev_attr_in6_max.dev_attr.attr,
	&sensor_dev_attr_in6_alarm.dev_attr.attr,
	&sensor_dev_attr_in6_beep.dev_attr.attr,	/* 34 */

	&sensor_dev_attr_in7_input.dev_attr.attr,
	&sensor_dev_attr_in7_min.dev_attr.attr,
	&sensor_dev_attr_in7_max.dev_attr.attr,
	&sensor_dev_attr_in7_alarm.dev_attr.attr,
	&sensor_dev_attr_in7_beep.dev_attr.attr,	/* 39 */

	&sensor_dev_attr_in8_input.dev_attr.attr,	/* 40 */
	&sensor_dev_attr_in9_input.dev_attr.attr,	/* 41 */
	&sensor_dev_attr_in10_input.dev_attr.attr,	/* 42 */
	&sensor_dev_attr_in11_input.dev_attr.attr,	/* 43 */
	&sensor_dev_attr_in12_input.dev_attr.attr,	/* 44 */
	NULL
};

static const struct attribute_group it87_group_in = {
	.attrs = it87_attributes_in,
	.is_visible = it87_in_is_visible,
};

/* Keep existing EC temperature numbers, and expose the nine aggregate
 * SmartFan mirrors as temp7..temp15 on the H2RAM hwmon device.
 */
#define IT87_MIRROR_TEMP_FIRST NUM_TEMP
#define IT87_MIRROR_TEMP_COUNT 9

static int it87_curve_read(struct it87_data *data, u16 reg);

static ssize_t show_mirror_temp(struct device *dev, struct device_attribute *attr,
				char *buf)
{
	struct it87_data *data = dev_get_drvdata(dev);
	struct sensor_device_attribute *sa = to_sensor_dev_attr(attr);
	int value, err;

	err = it87_lock(data);
	if (err)
		return err;
	value = it87_curve_read(data, 0x902 + sa->index);
	it87_unlock(data);
	if (value < 0)
		return value;
	if (value >= 127)
		return -ENODATA;
	return sprintf(buf, "%d\n", value * 1000);
}

static ssize_t show_mirror_label(struct device *dev, struct device_attribute *attr,
				 char *buf)
{
	struct sensor_device_attribute *sa = to_sensor_dev_attr(attr);

	return sprintf(buf, "SmartFan source %d\n", sa->index + 1);
}

#define MIRROR_ATTR(n, i) \
	static SENSOR_DEVICE_ATTR(temp##n##_input, 0444, show_mirror_temp, NULL, i); \
	static SENSOR_DEVICE_ATTR(temp##n##_label, 0444, show_mirror_label, NULL, i);
#define MIRROR_PTR(n) \
	&sensor_dev_attr_temp##n##_input.dev_attr.attr, \
	&sensor_dev_attr_temp##n##_label.dev_attr.attr,

MIRROR_ATTR(7, 0)
MIRROR_ATTR(8, 1)
MIRROR_ATTR(9, 2)
MIRROR_ATTR(10, 3)
MIRROR_ATTR(11, 4)
MIRROR_ATTR(12, 5)
MIRROR_ATTR(13, 6)
MIRROR_ATTR(14, 7)
MIRROR_ATTR(15, 8)

static umode_t it87_temp_is_visible(struct kobject *kobj,
				    struct attribute *attr, int index)
{
	struct device *dev = kobj_to_dev(kobj);
	struct it87_data *data = dev_get_drvdata(dev);
	int i = index / 7;	/* temperature index */
	int a = index % 7;	/* attribute index */

	if (index >= NUM_TEMP * 7)
		return data->h2ram_sf_gen == IT87_H2RAM_SF_G2 ||
		       data->h2ram_sf_gen == IT87_H2RAM_SF_G3 ? attr->mode : 0;

	if (!(data->has_temp & BIT(i)))
		return 0;

	if (a && i >= data->num_temp_limit)
		return 0;

	if (a == 3) {
		if (get_temp_type(data, i) == 0)
			return 0;
		if (has_bank_sel(data))
			return 0444;
		return attr->mode;
	}

	if (a == 5 && i >= data->num_temp_offset)
		return 0;

	if (a == 6 && !data->has_beep)
		return 0;

	return attr->mode;
}

static struct attribute *it87_attributes_temp[] = {
	&sensor_dev_attr_temp1_input.dev_attr.attr,
	&sensor_dev_attr_temp1_max.dev_attr.attr,
	&sensor_dev_attr_temp1_min.dev_attr.attr,
	&sensor_dev_attr_temp1_type.dev_attr.attr,	/* 3 */
	&sensor_dev_attr_temp1_alarm.dev_attr.attr,
	&sensor_dev_attr_temp1_offset.dev_attr.attr,	/* 5 */
	&sensor_dev_attr_temp1_beep.dev_attr.attr,	/* 6 */

	&sensor_dev_attr_temp2_input.dev_attr.attr,	/* 7 */
	&sensor_dev_attr_temp2_max.dev_attr.attr,
	&sensor_dev_attr_temp2_min.dev_attr.attr,
	&sensor_dev_attr_temp2_type.dev_attr.attr,
	&sensor_dev_attr_temp2_alarm.dev_attr.attr,
	&sensor_dev_attr_temp2_offset.dev_attr.attr,
	&sensor_dev_attr_temp2_beep.dev_attr.attr,

	&sensor_dev_attr_temp3_input.dev_attr.attr,	/* 14 */
	&sensor_dev_attr_temp3_max.dev_attr.attr,
	&sensor_dev_attr_temp3_min.dev_attr.attr,
	&sensor_dev_attr_temp3_type.dev_attr.attr,
	&sensor_dev_attr_temp3_alarm.dev_attr.attr,
	&sensor_dev_attr_temp3_offset.dev_attr.attr,
	&sensor_dev_attr_temp3_beep.dev_attr.attr,

	&sensor_dev_attr_temp4_input.dev_attr.attr,	/* 21 */
	&sensor_dev_attr_temp4_max.dev_attr.attr,
	&sensor_dev_attr_temp4_min.dev_attr.attr,
	&sensor_dev_attr_temp4_type.dev_attr.attr,
	&sensor_dev_attr_temp4_alarm.dev_attr.attr,
	&sensor_dev_attr_temp4_offset.dev_attr.attr,
	&sensor_dev_attr_temp4_beep.dev_attr.attr,

	&sensor_dev_attr_temp5_input.dev_attr.attr,
	&sensor_dev_attr_temp5_max.dev_attr.attr,
	&sensor_dev_attr_temp5_min.dev_attr.attr,
	&sensor_dev_attr_temp5_type.dev_attr.attr,
	&sensor_dev_attr_temp5_alarm.dev_attr.attr,
	&sensor_dev_attr_temp5_offset.dev_attr.attr,
	&sensor_dev_attr_temp5_beep.dev_attr.attr,

	&sensor_dev_attr_temp6_input.dev_attr.attr,
	&sensor_dev_attr_temp6_max.dev_attr.attr,
	&sensor_dev_attr_temp6_min.dev_attr.attr,
	&sensor_dev_attr_temp6_type.dev_attr.attr,
	&sensor_dev_attr_temp6_alarm.dev_attr.attr,
	&sensor_dev_attr_temp6_offset.dev_attr.attr,
	&sensor_dev_attr_temp6_beep.dev_attr.attr,
	MIRROR_PTR(7)
	MIRROR_PTR(8)
	MIRROR_PTR(9)
	MIRROR_PTR(10)
	MIRROR_PTR(11)
	MIRROR_PTR(12)
	MIRROR_PTR(13)
	MIRROR_PTR(14)
	MIRROR_PTR(15)
	NULL
};

static const struct attribute_group it87_group_temp = {
	.attrs = it87_attributes_temp,
	.is_visible = it87_temp_is_visible,
};

static umode_t it87_is_visible(struct kobject *kobj,
			       struct attribute *attr, int index)
{
	struct device *dev = kobj_to_dev(kobj);
	struct it87_data *data = dev_get_drvdata(dev);

	if ((index == 2 || index == 3) && !data->has_vid)
		return 0;

	if (index > 3 && !(data->in_internal & BIT(index - 4)))
		return 0;

	return attr->mode;
}

static struct attribute *it87_attributes[] = {
	&dev_attr_alarms.attr,
	&sensor_dev_attr_intrusion0_alarm.dev_attr.attr,
	&dev_attr_vrm.attr,				/* 2 */
	&dev_attr_cpu0_vid.attr,			/* 3 */
	&sensor_dev_attr_in3_label.dev_attr.attr,	/* 4 .. 7 */
	&sensor_dev_attr_in7_label.dev_attr.attr,
	&sensor_dev_attr_in8_label.dev_attr.attr,
	&sensor_dev_attr_in9_label.dev_attr.attr,
	NULL
};

static const struct attribute_group it87_group = {
	.attrs = it87_attributes,
	.is_visible = it87_is_visible,
};

static umode_t it87_fan_is_visible(struct kobject *kobj,
				   struct attribute *attr, int index)
{
	struct device *dev = kobj_to_dev(kobj);
	struct it87_data *data = dev_get_drvdata(dev);
	int i = index / 5;	/* fan index */
	int a = index % 5;	/* attribute index */

	if (index >= 15) {	/* fan 4..7 don't have divisor attributes */
		i = (index - 15) / 4 + 3;
		a = (index - 15) % 4;
	}

	/*
	 * H2RAM tachometer channels use a separate register path from the
	 * legacy EC fan monitor.  Only fanN_input is valid for those channels;
	 * fanN_min, fanN_alarm, fanN_beep and fanN_div describe EC state.
	 */
	if (it87_h2ram_tach_channel(data, i) && a != 0)
		return 0;

	if (!(data->has_fan & BIT(i)))
		return 0;

	if (a == 3) {				/* beep */
		if (!data->has_beep)
			return 0;
		/* first fan beep attribute is writable */
		if (i == __ffs(data->has_fan))
			return attr->mode | S_IWUSR;
	}

	if (a == 4 && has_16bit_fans(data))	/* divisor */
		return 0;

	return attr->mode;
}

static struct attribute *it87_attributes_fan[] = {
	&sensor_dev_attr_fan1_input.dev_attr.attr,
	&sensor_dev_attr_fan1_min.dev_attr.attr,
	&sensor_dev_attr_fan1_alarm.dev_attr.attr,
	&sensor_dev_attr_fan1_beep.dev_attr.attr,	/* 3 */
	&sensor_dev_attr_fan1_div.dev_attr.attr,	/* 4 */

	&sensor_dev_attr_fan2_input.dev_attr.attr,
	&sensor_dev_attr_fan2_min.dev_attr.attr,
	&sensor_dev_attr_fan2_alarm.dev_attr.attr,
	&sensor_dev_attr_fan2_beep.dev_attr.attr,
	&sensor_dev_attr_fan2_div.dev_attr.attr,	/* 9 */

	&sensor_dev_attr_fan3_input.dev_attr.attr,
	&sensor_dev_attr_fan3_min.dev_attr.attr,
	&sensor_dev_attr_fan3_alarm.dev_attr.attr,
	&sensor_dev_attr_fan3_beep.dev_attr.attr,
	&sensor_dev_attr_fan3_div.dev_attr.attr,	/* 14 */

	&sensor_dev_attr_fan4_input.dev_attr.attr,	/* 15 */
	&sensor_dev_attr_fan4_min.dev_attr.attr,
	&sensor_dev_attr_fan4_alarm.dev_attr.attr,
	&sensor_dev_attr_fan4_beep.dev_attr.attr,

	&sensor_dev_attr_fan5_input.dev_attr.attr,	/* 19 */
	&sensor_dev_attr_fan5_min.dev_attr.attr,
	&sensor_dev_attr_fan5_alarm.dev_attr.attr,
	&sensor_dev_attr_fan5_beep.dev_attr.attr,

	&sensor_dev_attr_fan6_input.dev_attr.attr,	/* 23 */
	&sensor_dev_attr_fan6_min.dev_attr.attr,
	&sensor_dev_attr_fan6_alarm.dev_attr.attr,
	&sensor_dev_attr_fan6_beep.dev_attr.attr,

	/* IT57xx extension: fan7 has input only in this barebones interface. */
	&sensor_dev_attr_fan7_input.dev_attr.attr,
	NULL
};

static const struct attribute_group it87_group_fan = {
	.attrs = it87_attributes_fan,
	.is_visible = it87_fan_is_visible,
};

/*
 * Automatic curve engines. Register fields are expressed in the same units
 * independently of transport: temperature in mC, PWM in counts, slope in Q3.
 * Do not infer a vector layout from the number of PWM outputs.
 */
enum it87_curve_engine {
	CURVE_NONE, CURVE_NATIVE_ADD, CURVE_NATIVE_COORD, CURVE_G2, CURVE_G3,
	CURVE_SINGLE,
};

enum it87_curve_attr {
	CURVE_SOURCE, CURVE_OFF, CURVE_START_TEMP, CURVE_FULL,
	CURVE_START_PWM, CURVE_SLOPE, CURVE_HYST, CURVE_OFF_HYST,
	CURVE_VECTOR_FULL, CURVE_EXTRA,
};

enum it87_vector_attr {
	VECTOR_TEMP, VECTOR_SLOPE, VECTOR_NEGATIVE, VECTOR_ENABLE,
	VECTOR_SOURCE, VECTOR_HYST, VECTOR_PWM, VECTOR_FIELDS,
};

/* Keep raw selectors for advanced and non-hwmon source codes. */
#define CURVE_SOURCE_MASK (CURVE_EXTRA + 9 * VECTOR_FIELDS)

struct it87_curve_part {
	u16 reg;
	u8 mask;
	u8 shift;	/* Shift within register */
	u8 pos;		/* Shift within the logical value */
};

struct it87_curve_field {
	struct it87_curve_part part[2];
	u8 count;
	u16 max;
};

/* Native additive engines are distinct from the coordinate engines. */
static bool it87_native_additive(enum chips type, u8 revision)
{
	return type == it8686 || (type == it8688 && revision < 2);
}

static enum it87_curve_engine it87_curve_engine(const struct it87_data *data,
					       int nr)
{
	if (!(data->has_pwm & BIT(nr)))
		return CURVE_NONE;
	if (it87_uses_h2ram_vectors(data, nr))
		return data->h2ram_sf_gen == IT87_H2RAM_SF_G2 ?
		       CURVE_G2 : CURVE_G3;
	if (nr >= ARRAY_SIZE(IT87_REG_PWM) ||
	    data->h2ram_sf_gen != IT87_H2RAM_SF_NONE ||
	    !gigabyte_platform_valid())
		return nr < ARRAY_SIZE(IT87_REG_PWM) &&
		       data->h2ram_sf_gen == IT87_H2RAM_SF_NONE &&
		       has_newer_autopwm(data) ? CURVE_SINGLE : CURVE_NONE;

	/* All populated native additive channels share the bank-2 layout. */
	if (it87_native_additive(data->type, data->revision))
		return CURVE_NATIVE_ADD;

	switch (data->type) {
	case it8688:
	case it8689:
	case it8696:
	case it8698:
		return CURVE_NATIVE_COORD;
	default:
		return has_newer_autopwm(data) ? CURVE_SINGLE : CURVE_NONE;
	}
}

static void it87_curve_part(struct it87_curve_field *f, u16 reg, u8 mask,
			    u8 shift, u8 pos)
{
	f->part[f->count++] = (struct it87_curve_part) {
		.reg = reg, .mask = mask, .shift = shift, .pos = pos,
	};
	f->max |= (mask >> shift) << pos;
}

/* Returns -EOPNOTSUPP for fields the detected engine does not implement. */
static int it87_curve_field(const struct it87_data *data, int nr, int attr,
			    struct it87_curve_field *f)
{
	enum it87_curve_engine engine = it87_curve_engine(data, nr);
	bool h2 = engine == CURVE_G2 || engine == CURVE_G3;
	bool coord = engine == CURVE_NATIVE_COORD || engine == CURVE_G3;
	u16 a, b, d, reg;
	int i, k, shift;

	memset(f, 0, sizeof(*f));
	if (engine == CURVE_NONE)
		return -EOPNOTSUPP;
	if (attr == CURVE_SOURCE_MASK)
		attr = CURVE_SOURCE;

	a = h2 ? it87_h2ram_vector_base(data, nr) : IT87_REG_AUTO_BASE[nr];
	b = 0x210 + 0x10 * nr;
	d = 0x310 + 0x10 * nr;

	switch (attr) {
	case CURVE_SOURCE:
		if (h2)
			it87_curve_part(f, a, 0x0f, 0, 0);
		else
			it87_curve_part(f, data->REG_PWM[nr],
					data->pwm_temp_map_mask << data->pwm_temp_map_shift,
					data->pwm_temp_map_shift, 0);
		break;
	case CURVE_OFF:
	case CURVE_START_TEMP:
	case CURVE_FULL:
	case CURVE_START_PWM:
		it87_curve_part(f, a + attr - CURVE_OFF + h2, 0xff, 0, 0);
		break;
	case CURVE_SLOPE:
		if (engine == CURVE_NATIVE_COORD) {
			it87_curve_part(f, a + 4, 0xff, 0, 3);
			it87_curve_part(f, b + 0xc, 0x70, 4, 0);
		} else if (engine == CURVE_G3) {
			it87_curve_part(f, a + 5, 0xff, 0, 0);
			it87_curve_part(f, a + 6, 0x07, 0, 8);
		} else {
			it87_curve_part(f, a + 4 + h2, 0x7f, 0, 0);
		}
		break;
	case CURVE_OFF_HYST:
		if (h2)
			return -EOPNOTSUPP;
		fallthrough;
	case CURVE_HYST:
		it87_curve_part(f, h2 ? a : a + 5,
				h2 ? 0xf0 : 0x1f, h2 ? 4 : 0, 0);
		break;
	case CURVE_VECTOR_FULL:
		if (engine != CURVE_NATIVE_ADD)
			return -EOPNOTSUPP;
		it87_curve_part(f, b + 0xc, 0xff, 0, 0);
		break;
	default:
		i = (attr - CURVE_EXTRA) / VECTOR_FIELDS;
		k = (attr - CURVE_EXTRA) % VECTOR_FIELDS;
		if (engine == CURVE_SINGLE || attr < CURVE_EXTRA ||
		    i >= (coord ? 9 : 3))
			return -EOPNOTSUPP;

		if (engine == CURVE_NATIVE_ADD) {
			reg = b + 4 * i;
			switch (k) {
			case VECTOR_TEMP:
				it87_curve_part(f, reg, 0xff, 0, 0);
				break;
			case VECTOR_SLOPE:
				it87_curve_part(f, reg + 1, 0x7f, 0, 0);
				break;
			case VECTOR_NEGATIVE:
				it87_curve_part(f, reg + 3, 0x80, 7, 0);
				break;
			case VECTOR_ENABLE:
				it87_curve_part(f, reg + 1, 0x80, 7, 0);
				break;
			case VECTOR_SOURCE:
				it87_curve_part(f, reg + 2, 0xe0, 5, 0);
				break;
			case VECTOR_HYST:
				it87_curve_part(f, reg + 2, 0x1f, 0, 0);
				break;
			}
		} else if (engine == CURVE_NATIVE_COORD) {
			if (i < 3) {
				reg = b + 4 * i;
				switch (k) {
				case VECTOR_TEMP:
					it87_curve_part(f, reg, 0xff, 0, 0);
					break;
				case VECTOR_SLOPE:
					it87_curve_part(f, reg + 1, 0xff, 0, 3);
					it87_curve_part(f, reg + 2, 0x07, 0, 0);
					break;
				case VECTOR_NEGATIVE:
					it87_curve_part(f, reg + 2, 0x08, 3, 0);
					break;
				case VECTOR_ENABLE:
					it87_curve_part(f, reg + 2, 0x80, 7, 0);
					break;
				case VECTOR_PWM:
					it87_curve_part(f, reg + 3, 0xff, 0, 0);
					break;
				}
			} else {
				i -= 3;
				reg = d + 0xd + i / 2;
				shift = 4 * (i % 2);
				switch (k) {
				case VECTOR_TEMP:
					it87_curve_part(f, d + 2 * i, 0xff, 0, 0);
					break;
				case VECTOR_SLOPE:
					it87_curve_part(f, d + 2 * i + 1, 0xff, 0, 3);
					it87_curve_part(f, reg, 0x07 << shift, shift, 0);
					break;
				case VECTOR_NEGATIVE:
					it87_curve_part(f, reg, BIT(shift + 3), shift + 3, 0);
					break;
				case VECTOR_ENABLE:
					it87_curve_part(f, d + 0xc, BIT(i), i, 0);
					break;
				case VECTOR_PWM:
					it87_curve_part(f, 0x370 + 0x10 * (nr / 2) +
							6 * (nr % 2) + i, 0xff, 0, 0);
					break;
				}
			}
		} else if (engine == CURVE_G2) {
			reg = a + 6 + 2 * i;
			switch (k) {
			case VECTOR_TEMP:
				it87_curve_part(f, reg, 0xff, 0, 0);
				break;
			case VECTOR_SLOPE:
				it87_curve_part(f, reg + 1, 0x7f, 0, 0);
				break;
			case VECTOR_NEGATIVE:
				it87_curve_part(f, reg + 1, 0x80, 7, 0);
				break;
			}
		} else {
			reg = a + 7 + 4 * i;
			switch (k) {
			case VECTOR_TEMP:
				it87_curve_part(f, reg, 0xff, 0, 0);
				break;
			case VECTOR_PWM:
				it87_curve_part(f, reg + 1, 0xff, 0, 0);
				break;
			case VECTOR_SLOPE:
				it87_curve_part(f, reg + 2, 0xff, 0, 0);
				it87_curve_part(f, reg + 3, 0x07, 0, 8);
				break;
			case VECTOR_NEGATIVE:
				it87_curve_part(f, reg + 3, 0x08, 3, 0);
				break;
			}
		}
	}
	return f->count ? 0 : -EOPNOTSUPP;
}

/*
 * The older transport wrappers return zero on a failed ECIO/bridge read.
 * For curve transactions distinguish a transport failure from actual zero.
 * Keep the existing lock ordering (update_lock, then backend lock).
 */
static int it87_curve_read(struct it87_data *data, u16 reg)
{
	int ret, slot;
	u8 value;

	if (data->read == it87_ecio_read && reg >= H2RAM_LOW_BOUND &&
	    reg <= H2RAM_HI_BOUND && data->ecio_h2ram) {
		mutex_lock(&it87_ecio_lock);
		ret = it87_ecio_read_once(reg, &value);
		mutex_unlock(&it87_ecio_lock);
		return ret ? ret : value;
	}
	if (data->read == it87_bridge_read ||
	    (data->read == it87_h2ram_read && reg >= H2RAM_LOW_BOUND &&
	     reg <= H2RAM_HI_BOUND && !has_h2ram_direct(data))) {
		slot = data->sioaddr == REG_4E ? 1 : 0;
		mutex_lock(&mmio_lock);
		ret = it87_h2_global_use_slot(slot);
		if (!ret)
			ret = it87_mmio_read(data, reg);
		mutex_unlock(&mmio_lock);
		return ret;
	}
	return data->read(data, reg);
}

static int it87_curve_write(struct it87_data *data, u16 reg, u8 value)
{
	int ret;

	ret = it87_curve_read(data, reg);
	if (ret < 0 || ret == value)
		return ret < 0 ? ret : 0;
	if (data->write == it87_ecio_write && reg >= H2RAM_LOW_BOUND &&
	    reg <= H2RAM_HI_BOUND && data->ecio_h2ram) {
		mutex_lock(&it87_ecio_lock);
		ret = it87_ecio_write_once(reg, value);
		mutex_unlock(&it87_ecio_lock);
		if (ret)
			return ret;
	} else {
		data->write(data, reg, value);
	}
	ret = it87_curve_read(data, reg);
	return ret < 0 ? ret : ret == value ? 0 : -EIO;
}

/* Report the saved automatic configuration, not a temporary flattened curve. */
static int it87_curve_read_saved(struct it87_data *data, int nr, u16 reg)
{
	int i;

	if (it87_uses_h2ram_vectors(data, nr)) {
		if (data->h2ram_vector_saved[nr]) {
			i = reg - it87_h2ram_vector_base(data, nr);
			if (i < 0 || i >= it87_h2ram_curve_size(data))
				return -EINVAL;
			return data->h2ram_curve_saved[nr][i];
		}
	} else {
		if (data->pwm_state_saved[nr]) {
			if (reg == data->REG_PWM[nr])
				return data->pwm_ctrl_saved[nr];
			if (reg == IT87_REG_PWM_DUTY[nr])
				return data->pwm_duty_saved[nr];
		}
		if (data->extvec_enable_saved[nr]) {
			for (i = 0; i < 3; i++)
				if (reg == IT87_EXTVEC_B2_ENABLE(nr, i))
					return data->extvec_saved[nr][i];
			if (reg == IT87_EXTVEC_B3_ENABLE(nr))
				return data->extvec_saved[nr][3];
		}
	}
	return it87_curve_read(data, reg);
}

static struct it87_curve_byte *it87_curve_image_find(struct it87_curve_image *image,
						     u16 reg)
{
	int i;

	for (i = 0; i < image->count; i++)
		if (image->byte[i].reg == reg)
			return &image->byte[i];
	return NULL;
}

static int it87_curve_image_set(struct it87_curve_image *image, u16 reg,
				u8 mask, u8 value, u8 enable)
{
	struct it87_curve_byte *b = it87_curve_image_find(image, reg);

	if (!b) {
		if (image->count >= ARRAY_SIZE(image->byte))
			return -E2BIG;
		b = &image->byte[image->count++];
		*b = (struct it87_curve_byte) { .reg = reg };
	}
	b->value = (b->value & ~mask) | (value & mask);
	b->mask |= mask;
	b->enable |= enable;
	return 0;
}

static int it87_curve_read_image(struct it87_data *data, int nr,
				struct it87_curve_image *image, u16 reg)
{
	struct it87_curve_byte *b = it87_curve_image_find(image, reg);
	int ret = it87_curve_read_saved(data, nr, reg);

	if (ret < 0 || !b)
		return ret;
	return (ret & ~b->mask) | b->value;
}

static int it87_curve_read_auto(struct it87_data *data, int nr, u16 reg)
{
	return it87_curve_read_image(data, nr, &data->curve_pending[nr], reg);
}

static int it87_curve_stage_field(struct it87_curve_image *image,
				  const struct it87_curve_field *f, int value)
{
	int i, err;

	for (i = 0; i < f->count; i++) {
		const struct it87_curve_part *p = &f->part[i];

		err = it87_curve_image_set(image, p->reg, p->mask,
				(value >> p->pos) << p->shift, 0);
		if (err)
			return err;
	}
	return 0;
}

static bool it87_curve_temperature(int attr)
{
	return attr == CURVE_OFF || attr == CURVE_START_TEMP ||
	       attr == CURVE_FULL || attr == CURVE_VECTOR_FULL ||
	       attr == CURVE_OFF_HYST ||
	       (attr >= CURVE_EXTRA &&
		(attr - CURVE_EXTRA) % VECTOR_FIELDS == VECTOR_TEMP);
}

static bool it87_curve_source(int attr)
{
	return attr == CURVE_SOURCE || (attr >= CURVE_EXTRA &&
		(attr - CURVE_EXTRA) % VECTOR_FIELDS == VECTOR_SOURCE);
}

static int it87_curve_read_field_image(struct it87_data *data, int nr,
				       struct it87_curve_image *image,
				       const struct it87_curve_field *f)
{
	int i, ret, value = 0;

	for (i = 0; i < f->count; i++) {
		const struct it87_curve_part *p = &f->part[i];

		ret = it87_curve_read_image(data, nr, image, p->reg);
		if (ret < 0)
			return ret;
		value |= ((ret & p->mask) >> p->shift) << p->pos;
	}
	return value;
}

static int it87_curve_read_field(struct it87_data *data, int nr,
				 const struct it87_curve_field *f)
{
	return it87_curve_read_field_image(data, nr, &data->curve_pending[nr], f);
}

/* Only real physical sources may be selected until injection has a watchdog. */
static int it87_curve_check_source(struct it87_data *data, int nr, int attr,
				   long value)
{
	int temp;

	if (it87_uses_h2ram_vectors(data, nr)) {
		if (value < 1 || value > 9)
			return -EINVAL;
		temp = it87_curve_read(data, 0x902 + value - 1);
		if (temp < 0)
			return temp;
		if (temp >= 127)
			return -ENODATA;
	} else {
		if (value < 1 || value > (attr == CURVE_SOURCE ?
					   data->pwm_num_temp_map : 6))
			return -EINVAL;
		if (value <= NUM_TEMP && !(data->has_temp & BIT(value - 1)))
			return -ENODATA;
	}
	return 0;
}

/*
 * Native additive threshold edits require toggling the affected vector.
 * Hold the channel at full manual duty first, including during rollback;
 * the third vector's full-speed comparator disappears when it is disabled.
 * All registers here are unique to the current channel.
 */
static int it87_curve_edit_threshold(struct it87_data *data, int nr,
				     u16 reg, u8 old, u8 value, u8 enabled)
{
	u16 ctrl_reg = data->REG_PWM[nr], duty_reg = IT87_REG_PWM_DUTY[nr];
	int ctrl, duty, err, rollback = 0;

	ctrl = it87_curve_read(data, ctrl_reg);
	if (ctrl < 0)
		return ctrl;
	duty = it87_curve_read(data, duty_reg);
	if (duty < 0)
		return duty;
	err = it87_curve_write(data, duty_reg, 255);
	if (!err)
		err = it87_curve_write(data, ctrl_reg, ctrl & ~BIT(7));
	if (err)
		goto restore_mode;
	err = it87_curve_write(data, reg + 1, enabled & ~BIT(7));
	if (!err)
		err = it87_curve_write(data, reg, value);
	if (!err)
		err = it87_curve_write(data, reg + 1, enabled);
	if (err) {
		/* Restore the original threshold before re-enabling the vector. */
		rollback |= it87_curve_write(data, reg + 1, enabled & ~BIT(7));
		rollback |= it87_curve_write(data, reg, old);
		rollback |= it87_curve_write(data, reg + 1, enabled);
	}
restore_mode:
	if (!rollback) {
		/* Re-enter automatic with a full anchor, then restore Start PWM. */
		rollback = it87_curve_write(data, ctrl_reg, ctrl);
		if (!rollback)
			rollback = it87_curve_write(data, duty_reg, duty);
	}
	if (rollback) {
		/* Best effort only; a failed transport cannot guarantee cooling. */
		it87_curve_write(data, duty_reg, 255);
		it87_curve_write(data, ctrl_reg, ctrl & ~BIT(7));
		pr_err("PWM%d vector edit recovery failed; verify cooling\n", nr + 1);
		return -EIO;
	}
	return err;
}

/* Read all affected bytes before touching hardware; restore on any failure. */
static int it87_curve_write_field(struct it87_data *data, int nr, int attr,
				  const struct it87_curve_field *f, int value)
{
	u8 before[2], after[2];
	int i, ret, err, rollback = 0;

	for (i = 0; i < f->count; i++) {
		const struct it87_curve_part *p = &f->part[i];

		ret = it87_curve_read(data, p->reg);
		if (ret < 0)
			return ret;
		before[i] = ret;
		after[i] = (ret & ~p->mask) |
			   (((value >> p->pos) << p->shift) & p->mask);
	}

	if (f->count == 1 && before[0] == after[0])
		return 0;
	if (it87_curve_engine(data, nr) == CURVE_NATIVE_ADD &&
	    attr >= CURVE_EXTRA &&
	    (attr - CURVE_EXTRA) % VECTOR_FIELDS == VECTOR_TEMP) {
		ret = it87_curve_read(data, f->part[0].reg + 1);
		if (ret < 0)
			return ret;
		if (ret & BIT(7))
			return it87_curve_edit_threshold(data, nr, f->part[0].reg,
							 before[0], after[0], ret);
	}

	for (i = 0; i < f->count; i++) {
		err = it87_curve_write(data, f->part[i].reg, after[i]);
		if (err)
			goto restore;
	}
	return 0;

restore:
	for (; i >= 0; i--)
		rollback |= it87_curve_write(data, f->part[i].reg, before[i]);
	if (rollback) {
		pr_err("PWM%d vector field rollback failed; verify cooling\n", nr + 1);
		return -EIO;
	}
	return err;
}

/* Resolve a logical field against a candidate image, without changing hardware. */
static int it87_curve_get(struct it87_data *data, int nr,
			  struct it87_curve_image *image, int attr)
{
	struct it87_curve_field f;
	int err = it87_curve_field(data, nr, attr, &f);

	return err ? err : it87_curve_read_field_image(data, nr, image, &f);
}

static int it87_curve_put(struct it87_data *data, int nr,
			  struct it87_curve_image *image, int attr, int value)
{
	struct it87_curve_field f;
	int err = it87_curve_field(data, nr, attr, &f);

	if (err)
		return err;
	if (value < 0 || value > f.max)
		return -EINVAL;
	return it87_curve_stage_field(image, &f, value);
}

static int it87_curve_validate(struct it87_data *data, int nr,
			       struct it87_curve_image *image)
{
	int off, start, full, src, v, attr, enabled, err;

	off = it87_curve_get(data, nr, image, CURVE_OFF);
	start = it87_curve_get(data, nr, image, CURVE_START_TEMP);
	full = it87_curve_get(data, nr, image, CURVE_FULL);
	src = it87_curve_get(data, nr, image, CURVE_SOURCE);
	if (off < 0 || start < 0 || full < 0 || src < 0)
		return -EIO;
	if (!it87_uses_h2ram_vectors(data, nr)) {
		off = (s8)off;
		start = (s8)start;
		full = (s8)full;
	} else if (off > 127 || start > 127 || full > 127) {
		return -EINVAL;
	}
	if (off > start || start > full)
		return -EINVAL;
	err = it87_curve_check_source(data, nr, CURVE_SOURCE, src + 1);
	if (err)
		return err;
	if (it87_curve_engine(data, nr) != CURVE_NATIVE_ADD)
		return 0;

	for (v = 0; v < 3; v++) {
		attr = CURVE_EXTRA + v * VECTOR_FIELDS;
		enabled = it87_curve_get(data, nr, image, attr + VECTOR_ENABLE);
		if (enabled < 0)
			return enabled;
		if (!enabled)
			continue;
		src = it87_curve_get(data, nr, image, attr + VECTOR_SOURCE);
		if (src < 0)
			return src;
		err = it87_curve_check_source(data, nr, attr + VECTOR_SOURCE,
					      src + 1);
		if (err)
			return err;
	}
	return 0;
}

static int it87_curve_write_masked(struct it87_data *data, u16 reg,
				    u8 mask, u8 value)
{
	int old = it87_curve_read(data, reg);

	if (old < 0)
		return old;
	return it87_curve_write(data, reg, (old & ~mask) | (value & mask));
}

/* Build a complete native register image including every enable field.
 * The recovery image contains live bytes before the commit; the target
 * contains the saved automatic fields with staged changes merged in.
 */
static int it87_curve_native_images(struct it87_data *data, int nr,
				     struct it87_curve_image *pending,
				     struct it87_curve_image *before,
				     struct it87_curve_image *target)
{
	struct it87_curve_field f;
	int attr, i, err, live, value;
	u8 enable;

	for (attr = 0; attr < CURVE_EXTRA + 9 * VECTOR_FIELDS; attr++) {
		if (it87_curve_field(data, nr, attr, &f))
			continue;
		for (i = 0; i < f.count; i++) {
			const struct it87_curve_part *p = &f.part[i];

			enable = attr >= CURVE_EXTRA &&
				 (attr - CURVE_EXTRA) % VECTOR_FIELDS == VECTOR_ENABLE ?
				 p->mask : 0;
			live = it87_curve_read(data, p->reg);
			value = it87_curve_read_image(data, nr, pending, p->reg);
			if (live < 0 || value < 0)
				return live < 0 ? live : value;
			err = it87_curve_image_set(before, p->reg, p->mask,
						   live, enable);
			if (!err)
				err = it87_curve_image_set(target, p->reg, p->mask,
							   value, enable);
			if (err)
				return err;
		}
	}
	/* Track the auto-mode bit separately from the temperature selector. */
	live = it87_curve_read(data, data->REG_PWM[nr]);
	if (live < 0)
		return live;
	err = it87_curve_image_set(before, data->REG_PWM[nr], BIT(7), live, 0);
	if (!err)
		err = it87_curve_image_set(target, data->REG_PWM[nr], BIT(7), BIT(7), 0);
	if (err)
		return err;
	if (it87_has_shared_fan_ctl(data, nr)) {
		live = it87_curve_read(data, IT87_REG_FAN_CTL);
		if (live < 0)
			return live;
		before->fan_ctl = live & BIT(nr);
		target->fan_ctl = data->fan_ctl_saved_bits & BIT(nr);
		live = it87_curve_read(data, IT87_REG_FAN_MAIN_CTRL);
		if (live < 0)
			return live;
		before->fan_main = live & BIT(nr);
		target->fan_main = BIT(nr);
	}
	return 0;
}

/* Keep full manual output while changing thresholds and slopes. Restore
 * enable fields only after the main curve is ready; Start PWM is last.
 * This is a checked sequence, not an atomic hardware transaction.
 */
static int it87_curve_native_apply(struct it87_data *data, int nr,
				    struct it87_curve_image *image)
{
	u16 ctrl = data->REG_PWM[nr], duty = IT87_REG_PWM_DUTY[nr];
	struct it87_curve_byte *c = it87_curve_image_find(image, ctrl);
	struct it87_curve_byte *d = it87_curve_image_find(image, duty);
	struct it87_curve_byte *b;
	int i, err;

	if (!c || !d)
		return -EINVAL;
	err = it87_curve_write(data, duty, 255);
	if (!err)
		err = it87_curve_write_masked(data, ctrl, BIT(7), 0);
	if (err)
		return err;
	for (i = 0; i < image->count; i++) {
		b = &image->byte[i];
		if (b->enable) {
			err = it87_curve_write_masked(data, b->reg, b->enable, 0);
			if (err)
				return err;
		}
	}
	for (i = 0; i < image->count; i++) {
		b = &image->byte[i];
		if (b->reg == ctrl || b->reg == duty)
			continue;
		err = it87_curve_write_masked(data, b->reg, b->mask & ~b->enable,
					      b->value);
		if (err)
			return err;
	}
	if (it87_has_shared_fan_ctl(data, nr)) {
		err = it87_curve_write_masked(data, IT87_REG_FAN_CTL, BIT(nr),
					      image->fan_ctl);
		if (!err && !image->fan_main)
			err = it87_curve_write_masked(data, IT87_REG_FAN_MAIN_CTRL,
						      BIT(nr), 0);
		if (err)
			return err;
	}
	err = it87_curve_write_masked(data, ctrl, c->mask, c->value);
	if (!err && it87_has_shared_fan_ctl(data, nr) && image->fan_main)
		err = it87_curve_write_masked(data, IT87_REG_FAN_MAIN_CTRL,
					      BIT(nr), image->fan_main);
	if (err)
		return err;
	for (i = 0; i < image->count; i++) {
		b = &image->byte[i];
		if (b->enable) {
			err = it87_curve_write_masked(data, b->reg, b->enable,
						      b->value);
			if (err)
				return err;
		}
	}
	return it87_curve_write_masked(data, duty, d->mask, d->value);
}

static int it87_curve_recover_native(struct it87_data *data, int nr)
{
	struct it87_curve_image *image = &data->curve_recovery[nr];
	int err;

	if (!image->count)
		return 0;
	err = it87_curve_native_apply(data, nr, image);
	if (!err)
		image->count = 0;
	else
		pr_err("PWM%d curve recovery failed; verify cooling\n", nr + 1);
	data->valid = false;
	return err;
}

static int it87_curve_commit_native(struct it87_data *data, int nr,
				     struct it87_curve_image *pending)
{
	struct it87_curve_image target = {};
	struct it87_curve_image *before = &data->curve_recovery[nr];
	int err;

	if (!data->pwm_state_saved[nr] || before->count)
		return -EBUSY;
	err = it87_curve_native_images(data, nr, pending, before, &target);
	if (err) {
		before->count = 0;
		return err;
	}
	err = it87_curve_native_apply(data, nr, &target);
	if (err) {
		if (it87_curve_recover_native(data, nr))
			return -EIO;
		return err;
	}
	/* Explicit configuration change: do not restore the old snapshot. */
	before->count = 0;
	data->pwm_state_saved[nr] = false;
	data->pwm_modified[nr] = 0;
	data->extvec_enable_saved[nr] = false;
	data->pwm_override_mask &= ~BIT(nr);
	return 0;
}

static int it87_curve_commit_h2ram(struct it87_data *data, int nr,
				    struct it87_curve_image *pending)
{
	u16 base = it87_h2ram_vector_base(data, nr);
	u16 temp = it87_h2ram_private_temp(data, nr);
	u8 curve[IT87_H2RAM_G3_VECTOR_SIZE];
	int size = it87_h2ram_curve_size(data), i, err, value;

	if (!data->h2ram_vector_saved[nr] || !temp ||
	    !data->h2ram_smartfan_orig_valid ||
	    !(data->h2ram_smartfan_orig & BIT(0)))
		return -EBUSY;
	for (i = 0; i < size; i++) {
		value = it87_curve_read_image(data, nr, pending, base + i);
		if (value < 0)
			return value;
		curve[i] = value;
	}

	/* The private source remains selected until the other bytes are
	 * programmed, following the existing H2RAM restore ordering.
	 */
	data->h2ram_manual_flat[nr] = false;
	for (i = 1; i < size; i++) {
		err = it87_curve_write(data, base + i, curve[i]);
		if (err)
			goto rollback;
	}
	err = it87_curve_write(data, base, curve[0]);
	if (!err)
		err = it87_curve_write(data, temp, data->h2ram_temp_saved[nr]);
	if (err)
		goto rollback;
	data->pwm_override_mask &= ~BIT(nr);
	err = it87_h2ram_release_control_if_idle(data);
	if (err) {
		data->pwm_override_mask |= BIT(nr);
		goto rollback;
	}
	data->h2ram_vector_saved[nr] = false;
	data->h2ram_pwm_mode[nr] = 2;
	return 0;

rollback:
	if (it87_h2ram_set_manual(data, nr, data->pwm_override_duty[nr]) ||
	    it87_h2ram_take_control(data)) {
		pr_err("PWM%d staged H2RAM rollback failed; verify cooling\n", nr + 1);
		return -EIO;
	}
	return err;
}

/* Defined below; points compile into a local candidate, not the saved image. */
static int it87_curve_compile_points(struct it87_data *data, int nr,
				      struct it87_curve_image *pending);

static int it87_curve_commit(struct it87_data *data, int nr)
{
	struct it87_curve_image pending = data->curve_pending[nr];
	int err;

	if (!(data->pwm_override_mask & BIT(nr)))
		return -EBUSY;
	err = it87_curve_compile_points(data, nr, &pending);
	if (!err)
		err = it87_curve_validate(data, nr, &pending);
	if (!err)
		err = it87_uses_h2ram_vectors(data, nr) ?
			it87_curve_commit_h2ram(data, nr, &pending) :
			it87_curve_commit_native(data, nr, &pending);
	if (!err) {
		data->curve_pending[nr].count = 0;
		data->curve_points[nr].count = 0;
	}
	data->valid = false;
	return err;
}

/* The standard mask addresses exposed tempN_input channels, not raw
 * firmware selector numbers. Native additive vectors may use independent
 * physical sources; report the union and use raw selectors for editing.
 */
static int it87_curve_source_to_mask(struct it87_data *data, int nr, int src)
{
	if (src < 0)
		return src;
	if (it87_uses_h2ram_vectors(data, nr)) {
		if (src >= IT87_MIRROR_TEMP_COUNT)
			return -ENODATA;
		return BIT(IT87_MIRROR_TEMP_FIRST + src);
	}
	if (src >= NUM_TEMP || !(data->has_temp & BIT(src)))
		return -ENODATA;
	return BIT(src);
}

static int it87_curve_mask_to_source(struct it87_data *data, int nr, long mask)
{
	int src;

	if (mask <= 0 || !is_power_of_2((unsigned long)mask))
		return -EINVAL;
	src = __ffs((unsigned long)mask);
	if (it87_uses_h2ram_vectors(data, nr)) {
		src -= IT87_MIRROR_TEMP_FIRST;
		if (src < 0 || src >= IT87_MIRROR_TEMP_COUNT)
			return -EINVAL;
	} else if (src >= NUM_TEMP || !(data->has_temp & BIT(src))) {
		return -EINVAL;
	}
	return src;
}

static int it87_curve_show_mask(struct it87_data *data, int nr, int src)
{
	struct it87_curve_image *image = &data->curve_pending[nr];
	int mask, extra, v, attr, enabled;

	mask = it87_curve_source_to_mask(data, nr, src);
	if (mask < 0 || it87_curve_engine(data, nr) != CURVE_NATIVE_ADD)
		return mask;
	for (v = 0; v < 3; v++) {
		attr = CURVE_EXTRA + v * VECTOR_FIELDS;
		enabled = it87_curve_get(data, nr, image, attr + VECTOR_ENABLE);
		if (enabled < 0)
			return enabled;
		if (!enabled)
			continue;
		extra = it87_curve_get(data, nr, image, attr + VECTOR_SOURCE);
		extra = it87_curve_source_to_mask(data, nr, extra);
		if (extra < 0)
			return extra;
		mask |= extra;
	}
	return mask;
}

static ssize_t show_curve(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct sensor_device_attribute_2 *sa = to_sensor_dev_attr_2(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	struct it87_curve_field f;
	int err, value, off;

	err = it87_curve_field(data, sa->nr, sa->index, &f);
	if (err)
		return err;
	err = it87_lock(data);
	if (err)
		return err;
	value = it87_curve_read_field(data, sa->nr, &f);
	if (value < 0)
		goto unlock;
	if (sa->index == CURVE_SOURCE_MASK) {
		value = it87_curve_show_mask(data, sa->nr, value);
		it87_unlock(data);
		return value < 0 ? value : sprintf(buf, "%d\n", value);
	}
	if (sa->index == CURVE_OFF_HYST) {
		off = it87_curve_read_auto(data, sa->nr, IT87_REG_AUTO_BASE[sa->nr]);
		if (off < 0) {
			value = off;
			goto unlock;
		}
		/* Like the existing ABI, the absolute boundary may be negative. */
		off = (s8)off - value;
		it87_unlock(data);
		return sprintf(buf, "%d\n", off * 1000);
	}
	it87_unlock(data);
	if (it87_curve_temperature(sa->index)) {
		/* The legacy native main trip-point ABI is signed. Extra
		 * thresholds and H2RAM thresholds are raw unsigned degrees.
		 */
		if (!it87_uses_h2ram_vectors(data, sa->nr) &&
		    sa->index >= CURVE_OFF && sa->index <= CURVE_FULL)
			value = (s8)value;
		value *= 1000;
	} else if (it87_curve_source(sa->index))
		value++;
	return sprintf(buf, "%d\n", value);

unlock:
	it87_unlock(data);
	return value;
}

static ssize_t set_curve(struct device *dev, struct device_attribute *attr,
			 const char *buf, size_t count)
{
	struct sensor_device_attribute_2 *sa = to_sensor_dev_attr_2(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	struct it87_curve_field f;
	int err, nr = sa->nr, index = sa->index, ctrl, off;
	bool staged;
	long value;

	err = kstrtol(buf, 10, &value);
	if (err)
		return err;
	if (index == CURVE_SOURCE_MASK) {
		if (it87_curve_engine(data, nr) == CURVE_NATIVE_ADD)
			return -EOPNOTSUPP;
		err = it87_curve_mask_to_source(data, nr, value);
		if (err < 0)
			return err;
		index = CURVE_SOURCE;
		value = err + 1;
	}
	err = it87_curve_field(data, nr, index, &f);
	if (err)
		return err;

	if (it87_curve_temperature(index)) {
		/*
		 * Retain signed native main trip points. The extra and H2RAM
		 * thresholds are only qualified over nonnegative temperatures.
		 */
		if (value < ((!it87_uses_h2ram_vectors(data, nr) &&
			      (index <= CURVE_FULL || index == CURVE_OFF_HYST)) ?
			     -128000 : 0) || value > 127000)
			return -EINVAL;
		value = TEMP_TO_REG(value);
	} else if (!it87_curve_source(index) && (value < 0 || value > f.max)) {
		return -EINVAL;
	}

	err = it87_lock(data);
	if (err)
		return err;
	staged = data->pwm_override_mask & BIT(nr);
	if (data->suspend_defaults_restored || data->curve_recovery[nr].count ||
	    (staged && !(it87_uses_h2ram_vectors(data, nr) ?
			 data->h2ram_vector_saved[nr] : data->pwm_state_saved[nr])) ||
	    (!staged && (data->pwm_state_saved[nr] ||
			 data->h2ram_vector_saved[nr] || data->extvec_enable_saved[nr]))) {
		err = -EBUSY;
		goto unlock;
	}

	if (staged)
		goto convert;

	if (it87_uses_h2ram_vectors(data, nr)) {
		ctrl = it87_curve_read(data, IT87_SMARTFAN_ENABLE);
	} else {
		ctrl = it87_curve_read(data, data->REG_PWM[nr]);
	}
	if (ctrl < 0) {
		err = ctrl;
		goto unlock;
	}
	if (it87_uses_h2ram_vectors(data, nr) ?
	    (!(ctrl & BIT(0)) || data->h2ram_pwm_mode[nr] != 2) :
	    !(ctrl & BIT(7))) {
		err = -EBUSY;
		goto unlock;
	}

	if (!it87_uses_h2ram_vectors(data, nr) &&
	    it87_has_shared_fan_ctl(data, nr)) {
		ctrl = it87_curve_read(data, IT87_REG_FAN_MAIN_CTRL);
		if (ctrl < 0 || !(ctrl & BIT(nr))) {
			err = ctrl < 0 ? ctrl : -EBUSY;
			goto unlock;
		}
	}

convert:
	if (it87_curve_source(index)) {
		err = it87_curve_check_source(data, nr, index, value);
		if (err)
			goto unlock;
		value--;
	} else if (index == CURVE_OFF_HYST) {
		off = it87_curve_read_auto(data, nr, IT87_REG_AUTO_BASE[nr]);
		if (off < 0) {
			err = off;
			goto unlock;
		}
		value = clamp_val((s8)off - value, 0, 31);
	} else if (it87_curve_temperature(index)) {
		value = (u8)value;
	}

	if (staged) {
		struct it87_curve_image pending = data->curve_pending[nr];

		err = it87_curve_stage_field(&pending, &f, value);
		if (!err)
			data->curve_pending[nr] = pending;
	} else {
		err = it87_curve_write_field(data, nr, index, &f, value);
	}
	data->valid = false;
unlock:
	it87_unlock(data);
	return err ? err : count;
}

/* A simple curve is a nondecreasing, single-source point list. Native
 * additive vector 3 is reserved for the independent full-speed guard.
 * The final point holds its PWM until the separate full-speed threshold.
 */
static int it87_curve_point_capacity(enum it87_curve_engine engine)
{
	switch (engine) {
	case CURVE_SINGLE:
		return 2;
	case CURVE_NATIVE_ADD:
		return 3;
	case CURVE_G2:
		return 4;
	case CURVE_NATIVE_COORD:
	case CURVE_G3:
		return 10;
	default:
		return 0;
	}
}

static int it87_curve_compile_points(struct it87_data *data, int nr,
				      struct it87_curve_image *pending)
{
	const struct it87_curve_points *p = &data->curve_points[nr];
	enum it87_curve_engine engine = it87_curve_engine(data, nr);
	bool additive = engine == CURVE_NATIVE_ADD || engine == CURVE_G2;
	int cap = it87_curve_point_capacity(engine);
	int slope[IT87_CURVE_MAX_POINTS] = {};
	int i, dt, delta, q3, previous, attr, off, full, src, hyst, park, err;

	if (!p->count)
		return 0;
	if (p->count < 2 || p->count > cap ||
	    p->have_temp != GENMASK(p->count - 1, 0) ||
	    p->have_pwm != GENMASK(p->count - 1, 0))
		return -EINVAL;

	off = it87_curve_get(data, nr, pending, CURVE_OFF);
	full = it87_curve_get(data, nr, pending, CURVE_FULL);
	src = it87_curve_get(data, nr, pending, CURVE_SOURCE);
	hyst = it87_curve_get(data, nr, pending, CURVE_HYST);
	if (off < 0 || full < 0 || src < 0 || hyst < 0)
		return -EIO;
	if (!it87_uses_h2ram_vectors(data, nr)) {
		off = (s8)off;
		full = (s8)full;
	}
	if (off > p->temp[0] || full < p->temp[p->count - 1])
		return -EINVAL;
	if (engine == CURVE_SINGLE &&
	    (p->temp[1] != full || p->pwm[1] != 255))
		return -EINVAL;
	err = it87_curve_check_source(data, nr, CURVE_SOURCE, src + 1);
	if (err)
		return err;

	/* Carry Q3 rounding error through additive segments. Each requested
	 * point must be within one PWM count of the nominal encoded curve.
	 * Coordinate anchors reset the rounding error at each segment.
	 */
	previous = 8 * p->pwm[0];
	for (i = 0; i < p->count - 1; i++) {
		dt = p->temp[i + 1] - p->temp[i];
		if (dt <= 0 || p->pwm[i + 1] < p->pwm[i])
			return -EINVAL;
		q3 = 8 * p->pwm[i + 1];
		delta = max(0, q3 - previous);
		slope[i] = DIV_ROUND_CLOSEST(delta, dt);
		previous += slope[i] * dt;
		if (abs(previous - q3) > 8)
			return -ERANGE;
		if (!additive)
			previous = q3;
	}
	/* The last anchor is flat; in additive engines cancel the prior slope. */
	err = it87_curve_put(data, nr, pending, CURVE_START_TEMP, p->temp[0]);
	if (!err)
		err = it87_curve_put(data, nr, pending, CURVE_START_PWM, p->pwm[0]);
	if (!err)
		err = it87_curve_put(data, nr, pending, CURVE_SLOPE, slope[0]);
	if (err || engine == CURVE_SINGLE)
		return err;
	park = full + hyst + 1;
	if (engine == CURVE_G3 && p->count < cap && park > 127)
		return -ERANGE;

	for (i = 0; i < cap - 1; i++) {
		bool used = i + 1 < p->count;

		attr = CURVE_EXTRA + i * VECTOR_FIELDS;
		delta = used ? slope[i + 1] - (additive ? slope[i] : 0) : 0;

		if (engine == CURVE_NATIVE_ADD || engine == CURVE_NATIVE_COORD) {
			err = it87_curve_put(data, nr, pending, attr + VECTOR_ENABLE, used);
			if (err)
				return err;
			if (!used)
				continue;
		}
		err = it87_curve_put(data, nr, pending, attr + VECTOR_SLOPE, abs(delta));
		if (!err)
			err = it87_curve_put(data, nr, pending, attr + VECTOR_NEGATIVE,
					      delta < 0);
		if (err)
			return err;
		if (!used && engine == CURVE_G2)
			continue;
		err = it87_curve_put(data, nr, pending, attr + VECTOR_TEMP,
				      used ? p->temp[i + 1] : park);
		if (!err && (engine == CURVE_NATIVE_COORD || engine == CURVE_G3))
			err = it87_curve_put(data, nr, pending, attr + VECTOR_PWM,
					      used ? p->pwm[i + 1] : 255);
		if (!err && engine == CURVE_NATIVE_ADD)
			err = it87_curve_put(data, nr, pending, attr + VECTOR_SOURCE, src);
		if (!err && engine == CURVE_NATIVE_ADD)
			err = it87_curve_put(data, nr, pending, attr + VECTOR_HYST, 0);
		if (err)
			return err;
	}
	if (engine == CURVE_NATIVE_ADD) {
		/* Preserve vector 3 enable/source/threshold and the independent
		 * full-speed comparator, but remove its ramp contribution.
		 */
		attr = CURVE_EXTRA + 2 * VECTOR_FIELDS;
		err = it87_curve_put(data, nr, pending, attr + VECTOR_SLOPE, 0);
		if (!err)
			err = it87_curve_put(data, nr, pending, attr + VECTOR_NEGATIVE, 0);
		if (err)
			return err;
	}
	return 0;
}

enum it87_point_attr {
	POINT_COUNT, POINT_MAX, POINT_PENDING, POINT_FIRST,
};

static ssize_t show_curve_point(struct device *dev, struct device_attribute *attr,
				char *buf)
{
	struct sensor_device_attribute_2 *sa = to_sensor_dev_attr_2(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	struct it87_curve_points *p = &data->curve_points[sa->nr];
	int index = sa->index, point, value, err;
	bool pwm;

	err = it87_lock(data);
	if (err)
		return err;
	switch (index) {
	case POINT_COUNT:
		value = p->count;
		break;
	case POINT_MAX:
		value = it87_curve_point_capacity(it87_curve_engine(data, sa->nr));
		break;
	case POINT_PENDING:
		value = !!(p->count || data->curve_pending[sa->nr].count);
		break;
	default:
		point = (index - POINT_FIRST) / 2;
		pwm = (index - POINT_FIRST) % 2;
		if (point >= p->count ||
		    !((pwm ? p->have_pwm : p->have_temp) & BIT(point))) {
			it87_unlock(data);
			return -ENODATA;
		}
		value = pwm ? p->pwm[point] : p->temp[point] * 1000;
	}
	it87_unlock(data);
	return sprintf(buf, "%d\n", value);
}

static ssize_t set_curve_point(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct sensor_device_attribute_2 *sa = to_sensor_dev_attr_2(attr);
	struct it87_data *data = dev_get_drvdata(dev);
	struct it87_curve_points *p = &data->curve_points[sa->nr];
	int nr = sa->nr, index = sa->index, point, err;
	long value;

	err = kstrtol(buf, 10, &value);
	if (err)
		return err;
	err = it87_lock(data);
	if (err)
		return err;
	if (data->suspend_defaults_restored || data->curve_recovery[nr].count ||
	    !(data->pwm_override_mask & BIT(nr)) ||
	    !(it87_uses_h2ram_vectors(data, nr) ? data->h2ram_vector_saved[nr] :
	      data->pwm_state_saved[nr])) {
		err = -EBUSY;
		goto unlock;
	}
	switch (index) {
	case POINT_COUNT:
		if (value < 0 || value == 1 ||
		    value > it87_curve_point_capacity(it87_curve_engine(data, nr))) {
			err = -EINVAL;
			break;
		}
		memset(p, 0, sizeof(*p));
		p->count = value;
		break;
	case POINT_PENDING:
		if (value) {
			err = -EINVAL;
			break;
		}
		memset(p, 0, sizeof(*p));
		data->curve_pending[nr].count = 0;
		break;
	case POINT_MAX:
		err = -EINVAL;
		break;
	default:
		point = (index - POINT_FIRST) / 2;
		if (point >= p->count || value < 0) {
			err = -EINVAL;
			break;
		}
		if ((index - POINT_FIRST) % 2) {
			if (value > 255) {
				err = -EINVAL;
				break;
			}
			p->pwm[point] = value;
			p->have_pwm |= BIT(point);
		} else {
			if (value > 127000) {
				err = -EINVAL;
				break;
			}
			p->temp[point] = TEMP_TO_REG(value);
			p->have_temp |= BIT(point);
		}
	}
unlock:
	it87_unlock(data);
	return err ? err : count;
}

#define POINT_ATTR(n, name, field) \
	static struct sensor_device_attribute_2 point_pwm##n##_##name = { \
		.dev_attr = __ATTR(pwm##n##_##name, 0644, show_curve_point, set_curve_point), \
		.nr = (n) - 1, .index = (field), \
	};
#define POINT_PTR(n, name, field) &point_pwm##n##_##name.dev_attr.attr,
#define POINT_PAIR(F, n, i) \
	F(n, auto_curve_point##i##_temp, POINT_FIRST + 2 * ((i) - 1)) \
	F(n, auto_curve_point##i##_pwm, POINT_FIRST + 2 * ((i) - 1) + 1)
#define POINT_CHANNEL(F, n) \
	F(n, auto_curve_count, POINT_COUNT) \
	F(n, auto_curve_max_points, POINT_MAX) \
	F(n, auto_curve_pending, POINT_PENDING) \
	POINT_PAIR(F, n, 1) \
	POINT_PAIR(F, n, 2) \
	POINT_PAIR(F, n, 3) \
	POINT_PAIR(F, n, 4) \
	POINT_PAIR(F, n, 5) \
	POINT_PAIR(F, n, 6) \
	POINT_PAIR(F, n, 7) \
	POINT_PAIR(F, n, 8) \
	POINT_PAIR(F, n, 9) \
	POINT_PAIR(F, n, 10)

POINT_CHANNEL(POINT_ATTR, 1)
POINT_CHANNEL(POINT_ATTR, 2)
POINT_CHANNEL(POINT_ATTR, 3)
POINT_CHANNEL(POINT_ATTR, 4)
POINT_CHANNEL(POINT_ATTR, 5)
POINT_CHANNEL(POINT_ATTR, 6)
POINT_CHANNEL(POINT_ATTR, 7)

/* Attribute names match the existing auto-curve ABI and PR #163. */
#define CURVE_ATTR(n, name, field) \
	static struct sensor_device_attribute_2 curve_pwm##n##_##name = { \
		.dev_attr = __ATTR(pwm##n##_##name, 0644, show_curve, set_curve), \
		.nr = (n) - 1, .index = (field), \
	};
#define CURVE_PTR(n, name, field) &curve_pwm##n##_##name.dev_attr.attr,
#define CURVE_VECTOR(F, n, v) \
	F(n, auto_vector##v##_temp, CURVE_EXTRA + ((v) - 1) * VECTOR_FIELDS + VECTOR_TEMP) \
	F(n, auto_vector##v##_slope, CURVE_EXTRA + ((v) - 1) * VECTOR_FIELDS + VECTOR_SLOPE) \
	F(n, auto_vector##v##_slope_negative, CURVE_EXTRA + ((v) - 1) * VECTOR_FIELDS + VECTOR_NEGATIVE) \
	F(n, auto_vector##v##_enable, CURVE_EXTRA + ((v) - 1) * VECTOR_FIELDS + VECTOR_ENABLE) \
	F(n, auto_vector##v##_channels_temp, CURVE_EXTRA + ((v) - 1) * VECTOR_FIELDS + VECTOR_SOURCE) \
	F(n, auto_vector##v##_hyst_raw, CURVE_EXTRA + ((v) - 1) * VECTOR_FIELDS + VECTOR_HYST) \
	F(n, auto_vector##v##_pwm, CURVE_EXTRA + ((v) - 1) * VECTOR_FIELDS + VECTOR_PWM)
#define CURVE_CHANNEL(F, n) \
	F(n, auto_channels_temp, CURVE_SOURCE_MASK) \
	F(n, auto_source, CURVE_SOURCE) \
	F(n, auto_point1_temp, CURVE_OFF) \
	F(n, auto_point2_temp, CURVE_START_TEMP) \
	F(n, auto_point3_temp, CURVE_FULL) \
	F(n, auto_start, CURVE_START_PWM) \
	F(n, auto_slope, CURVE_SLOPE) \
	F(n, auto_hyst_raw, CURVE_HYST) \
	F(n, auto_point1_temp_hyst, CURVE_OFF_HYST) \
	F(n, auto_vector_full_temp, CURVE_VECTOR_FULL) \
	CURVE_VECTOR(F, n, 1) \
	CURVE_VECTOR(F, n, 2) \
	CURVE_VECTOR(F, n, 3) \
	CURVE_VECTOR(F, n, 4) \
	CURVE_VECTOR(F, n, 5) \
	CURVE_VECTOR(F, n, 6) \
	CURVE_VECTOR(F, n, 7) \
	CURVE_VECTOR(F, n, 8) \
	CURVE_VECTOR(F, n, 9)

CURVE_CHANNEL(CURVE_ATTR, 1)
CURVE_CHANNEL(CURVE_ATTR, 2)
CURVE_CHANNEL(CURVE_ATTR, 3)
CURVE_CHANNEL(CURVE_ATTR, 4)
CURVE_CHANNEL(CURVE_ATTR, 5)
CURVE_CHANNEL(CURVE_ATTR, 6)
CURVE_CHANNEL(CURVE_ATTR, 7)

static struct attribute *it87_attributes_curve[] = {
	CURVE_CHANNEL(CURVE_PTR, 1)
	CURVE_CHANNEL(CURVE_PTR, 2)
	CURVE_CHANNEL(CURVE_PTR, 3)
	CURVE_CHANNEL(CURVE_PTR, 4)
	CURVE_CHANNEL(CURVE_PTR, 5)
	CURVE_CHANNEL(CURVE_PTR, 6)
	CURVE_CHANNEL(CURVE_PTR, 7)
	POINT_CHANNEL(POINT_PTR, 1)
	POINT_CHANNEL(POINT_PTR, 2)
	POINT_CHANNEL(POINT_PTR, 3)
	POINT_CHANNEL(POINT_PTR, 4)
	POINT_CHANNEL(POINT_PTR, 5)
	POINT_CHANNEL(POINT_PTR, 6)
	POINT_CHANNEL(POINT_PTR, 7)
	NULL
};

static umode_t it87_curve_is_visible(struct kobject *kobj,
				    struct attribute *attr, int index)
{
	struct it87_data *data = dev_get_drvdata(kobj_to_dev(kobj));
	struct sensor_device_attribute_2 *sa =
		to_sensor_dev_attr_2(container_of(attr, struct device_attribute, attr));
	struct it87_curve_field f;

	if (sa->dev_attr.show == show_curve_point) {
		int cap = it87_curve_point_capacity(it87_curve_engine(data, sa->nr));

		if (!cap || (sa->index >= POINT_FIRST &&
			     (sa->index - POINT_FIRST) / 2 >= cap))
			return 0;
		return sa->index == POINT_MAX ? 0444 : attr->mode;
	}
	if (it87_curve_field(data, sa->nr, sa->index, &f))
		return 0;
	if (sa->index == CURVE_SOURCE_MASK &&
	    it87_curve_engine(data, sa->nr) == CURVE_NATIVE_ADD)
		return 0444;
	return attr->mode;
}

static const struct attribute_group it87_group_curve = {
	.attrs = it87_attributes_curve,
	.is_visible = it87_curve_is_visible,
};

static umode_t it87_pwm_is_visible(struct kobject *kobj,
				   struct attribute *attr, int index)
{
	struct device *dev = kobj_to_dev(kobj);
	struct it87_data *data = dev_get_drvdata(dev);
	int i = index / 4;	/* pwm index */
	int a = index % 4;	/* attribute index */

	/* H2RAM has no conventional frequency control. */
	if (it87_uses_h2ram_vectors(data, i) && a >= 2)
		return 0;
	if (a == 3 && it87_curve_engine(data, i) != CURVE_NONE)
		return 0;

	if (!(data->has_pwm & BIT(i)))
		return 0;

	/* pwmX_auto_channels_temp is only writable if auto pwm is supported */
	if (a == 3 && (has_old_autopwm(data) || has_newer_autopwm(data)))
		return attr->mode | S_IWUSR;

	/* pwm2_freq is writable if there are two pwm frequency selects */
	if (has_pwm_freq2(data) && i == 1 && a == 2)
		return attr->mode | S_IWUSR;

	return attr->mode;
}

static struct attribute *it87_attributes_pwm[] = {
	&sensor_dev_attr_pwm1_enable.dev_attr.attr,
	&sensor_dev_attr_pwm1.dev_attr.attr,
	&sensor_dev_attr_pwm1_freq.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_channels_temp.dev_attr.attr,

	&sensor_dev_attr_pwm2_enable.dev_attr.attr,
	&sensor_dev_attr_pwm2.dev_attr.attr,
	&sensor_dev_attr_pwm2_freq.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_channels_temp.dev_attr.attr,

	&sensor_dev_attr_pwm3_enable.dev_attr.attr,
	&sensor_dev_attr_pwm3.dev_attr.attr,
	&sensor_dev_attr_pwm3_freq.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_channels_temp.dev_attr.attr,

	&sensor_dev_attr_pwm4_enable.dev_attr.attr,
	&sensor_dev_attr_pwm4.dev_attr.attr,
	&sensor_dev_attr_pwm4_freq.dev_attr.attr,
	&sensor_dev_attr_pwm4_auto_channels_temp.dev_attr.attr,

	&sensor_dev_attr_pwm5_enable.dev_attr.attr,
	&sensor_dev_attr_pwm5.dev_attr.attr,
	&sensor_dev_attr_pwm5_freq.dev_attr.attr,
	&sensor_dev_attr_pwm5_auto_channels_temp.dev_attr.attr,

	&sensor_dev_attr_pwm6_enable.dev_attr.attr,
	&sensor_dev_attr_pwm6.dev_attr.attr,
	&sensor_dev_attr_pwm6_freq.dev_attr.attr,
	&sensor_dev_attr_pwm6_auto_channels_temp.dev_attr.attr,

	/* IT57xx extension: curve attributes are in it87_group_curve. */
	&sensor_dev_attr_pwm7_enable.dev_attr.attr,
	&sensor_dev_attr_pwm7.dev_attr.attr,

	NULL
};

static const struct attribute_group it87_group_pwm = {
	.attrs = it87_attributes_pwm,
	.is_visible = it87_pwm_is_visible,
};

static umode_t it87_auto_pwm_is_visible(struct kobject *kobj,
					struct attribute *attr, int index)
{
	struct device *dev = kobj_to_dev(kobj);
	struct it87_data *data = dev_get_drvdata(dev);
	int i = index / 11;	/* pwm index */
	int a = index % 11;	/* attribute index */

	/* H2RAM automatic attributes are in it87_group_curve. */
	if (data->h2ram_sf_gen != IT87_H2RAM_SF_NONE)
		return 0;

	if (index >= 33) {	/* pwm 4..6 */
		i = (index - 33) / 6 + 3;
		a = (index - 33) % 6 + 4;
		/* No auto_point4_temp, so auto_start and auto_slope move up */
		if (a >= 8)
			a++;
	}

	if (!(data->has_pwm & BIT(i)) || it87_curve_engine(data, i) != CURVE_NONE)
		return 0;

	if (has_newer_autopwm(data)) {
		if (a < 4)	/* no auto point pwm */
			return 0;
		if (a == 8)	/* no auto_point4 */
			return 0;
	}
	if (has_old_autopwm(data)) {
		if (a >= 9)	/* no pwm_auto_start, pwm_auto_slope */
			return 0;
	}

	return attr->mode;
}

static struct attribute *it87_attributes_auto_pwm[] = {
	&sensor_dev_attr_pwm1_auto_point1_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_point2_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_point3_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_point4_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_point1_temp.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_point1_temp_hyst.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_point2_temp.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_point3_temp.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_point4_temp.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_start.dev_attr.attr,
	&sensor_dev_attr_pwm1_auto_slope.dev_attr.attr,

	&sensor_dev_attr_pwm2_auto_point1_pwm.dev_attr.attr,	/* 11 */
	&sensor_dev_attr_pwm2_auto_point2_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_point3_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_point4_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_point1_temp.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_point1_temp_hyst.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_point2_temp.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_point3_temp.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_point4_temp.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_start.dev_attr.attr,
	&sensor_dev_attr_pwm2_auto_slope.dev_attr.attr,

	&sensor_dev_attr_pwm3_auto_point1_pwm.dev_attr.attr,	/* 22 */
	&sensor_dev_attr_pwm3_auto_point2_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_point3_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_point4_pwm.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_point1_temp.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_point1_temp_hyst.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_point2_temp.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_point3_temp.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_point4_temp.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_start.dev_attr.attr,
	&sensor_dev_attr_pwm3_auto_slope.dev_attr.attr,

	&sensor_dev_attr_pwm4_auto_point1_temp.dev_attr.attr,	/* 33 */
	&sensor_dev_attr_pwm4_auto_point1_temp_hyst.dev_attr.attr,
	&sensor_dev_attr_pwm4_auto_point2_temp.dev_attr.attr,
	&sensor_dev_attr_pwm4_auto_point3_temp.dev_attr.attr,
	&sensor_dev_attr_pwm4_auto_start.dev_attr.attr,
	&sensor_dev_attr_pwm4_auto_slope.dev_attr.attr,

	&sensor_dev_attr_pwm5_auto_point1_temp.dev_attr.attr,
	&sensor_dev_attr_pwm5_auto_point1_temp_hyst.dev_attr.attr,
	&sensor_dev_attr_pwm5_auto_point2_temp.dev_attr.attr,
	&sensor_dev_attr_pwm5_auto_point3_temp.dev_attr.attr,
	&sensor_dev_attr_pwm5_auto_start.dev_attr.attr,
	&sensor_dev_attr_pwm5_auto_slope.dev_attr.attr,

	&sensor_dev_attr_pwm6_auto_point1_temp.dev_attr.attr,
	&sensor_dev_attr_pwm6_auto_point1_temp_hyst.dev_attr.attr,
	&sensor_dev_attr_pwm6_auto_point2_temp.dev_attr.attr,
	&sensor_dev_attr_pwm6_auto_point3_temp.dev_attr.attr,
	&sensor_dev_attr_pwm6_auto_start.dev_attr.attr,
	&sensor_dev_attr_pwm6_auto_slope.dev_attr.attr,

	NULL,
};

static const struct attribute_group it87_group_auto_pwm = {
	.attrs = it87_attributes_auto_pwm,
	.is_visible = it87_auto_pwm_is_visible,
};

/*
 * Original explanation:
 * On various Gigabyte AM4 boards (AB350, AX370), the second Super-IO chip
 * (IT8792E) needs to be in configuration mode before accessing the first
 * due to a bug in IT8792E which otherwise results in LPC bus access errors.
 * This needs to be done before accessing the first Super-IO chip since
 * the second chip may have been accessed prior to loading this driver.
 *
 * The problem is also reported to affect IT8795E, which is used on X299 boards
 * and has the same chip ID as IT8792E (0x8733). It also appears to affect
 * systems with IT8790E, which is used on some Z97X-Gaming boards as well as
 * Z87X-OC.
 *
 * From other information supplied:
 * ChipIDs 0x8733, 0x8695 (early ID for IT87952E) and 0x8790 are initialised
 * and left in configuration mode, and entering and/or exiting configuration
 * mode is what causes the crash.
 *
 * The recommendation is to look up the chipID before doing any mode swap
 * and then act accordingly.
 */
/* SuperIO detection - will change isa_address if a chip is found */
static int __init it87_find(int sioaddr, unsigned short *address,
			    phys_addr_t *mmio_address,
			    struct it87_sio_data *sio_data,
			    int chip_cnt)
{
	const struct it87_devices *config = NULL;
	phys_addr_t base = 0;
	char mmio_str[32];
	u16 chip_type;
	int err;
	bool enabled = false;
	bool it8883;
	bool direct_mmio;
	bool bridge_mmio;
	bool gigabyte_ok;

	/* First step, lock memory but don't enter configuration mode */
	err = superio_enter(sioaddr, true);
	if (err)
		return err;

	sio_data->sioaddr = sioaddr;

	err = -ENODEV;
	chip_type = superio_inw(sioaddr, DEVID);
	/* Check for a valid chip before forcing chip id */
	if (chip_type == 0xffff) {
		/* Enter configuration mode */
		__superio_enter(sioaddr);
		enabled = true;
		/* and then try again */
		chip_type = superio_inw(sioaddr, DEVID);
		if (chip_type == 0xffff)
			goto exit;
	}

	it8883 = sioaddr == REG_4E && chip_type == IT8883_DEVID;
	if (it8883) {
		/* Restore bridge transparency without exiting config mode. */
		enabled = false;
		superio_outb(sioaddr, IT8883_CONTROL_REG, IT8883_TRANSPARENT);
		usleep_range(1000, 2000);
		chip_type = superio_inw(sioaddr, DEVID);
		pr_info("IT8883 bridge at 0x%x: DEVID after recovery=0x%04x\n",
			sioaddr, chip_type);
	} else if (force_id_cnt == 1) {
		/* If only one value given use for all chips */
		if (force_id[0])
			chip_type = force_id[0];
	} else if (force_id[chip_cnt])
		chip_type = force_id[chip_cnt];

	switch (chip_type) {
	case IT8705F_DEVID:
		sio_data->type = it87;
		break;
	case IT8712F_DEVID:
		sio_data->type = it8712;
		break;
	case IT8716F_DEVID:
	case IT8726F_DEVID:
		sio_data->type = it8716;
		break;
	case IT8718F_DEVID:
		sio_data->type = it8718;
		break;
	case IT8720F_DEVID:
		sio_data->type = it8720;
		break;
	case IT8721F_DEVID:
		sio_data->type = it8721;
		break;
	case IT8728F_DEVID:
		sio_data->type = it8728;
		break;
	case IT8732F_DEVID:
		sio_data->type = it8732;
		break;
	case IT8736F_DEVID:
		sio_data->type = it8736;
		break;
	case IT8738E_DEVID:
		sio_data->type = it8738;
		break;
	case IT8792E_DEVID:
		sio_data->type = it8792;
		break;
	case IT8771E_DEVID:
		sio_data->type = it8771;
		break;
	case IT8772E_DEVID:
		sio_data->type = it8772;
		break;
	case IT8781F_DEVID:
		sio_data->type = it8781;
		break;
	case IT8782F_DEVID:
		sio_data->type = it8782;
		break;
	case IT8783E_DEVID:
		sio_data->type = it8783;
		break;
	case IT8785E_DEVID:
		sio_data->type = it8785;
		break;
	case IT8786E_DEVID:
		sio_data->type = it8786;
		break;
	case IT8790E_DEVID:
		sio_data->type = it8790;
		break;
	case IT8603E_DEVID:
	case IT8623E_DEVID:
		sio_data->type = it8603;
		break;
	case IT8606E_DEVID:
		sio_data->type = it8606;
		break;
	case IT8607E_DEVID:
		sio_data->type = it8607;
		break;
	case IT8613E_DEVID:
		sio_data->type = it8613;
		break;
	case IT8620E_DEVID:
		sio_data->type = it8620;
		break;
	case IT8622E_DEVID:
		sio_data->type = it8622;
		break;
	case IT8625E_DEVID:
		sio_data->type = it8625;
		break;
	case IT8628E_DEVID:
		sio_data->type = it8628;
		break;
	case IT8655E_DEVID:
		sio_data->type = it8655;
		break;
	case IT8665E_DEVID:
		sio_data->type = it8665;
		break;
	case IT8686E_DEVID:
		sio_data->type = it8686;
		break;
	case IT8688E_DEVID:
		sio_data->type = it8688;
		break;
	case IT8689E_DEVID:
		sio_data->type = it8689;
		break;
	case IT87952E_DEVID:
		sio_data->type = it87952;
		break;
	case IT8696E_DEVID:
		sio_data->type = it8696;
		break;
	case IT8698E_DEVID:
		sio_data->type = it8698;
		break;
	case 0xffff:	/* No device at all */
		goto exit;
	default:
		pr_debug("Unsupported chip (DEVID=0x%x)\n", chip_type);
		goto exit;
	}

	config = &it87_devices[sio_data->type];
	/* Recovered chips must remain in configuration mode. */
	if (it8883 && !has_noconf(config))
		goto exit;
	gigabyte_ok = gigabyte_platform_valid();

	/*
	 * If previously we didn't enter configuration mode and it isn't a
	 * chip we know is initialised in configuration mode, then enter
	 * configuration mode.
	 *
	 * I don't know if any such chips can exist but be defensive.
	 */
	if (!enabled && !has_noconf(config)) {
		__superio_enter(sioaddr);
		enabled = true;
	}

	superio_select(sioaddr, PME);
	if (!(superio_inb(sioaddr, IT87_ACT_REG) & 0x01)) {
		pr_info("Device (chip %s ioreg 0x%x) not activated, skipping\n",
			config->model, sioaddr);
		goto exit;
	}

	*address = superio_inw(sioaddr, IT87_BASE_REG) & ~(IT87_EXTENT - 1);
	if (*address == 0) {
		pr_info("Base address not set (chip %s ioreg 0x%x), skipping\n",
			config->model, sioaddr);
		goto exit;
	}

	err = 0;
	sio_data->revision = superio_inb(sioaddr, DEVREV) & 0x0f;
	direct_mmio = has_mmio(config);
	bridge_mmio = has_bridge_mmio(config);

	/* IT8688 revision 2 uses the directly decoded EC MMIO aperture. */
	if (sio_data->type == it8688 && sio_data->revision == 0x02) {
		direct_mmio = true;
		bridge_mmio = false;
	}

	/* Native MMIO is generic; ISA-bridge MMIO is Gigabyte-specific. */
	if (mmio && (direct_mmio || (bridge_mmio && gigabyte_ok))) {
		u8 reg;

		reg = superio_inb(sioaddr, IT87_EC_HWM_MIO_REG);
		if (reg & BIT(5)) {
			base = 0xf0000000 + ((reg & 0x0f) << 24);
			base += (reg & 0xc0) << 14;

			if (bridge_mmio && gigabyte_ok) {
			    sio_data->mmio_bridge = 1;
			} else {
				sio_data->mmio = 1;
			}
		}
	}
	/* H2RAM MMIO/ECIO is a Gigabyte-specific firmware interface. */
	if (has_h2ram_mmio(config) && mmio && gigabyte_ok) {
		u8 enable;
		u8 reg;
		u8 reg1;
		u8 reg2;
		/* Select H2RAM (SMFI) configuration space */
		superio_select(sioaddr, H2RAM);
		/* Read SMFI enable register */
		enable = superio_inb(sioaddr, IT87_SMFI_ENABLE);
		/* If SMFI is enabled Read MMIO base address */
		if (enable) {
			reg  = superio_inb(sioaddr, IT87_SMFI_BASE_LOW);
			reg1 = superio_inb(sioaddr, IT87_SMFI_BASE_HI);
			/* If IT87952 compose 24 bit address */
			if (has_h2ram_ex_addr(config)) {
				reg2  = superio_inb(sioaddr, IT87_SMFI_BASE_EX);
				base  = 0xFC000000;
				base |= (u32)reg1 << 16;           /* F6 full       */
				base |= (u32)(reg & 0xF0) << 12;   /* F5 high nib   */
				base |= (u32)(reg2 & 0x0F) << 24;
			}
			/* If not IT87952 compose 16 bit address */
			else {
				base  = 0xFF000000;
				base |= (u32)reg1 << 16;           /* F6 full       */
				base |= (u32)(reg & 0xF0) << 12;
			}
			sio_data->mmio_h2ram = 1;
		}
		/* If SMFI is disabled check if has ECIO and on AMD, if so, then enable ECIO */
		else if ((boot_cpu_data.x86_vendor == X86_VENDOR_AMD) && has_h2ram_ecio(config)) {
			pr_info("AMD platform with ECIO H2RAM detected, enabling ECIO backend\n");
			sio_data->ecio_h2ram = 1;
		}

		superio_select(sioaddr, PME);
	}

	*mmio_address = base;

	mmio_str[0] = '\0';
	if (base)
		snprintf(mmio_str, sizeof(mmio_str), " [MMIO at %pa]", &base);

	pr_info("Found %s chip at 0x%x%s, revision %d\n",
		it87_devices[sio_data->type].model,
		*address, mmio_str, sio_data->revision);

	/* in7 (VSB or VCCH5V) is always internal on some chips */
	if (has_in7_internal(config))
		sio_data->internal |= BIT(1);

	/* in8 (Vbat) is always internal */
	sio_data->internal |= BIT(2);

	/* in9 (AVCC3), always internal if supported */
	if (has_avcc3(config))
		sio_data->internal |= BIT(3); /* in9 is AVCC */
	else
		sio_data->skip_in |= BIT(9);

	/*
	 * These chips have no VIN6: the register reads 0xff, or about 1.4 V on
	 * the IT87952E.
	 */
	if (sio_data->type == it8790 || sio_data->type == it8792 ||
	    sio_data->type == it87952)
		sio_data->skip_in |= BIT(6);

	if (!has_four_pwm(config))
		sio_data->skip_pwm |= BIT(3) | BIT(4) | BIT(5);
	else if (!has_five_pwm(config))
		sio_data->skip_pwm |= BIT(4) | BIT(5);
	else if (!has_six_pwm(config))
		sio_data->skip_pwm |= BIT(5);

	if (!has_vid(config))
		sio_data->skip_vid = 1;

	/* Read GPIO config and VID value from LDN 7 (GPIO) */
	if (sio_data->type == it87) {
		/* The IT8705F has a different LD number for GPIO */
		superio_select(sioaddr, 5);
		sio_data->beep_pin = superio_inb(sioaddr,
						 IT87_SIO_BEEP_PIN_REG) & 0x3f;
	} else if (sio_data->type == it8783) {
		int reg25, reg27, reg2a, reg2c, regef;

		superio_select(sioaddr, GPIO);

		reg25 = superio_inb(sioaddr, IT87_SIO_GPIO1_REG);
		reg27 = superio_inb(sioaddr, IT87_SIO_GPIO3_REG);
		reg2a = superio_inb(sioaddr, IT87_SIO_PINX1_REG);
		reg2c = superio_inb(sioaddr, IT87_SIO_PINX2_REG);
		regef = superio_inb(sioaddr, IT87_SIO_SPI_REG);

		/* Check if fan3 is there or not */
		if ((reg27 & BIT(0)) || !(reg2c & BIT(2)))
			sio_data->skip_fan |= BIT(2);
		if ((reg25 & BIT(4)) ||
		    (!(reg2a & BIT(1)) && (regef & BIT(0))))
			sio_data->skip_pwm |= BIT(2);

		/* Check if fan2 is there or not */
		if (reg27 & BIT(7))
			sio_data->skip_fan |= BIT(1);
		if (reg27 & BIT(3))
			sio_data->skip_pwm |= BIT(1);

		/* VIN5 */
		if ((reg27 & BIT(0)) || (reg2c & BIT(2)))
			sio_data->skip_in |= BIT(5); /* No VIN5 */

		/* VIN6 */
		if (reg27 & BIT(1))
			sio_data->skip_in |= BIT(6); /* No VIN6 */

		/*
		 * VIN7
		 * Does not depend on bit 2 of Reg2C, contrary to datasheet.
		 */
		if (reg27 & BIT(2)) {
			/*
			 * The data sheet is a bit unclear regarding the
			 * internal voltage divider for VCCH5V. It says
			 * "This bit enables and switches VIN7 (pin 91) to the
			 * internal voltage divider for VCCH5V".
			 * This is different to other chips, where the internal
			 * voltage divider would connect VIN7 to an internal
			 * voltage source. Maybe that is the case here as well.
			 *
			 * Since we don't know for sure, re-route it if that is
			 * not the case, and ask the user to report if the
			 * resulting voltage is sane.
			 */
			if (!(reg2c & BIT(1))) {
				reg2c |= BIT(1);
				superio_outb(sioaddr, IT87_SIO_PINX2_REG,
					     reg2c);
				sio_data->need_in7_reroute = true;
				pr_notice("Routing internal VCCH5V to in7.\n");
			}
			pr_notice("in7 routed to internal voltage divider, with external pin disabled.\n");
			pr_notice("Please report if it displays a reasonable voltage.\n");
		}

		if (reg2c & BIT(0))
			sio_data->internal |= BIT(0);
		if (reg2c & BIT(1))
			sio_data->internal |= BIT(1);

		sio_data->beep_pin = superio_inb(sioaddr,
						 IT87_SIO_BEEP_PIN_REG) & 0x3f;
	} else if (sio_data->type == it8603 || sio_data->type == it8606 ||
		   sio_data->type == it8607) {
		int reg27, reg29;

		superio_select(sioaddr, GPIO);

		reg27 = superio_inb(sioaddr, IT87_SIO_GPIO3_REG);

		/* Check if fan3 is there or not */
		if (reg27 & BIT(6))
			sio_data->skip_pwm |= BIT(2);
		if (reg27 & BIT(7))
			sio_data->skip_fan |= BIT(2);

		/* Check if fan2 is there or not */
		reg29 = superio_inb(sioaddr, IT87_SIO_GPIO5_REG);
		if (reg29 & BIT(1))
			sio_data->skip_pwm |= BIT(1);
		if (reg29 & BIT(2))
			sio_data->skip_fan |= BIT(1);

		switch (sio_data->type) {
		case it8603:
			sio_data->skip_in |= BIT(5); /* No VIN5 */
			sio_data->skip_in |= BIT(6); /* No VIN6 */
			break;
		case it8607:
			sio_data->skip_pwm |= BIT(0);/* No fan1 */
			sio_data->skip_fan |= BIT(0);
			break;
		default:
			break;
		}

		sio_data->beep_pin = superio_inb(sioaddr,
				IT87_SIO_BEEP_PIN_REG) & 0x3f;
	} else if (sio_data->type == it8613) {
		int reg27, reg29, reg2a;

		superio_select(sioaddr, GPIO);

		/* Check for pwm3, fan3, pwm5, fan5 */
		reg27 = superio_inb(sioaddr, IT87_SIO_GPIO3_REG);
		if (!(reg27 & BIT(1)))
			sio_data->skip_fan |= BIT(4);
		if (reg27 & BIT(3))
			sio_data->skip_pwm |= BIT(4);
		if (reg27 & BIT(6))
			sio_data->skip_pwm |= BIT(2);
		if (reg27 & BIT(7))
			sio_data->skip_fan |= BIT(2);

		/* Check for pwm2, fan2 */
		reg29 = superio_inb(sioaddr, IT87_SIO_GPIO5_REG);
		if (reg29 & BIT(1))
			sio_data->skip_pwm |= BIT(1);
		if (reg29 & BIT(2))
			sio_data->skip_fan |= BIT(1);

		/* Check for pwm4, fan4 */
		reg2a = superio_inb(sioaddr, IT87_SIO_PINX1_REG);
		if (!(reg2a & BIT(0)) || (reg29 & BIT(7))) {
			sio_data->skip_fan |= BIT(3);
			sio_data->skip_pwm |= BIT(3);
		}

		sio_data->skip_pwm |= BIT(0); /* No pwm1 */
		sio_data->skip_fan |= BIT(0); /* No fan1 */
		sio_data->skip_in |= BIT(3);  /* No VIN3 */
		sio_data->skip_in |= BIT(6);  /* No VIN6 */

		sio_data->beep_pin = superio_inb(sioaddr,
						 IT87_SIO_BEEP_PIN_REG) & 0x3f;

	}
	else if (sio_data->type == it8620 || sio_data->type == it8628 ||
		 sio_data->type == it8686 ||
		 sio_data->type == it8688 || sio_data->type == it8689 ||
		 sio_data->type == it8696 || sio_data->type == it8698) {
		int reg;

		superio_select(sioaddr, GPIO);

		/* Check for pwm5 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO1_REG);
		if (reg & BIT(6))
			sio_data->skip_pwm |= BIT(4);

		/* Check for fan4, fan5 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO2_REG);
		if (!(reg & BIT(5)))
			sio_data->skip_fan |= BIT(3);
		if (!(reg & BIT(4)))
			sio_data->skip_fan |= BIT(4);

		/* Check for pwm3, fan3 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO3_REG);
		if (reg & BIT(6))
			sio_data->skip_pwm |= BIT(2);
		if (reg & BIT(7))
			sio_data->skip_fan |= BIT(2);

		/* Check for pwm4 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO4_REG);
		if (reg & BIT(2))
			sio_data->skip_pwm |= BIT(3);

		/* Check for pwm2, fan2 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO5_REG);
		if (reg & BIT(1))
			sio_data->skip_pwm |= BIT(1);
		if (reg & BIT(2))
			sio_data->skip_fan |= BIT(1);
		/* Check for pwm6, fan6 */
		if (!(reg & BIT(7))) {
			sio_data->skip_pwm |= BIT(5);
			sio_data->skip_fan |= BIT(5);
		}

		/*
		 * On the IT8686E and later, PINX2 bit 0 enables AVCC3
		 * monitoring on in9. Without it in9 always reads 0x80,
		 * which would show up as 3.07 V.
		 */
		reg = superio_inb(sioaddr, IT87_SIO_PINX2_REG);
		if (reg & BIT(0)) {
			/* For it8686, the bit just enables AVCC3 */
			if (sio_data->type != it8686 &&
			    sio_data->type != it8688 &&
			    sio_data->type != it8689 &&
			    sio_data->type != it8696 &&
			    sio_data->type != it8698)
				sio_data->internal |= BIT(0);
		} else {
			sio_data->internal &= ~BIT(3);
			sio_data->skip_in |= BIT(9);
		}

		sio_data->beep_pin = superio_inb(sioaddr,
						 IT87_SIO_BEEP_PIN_REG) & 0x3f;
	} else if (sio_data->type == it8622) {
		int reg;

		superio_select(sioaddr, GPIO);

		/* Check for pwm4, fan4 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO1_REG);
		if (reg & BIT(6))
			sio_data->skip_fan |= BIT(3);
		if (reg & BIT(5))
			sio_data->skip_pwm |= BIT(3);

		/* Check for pwm3, fan3, pwm5, fan5 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO3_REG);
		if (reg & BIT(6))
			sio_data->skip_pwm |= BIT(2);
		if (reg & BIT(7))
			sio_data->skip_fan |= BIT(2);
		if (reg & BIT(3))
			sio_data->skip_pwm |= BIT(4);
		if (reg & BIT(1))
			sio_data->skip_fan |= BIT(4);

		/* Check for pwm2, fan2 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO5_REG);
		if (reg & BIT(1))
			sio_data->skip_pwm |= BIT(1);
		if (reg & BIT(2))
			sio_data->skip_fan |= BIT(1);

		/* Check for AVCC */
		reg = superio_inb(sioaddr, IT87_SIO_PINX2_REG);
		if (!(reg & BIT(0)))
			sio_data->skip_in |= BIT(9);

		sio_data->beep_pin = superio_inb(sioaddr,
						 IT87_SIO_BEEP_PIN_REG) & 0x3f;
	} else if (sio_data->type == it8732 || sio_data->type == it8736 ||
		   sio_data->type == it8738) {
		int reg;

		superio_select(sioaddr, GPIO);

		/* Check for pwm2, fan2 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO5_REG);
		if (reg & BIT(1))
			sio_data->skip_pwm |= BIT(1);
		if (reg & BIT(2))
			sio_data->skip_fan |= BIT(1);

		/* Check for pwm3, fan3, fan4 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO3_REG);
		if (reg & BIT(6))
			sio_data->skip_pwm |= BIT(2);
		if (reg & BIT(7))
			sio_data->skip_fan |= BIT(2);
		if (reg & BIT(5))
			sio_data->skip_fan |= BIT(3);

		/* Check if AVCC is on VIN3 */
		if (sio_data->type != it8738) {
			reg = superio_inb(sioaddr, IT87_SIO_PINX2_REG);
			if (reg & BIT(0))
				sio_data->internal |= BIT(0);
		}

		sio_data->beep_pin = superio_inb(sioaddr,
						 IT87_SIO_BEEP_PIN_REG) & 0x3f;
	} else if (sio_data->type == it8655) {
		int reg;

		superio_select(sioaddr, GPIO);

		/* Check for pwm2 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO5_REG);
		if (reg & BIT(1))
			sio_data->skip_pwm |= BIT(1);

		/* Check for fan2 */
		reg = superio_inb(sioaddr, IT87_SIO_PINX4_REG);
		if (reg & BIT(4))
			sio_data->skip_fan |= BIT(1);

		/* Check for pwm3, fan3 */
		reg = superio_inb(sioaddr, IT87_SIO_GPIO3_REG);
		if (reg & BIT(6))
			sio_data->skip_pwm |= BIT(2);
		if (reg & BIT(7))
			sio_data->skip_fan |= BIT(2);

		sio_data->beep_pin = superio_inb(sioaddr,
						 IT87_SIO_BEEP_PIN_REG) & 0x3f;
	} else if (sio_data->type == it8665 || sio_data->type == it8625) {
		int reg27, reg29, reg2d, regd3;

		superio_select(sioaddr, GPIO);

		reg27 = superio_inb(sioaddr, IT87_SIO_GPIO3_REG);
		reg29 = superio_inb(sioaddr, IT87_SIO_GPIO5_REG);
		reg2d = superio_inb(sioaddr, IT87_SIO_PINX4_REG);
		regd3 = superio_inb(sioaddr, IT87_SIO_GPIO9_REG);

		/* Check for pwm2 */
		if (reg29 & BIT(1))
			sio_data->skip_pwm |= BIT(1);

		/* Check for pwm3, fan3 */
		if (reg27 & BIT(6))
			sio_data->skip_pwm |= BIT(2);
		if (reg27 & BIT(7))
			sio_data->skip_fan |= BIT(2);

		/* Check for fan2, pwm4, fan4, pwm5, fan5 */
		if (sio_data->type == it8625) {
			int reg25 = superio_inb(sioaddr, IT87_SIO_GPIO1_REG);

			if (reg29 & BIT(2))
				sio_data->skip_fan |= BIT(1);
			if (reg25 & BIT(6))
				sio_data->skip_fan |= BIT(3);
			if (reg25 & BIT(5))
				sio_data->skip_pwm |= BIT(3);
			if (reg27 & BIT(3))
				sio_data->skip_pwm |= BIT(4);
			if (!(reg27 & BIT(1)))
				sio_data->skip_fan |= BIT(4);
		} else {
			int reg26 = superio_inb(sioaddr, IT87_SIO_GPIO2_REG);

			if (reg2d & BIT(4))
				sio_data->skip_fan |= BIT(1);
			if (regd3 & BIT(2))
				sio_data->skip_pwm |= BIT(3);
			if (regd3 & BIT(3))
				sio_data->skip_fan |= BIT(3);
			if (reg26 & BIT(5))
				sio_data->skip_pwm |= BIT(4);
			/*
			 * Table 6-1 in datasheet claims that FAN_TAC5 would
			 * be enabled with 26h[4]=0. This contradicts with the
			 * information in section 8.3.9 and with feedback from
			 * users.
			 */
			if (!(reg26 & BIT(4)))
				sio_data->skip_fan |= BIT(4);
		}

		/* Check for pwm6, fan6 */
		if (regd3 & BIT(0))
			sio_data->skip_pwm |= BIT(5);
		if (regd3 & BIT(1))
			sio_data->skip_fan |= BIT(5);

		sio_data->beep_pin = superio_inb(sioaddr,
						 IT87_SIO_BEEP_PIN_REG) & 0x3f;
	} else {
		int reg;
		bool uart6;

		superio_select(sioaddr, GPIO);

		/* Check for fan4, fan5 */
		if (has_five_fans(config)) {
			reg = superio_inb(sioaddr, IT87_SIO_GPIO2_REG);
			switch (sio_data->type) {
			case it8718:
				if (reg & BIT(5))
					sio_data->skip_fan |= BIT(3);
				if (reg & BIT(4))
					sio_data->skip_fan |= BIT(4);
				break;
			case it8720:
			case it8721:
			case it8728:
				if (!(reg & BIT(5)))
					sio_data->skip_fan |= BIT(3);
				if (!(reg & BIT(4)))
					sio_data->skip_fan |= BIT(4);
				break;
			default:
				break;
			}
		}

		reg = superio_inb(sioaddr, IT87_SIO_GPIO3_REG);
		if (!sio_data->skip_vid) {
			/* We need at least 4 VID pins */
			if (reg & 0x0f) {
				pr_info("VID is disabled (pins used for GPIO)\n");
				sio_data->skip_vid = 1;
			}
		}

		/* Check if fan3 is there or not */
		if (reg & BIT(6))
			sio_data->skip_pwm |= BIT(2);
		if (reg & BIT(7))
			sio_data->skip_fan |= BIT(2);

		/* Check if fan2 is there or not */
		if (sio_data->type == it8785)
			reg = superio_inb(sioaddr, IT87_SIO_GPIO4_REG);
		else
			reg = superio_inb(sioaddr, IT87_SIO_GPIO5_REG);
		if (reg & BIT(1))
			sio_data->skip_pwm |= BIT(1);
		if (reg & BIT(2))
			sio_data->skip_fan |= BIT(1);

		if ((sio_data->type == it8718 || sio_data->type == it8720) &&
		    !(sio_data->skip_vid))
			sio_data->vid_value = superio_inb(sioaddr,
							  IT87_SIO_VID_REG);

		reg = superio_inb(sioaddr, IT87_SIO_PINX2_REG);

		uart6 = sio_data->type == it8782 && (reg & BIT(2));

		/*
		 * The IT8720F has no VIN7 pin, so VCCH5V should always be
		 * routed internally to VIN7 with an internal divider.
		 * Curiously, there still is a configuration bit to control
		 * this, which means it can be set incorrectly. And even
		 * more curiously, many boards out there are improperly
		 * configured, even though the IT8720F datasheet claims
		 * that the internal routing of VCCH5V to VIN7 is the default
		 * setting. So we force the internal routing in this case.
		 *
		 * On IT8782F, VIN7 is multiplexed with one of the UART6 pins.
		 * If UART6 is enabled, re-route VIN7 to the internal divider
		 * if that is not already the case.
		 */
		if ((sio_data->type == it8720 || uart6) && !(reg & BIT(1))) {
			reg |= BIT(1);
			superio_outb(sioaddr, IT87_SIO_PINX2_REG, reg);
			sio_data->need_in7_reroute = true;
			pr_notice("Routing internal VCCH5V to in7\n");
		}
		if (reg & BIT(0))
			sio_data->internal |= BIT(0);
		if (reg & BIT(1))
			sio_data->internal |= BIT(1);

		/*
		 * On IT8782F, UART6 pins overlap with VIN5, VIN6, and VIN7.
		 * While VIN7 can be routed to the internal voltage divider,
		 * VIN5 and VIN6 are not available if UART6 is enabled.
		 *
		 * Also, temp3 is not available if UART6 is enabled and TEMPIN3
		 * is the temperature source. Since we can not read the
		 * temperature source here, skip_temp is preliminary.
		 */
		if (uart6) {
			sio_data->skip_in |= BIT(5) | BIT(6);
			sio_data->skip_temp |= BIT(2);
		}

		sio_data->beep_pin = superio_inb(sioaddr,
						 IT87_SIO_BEEP_PIN_REG) & 0x3f;
	}
	if (sio_data->beep_pin)
		pr_info("Beeping is supported\n");

	/* Set values based on DMI matches */
	if (dmi_data)
		sio_data->skip_pwm |= dmi_data->skip_pwm;

	/* SMBus shadowing only needs to be disabled for indexed HWM I/O. */
	if (config->smbus_bitmap && !base) {
		u8 reg;

		superio_select(sioaddr, PME);
		reg = superio_inb(sioaddr, IT87_SPECIAL_CFG_REG);
		sio_data->ec_special_config = reg;
		sio_data->smbus_bitmap = reg & config->smbus_bitmap;
	}

exit:
	superio_exit(sioaddr, !enabled);
	return err;
}

static void it87_init_regs(struct platform_device *pdev)
{
	struct it87_data *data = platform_get_drvdata(pdev);

	/* Initialize chip specific register pointers */
	switch (data->type) {
	case it8628:
	case it8686:
	case it8688:
	case it8689:
	case it8696:
	case it8698:
		data->REG_FAN = IT87_REG_FAN;
		data->REG_FANX = IT87_REG_FANX;
		data->REG_FAN_MIN = IT87_REG_FAN_MIN;
		data->REG_FANX_MIN = IT87_REG_FANX_MIN;
		data->REG_PWM = IT87_REG_PWM;
		data->REG_TEMP_OFFSET = IT87_REG_TEMP_OFFSET_8686;
		data->REG_TEMP_LOW = IT87_REG_TEMP_LOW_8686;
		data->REG_TEMP_HIGH = IT87_REG_TEMP_HIGH_8686;
		break;
	case it8625:
	case it8655:
	case it8665:
		data->REG_FAN = IT87_REG_FAN_8665;
		data->REG_FANX = IT87_REG_FANX_8665;
		data->REG_FAN_MIN = IT87_REG_FAN_MIN_8665;
		data->REG_FANX_MIN = IT87_REG_FANX_MIN_8665;
		data->REG_PWM = IT87_REG_PWM_8665;
		data->REG_TEMP_OFFSET = IT87_REG_TEMP_OFFSET;
		data->REG_TEMP_LOW = IT87_REG_TEMP_LOW;
		data->REG_TEMP_HIGH = IT87_REG_TEMP_HIGH;
		break;
	case it8622:
		data->REG_FAN = IT87_REG_FAN;
		data->REG_FANX = IT87_REG_FANX;
		data->REG_FAN_MIN = IT87_REG_FAN_MIN;
		data->REG_FANX_MIN = IT87_REG_FANX_MIN;
		data->REG_PWM = IT87_REG_PWM_8665;
		data->REG_TEMP_OFFSET = IT87_REG_TEMP_OFFSET;
		data->REG_TEMP_LOW = IT87_REG_TEMP_LOW;
		data->REG_TEMP_HIGH = IT87_REG_TEMP_HIGH;
		break;
	case it8613:
		data->REG_FAN = IT87_REG_FAN;
		data->REG_FANX = IT87_REG_FANX;
		data->REG_FAN_MIN = IT87_REG_FAN_MIN;
		data->REG_FANX_MIN = IT87_REG_FANX_MIN;
		data->REG_PWM = IT87_REG_PWM_8665;
		data->REG_TEMP_OFFSET = IT87_REG_TEMP_OFFSET;
		data->REG_TEMP_LOW = IT87_REG_TEMP_LOW;
		data->REG_TEMP_HIGH = IT87_REG_TEMP_HIGH;
		break;
	default:
		data->REG_FAN = IT87_REG_FAN;
		data->REG_FANX = IT87_REG_FANX;
		data->REG_FAN_MIN = IT87_REG_FAN_MIN;
		data->REG_FANX_MIN = IT87_REG_FANX_MIN;
		data->REG_PWM = IT87_REG_PWM;
		data->REG_TEMP_OFFSET = IT87_REG_TEMP_OFFSET;
		data->REG_TEMP_LOW = IT87_REG_TEMP_LOW;
		data->REG_TEMP_HIGH = IT87_REG_TEMP_HIGH;
		break;
	}
	/* Sets various read/write routines for MMIO/ECIO devices *
	 * it87_bridge_read/write use ISA bridge access to MMIO   *
	 * it87_h2ram_read/write uses MMIO and conventional I/O   *
	 * port access in the same memory space                   *
	 * it87_ecio_read/write uses ECIO (special ports) and     *
	 * conventional I/O in the same memory space              */
	if (data->mmio) {
		if (data->mmio_bridge) {
			data->read  = it87_bridge_read;
			data->write = it87_bridge_write;
		} else if (data->mmio_h2ram) {
			data->read  = it87_h2ram_read;
			data->write = it87_h2ram_write;
		} else {
		    data->read  = it87_mmio_read;
		    data->write = it87_mmio_write;
		}
	} else if (data->ecio_h2ram) {
		data->read  = it87_ecio_read;
		data->write = it87_ecio_write;
	} else if (has_bank_sel(data)) {
		data->read = it87_io_read;
		data->write = it87_io_write;
	} else {
		data->read = _it87_io_read;
		data->write = _it87_io_write;
	}
}

static void it87_detect_h2ram_smartfan(struct device *dev,
				       struct it87_data *data)
{
	const char *h2ram_transport;
	u8 g23_major, g23_minor;
	u8 g1_major = 0, g1_minor = 0;
	u8 it57_major = 0, it57_minor = 0;
	u8 version_major, version_minor, smartfan;
	bool siv_valid = false;
	int i, channels;

	if (!gigabyte_platform_valid())
		return;

	if (!data->mmio_h2ram && !data->ecio_h2ram)
		return;

	if (data->type != it8790 && data->type != it8792 &&
	    data->type != it87952)
		return;

	g23_major = data->read(data, IT87_H2RAM_G23_MAJOR);
	g23_minor = data->read(data, IT87_H2RAM_G23_MINOR);

	if (g23_major == 0x01 && g23_minor == 0x00 &&
	    (data->type == it8792 || data->type == it87952)) {
		data->h2ram_sf_gen = IT87_H2RAM_SF_G3;
	} else if (g23_major == 0x00 &&
		   (g23_minor == 0x01 || g23_minor == 0x03 ||
		    g23_minor == 0x04) && data->type == it8792) {
		data->h2ram_sf_gen = IT87_H2RAM_SF_G2;
		data->h2ram_g2_minor = g23_minor;
	} else {
		g1_major = data->read(data, IT87_H2RAM_G1_MAJOR);
		g1_minor = data->read(data, IT87_H2RAM_G1_MINOR);
		if (g1_major && g1_minor &&
		    (data->type == it8790 || data->type == it8792))
			data->h2ram_sf_gen = IT87_H2RAM_SF_G1;
	}

	if (data->h2ram_sf_gen == IT87_H2RAM_SF_NONE)
		return;

	/*
	 * IT57xx is only valid as an extension of IT879x G3.  Require both
	 * the extension version signature and Gigabyte SIV fan_count > 8.
	 * There is no separate IT57xx SmartFan enable byte: 0x947 controls
	 * the complete G3 controller, including all IT57xx channels.
	 */
	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G3 &&
	    !gbw_siv_fan_count(&data->siv_fan_count)) {
		siv_valid = true;
		if (data->siv_fan_count > 8) {
			it57_major = data->read(data, IT87_IT57XX_MAJOR);
			it57_minor = data->read(data, IT87_IT57XX_MINOR);

			if (it57_minor == 0x00 && it57_major == 0x01) {
				data->it57xx_version = 1;
				data->it57xx_fans = 2;
			} else if (it57_minor == 0x00 && it57_major == 0x02) {
				data->it57xx_version = 2;
				data->it57xx_fans = data->ecio_h2ram ? 2 : 4;
			}

			/*
			 * The SIV fan count includes the eight fans of the
			 * IT87xx/IT879x chips; the rest are IT57xx channels.
			 * Don't expose channels the board doesn't wire up.
			 */
			if (data->it57xx_fans > data->siv_fan_count - 8)
				data->it57xx_fans = data->siv_fan_count - 8;
		}
	}

	smartfan = data->read(data, IT87_SMARTFAN_ENABLE);

	channels = it87_h2ram_channel_count(data);
	if (channels) {
		for (i = 0; i < channels; i++)
			data->h2ram_pwm_mode[i] = (smartfan & 0x01) ? 2 : 1;
	}

	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G1) {
		version_major = g1_major;
		version_minor = g1_minor;
	} else {
		version_major = g23_major;
		version_minor = g23_minor;
	}

	/*
	 * H2RAM backends use conventional EC I/O below 0x800.
	 * The high H2RAM range uses bridge MMIO, direct MMIO, or ECIO.
	 */
	h2ram_transport = data->ecio_h2ram ? "ECIO" : "MMIO";

	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G3 && siv_valid)
		dev_info(dev,
			 "H2RAM SmartFan: %s rev %02x, G%u v%02x.%02x, access=EC, H2RAM=%s, SmartFan=0x%02x, channels=%d, SIV fan count=%u\n",
			 it87_devices[data->type].name, data->revision,
			 data->h2ram_sf_gen, version_major, version_minor,
			 h2ram_transport, smartfan, channels,
			 data->siv_fan_count);
	else if (data->h2ram_sf_gen == IT87_H2RAM_SF_G3)
		dev_info(dev,
			 "H2RAM SmartFan: %s rev %02x, G%u v%02x.%02x, access=EC, H2RAM=%s, SmartFan=0x%02x, channels=%d, SIV fan count=unavailable\n",
			 it87_devices[data->type].name, data->revision,
			 data->h2ram_sf_gen, version_major, version_minor,
			 h2ram_transport, smartfan, channels);
	else
		dev_info(dev,
			 "H2RAM SmartFan: %s rev %02x, G%u v%02x.%02x, access=EC, H2RAM=%s, SmartFan=0x%02x, channels=%d\n",
			 it87_devices[data->type].name, data->revision,
			 data->h2ram_sf_gen, version_major, version_minor,
			 h2ram_transport, smartfan, channels);

	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G3 && siv_valid &&
	    data->siv_fan_count > 8) {
		if (data->it57xx_fans)
			dev_info(dev,
				 "IT57xx extension: v%02x.%02x, %u usable channels%s\n",
				 it57_major, it57_minor, data->it57xx_fans,
				 data->ecio_h2ram && data->it57xx_version == 2 ?
				 " (ECIO limit)" : "");
		else
			dev_info(dev,
				 "IT57xx extension: unrecognized v%02x.%02x (SIV fan count %u)\n",
				 it57_major, it57_minor, data->siv_fan_count);
	}
}

/*
 * Some chips seem to have default value 0xff for all limit
 * registers. For low voltage limits it makes no sense and triggers
 * alarms, so change to 0 instead. For high temperature limits, it
 * means -1 degree C, which surprisingly doesn't trigger an alarm,
 * but is still confusing, so change to 127 degrees C.
 */
static void it87_check_limit_regs(struct it87_data *data)
{
	int i, reg;

	for (i = 0; i < NUM_VIN_LIMIT; i++) {
		reg = data->read(data, IT87_REG_VIN_MIN(i));
		if (reg == 0xff)
			data->write(data, IT87_REG_VIN_MIN(i), 0);
	}
	for (i = 0; i < data->num_temp_limit; i++) {
		reg = data->read(data, data->REG_TEMP_HIGH[i]);
		if (reg == 0xff)
			data->write(data, data->REG_TEMP_HIGH[i], 127);
	}
}

/* Check if voltage monitors are reset manually or by some reason */
static void it87_check_voltage_monitors_reset(struct it87_data *data)
{
	int reg;

	reg = data->read(data, IT87_REG_VIN_ENABLE);
	if ((reg & 0xff) == 0) {
		/* Enable all voltage monitors */
		data->write(data, IT87_REG_VIN_ENABLE, 0xff);
	}
}

/* Check if tachometers are reset manually or by some reason */
static void it87_check_tachometers_reset(struct platform_device *pdev)
{
	struct it87_sio_data *sio_data = dev_get_platdata(&pdev->dev);
	struct it87_data *data = platform_get_drvdata(pdev);
	u8 mask, fan_main_ctrl;

	mask = 0x70 & ~(sio_data->skip_fan << 4);
	fan_main_ctrl = data->read(data, IT87_REG_FAN_MAIN_CTRL);
	if ((fan_main_ctrl & mask) == 0) {
		/* Enable all fan tachometers */
		fan_main_ctrl |= mask;
		data->write(data, IT87_REG_FAN_MAIN_CTRL, fan_main_ctrl);
	}
}

/* Set tachometers to 16-bit mode if needed */
static void it87_check_tachometers_16bit_mode(struct platform_device *pdev)
{
	struct it87_data *data = platform_get_drvdata(pdev);
	int reg;

	if (!has_fan16_config(data))
		return;

	reg = data->read(data, IT87_REG_FAN_16BIT);
	if (~reg & 0x07 & data->has_fan) {
		dev_dbg(&pdev->dev,
			"Setting fan1-3 to 16-bit mode\n");
		data->write(data, IT87_REG_FAN_16BIT, reg | 0x07);
	}
}

static void it87_start_monitoring(struct it87_data *data)
{
	data->write(data, IT87_REG_CONFIG,
		    (data->read(data, IT87_REG_CONFIG) & 0x3e)
		    | (update_vbat ? 0x41 : 0x01));
}

/* Called when we have found a new IT87. */
static void it87_init_device(struct platform_device *pdev)
{
	struct it87_sio_data *sio_data = dev_get_platdata(&pdev->dev);
	struct it87_data *data = platform_get_drvdata(pdev);
	int tmp, i;

	if (has_new_tempmap(data)) {
		data->pwm_temp_map_shift = 3;
		data->pwm_temp_map_mask = 0x07;
	} else {
		data->pwm_temp_map_shift = 0;
		data->pwm_temp_map_mask = 0x03;
	}

	/*
	 * For each PWM channel:
	 * - If it is in automatic mode, setting to manual mode should set
	 *   the fan to full speed by default.
	 * - If it is in manual mode, we need a mapping to temperature
	 *   channels to use when later setting to automatic mode later.
	 *   Map to the first sensor by default (we are clueless.)
	 * In both cases, the value can (and should) be changed by the user
	 * prior to switching to a different mode.
	 * Note that this is no longer needed for the IT8721F and later, as
	 * these have separate registers for the temperature mapping and the
	 * manual duty cycle.
	 */
	for (i = 0; i < NUM_AUTO_PWM; i++) {
		data->pwm_temp_map[i] = 0;
		data->pwm_duty[i] = 0x7f;	/* Full speed */
		data->auto_pwm[i][3] = 0x7f;	/* Full speed, hard-coded */
	}

	it87_check_limit_regs(data);

	/*
	 * Temperature channels are not forcibly enabled, as they can be
	 * set to two different sensor types and we can't guess which one
	 * is correct for a given system. These channels can be enabled at
	 * run-time through the temp{1-3}_type sysfs accessors if needed.
	 */

	it87_check_voltage_monitors_reset(data);

	it87_check_tachometers_reset(pdev);

	data->fan_main_ctrl = data->read(data, IT87_REG_FAN_MAIN_CTRL);
	data->has_fan = (data->fan_main_ctrl >> 4) & 0x07;

	it87_check_tachometers_16bit_mode(pdev);

	/* Check for additional fans */
	tmp = data->read(data, IT87_REG_FAN_16BIT);

	if (has_four_fans(data) && (tmp & BIT(4)))
		data->has_fan |= BIT(3); /* fan4 enabled */
	if (has_five_fans(data) && (tmp & BIT(5)))
		data->has_fan |= BIT(4); /* fan5 enabled */
	if (has_six_fans(data)) {
		switch (data->type) {
		case it8620:
		case it8628:
		case it8686:
		case it8688:
		case it8689:
		case it8696:
		case it8698:
			if (tmp & BIT(2))
				data->has_fan |= BIT(5); /* fan6 enabled */
			break;
		case it8625:
		case it8665:
			tmp = data->read(data, IT87_REG_FAN_DIV);
			if (tmp & BIT(3))
				data->has_fan |= BIT(5); /* fan6 enabled */
			break;
		default:
			break;
		}
	}

	/* Fan input pins may be used for alternative functions */
	data->has_fan &= ~sio_data->skip_fan;

	/* Check if pwm6 is enabled */
	if (has_six_pwm(data)) {
		switch (data->type) {
		case it8620:
		case it8686:
		case it8688:
		case it8689:
		case it8696:
		case it8698:
			tmp = data->read(data, IT87_REG_FAN_DIV);
			if (!(tmp & BIT(3)))
				sio_data->skip_pwm |= BIT(5);
			break;
		default:
			break;
		}
	}

	if (has_bank_sel(data)) {
		for (i = 0; i < 3; i++)
			data->temp_src[i] =
				data->read(data, IT87_REG_TEMP_SRC1[i]);
		data->temp_src[3] = data->read(data, IT87_REG_TEMP_SRC2);
	}

	it87_start_monitoring(data);
}

/* Return 1 if and only if the PWM interface is safe to use */
static int it87_check_pwm(struct device *dev)
{
	struct it87_data *data = dev_get_drvdata(dev);

	if (data->h2ram_sf_gen == IT87_H2RAM_SF_G2 ||
	    data->h2ram_sf_gen == IT87_H2RAM_SF_G3)
		return 1;
	/*
	 * Some BIOSes fail to correctly configure the IT87 fans. All fans off
	 * and polarity set to active low is sign that this is the case so we
	 * disable pwm control to protect the user.
	 */
	int tmp = data->read(data, IT87_REG_FAN_CTL);

	if ((tmp & 0x87) == 0) {
		if (fix_pwm_polarity) {
			/*
			 * The user asks us to attempt a chip reconfiguration.
			 * This means switching to active high polarity and
			 * inverting all fan speed values.
			 */
			int i;
			u8 pwm[3];

			for (i = 0; i < ARRAY_SIZE(pwm); i++)
				pwm[i] = data->read(data,
						    data->REG_PWM[i]);

			/*
			 * If any fan is in automatic pwm mode, the polarity
			 * might be correct, as suspicious as it seems, so we
			 * better don't change anything (but still disable the
			 * PWM interface).
			 */
			if (!((pwm[0] | pwm[1] | pwm[2]) & 0x80)) {
				dev_info(dev,
					 "Reconfiguring PWM to active high polarity\n");
				data->write(data, IT87_REG_FAN_CTL, tmp | 0x87);
				for (i = 0; i < 3; i++)
					data->write(data, data->REG_PWM[i],
						    0x7f & ~pwm[i]);
				return 1;
			}

			dev_info(dev,
				 "PWM configuration is too broken to be fixed\n");
		}

		return 0;
	} else if (fix_pwm_polarity) {
		dev_info(dev,
			 "PWM configuration looks sane, won't touch\n");
	}

	return 1;
}

/*
 * Keep resource conflict handling and runtime locking in agreement.
 * it87_device_add() only supplies the HWM I/O resource for backends
 * that use indexed HWM I/O, including the hybrid backends.
 */
static bool it87_hwm_uses_global_lock(bool has_io)
{
	return has_io && it87_acpi_sio_managed();
}

static int it87_probe(struct platform_device *pdev)
{
	struct it87_data      *data;
	struct resource       *res_io;
	struct resource       *res_mmio;
	struct resource       *res_ecio;
	struct device         *dev       = &pdev->dev;
	struct it87_sio_data  *sio_data  = dev_get_platdata(dev);
	struct gbw_siv_info    siv_info;
	const char             *hwmon_name;
	int                    enable_pwm_interface;
	struct device         *hwmon_dev;
	int                    err;

	sio_data->probe_access_error = 0;
	data = devm_kzalloc_obj(dev, struct it87_data);
	if (!data)
		return -ENOMEM;

	hwmon_name = it87_devices[sio_data->type].name;
	if (!gbw_read_siv_info(&siv_info)) {
		hwmon_name = devm_kasprintf(dev, GFP_KERNEL, "%s_%08x",
					   hwmon_name, siv_info.siv);
		if (!hwmon_name)
			return -ENOMEM;
	}

	/*
     * Resource layout from it87_device_add():
     *   IORESOURCE_IO  index 0: EC HWM window
     *   IORESOURCE_IO  index 1: ECIO range
     *   IORESOURCE_MEM index 0: MMIO/H2RAM window
     */

	/* Primary EC I/O window (always present) */
	res_io = platform_get_resource(pdev, IORESOURCE_IO, 0);
	if (res_io) {
		if (!devm_request_region(dev, res_io->start, IT87_EC_EXTENT,
					 DRVNAME)) {
			dev_err(dev, "Failed to request Conventional IO region %pR\n", res_io);
			return -EBUSY;
		}
	}

	/* Extended EC I/O window */
	res_ecio = platform_get_resource(pdev, IORESOURCE_IO, 1);
	if (res_ecio) {
		if (!devm_request_region(dev, res_ecio->start, EXT_ECIO_EXTENT,
					 DRVNAME)) {
			dev_err(dev, "Failed to request Extended ECIO region %pR\n", res_ecio);
			return -EBUSY;
		}
	}

	/* Map Memory resources for MMIO */
	res_mmio = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (res_mmio)
	{
		data->mmio = devm_ioremap_resource(dev, res_mmio);
		if (IS_ERR(data->mmio))
			return PTR_ERR(data->mmio);
	}
	else
	{
		data->mmio = NULL;
	}

	if(res_io)
		data->addr = res_io->start;
	else
		data->addr = 0;    /* no conventional EC I/O available */
	data->type              = sio_data->type;
	data->revision          = sio_data->revision;
	data->sioaddr           = sio_data->sioaddr;
	data->smbus_bitmap      = sio_data->smbus_bitmap;
	data->ec_special_config = sio_data->ec_special_config;
	data->features          = it87_devices[sio_data->type].features;
	data->num_temp_limit    = it87_devices[sio_data->type].num_temp_limit;
	data->num_temp_offset   = it87_devices[sio_data->type].num_temp_offset;
	data->pwm_num_temp_map  = it87_devices[sio_data->type].num_temp_map;
	data->peci_mask         = it87_devices[sio_data->type].peci_mask;
	data->old_peci_mask     = it87_devices[sio_data->type].old_peci_mask;
	data->mmio_bridge       = sio_data->mmio_bridge;
	data->mmio_h2ram        = sio_data->mmio_h2ram;
	data->ecio_h2ram        = sio_data->ecio_h2ram;

	if (data->type == it8688 && data->revision == 0x02) {
		data->features &= ~FEAT_BRIDGE_MMIO;
		data->features |= FEAT_MMIO;
	}

	switch(data->type)
	{
	case it87:
		if (sio_data->revision >= 0x03)
		{
			data->features &= ~FEAT_OLD_AUTOPWM;
			data->features |= FEAT_FAN16_CONFIG | FEAT_16BIT_FANS;
		}
		break;
	case it8712:
		if (sio_data->revision >= 0x08)
		{
			data->features &= ~FEAT_OLD_AUTOPWM;
			data->features |= FEAT_FAN16_CONFIG | FEAT_16BIT_FANS |
			      FEAT_FIVE_FANS;
		}
		break;
	default:
		break;
	}

	platform_set_drvdata(pdev, data);
	mutex_init(&data->update_lock);

	/* Initialize register accessors (select IO vs MMIO backend) */
	it87_init_regs(pdev);

	data->use_acpi_global_lock = it87_hwm_uses_global_lock(res_io != NULL);
	if (data->use_acpi_global_lock)
		dev_info(dev, "Using ACPI Global Lock for indexed HWM I/O\n");

	/* Acquire HWM access while probing sensor blocks. */
	err = it87_access_begin(data);
	sio_data->probe_access_error = err;
	if (err)
		return err;

	if ((data->read(data, IT87_REG_CONFIG) & 0x80) ||
       data->read(data, IT87_REG_CHIPID) != 0x90)
	{
		it87_access_end(data);
		return -ENODEV;
	}

	data->has_noise = it87_gigabyte_noise_supported(data);

	it87_detect_h2ram_smartfan(dev, data);

	enable_pwm_interface = it87_check_pwm(dev);
	if (!enable_pwm_interface)
		dev_info(dev, "Detected broken BIOS defaults, disabling PWM interface\n");

	if (has_scaling(data))
	{
		if (sio_data->internal & BIT(0))
			data->in_scaled |= BIT(3);   /* in3 is AVCC */
		if (sio_data->internal & BIT(1))
			data->in_scaled |= BIT(7);   /* in7 is VSB */
		if (sio_data->internal & BIT(2))
			data->in_scaled |= BIT(8);   /* in8 is Vbat */
		if (sio_data->internal & BIT(3))
			data->in_scaled |= BIT(9);   /* in9 is AVCC */
	}
	else if (sio_data->type == it8781 || sio_data->type == it8782 || sio_data->type == it8783)
	{
		if (sio_data->internal & BIT(0))
			data->in_scaled |= BIT(3);   /* in3 is VCC5V */
		if (sio_data->internal & BIT(1))
			data->in_scaled |= BIT(7);   /* in7 is VCCH5V */
	}

	data->has_temp = 0x07;
	if (sio_data->skip_temp & BIT(2))
	{
		if (sio_data->type == it8782 &&
	   !(data->read(data, IT87_REG_TEMP_EXTRA) & 0x80))
			data->has_temp &= ~BIT(2);
	}

	data->in_internal      = sio_data->internal;
	data->need_in7_reroute = sio_data->need_in7_reroute;
	data->has_in           = 0x3ff & ~sio_data->skip_in;
	if (data->has_noise)
		data->has_in &= ~BIT(IT87_GIGABYTE_NOISE_VIN);

	if (has_four_temp(data))
	{
		data->has_temp |= BIT(3);
	}
	else if (has_six_temp(data))
	{
		if (sio_data->type == it8655 || sio_data->type == it8665)
		{
			data->has_temp |= BIT(3) | BIT(4) | BIT(5);
		}
		else
		{
			u8 reg = data->read(data, IT87_REG_TEMP456_ENABLE);

			if ((reg & 0x03) >= 0x02)
				data->has_temp |= BIT(3);
			if (((reg >> 2) & 0x03) >= 0x02)
				data->has_temp |= BIT(4);
			if (((reg >> 4) & 0x03) >= 0x02)
				data->has_temp |= BIT(5);

			if ((reg & 0x03) == 0x01)
				data->has_in |= BIT(10);
			if (((reg >> 2) & 0x03) == 0x01)
				data->has_in |= BIT(11);
			if (((reg >> 4) & 0x03) == 0x01)
				data->has_in |= BIT(12);
		}
	}

	data->has_beep = !!sio_data->beep_pin;

	it87_init_device(pdev);

	/* IT57xx channels extend the IT879x G3 hwmon instance as fan4..fan7. */
	if (data->it57xx_fans)
		data->has_fan |= (BIT(data->it57xx_fans) - 1)
				 << IT87_H2RAM_BASE_FANS;

	it87_access_end(data);

	if (!sio_data->skip_vid)
	{
		data->has_vid = true;
		data->vrm     = vid_which_vrm();
		data->vid     = sio_data->vid_value;
	}

	data->groups[0] = &it87_group;
	data->groups[1] = &it87_group_in;
	data->groups[2] = &it87_group_temp;
	data->groups[3] = &it87_group_fan;

	if (data->has_noise)
		data->groups[4] = &it87_group_noise;

	if (enable_pwm_interface)
	{
		int group = data->has_noise ? 5 : 4;

		data->has_pwm = BIT(ARRAY_SIZE(IT87_REG_PWM)) - 1;
		data->has_pwm &= ~sio_data->skip_pwm;

		/* IT57xx channels extend the same device as pwm4..pwm7. */
		if (data->it57xx_fans)
			data->has_pwm |= (BIT(data->it57xx_fans) - 1)
					 << IT87_H2RAM_BASE_FANS;

		data->groups[group++] = &it87_group_pwm;
		/* Conventional automatic attributes remain for older engines. */
		if ((has_old_autopwm(data) || has_newer_autopwm(data)) &&
		    data->h2ram_sf_gen == IT87_H2RAM_SF_NONE)
			data->groups[group++] = &it87_group_auto_pwm;
		data->groups[group] = &it87_group_curve;
	}

	/*
	 * Match the vendor utility's quirk: VIN3 mux setup is best-effort and
	 * does not revoke support when configuration mode cannot be entered.
	 */
	if (data->has_noise) {
		err = it87_configure_gigabyte_noise_input(data);
		if (err)
			dev_warn(dev, "Unable to configure Gigabyte noise input (%d)\n",
				 err);
	}

	/*
	 * Register this before the hwmon device so devres teardown removes
	 * sysfs first, then restores firmware state while the bridge still exists.
	 */
	err = devm_add_action_or_reset(dev, it87_restore_firmware_state, data);
	if (err)
		return err;

	hwmon_dev = devm_hwmon_device_register_with_groups(dev,
			     hwmon_name,
			     data, data->groups);
	return PTR_ERR_OR_ZERO(hwmon_dev);
}

static void it87_resume_sio(struct platform_device *pdev)
{
	struct it87_data *data = dev_get_drvdata(&pdev->dev);
	int err;
	int reg2c;

	if (data->has_noise) {
		err = it87_configure_gigabyte_noise_input(data);
		if (err)
			dev_warn(&pdev->dev,
				 "Unable to reconfigure Gigabyte noise input (%d)\n",
				 err);
	}

	if (!data->need_in7_reroute)
		return;

	err = superio_enter(data->sioaddr, has_noconf(data));
	if (err) {
		dev_warn(&pdev->dev,
			 "Unable to enter Super I/O to reroute in7 (%d)",
			 err);
		return;
	}

	superio_select(data->sioaddr, GPIO);

	reg2c = superio_inb(data->sioaddr, IT87_SIO_PINX2_REG);
	if (!(reg2c & BIT(1))) {
		dev_dbg(&pdev->dev,
			"Routing internal VCCH5V to in7 again");

		reg2c |= BIT(1);
		superio_outb(data->sioaddr, IT87_SIO_PINX2_REG,
			     reg2c);
	}

	superio_exit(data->sioaddr, has_noconf(data));
}

static int it87_suspend(struct device *dev)
{
	struct it87_data *data = dev_get_drvdata(dev);
	int err;

	mutex_lock(&data->update_lock);
	if (data->pwm_override_mask && !data->suspend_defaults_restored) {
		err = it87_access_begin(data);
		if (err) {
			mutex_unlock(&data->update_lock);
			return err;
		}

		/*
		 * Hardware leaves suspend owned by firmware.  Keep all snapshots and
		 * desired software values in memory so a successful resume can retake
		 * control without changing what "automatic" means.
		 */
		err = it87_restore_overrides_to_firmware(data, false);
		if (err) {
			/* Suspend is aborted: try to reinstate the active overrides. */
			if (it87_reapply_overrides(data))
				dev_warn(dev, "Unable to reinstate fan overrides\n");
			it87_access_end(data);
			mutex_unlock(&data->update_lock);
			return err;
		}
		data->suspend_defaults_restored = true;
		data->valid = false;
		it87_access_end(data);
	}
	mutex_unlock(&data->update_lock);

	if (data->mmio_bridge ||
	    (data->mmio_h2ram && !has_h2ram_direct(data)))
		return it87_h2_global_suspend(data->sioaddr == REG_4E ? 1 : 0);
	return 0;
}

static int it87_resume(struct device *dev)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct it87_data *data = dev_get_drvdata(dev);
	int err;
	int pwm_safe;

	if (data->mmio_bridge ||
	    (data->mmio_h2ram && !has_h2ram_direct(data))) {
		err = it87_h2_global_resume(data->sioaddr == REG_4E ? 1 : 0);
		if (err)
			return err;
	}

	it87_resume_sio(pdev);

	err = it87_lock(data);
	if (err)
		return err;

	pwm_safe = it87_check_pwm(dev);
	it87_check_limit_regs(data);
	it87_check_voltage_monitors_reset(data);
	it87_check_tachometers_reset(pdev);
	it87_check_tachometers_16bit_mode(pdev);

	/* Only a sane resume that reached this point retakes software ownership. */
	if (data->suspend_defaults_restored && pwm_safe) {
		err = it87_reapply_overrides(data);
		if (err) {
			dev_warn(dev, "Unable to reapply fan overrides: %d\n", err);
			if (it87_restore_overrides_to_firmware(data, true))
				dev_warn(dev, "Unable to restore firmware fan state\n");
			else
				memset(data->h2ram_pwm_mode, 2, sizeof(data->h2ram_pwm_mode));
		}
		data->suspend_defaults_restored = false;
	} else if (data->suspend_defaults_restored) {
		dev_warn(dev,
			 "PWM sanity check failed after resume; leaving firmware fan curves active\n");
	}

	it87_start_monitoring(data);

	/* force update */
	data->valid = false;

	it87_unlock(data);

	it87_update_device(dev);

	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(it87_dev_pm_ops, it87_suspend, it87_resume);

static struct platform_driver it87_driver = {
	.driver = {
		.name	= DRVNAME,
		.pm	= pm_sleep_ptr(&it87_dev_pm_ops),
		.probe_type = PROBE_FORCE_SYNCHRONOUS,
	},
	.probe	= it87_probe,
};

enum it87_acpi_hwm_lock_rule {
	IT87_ACPI_LOCK_UNKNOWN,
	IT87_ACPI_LOCKED,
	IT87_ACPI_NOLOCK,
};

#ifdef CONFIG_ACPI
/* AML opcodes and FieldFlags LockRule bit (ACPI specification). */
#define IT87_AML_EXT_OP		0x5b
#define IT87_AML_DEVICE_OP	0x82
#define IT87_AML_FIELD_OP	0x81
#define IT87_AML_INDEX_FIELD_OP	0x86
#define IT87_AML_FIELD_LOCK	BIT(4)

/* Return a package body and end, checking the variable-length PkgLength. */
static const u8 *__init it87_aml_package(const u8 *aml, const u8 *end,
					u8 opcode, const u8 **pkg_end)
{
	unsigned int bytes, i;
	u32 length;

	if (end - aml < 3 || aml[0] != IT87_AML_EXT_OP || aml[1] != opcode)
		return NULL;

	aml += 2;
	bytes = (aml[0] >> 6) + 1;
	if ((size_t)(end - aml) < bytes || (bytes > 1 && (aml[0] & 0x30)))
		return NULL;

	length = aml[0] & (bytes == 1 ? 0x3f : 0x0f);
	for (i = 1; i < bytes; i++)
		length |= (u32)aml[i] << (4 + 8 * (i - 1));

	if (length < bytes || length > (size_t)(end - aml))
		return NULL;

	*pkg_end = aml + length;
	return aml + bytes;
}

/*
 * The audited GSWApp template has a single indexed HWM pair in GSA1:
 *
 * Name (SIOG, <port>)
 * OperationRegion (SIO1, SystemIO, SIOG, 2)
 * Field (SIO1, ByteAcc, Lock, ...) { SIO2, 8, SIO3, 8 }
 * IndexField (SIO2, SIO3, ByteAcc, Lock, ...) { ... }
 *
 * This is intentionally a narrow template check, not a general AML parser.
 * Require the entire layout and both LockRules; do not assume that missing
 * or unfamiliar AML is safe. The port is derived from the firmware.
 */
static enum it87_acpi_hwm_lock_rule __init
it87_aml_hwm_lock_rule(const u8 *aml, const u8 *end, resource_size_t port,
			bool *present)
{
	static const u8 region[] = "\x5b\x80" "SIO1\x01" "SIOG\x0a\x02";
	const u8 *p, *body, *pkg_end, *gsa1 = NULL, *gsa1_end = NULL;
	unsigned int sio1 = 0, sio2 = 0, sio3 = 0;
	bool field_lock;
	u64 base;
	unsigned int bytes, i;

	/* Restrict the check to the GSA1 device, not a coincidental NameSeg. */
	*present = false;
	for (p = aml; end - p >= 3; p++) {
		body = it87_aml_package(p, end, IT87_AML_DEVICE_OP, &pkg_end);
		if (!body || pkg_end - body < 4 || memcmp(body, "GSA1", 4))
			continue;
		*present = true;
		if (gsa1)
			return IT87_ACPI_LOCK_UNKNOWN;
		gsa1 = body + 4;
		gsa1_end = pkg_end;
	}
	if (!gsa1)
		return IT87_ACPI_LOCK_UNKNOWN;

	/*
	 * Additional references to the region or its index/data fields are
	 * not covered by this template. Be conservative about other layouts.
	 */
	for (p = gsa1; gsa1_end - p >= 4; p++) {
		if (!memcmp(p, "SIO1", 4))
			sio1++;
		if (!memcmp(p, "SIO2", 4))
			sio2++;
		if (!memcmp(p, "SIO3", 4))
			sio3++;
	}
	if (sio1 != 2 || sio2 != 2 || sio3 != 2)
		return IT87_ACPI_LOCK_UNKNOWN;

	for (p = gsa1; gsa1_end - p >= 6; p++) {
		/* NameOp, SIOG, followed by an AML integer constant. */
		if (memcmp(p, "\x08" "SIOG", 5))
			continue;
		switch (p[5]) {
		case 0x0a:
			bytes = 1;
			break;
		case 0x0b:
			bytes = 2;
			break;
		case 0x0c:
			bytes = 4;
			break;
		case 0x0e:
			bytes = 8;
			break;
		default:
			continue;
		}
		if ((size_t)(gsa1_end - p) < 6 + bytes + sizeof(region) - 1)
			continue;

		base = 0;
		for (i = 0; i < bytes; i++)
			base |= (u64)p[6 + i] << (8 * i);
		if (base != port)
			continue;

		body = p + 6 + bytes;
		if (memcmp(body, region, sizeof(region) - 1))
			continue;
		body += sizeof(region) - 1;

		body = it87_aml_package(body, gsa1_end, IT87_AML_FIELD_OP,
					&pkg_end);
		if (!body || pkg_end - body != 15 ||
		    memcmp(body, "SIO1", 4) || (body[4] & 0x0f) != 1 ||
		    memcmp(body + 5, "SIO2\x08" "SIO3\x08", 10))
			return IT87_ACPI_LOCK_UNKNOWN;
		field_lock = body[4] & IT87_AML_FIELD_LOCK;

		body = it87_aml_package(pkg_end, gsa1_end,
					IT87_AML_INDEX_FIELD_OP, &pkg_end);
		if (!body || pkg_end - body < 9 ||
		    memcmp(body, "SIO2SIO3", 8) || (body[8] & 0x0f) != 1)
			return IT87_ACPI_LOCK_UNKNOWN;

		if (!field_lock || !(body[8] & IT87_AML_FIELD_LOCK))
			return IT87_ACPI_NOLOCK;

		return IT87_ACPI_LOCKED;
	}

	return IT87_ACPI_LOCK_UNKNOWN;
}

static enum it87_acpi_hwm_lock_rule __init
it87_acpi_hwm_lock_rule(struct resource *res)
{
	enum it87_acpi_hwm_lock_rule rule = IT87_ACPI_LOCK_UNKNOWN;
	struct acpi_table_header *table;
	unsigned long long port;
	acpi_handle handle;
	acpi_object_type type;
	acpi_status status;
	unsigned int found = 0;
	u32 i;

	/* Verify the live namespace and reject additional overlapping regions. */
	if (resource_size(res) != IT87_EC_EXTENT ||
	    !it87_acpi_has_object(NULL, "\\GSA1.SIO1", ACPI_TYPE_REGION) ||
	    ACPI_FAILURE(acpi_get_handle(NULL, "\\GSA1.SIOG", &handle)) ||
	    ACPI_FAILURE(acpi_get_type(handle, &type)) ||
	    type != ACPI_TYPE_INTEGER ||
	    ACPI_FAILURE(acpi_evaluate_integer(handle, NULL, NULL, &port)) ||
	    port != res->start ||
	    acpi_check_address_range(ACPI_ADR_SPACE_SYSTEM_IO, res->start,
				     resource_size(res), false) != 1)
		return IT87_ACPI_LOCK_UNKNOWN;

	/*
	 * Firmware can replace the OEM table ID (e.g. GSWApp with A M I)
	 * when installing SSDTs. Identify the template by its AML instead.
	 * Count even unrecognized GSA1 devices to reject ambiguous layouts.
	 */
	for (i = 1; ; i++) {
		enum it87_acpi_hwm_lock_rule candidate;
		bool present;

		status = acpi_get_table(ACPI_SIG_SSDT, i, &table);
		if (ACPI_FAILURE(status))
			break;
		if (table->length >= sizeof(*table)) {
			candidate = it87_aml_hwm_lock_rule(
				(const u8 *)(table + 1),
				(const u8 *)table + table->length,
				res->start, &present);
			if (present) {
				found++;
				rule = candidate;
			}
		}
		acpi_put_table(table);
	}

	/* Ambiguous or absent tables must not grant an exception. */
	return found == 1 && status == AE_NOT_FOUND ?
		rule : IT87_ACPI_LOCK_UNKNOWN;
}
#else
static inline enum it87_acpi_hwm_lock_rule
it87_acpi_hwm_lock_rule(struct resource *res)
{
	return IT87_ACPI_LOCK_UNKNOWN;
}
#endif

static int __init it87_check_io_conflict(struct resource *res, bool global_lock)
{
	int err = acpi_check_resource_conflict(res);

	if (!err)
		return 0;

	if (global_lock) {
#ifdef CONFIG_ACPI
		/*
		 * Only ignore the audited HWM pair and only when it has a
		 * single overlapping ACPI region. Other conflicts still
		 * require verified locking or an explicit user override.
		 */
		if (dmi_data && dmi_data->unused_hwm_port &&
		    res->start == dmi_data->unused_hwm_port &&
		    resource_size(res) == IT87_EC_EXTENT &&
		    acpi_check_address_range(ACPI_ADR_SPACE_SYSTEM_IO,
					     res->start, resource_size(res),
					     false) == 1) {
			pr_info("Allowing ACPI HWM I/O conflict for %pR (unused firmware region quirk)\n",
				res);
			return 0;
		}
#endif
		switch (it87_acpi_hwm_lock_rule(res)) {
		case IT87_ACPI_LOCKED:
			pr_info("Allowing ACPI HWM I/O conflict for %pR with verified Global Lock\n",
				res);
			return 0;
		case IT87_ACPI_NOLOCK:
			pr_warn("ACPI uses %pR without the Global Lock\n", res);
			break;
		case IT87_ACPI_LOCK_UNKNOWN:
			pr_warn("Cannot verify ACPI Global Lock use for %pR\n", res);
			break;
		}
	}

	if (ignore_resource_conflict) {
		pr_warn("Ignoring ACPI resource conflict for %pR at user request\n",
			res);
		return 0;
	}

	return err;
}

static int __init it87_device_add(int index, unsigned short sio_address,
				  phys_addr_t mmio_address,
				  const struct it87_sio_data *sio_data)
{
	struct platform_device *pdev;
	struct it87_sio_data *pdata;
	struct resource res[3];
	int nres = 0;
	int err;

	memset(res, 0, sizeof(res));

	/* Only allocate IO Ports if we don't use MMIO */
	if (!((sio_data->mmio_bridge || sio_data->mmio) && mmio_address)) {
		/*
		* 1) Primary EC I/O window (If enabled, ACPI-checked)
		*/
		res[nres].name  = DRVNAME;
		res[nres].start = sio_address + IT87_EC_OFFSET;
		res[nres].end   = sio_address + IT87_EC_OFFSET + IT87_EC_EXTENT - 1;
		res[nres].flags = IORESOURCE_IO;

		err = it87_check_io_conflict(&res[nres],
					     it87_hwm_uses_global_lock(true));
		if (err)
			return err;

		nres++;

		/* Extended ECIO port pair (I/O, also ACPI-checked)
		 * Reserves base pair between 0x3F0 and 0x3F4 */
		if (sio_data->ecio_h2ram)
		{
			struct resource *io_ecio = &res[nres];

			io_ecio->name  = DRVNAME;
			io_ecio->start = ECIO_DATA;
			io_ecio->end   = ECIO_CMD_STAT;
			io_ecio->flags = IORESOURCE_IO;

			/* ECIO mailbox locking by AML has not been established. */
			err = it87_check_io_conflict(io_ecio, false);
			if (err)
				return err;

			nres++;
		}
	}

	/* Secondary MMIO Resource*/
	if (mmio_address)
	{
		phys_addr_t start = mmio_address;
		phys_addr_t end   = mmio_address + MMIO_HI_BOUND; /* 0x000–0x3FF */

		/* H2RAM chips have an extra EC/HWM block mapped into the window
	     * at base+0x900..base+0xCFF instead of base+0x000..base+0x3FF. */
		if (sio_data->mmio_h2ram)
		{
			start = mmio_address;
			end   = mmio_address + H2RAM_HI_BOUND;
		}

		res[nres].name  = DRVNAME;
		res[nres].start = start;
		res[nres].end   = end;
		res[nres].flags = IORESOURCE_MEM;
		nres++;
	}

	pdev = platform_device_alloc(DRVNAME, sio_address);
	if (!pdev)
		return -ENOMEM;

	err = platform_device_add_resources(pdev, res, nres);
	if (err)
	{
		pr_err("Device resource addition failed (%d)\n", err);
		goto exit_device_put;
	}

	err = platform_device_add_data(pdev, sio_data,
				   sizeof(struct it87_sio_data));
	if (err)
	{
		pr_err("Platform data allocation failed\n");
		goto exit_device_put;
	}

	err = platform_device_add(pdev);
	if (err)
	{
		pr_err("Device addition failed (%d)\n", err);
		goto exit_device_put;
	}

	/*
	 * platform_device_add() does not return the probe error. Propagate
	 * initial access failures, but leave unrelated probe errors and
	 * deferred probing to the driver core as before.
	 */
	pdata = dev_get_platdata(&pdev->dev);
	device_lock(&pdev->dev);
	err = pdata->probe_access_error;
	device_unlock(&pdev->dev);
	if (err) {
		pr_err("Initial HWM access failed at 0x%x (%d)\n",
		       sio_address, err);
		platform_device_unregister(pdev);
		return err;
	}

	it87_pdev[index] = pdev;
	return 0;

exit_device_put:
	platform_device_put(pdev);
	return err;
}

/* callback function for DMI */
static int it87_dmi_cb(const struct dmi_system_id *dmi_entry)
{
	dmi_data = dmi_entry->driver_data;

	if (dmi_data && dmi_data->skip_pwm)
		pr_info("Disabling pwm2 due to hardware constraints\n");

	return 1;
}

/*
 * On the Shuttle SN68PT, FAN_CTL2 is apparently not
 * connected to a fan, but to something else. One user
 * has reported instant system power-off when changing
 * the PWM2 duty cycle, so we disable it.
 * I use the board name string as the trigger in case
 * the same board is ever used in other systems.
 */
static struct it87_dmi_data nvidia_fn68pt = {
	.skip_pwm = BIT(1),
};

/*
 * The audited GSWApp tables for these boards declare the HWM index/data
 * pair, but no ordinary AML call paths reach the methods accessing it.
 * Limit the resource exception to that pair, not the whole board.
 */
static struct it87_dmi_data it87_unused_hwm = {
	.unused_hwm_port = 0x0a45,
};

#define IT87_DMI_UNUSED_HWM_REGION(name) \
	{ \
		.callback = it87_dmi_cb, \
		.matches = { \
			DMI_EXACT_MATCH(DMI_BOARD_VENDOR, \
					"Gigabyte Technology Co., Ltd."), \
			DMI_EXACT_MATCH(DMI_BOARD_NAME, name), \
		}, \
		.driver_data = &it87_unused_hwm, \
	}

static const struct dmi_system_id it87_dmi_table[] __initconst = {
	IT87_DMI_UNUSED_HWM_REGION("X299 AORUS Gaming 3 Pro-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X299 AORUS Gaming 3-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X299 AORUS Gaming 7"),
	IT87_DMI_UNUSED_HWM_REGION("X299 AORUS Gaming 7 Pro"),
	IT87_DMI_UNUSED_HWM_REGION("X299 AORUS Gaming 9"),
	IT87_DMI_UNUSED_HWM_REGION("X299 AORUS Gaming-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X299 AORUS MASTER"),
	IT87_DMI_UNUSED_HWM_REGION("X299 AORUS Ultra Gaming Pro-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X299 AORUS Ultra Gaming-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X299 DESIGNARE EX-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X299 UD4 Pro-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X299 UD4-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X399 AORUS Gaming 7"),
	IT87_DMI_UNUSED_HWM_REGION("X399 AORUS PRO-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X399 AORUS XTREME-CF"),
	IT87_DMI_UNUSED_HWM_REGION("X399 DESIGNARE EX-CF"),
	{
		.callback = it87_dmi_cb,
		.matches = {
			DMI_EXACT_MATCH(DMI_BOARD_VENDOR, "nVIDIA"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "FN68PT"),
		},
		.driver_data = &nvidia_fn68pt,
	},
	{ }
};
MODULE_DEVICE_TABLE(dmi, it87_dmi_table);

static bool it87_main_ec_mmio_enabled(const struct it87_sio_data *sio)
{
	if (!sio)
		return false;

	switch (sio->type) {
	case it8688:
	case it8689:
	case it8696:
	case it8698:
		return sio->mmio || sio->mmio_bridge;
	default:
		return false;
	}
}

static bool it87_select_mmio_switch(const struct it87_sio_data *sio,
				    bool main_ec_mmio)
{
	return main_ec_mmio && (sio->mmio_bridge || sio->mmio_h2ram);
}

static int __init sm_it87_init(void)
{
	int                 sioaddr[2] = { REG_2E, REG_4E };
	struct it87_sio_data sio_data;
	unsigned short      isa_address[2];
	phys_addr_t         mmio_address;
	bool                found = false;
	bool                main_ec_mmio_enabled = false;
	int                 i, err;

	pr_info("it87 driver version %s\n", IT87_DRIVER_VERSION);
	err = gigabyte_ids_init();
	if (err)
		return err;

	err = it87_acpi_sio_init(gigabyte_dmi_valid);
	if (err) {
		gigabyte_ids_exit();
		return err;
	}

	err = platform_driver_register(&it87_driver);
	if (err) {
		gigabyte_ids_exit();
		return err;
	}

	dmi_check_system(it87_dmi_table);

	for (i=0; i<ARRAY_SIZE(sioaddr); i++) {
		memset(&sio_data, 0, sizeof(struct it87_sio_data));
		isa_address[i] = 0;
		mmio_address   = 0;

		err = it87_find(sioaddr[i], &isa_address[i], &mmio_address,
						&sio_data, i);
		/* Do not silently skip a chip if firmware locking failed. */
		if (err == -EACCES || err == -ETIMEDOUT || err == -EIO)
			goto exit_unregister;
		if (err || isa_address[i]==0)
			continue;

		/* GCC chooses switched MMIO from the primary EC MMIO state,
		 * not the SIV platform generation.  The discovery flags reflect
		 * global SIO register 0x24 bit 5 and the controller model. */
		if (i == 0)
			main_ec_mmio_enabled =
				it87_main_ec_mmio_enabled(&sio_data);

		/*
	 * Don't register second chip if its ISA address matches
	 * the first chip's ISA address.
	 */
		if (i && isa_address[i]==isa_address[0])
			continue;

		/*
	 * If this chip has a valid MMIO address and is marked as using
	 * the ISA bridge window (mmio_bridge or bridge-backed H2RAM),
	 * configure the global H2 manager slot for it.
	 */
		if (mmio_address &&
		    (sio_data.mmio_bridge ||
		     (sio_data.mmio_h2ram &&
		      !has_h2ram_direct(&it87_devices[sio_data.type])))) {
			phys_addr_t base = mmio_address;
			int         slot;
			int         ret;

			/* Acquire the ISA bridge and snapshot its decode state once. */
			if (!it87_h2_global_inited) {
				ret = it87_h2_global_init();
				if (ret) {
					pr_err("H2RAM global bridge init failed: %d\n",
					       ret);
					err = ret;
					goto exit_unregister;
				} else {
					it87_h2_global_inited = true;
				}
			}
			if (it87_h2_global_ready) {
				/* Register the controller's address as slot 0=2E or slot 1=4E. */
				slot = (sioaddr[i]==REG_4E) ? 1 : 0;
				/* MMIO-backed H2RAM uses the switch API when the primary
				 * EC MMIO interface is enabled.  Otherwise legacy SMFI
				 * sharing preserves the preconfigured generic PCI window. */
				if (sio_data.mmio_bridge && !main_ec_mmio_enabled) {
					pr_err("bridge-backed EC MMIO lacks an enabled primary EC MMIO gate\n");
					err = -EOPNOTSUPP;
					goto exit_unregister;
				}
				ret = it87_h2_global_set_slot(slot, base,
						it87_select_mmio_switch(&sio_data,
							main_ec_mmio_enabled));
				if (ret) {
					pr_err("H2RAM set_slot(%d,%pa) failed: %d\n",
					       slot, &base, ret);
					err = ret;
					goto exit_unregister;
				}
			}
		}

		err = it87_device_add(i, isa_address[i], mmio_address, &sio_data);
		if (err)
			goto exit_unregister;
		found = true;
	}
	if (!found) {
		err = -ENODEV;
		goto exit_unregister;
	}

	return 0;

exit_unregister:
	if (it87_pdev[1]) {
		platform_device_unregister(it87_pdev[1]);
		it87_pdev[1] = NULL;
	}
	if (it87_pdev[0]) {
		platform_device_unregister(it87_pdev[0]);
		it87_pdev[0] = NULL;
	}

	it87_h2_global_release();
	platform_driver_unregister(&it87_driver);
	gigabyte_ids_exit();
	return err;
}

static void __exit sm_it87_exit(void) {
	if (it87_pdev[1]) {
		platform_device_unregister(it87_pdev[1]);
		it87_pdev[1] = NULL;
	}
	if (it87_pdev[0]) {
		platform_device_unregister(it87_pdev[0]);
		it87_pdev[0] = NULL;
	}

	it87_h2_global_release();
	platform_driver_unregister(&it87_driver);
	gigabyte_ids_exit();
}

MODULE_AUTHOR("Chris Gauthron, Jean Delvare <jdelvare@suse.de>, Frank Crawford");
MODULE_DESCRIPTION("IT87xxF/IT86xxE hardware monitoring driver");

module_param_array(force_id, ushort, &force_id_cnt, 0);
MODULE_PARM_DESC(force_id, "Override one or more detected device ID(s)");

module_param(ignore_resource_conflict, bool, 0);
MODULE_PARM_DESC(ignore_resource_conflict, "Ignore ACPI resource conflicts and missing firmware mutexes");

module_param(mmio, bool, 0);
MODULE_PARM_DESC(mmio, "Controls MMIO feature, on by default, use mmio=off to disable");

module_param(update_vbat, bool, 0);
MODULE_PARM_DESC(update_vbat, "Update vbat if set else return powerup value");

module_param(fix_pwm_polarity, bool, 0);
MODULE_PARM_DESC(fix_pwm_polarity,
		 "Force PWM polarity to active high (DANGEROUS)");

MODULE_LICENSE("GPL");
MODULE_VERSION(IT87_DRIVER_VERSION);

module_init(sm_it87_init);
module_exit(sm_it87_exit);

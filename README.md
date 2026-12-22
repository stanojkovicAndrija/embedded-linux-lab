# Embedded Linux Lab
# TMP105 character driver

A Linux kernel driver for the Texas Instruments TMP105 I2C temperature
sensor. It shows the sensor as a character device, `/dev/tmp105_0`:

- reading the device returns the current temperature
- writing to it sets the sensor's resolution (9 to 12 bits)

It is written for Linux 6.12 and tested on QEMU's `virt` arm64 machine. The
QEMU build in this lab has a TMP105 added on an I2C bus.

## Files

| File | What it is |
|---|---|
| `tmp105.c` | The driver |
| `Kconfig` | Adds the `CONFIG_TMP105` option |
| `Makefile` | Builds `tmp105.o` when `CONFIG_TMP105` is set |

The driver is added to the kernel tree with:

- `drivers/Kconfig`: `source "drivers/tmp105/Kconfig"`
- `drivers/Makefile`: `obj-$(CONFIG_TMP105) += tmp105/`

## Hardware and device tree

The driver binds to any device tree node with `compatible = "ti,tmp105"`.
In this lab the sensor is at address `0x48` on a Versatile I2C controller
at `0x090d0000`, set up in `arch/arm64/boot/dts/virt/virt-tmp105.dts`:

```dts
i2c@90d0000 {
	compatible = "arm,versatile-i2c";
	reg = <0x0 0x090d0000 0x0 0x1000>;
	#address-cells = <1>;
	#size-cells = <0>;
	status = "okay";

	temperature-sensor@48 {
		compatible = "ti,tmp105";
		reg = <0x48>;
	};
};
```

QEMU's `hw/arm/virt.c` creates the matching controller and sensor in
`create_i2c_with_tmp105()`.

## Building

`CONFIG_TMP105=y` is set in `configs/kernel.config`, so the driver is built
into the kernel. Set it to `m` to build a loadable module instead.

From the lab root:

```sh
./scripts/all-build-run.sh      # build the kernel in Docker, then boot QEMU
```

Or one step at a time:

```sh
./scripts/build-docker.sh bash scripts/build-kernel.sh   # kernel Image and dtbs
./scripts/build-qemu.sh 								#if running qemu first time
./scripts/run-qemu.sh                                     # boot with virt-tmp105.dtb
```

## Usage

Read the temperature in millidegrees Celsius:

```sh
$ cat /dev/tmp105_0
25000
```

For example, `25000` means 25.000 °C. Each read also logs the raw register value and the
temperature in whole degrees to the kernel log (`dmesg`).

Set the resolution by writing 9, 10, 11 or 12:

```sh
echo 12 > /dev/tmp105_0
```

| Value | Resolution | Step |
|---|---|---|
| 9 | 9 bits | 0.5 °C |
| 10 | 10 bits | 0.25 °C |
| 11 | 11 bits | 0.125 °C |
| 12 | 12 bits | 0.0625 °C |

Any other number is refused with `Invalid argument`. A higher resolution is
more precise, but the sensor takes longer for each conversion.

## How it works

### Registers used

| Register | Address | Size | Use |
|---|---|---|---|
| Temperature | `0x00` | 2 bytes | Read by `read()` |
| Configuration | `0x01` | 1 byte | Read in probe, written by `write()` |

The temperature is stored in the top 12 bits of the register, as a signed
value where each step is 0.0625 °C. The driver converts it like this:

```c
raw_temp = (s16)reg / 16;          /* drop the unused low 4 bits, keep the sign */
temp     = raw_temp * 1000 / 16;   /* millidegrees Celsius */
```

The resolution is set by bits 6:5 (R1:R0) of the configuration register.

### Probe

When the kernel finds a matching device tree node, `tmp105_probe()`:

1. Checks that the I2C adapter supports SMBus byte and word reads.
2. Allocates `struct tmp105_data` and stores it on the I2C client.
3. Reserves a major/minor number with `alloc_chrdev_region()`.
4. Creates the `tmp105` class.
5. Reads the configuration register and saves it in `data->config`.
6. Sets up the cdev with the file operations and adds it with `cdev_add()`.
7. Creates the `tmp105_0` device, so `/dev/tmp105_0` appears.

If any step fails, the steps before it are undone in reverse order.

### File operations

| Operation | What it does |
|---|---|
| `open()` | Uses `container_of()` to find `struct tmp105_data` from the inode's cdev and saves it in `file->private_data` |
| `read()` | Reads the temperature register, converts it to millidegrees and copies the text to user space with `simple_read_from_buffer()` |
| `write()` | Converts the user's text to a number, writes the matching resolution to the configuration register and reads it back into `data->config` |
| `release()` | Only logs that the file was closed |

### Remove

`tmp105_remove()` destroys the device, deletes the cdev, releases the device
numbers and frees `struct tmp105_data`.


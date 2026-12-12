#!/usr/bin/env python3
"""Fail unless the resolved kernel config is suitable for the RAM-only lab."""
import argparse
from pathlib import Path

REQUIRED = """
EXPERT MULTIUSER FUTEX POSIX_TIMERS SHMEM KALLSYMS BUG
ARM64 ARM64_4K_PAGES ARM64_VA_BITS_48 ARM64_PA_BITS_48 SMP
ARCH_EXYNOS ARM_PSCI_FW ARM_GIC ARM_ARCH_TIMER OF
COMMON_CLK_SAMSUNG EXYNOS_ARM64_COMMON_CLK PINCTRL_EXYNOS_ARM64
EXYNOS_CHIPID EXYNOS_PMU
BLK_DEV_INITRD RD_GZIP BINFMT_ELF DEVTMPFS PROC_FS SYSFS TMPFS
TTY PRINTK SERIAL_SAMSUNG SERIAL_SAMSUNG_CONSOLE
SERIAL_AMBA_PL011 SERIAL_AMBA_PL011_CONSOLE
""".split()
FORBIDDEN = """
BLOCK MMC USB_SUPPORT USB USB_GADGET NET MODULES PCI DRM FB
DEVTMPFS_MOUNT CMDLINE_FORCE INITRAMFS_FORCE
""".split()


def parse_config(text):
    return dict(line.split("=", 1) for line in text.splitlines()
                if line.startswith("CONFIG_") and "=" in line)


def check(text):
    config = parse_config(text)
    errors = []
    for name in REQUIRED:
        if config.get("CONFIG_" + name) != "y":
            errors.append(f"{name} must be built in")
    for name in FORBIDDEN:
        if config.get("CONFIG_" + name, "n") != "n":
            errors.append(f"{name} must stay disabled")
    for name in ("CMDLINE", "INITRAMFS_SOURCE"):
        if config.get("CONFIG_" + name) != '""':
            errors.append(f"{name} must be empty")
    if config.get("CONFIG_NR_CPUS") != "8":
        errors.append("NR_CPUS must be 8")
    if errors:
        raise ValueError("; ".join(errors))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path)
    args = parser.parse_args()
    try:
        check(args.config.read_text())
    except ValueError as exc:
        parser.exit(1, f"RAM_KERNEL_CONFIG_REJECTED: {exc}\n")
    print("RAM_KERNEL_CONFIG_OK: built-in Exynos core and virtual console; block/USB/network disabled.")

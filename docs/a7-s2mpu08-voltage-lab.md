# S2MPU08 voltage-metadata first C source port — Linux 6.15, SM-A750F

This is the **first bounded C-language source contribution** toward modern S2MPU08 regulator support. It is **not** a functional PMIC driver.

Hardware source: [Samsung A7 historical regulator source (GPL-2.0-or-later)](https://github.com/exynos7885-dev/kernel_samsung_exynos7885/blob/6020dfa8315134187f07ca903c9d2ed7ee0256f5/drivers/regulator/s2mpu08.c), [historical register constants](https://github.com/exynos7885-dev/kernel_samsung_exynos7885/blob/6020dfa8315134187f07ca903c9d2ed7ee0256f5/include/linux/mfd/samsung/s2mpu08-private.h), [A7 common DTS regulator constraints](https://github.com/exynos7885-dev/kernel_samsung_exynos7885/blob/6020dfa8315134187f07ca903c9d2ed7ee0256f5/arch/arm64/boot/dts/exynos/exynos7885-a7y18lte_common.dtsi).

## Exact model-specific voltage math

| A7 rail/channel | Historical enum ID | VSEL register | Step | A7 voltage constraint | Allowed selector range |
| --- | --- | --- | --- | --- | --- |
| `LDO2` → `vqmmc` (channel 2) | **1** | `0x2D` | 25,000 µV | 1,800,000–3,375,000 µV | 0–63 |
| `LDO35` → `vmmc` (channel 35) | **16** | `0x4F` | 25,000 µV | 1,800,000–3,000,000 µV | 0–48 |

The legacy `enum S2MPU08_regulators` skips disabled LDO15–LDO32 definitions, so channel 35 has enum ID **16**, not 35 (channel 2 has enum ID **1**, not 2). [The new source-level enum gate](../tools/check_s2mpu08_a7_legacy_enum.py) parses the **actual pinned Samsung header** and fails if those mappings or the voltage register definitions change. The chip supports 64 selector values per LDO, but the **A7 board** constrains LDO35 to a lower maximum; we must not interpret the full 6-bit range as permission to exceed 3.0 V. Neither rail is proven to operate on real hardware without ACPM transport and physical electrical validation.

## Staged source and proof

- [`s2mpu08-a7-voltage-lab.h`](../port/linux-6.15/drivers/regulator/s2mpu08-a7-voltage-lab.h): **host- and kernel-compilable** pure selector-to-voltage and voltage-to-selector conversion with strict board bounds. Includes a rev0 LDO35/36 integration guard, **not** the special sequence itself.
- [`s2mpu08-a7-voltage-lab.c`](../port/linux-6.15/drivers/regulator/s2mpu08-a7-voltage-lab.c): real modern `struct regulator_desc` data with the **correct sparse legacy enum IDs** and board-bounded LDO35 descriptor, plus **read-only calculation** operations for two rails. No platform driver, module init, Kconfig selection, regulator registration, enable/disable or register I/O.
- [Actual host C unit test](../tests/native/test_s2mpu08_a7_voltage_lab.c) runs every valid selector and rejects out-of-bound and non-step voltages.
- [Kernel ARM64 CI compile](../.github/workflows/a7-s2mpu08-voltage-lab.yml) stages this source into pinned Linux 6.15-rc1 **only for an explicit object build** and verifies the result is genuine AArch64. An earlier version of the source **compiled successfully in [run 42515323634](https://github.com/cihan-ux/GalaxyA7-Android17-Port/actions/runs/42515323634)**. The final source revision with sparse-enum checks and strict LDO35 board limits is separately exercised in [run 42515547576](https://github.com/cihan-ux/GalaxyA7-Android17-Port/actions/runs/42515547576); refer to that run for its full compiler status.

## The crucial unsolved dependencies

Modern Linux 6.15 does not have the inspected legacy **S2MPU08 MFD core, ACPM message protocol or S2MPU08 register driver**, and the checked SoC DTS does not define legacy `speedy@11ce0000`. The Samsung historical driver has a **rev0 LDO35/LDO36 coupled workaround** with special register sequences. The lab deliberately performs **no reads or writes** so it cannot inadvertently control phone power or produce a falsely flashable result.

Next: establish correct ACPM/SPEEDY transport and modern regulator/IRQ APIs, then implement the revision-specific guarded write sequence and test *without any hardware flash*. **Do not copy register layouts from S2MPU02/05, assume fixed voltages, or touch the working Android 11 phone.**

## Read-only regulator state adapter

Pinned legacy s2mpu08_core.c reads TOP register PMICID 0x00 as the
full revision byte; PCB revision is unrelated. The old s2m_is_enabled_regmap
uses LDO35 EXT_CTRL bit 3 at PMIC 0xff for PMIC rev0, or LDO36_CTRL
0x50 enable bits and SEQ44 0x75 high nibble when EXT bit 3 is clear.
The new read-state header implements that query and board-bounded
selector decoding behind a byte-read callback. Two equal decoded samples
are required; errors and out-of-range values do not publish state.
This is not atomic hardware observation. The separate Linux regulator
adapter implements get_voltage_sel and is_enabled under a caller-owned
context mutex. It is not registered, has no live transport, and cannot
change power. Existing pure voltage descriptors remain unchanged.
The native C test covers 128 rev0 state combinations and read failures.
The dedicated CI compiles both actual Linux 6.15 AArch64 objects without
adding either to the kernel's registered drivers. The rev0 coupled
enable/disable sequence, real ACPM backend and IRQ integration remain
unimplemented; no new device node is enabled.

## ACPM client bridge

The preceding read adapter and 128-state C test passed ARM64 CI
(47395827118). The new typed ACPM client replaces the arbitrary regulator
read callback in the unregistered kernel adapter. It restricts TOP/PMIC
addresses to the six needed rail registers, requires one newly completed
owner generation, checks request identity, sequence, terminal state and
reply status/value, and latches a sticky fault on failed exchange.
One externally serialized client is required; the adapter mutex only
serializes queries using that same context. No recovery/reset is exposed.
The native shared-RAM harness now drives the actual regulator state
decoder through 14 full simulated ACPM exchanges, including rev0 LDO35
coupling, then verifies sticky failure after a firmware error. No live
backend is provided: actual SRAM publication, IRQ ownership and barriers,
physical firmware response, regulator registration and coupled writes
remain unresolved. The adapter is still an explicit ARM64 object only.

# Galaxy A7 Lineage 24 boot blocker: vendor policy 30.0

Boot-only investigation, 2026-12-17. No device access, flashable image or hardware boot.

The [previous QEMU run](https://github.com/cihan-ux/GalaxyA7-Android17-Port/actions/runs/50046482831) reached Android init's SELinux setup without mounting vendor and aborted. This follow-up checks the real image pairing offline rather than treating that earlier absence as a handset result.

- Vendor reference: [public October 17 Lineage 18.1 a7y18lte release](https://github.com/A2L5E0X1/lineage/releases/tag/a7y18lte-20261017), archive SHA-256 `de3cc407bbb4ffa99f5d5f5f57fb2364218590a4280c81cf7b436b0605e0160a` verified in full. Reassembled vendor from `vendor.new.dat.br` and `vendor.transfer.list`; the ext4 image is 276779008 bytes, SHA-256 `a1ee22dcc81bbacde2a24f8fa0f063644acd638b1f991a8b71b6e47473109b06`. This is the public historical reference, not a read of the current phone.
- System: pinned [October 29 Lineage 24 GSI](https://github.com/eyzner/LineageOS-GSI/releases/tag/lineage-24.0-20261029), compressed and expanded hashes matched `config/a7-gsi.json`. Expanded SHA-256 `b200c87fa58aaa24bb1299b0e3c624a0a7421d9b86872f2476722f95f67c9df0`.
- Read-only ext4 inspection found that vendor's `/etc/selinux/plat_sepolicy_vers.txt` declares `30.0`. Both `vendor_sepolicy.cil` and `plat_pub_versioned.cil` were present; `/etc/selinux/precompiled_sepolicy` was not found in this vendor image.
- The target system has platform policy and mappings for 31.0–34.0 and newer date-based versions, but no `/system/etc/selinux/mapping/30.0.cil`. No 30.0 mapping was found under system_ext or product either. Offline policy assembly therefore stopped before compilation. This is a missing required input for this pairing, not an observed failure on physical hardware.

Next: either identify a source-backed, compatible 30.0 mapping and pass complete enforcing policy compilation or build a matching A7 vendor policy for the target platform. Only then advance to a read-only QEMU test with vendor attached, requiring explicit second-stage init evidence. Do not edit the declared version, disable SELinux, or upload vendor binaries to this public repository. The final device boot remains unverified.

## Strict offline compiler result

The 30.0 platform mapping and compatibility CIL from [LineageOS 23.2 source at 885cc50](https://github.com/LineageOS/android_system_sepolicy/tree/885cc500f6078a766d1f6def5ce4c06c55841773/private/compat/30.0) did not make the pinned system and public A7 vendor policy compatible. The target GSI's own AArch64 secilc, Build ID `3178600d8463ed2816dca8d31748c0c7`, executed under QEMU user-mode with the target bootstrap libraries. With neverallow validation enabled, it exited 255, logged 1,492 neverallow failure records (not a count of unique causes) and produced no binary policy. The conflicts include broad PHH su grants and other policy rules, so this result does not establish that removing su alone would suffice. No replacement policy or boot image was produced. The next useful path is a policy-clean source build or a matching rebuilt vendor, not skipping validation for this prebuilt pairing.

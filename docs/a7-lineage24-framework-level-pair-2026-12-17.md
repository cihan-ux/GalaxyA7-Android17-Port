# VINTF matrix preflight for the verified A7 image pair

This is a boot-related compatibility input check, independent of the [SELinux compiler failure](a7-lineage24-vendor-policy-pair-2026-12-17.md). No device access, no flashing, and no hardware boot.

The same hash-verified October Lineage 18.1 a7y18lte vendor and pinned October Lineage 24 GSI were used. XML was read from the actual ext4 images, not inferred from filenames, repository branches or the stock Android 10 reference.

| Read-only check | Result |
|---|---|
| Vendor manifest target framework compatibility level | 3 |
| Numbered framework matrices across system, system_ext and product | 7, 8, 202404, 202504, 202604 |
| Unnumbered additional framework matrices | system device matrix and product Lineage matrix |
| Explicit framework matrix for target level 3 | Not present |

The [AOSP FCM lifecycle](https://source.android.com/docs/core/architecture/vintf/fcm) explains the purpose and removal of level-specific framework matrices. The unnumbered additions do not declare themselves to be level 3. The missing exact matrix is an additional input gap for this pairing; this check alone does not claim a complete libvintf compatibility verdict, a runtime failure, or coverage of ODM/SKU-specific data or APEX fragments. The matching Android 17 host checkvintf tool and complete target metadata were not available, so the full check did not run. Do not change the vendor's declared level to hide the gap.

Run `python3 tools/check_a7_framework_level.py --self-test` for four synthetic cases, or pass an extracted metadata root containing vendor/etc/vintf and system/etc/vintf (plus system_ext/product where present). The checker does not extract images, decide HAL compatibility or alter any file. A rebuilt system/vendor pair still needs both enforcing SELinux compilation and a genuine libvintf check before further boot work.

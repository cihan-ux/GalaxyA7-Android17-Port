# Lineage 24 init handoff in QEMU

[Run 50046482831](https://github.com/cihan-ux/GalaxyA7-Android17-Port/actions/runs/50046482831) reached /system/bin/init selinux_setup as PID 1 after a custom first-stage mount. The workflow tests entry only. Android aborted with signal 6 after failing to open policy. No second stage, framework or phone boot was demonstrated.

The VM supplied the pinned system image without a matching vendor partition. No precompiled policy was found. The compilation fallback could not read /vendor/etc/selinux/plat_sepolicy_vers.txt. This says nothing about whether the handset has that file.

Next, use an identified A7 vendor image from the matching baseline, verify its provenance and mount it read-only in the guest before chroot. Check vendor policy version, vendor CIL and matching system mapping files together. Do not invent the version or disable enforcement. A successful follow-up needs positive second-stage evidence and must reject InitFatalReboot.

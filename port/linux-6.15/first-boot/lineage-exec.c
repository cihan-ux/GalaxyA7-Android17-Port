// SPDX-License-Identifier: GPL-2.0-only
// QEMU only. Never included in the RAM-only or phone kernel.
#define main ram_main
#include "init.c"
#undef main
#include <elf.h>

static int probe(void)
{
    if (mkdir("/lineage", 0755) && errno != EEXIST)
        return -1;
    for (int i = 0; i < 100 && access("/dev/vda", F_OK); i++)
        usleep(50000);
    if (mount("/dev/vda", "/lineage", "ext4",
              MS_RDONLY | MS_NODEV | MS_NOSUID, "noload"))
        return -1;
    marker("<5>A7_GSI_EXT4_MOUNTED_RO\n");
    if (mount("/dev", "/lineage/dev", NULL, MS_BIND, NULL) ||
        mount("/proc", "/lineage/proc", NULL, MS_BIND, NULL) ||
        mount("/sys", "/lineage/sys", NULL, MS_BIND, NULL))
        return -1;
    if (chroot("/lineage") || chdir("/"))
        return -1;
    int fd = open("/system/bin/init", O_RDONLY | O_CLOEXEC);
    Elf64_Ehdr h;
    if (fd < 0 || read(fd, &h, sizeof(h)) != sizeof(h))
        return -1;
    close(fd);
    if (memcmp(h.e_ident, ELFMAG, SELFMAG) || h.e_ident[EI_CLASS] != ELFCLASS64 ||
        h.e_machine != EM_AARCH64 || access("/system/etc/init/hw/init.rc", R_OK))
        return -1;
    return 0;
}

int main(int argc, char **argv)
{
    if (getpid() != 1)
        return ram_main(argc, argv);
    if (ram_mount("devtmpfs", "/dev") || ram_mount("proc", "/proc") ||
        ram_mount("sysfs", "/sys"))
        marker("<3>A7_PROBE_MOUNT_FAILED\n");
    else {
        report_cpu_count();
        if (!timer_probe())
            marker("<5>A7_FIRST_USERSPACE_TIMER_OK\n");
        int log = open("/dev/kmsg", O_WRONLY);
        if (log >= 0) {
            dup2(log, STDERR_FILENO);
            close(log);
        }
        if (probe())
            marker("<3>A7_GSI_PROBE_FAILED\n");
        else {
            marker("<5>A7_GSI_ARM64_INIT_AND_RC_READABLE\n");
            execl("/system/bin/init", "/system/bin/init", "selinux_setup", (char *)NULL);
            dprintf(2, "A7_EXEC_FAILED errno=%d\n", errno);
        }
    }
    for (;;)
        pause();
}

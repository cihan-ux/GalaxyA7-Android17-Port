/* SPDX-License-Identifier: GPL-2.0-only */
/* Minimal first-userspace marker, no Android, storage, USB or network I/O. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static void marker(const char *text)
{
	int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		if (write(fd, text, strlen(text)) < 0) {
			/* Continue to the inherited console on failure. */
		}
		close(fd);
	}
	if (write(STDERR_FILENO, text, strlen(text)) < 0)
		return;
}

static int ram_mount(const char *type, const char *dir)
{
	if (mkdir(dir, 0755) && errno != EEXIST)
		return -1;
	return mount(type, dir, type, MS_NOSUID | MS_NOEXEC, NULL);
}

int main(int argc, char **argv)
{
	int dev, proc, sys;

	/* Host/QEMU smoke test: no device access, mounts or waiting. */
	if (argc == 2 && !strcmp(argv[1], "--self-test")) {
		puts("A7_FIRST_USERSPACE_SELFTEST");
		return 0;
	}
	if (getpid() != 1)
		return 1;
	dev = ram_mount("devtmpfs", "/dev");
	/* Keep marker visible to kernel log and any inherited console. */
	marker("<5>A7_FIRST_USERSPACE_ENTERED\n");
	proc = ram_mount("proc", "/proc");
	sys = ram_mount("sysfs", "/sys");
	if (!dev && !proc && !sys)
		marker("<5>A7_FIRST_USERSPACE_READY\n");
	else
		marker("<3>A7_FIRST_USERSPACE_MOUNT_FAILED\n");
	/* Never mount block partitions, start Android, reboot or write flash.
	 * Remain PID 1. A physical device needs a separate recovery plan.
	 */
	for (;;)
		pause();
}

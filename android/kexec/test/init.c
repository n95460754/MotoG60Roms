// SPDX-License-Identifier: GPL-2.0
/* /init of the QEMU test: what the app does on the phone, as far as a machine without a phone's screen allows */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>

static int run(const char *a, const char *b, const char *c)
{
	int st;
	pid_t p = fork();

	if (!p) {
		execl("/hakios-start", "hakios-start", a, b, c, NULL);
		_exit(127);
	}
	waitpid(p, &st, 0);
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int main(void)
{
	int fd;
	char is = 0;

	mkdir("/proc", 0755);
	mkdir("/sys", 0755);
	mount("proc", "/proc", "proc", 0, NULL);
	mount("sysfs", "/sys", "sysfs", 0, NULL);
	mknod("/dev/ttyAMA0", S_IFCHR | 0600, makedev(204, 64));
	fd = open("/dev/ttyAMA0", O_RDWR);
	dup2(fd, 0);
	dup2(fd, 1);
	dup2(fd, 2);
	setvbuf(stdout, NULL, _IOLBF, 0);
	printf("test: cpus online: ");
	fd = open("/sys/devices/system/cpu/online", O_RDONLY);
	while (read(fd, &is, 1) == 1)
		putchar(is);
	printf("test: not a phone: %d\n", run("check", "/good.img", NULL));
	printf("test: damaged: %d\n", run("-n", "check", "/bad.img"));
	printf("test: cut off: %d\n", run("-n", "check", "/short.img"));
	printf("test: load: %d\n", run("-n", "load", "/good.img"));
	fd = open("/sys/kernel/kexec_loaded", O_RDONLY);
	printf("test: kexec_loaded %c\n", read(fd, &is, 1) == 1 ? is : '?');
	printf("test: unload: %d\n", run("unload", NULL, NULL));
	lseek(fd, 0, SEEK_SET);
	printf("test: kexec_loaded %c\n", read(fd, &is, 1) == 1 ? is : '?');
	printf("test: go\n");
	printf("test: still here: %d\n", run("-n", "go", "/good.img"));
	reboot(RB_POWER_OFF);
	return 0;
}

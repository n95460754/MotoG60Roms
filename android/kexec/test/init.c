// SPDX-License-Identifier: GPL-2.0
/* /init of the QEMU test: what the app does on the phone, as far as a machine without a phone's screen allows */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/timerfd.h>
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

/*
 * What panicked the phone's kernel: an epoll item gets the memory of one that had a wakeup source, and is for a timerfd
 * that gets none. Many at once, the freed ones come back in any order.
 */
static void stale(void)
{
	struct epoll_event e = { .events = EPOLLIN | EPOLLWAKEUP };
	int ep, fds[200];

	for (int round = 0; round < 20; round++) {
		ep = epoll_create1(0);
		for (int i = 0; i < 200; i++) {
			fds[i] = round & 1 ? timerfd_create(CLOCK_MONOTONIC, 0) : eventfd(0, 0);
			if (fds[i] < 0 || epoll_ctl(ep, EPOLL_CTL_ADD, fds[i], &e))
				printf("test: epoll does not work\n");
		}
		for (int i = 0; i < 200; i++)
			close(fds[i]);
		close(ep);
		usleep(100000);
	}
	printf("test: programs ended\n");
}

/* As Android leaves it when it wanted to sleep and something woke it: the kernel then takes no processor down, once. */
static void woken(void)
{
	char count[32];
	int fd = open("/sys/power/wakeup_count", O_RDWR), l = open("/sys/power/wake_lock", O_WRONLY);
	ssize_t n = read(fd, count, sizeof(count));

	printf("test: woken: %d\n", n > 0 && write(fd, count, n) == n && write(l, "test", 4) == 4);
}

int main(void)
{
	int fd;
	char is = 0, line[4096] = "";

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
	fd = open("/proc/cmdline", O_RDONLY);
	if (read(fd, line, sizeof(line) - 1) > 0 && strstr(line, "stale=1"))
		stale();
	printf("test: not a phone: %d\n", run("check", "/good.img", NULL));
	printf("test: damaged: %d\n", run("-n", "check", "/bad.img"));
	printf("test: cut off: %d\n", run("-n", "check", "/short.img"));
	printf("test: load: %d\n", run("-n", "load", "/good.img"));
	stale();
	fd = open("/sys/kernel/kexec_loaded", O_RDONLY);
	printf("test: kexec_loaded %c\n", read(fd, &is, 1) == 1 ? is : '?');
	printf("test: unload: %d\n", run("unload", NULL, NULL));
	lseek(fd, 0, SEEK_SET);
	printf("test: kexec_loaded %c\n", read(fd, &is, 1) == 1 ? is : '?');
	woken();
	printf("test: go\n");
	printf("test: still here: %d\n", run("-n", "go", "/good.img"));
	reboot(RB_POWER_OFF);
	return 0;
}

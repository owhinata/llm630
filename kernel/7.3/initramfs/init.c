/*
 * The first program of the kernel. Starts the system in the directory /debian13 of the
 * rootfs partition, or without that directory the stock system in the partition itself,
 * read-only as before.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

#define PARTITION "/dev/mmcblk0p16"
#define DISK "/disk"
#define DEBIAN DISK "/debian13"
#define ROOT "/newroot"
#define WAIT_SECONDS 20

/* To the kernel's log, which the stock system can read after a reset (ramoops) */
static void message(const char *format, ...)
{
	char text[256] = "<2>init: ";
	const size_t start = strlen(text);
	va_list args;
	int fd;

	va_start(args, format);
	vsnprintf(text + start, sizeof(text) - start, format, args);
	va_end(args);
	fd = open("/dev/kmsg", O_WRONLY);
	if (fd < 0)
		return;
	if (write(fd, text, strlen(text)) < 0) {
		/* There is no other place to tell it. */
	}
	close(fd);
}

/* The kernel panics when this program ends, and the board resets to the other slot. */
static int fail(const char *what)
{
	message("%s: %s", what, strerror(errno));
	sleep(1);
	return 1;
}

int main(void)
{
	char *const argv[] = { "/sbin/init", NULL };
	char *const envp[] = { "HOME=/", "TERM=linux", NULL };
	struct stat st;

	mkdir("/dev", 0755);
	mkdir(DISK, 0755);
	mkdir(ROOT, 0755);
	if (mount("devtmpfs", "/dev", "devtmpfs", 0, NULL))
		return fail("mount /dev");
	for (int i = 0; stat(PARTITION, &st) && i < WAIT_SECONDS * 10; ++i)
		usleep(100000);
	if (mount(PARTITION, DISK, "ext4", MS_RDONLY, NULL))
		return fail("mount " PARTITION);
	/* systemd, because /sbin/init is a link */
	if (!stat(DEBIAN "/usr/lib/systemd/systemd", &st)) {
		message("starting " DEBIAN);
		if (mount(NULL, DISK, NULL, MS_REMOUNT, NULL))
			return fail("make " PARTITION " writable");
		if (mount(DEBIAN, ROOT, NULL, MS_BIND, NULL))
			return fail("bind " DEBIAN);
	} else {
		message("no Debian, starting the stock system");
		if (mount(DISK, ROOT, NULL, MS_BIND, NULL))
			return fail("bind " DISK);
	}
	if (umount2(DISK, MNT_DETACH))
		return fail("umount " DISK);
	if (mount("/dev", ROOT "/dev", NULL, MS_MOVE, NULL))
		return fail("move /dev");
	if (chdir(ROOT) || mount(".", "/", NULL, MS_MOVE, NULL) || chroot(".") || chdir("/"))
		return fail("change to the new root");
	execve(argv[0], argv, envp);
	return fail("start /sbin/init");
}

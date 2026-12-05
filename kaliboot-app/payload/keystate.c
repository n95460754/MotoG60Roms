/*
 * keystate: exit 0 if KEY_VOLUMEUP is held down on any of the given evdev nodes, 1 otherwise.
 * Used by switch-init as the power-on boot menu (hold Volume Up -> Kali). BusyBox can only read key events, not
 * the state of a key that was already held before the driver probed; this asks the kernel with EVIOCGKEY.
 * Freestanding arm64 (no libc): build with
 *   clang --target=aarch64-linux-gnu -nostdlib -static -ffreestanding -fno-stack-protector -O2 -o keystate keystate.c
 */
#define SYS_openat 56
#define SYS_close  57
#define SYS_ioctl  29
#define SYS_exit   93
#define AT_FDCWD   (-100)
#define O_RDONLY   0
#define KEY_VOLUMEUP 115
#define KEY_BYTES  96                       /* KEY_MAX 0x2ff + 1 bits */
#define EVIOCGKEY(len) ((2UL << 30) | ((unsigned long)(len) << 16) | ('E' << 8) | 0x18)

static long sys(long n, long a, long b, long c, long d) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}

static int held(const char *path) {
    unsigned char keys[KEY_BYTES];
    for (int i = 0; i < KEY_BYTES; i++) keys[i] = 0;
    long fd = sys(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0);
    if (fd < 0) return 0;
    long r = sys(SYS_ioctl, fd, (long)EVIOCGKEY(KEY_BYTES), (long)keys, 0);
    sys(SYS_close, fd, 0, 0, 0);
    return r >= 0 && (keys[KEY_VOLUMEUP / 8] & (1 << (KEY_VOLUMEUP % 8)));
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++)
        if (held(argv[i])) return 0;
    return 1;
}

__attribute__((naked, noreturn)) void _start(void) {
    __asm__ volatile(
        "ldr x0, [sp]\n"            /* argc */
        "add x1, sp, #8\n"          /* argv */
        "bl main\n"
        "mov x8, #93\n"             /* exit(main's result) */
        "svc #0\n");
}

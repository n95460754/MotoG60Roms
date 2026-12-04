CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c11

test: test_a76emu
	./test_a76emu

test_a76emu: test_a76emu.c a76emu.c a76emu.h
	$(CC) $(CFLAGS) -frounding-math -o $@ test_a76emu.c a76emu.c -lm

clean:
	rm -f test_a76emu

.PHONY: test clean

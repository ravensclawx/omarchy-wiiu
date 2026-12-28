CC ?= powerpc-linux-gnu-gcc
CFLAGS ?= -O2 -Wall -Wextra -I/usr/include/libdrm
LDFLAGS ?= -ldrm

all: wiiu-boot-splash

wiiu-boot-splash: wiiu-boot-splash.c omarchy-logo.h
	$(CC) $(CFLAGS) -o $@ wiiu-boot-splash.c $(LDFLAGS)

install: wiiu-boot-splash
	install -Dm755 wiiu-boot-splash $(DESTDIR)/usr/local/bin/wiiu-boot-splash

clean:
	rm -f wiiu-boot-splash

.PHONY: all install clean

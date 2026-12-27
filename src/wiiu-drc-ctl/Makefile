CC ?= powerpc-linux-gnu-gcc
CFLAGS ?= -O2 -Wall -Wextra

all: wiiu-drc-ctl

wiiu-drc-ctl: wiiu-drc-ctl.c
	$(CC) $(CFLAGS) -o $@ $<

install: wiiu-drc-ctl
	install -Dm755 wiiu-drc-ctl $(DESTDIR)/usr/bin/wiiu-drc-ctl

clean:
	rm -f wiiu-drc-ctl

.PHONY: all install clean

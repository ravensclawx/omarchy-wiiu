CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Wno-unused-parameter
LDFLAGS ?= -lwayland-client -lxkbcommon -lm

PROTO_DIR := protocols
GEN_SRCS := virtual-keyboard-unstable-v1-protocol.c wlr-virtual-pointer-unstable-v1-protocol.c
GEN_HDRS := virtual-keyboard-unstable-v1-client-protocol.h wlr-virtual-pointer-unstable-v1-client-protocol.h

all: wiiu-gamepad-deck

virtual-keyboard-unstable-v1-client-protocol.h: $(PROTO_DIR)/virtual-keyboard-unstable-v1.xml
	wayland-scanner client-header $< $@

virtual-keyboard-unstable-v1-protocol.c: $(PROTO_DIR)/virtual-keyboard-unstable-v1.xml
	wayland-scanner private-code $< $@

wlr-virtual-pointer-unstable-v1-client-protocol.h: $(PROTO_DIR)/wlr-virtual-pointer-unstable-v1.xml
	wayland-scanner client-header $< $@

wlr-virtual-pointer-unstable-v1-protocol.c: $(PROTO_DIR)/wlr-virtual-pointer-unstable-v1.xml
	wayland-scanner private-code $< $@

wiiu-gamepad-deck: wiiu-gamepad-deck.c $(GEN_HDRS) $(GEN_SRCS)
	$(CC) $(CFLAGS) -I. wiiu-gamepad-deck.c $(GEN_SRCS) -o $@ $(LDFLAGS)

clean:
	rm -f wiiu-gamepad-deck $(GEN_SRCS) $(GEN_HDRS)

.PHONY: all clean

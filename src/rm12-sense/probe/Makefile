# Makefile for cfr_probe — passive QCA CFR capture probe (RX-only, no TX)
# Builds with libnl-3 + libnl-genl-3 via pkg-config.

CC ?= cc
CFLAGS := -Wall -Wextra -g -O0

.PHONY: all clean

all: cfr_probe

cfr_probe: cfr_probe.c
	$(CC) $(CFLAGS) $(shell pkg-config --cflags libnl-3.0 libnl-genl-3.0) \
		cfr_probe.c $(shell pkg-config --libs libnl-3.0 libnl-genl-3.0) -o cfr_probe

clean:
	rm -f cfr_probe

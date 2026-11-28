CC     ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin

all: pitv-ctl

pitv-ctl: pitv-ctl.c
	$(CC) $(CFLAGS) -o $@ $<

install: pitv-ctl
	install -d $(DESTDIR)$(BINDIR)
	install -m 0755 pitv-ctl $(DESTDIR)$(BINDIR)/pitv-ctl

clean:
	rm -f pitv-ctl

.PHONY: all install clean

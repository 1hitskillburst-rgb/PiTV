CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L
LDFLAGS ?= -pthread

PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin

SRCS_COMMON = ctl_json.c ctl_server.c
OBJS_COMMON = $(SRCS_COMMON:.c=.o)

all: pitv-ctl pitv-ctl-test

pitv-ctl: pitv-ctl.o $(OBJS_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

pitv-ctl-test: test_ctl.o $(OBJS_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c ctl_util.h ctl_server.h
	$(CC) $(CFLAGS) -c -o $@ $<

test: all
	./pitv-ctl-test

install: pitv-ctl
	install -d $(DESTDIR)$(BINDIR)
	install -m 0755 pitv-ctl $(DESTDIR)$(BINDIR)/pitv-ctl

clean:
	rm -f *.o pitv-ctl pitv-ctl-test

.PHONY: all test install clean

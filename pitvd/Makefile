CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L
LDFLAGS ?= -lm

PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin

SRCS_COMMON = config.c uinput_dev.c math_util.c pitvd_core.c
OBJS_COMMON = $(SRCS_COMMON:.c=.o)

all: pitvd pitvd-test

pitvd: pitvd.o $(OBJS_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

pitvd-test: test_sim.o $(OBJS_COMMON)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c pitvd.h
	$(CC) $(CFLAGS) -c -o $@ $<

test: all
	./pitvd-test --unit

test-sim: all
	./pitvd-test

install: pitvd
	install -d $(DESTDIR)$(BINDIR)
	install -m 0755 pitvd $(DESTDIR)$(BINDIR)/pitvd

clean:
	rm -f *.o pitvd pitvd-test

.PHONY: all test test-sim install clean

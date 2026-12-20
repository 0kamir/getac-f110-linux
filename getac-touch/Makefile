CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -Werror -O2
PREFIX  ?= /usr/local

.PHONY: all test clean install

all: getac-touch

getac-touch: main.o getac_touch_proto.o
	$(CC) $(CFLAGS) -o $@ $^

test_protocol: test_protocol.o getac_touch_proto.o
	$(CC) $(CFLAGS) -o $@ $^

test: test_protocol
	./test_protocol

%.o: %.c getac_touch_proto.h
	$(CC) $(CFLAGS) -c -o $@ $<

install: getac-touch
	install -D -m 0755 getac-touch $(DESTDIR)$(PREFIX)/bin/getac-touch
	install -D -m 0755 getac-touch-cycle $(DESTDIR)$(PREFIX)/bin/getac-touch-cycle
	install -D -m 0644 99-getac-f110-touch.rules $(DESTDIR)/etc/udev/rules.d/99-getac-f110-touch.rules
	install -D -m 0644 getac-touch-restore.service $(DESTDIR)/etc/systemd/system/getac-touch-restore.service

clean:
	rm -f *.o getac-touch test_protocol

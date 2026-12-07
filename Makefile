CC ?= gcc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra
PREFIX ?= $(HOME)/.local/bin

.PHONY: all install clean

all: memlens memlens-churn

memlens: memlens.c
	$(CC) $(CFLAGS) $< -o $@

memlens-churn: churn.c
	$(CC) $(CFLAGS) $< -o $@

install: all
	mkdir -p "$(PREFIX)"
	install -m 755 memlens "$(PREFIX)/memlens"
	install -m 755 memlens-churn "$(PREFIX)/memlens-churn"

clean:
	rm -f memlens memlens-churn
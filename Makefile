# Builds the stage 1 LOGIC 66 compiler.
#
#   make          build l66
#   make test     build it and run every test
#   make clean    remove what was built
CC     ?= cc
CFLAGS ?= -O2 -Wall -Wextra

l66: stage1/l66.c
	$(CC) -std=c11 $(CFLAGS) -o $@ $<

test: l66
	tests/run.sh

clean:
	rm -f l66

.PHONY: test clean

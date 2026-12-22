# Builds LOGIC 66 and cybrpk.
#
#   make          build l66, then cybrpk with it
#   make test     build both and run every test
#   make clean    remove what was built
CC     ?= cc
CFLAGS ?= -O2 -Wall -Wextra

all: l66 cybrpk/cybrpk

# runtime.s is held inside l66, so a change to either needs a new build.
l66: stage1/l66.c stage1/runtime.s
	$(CC) -std=c11 $(CFLAGS) -Wa,-Istage1 -o $@ $<

cybrpk/cybrpk: l66 $(wildcard cybrpk/*.l66) lib/text.l66
	./l66 build cybrpk/cybrpk.l66

test: all
	tests/run.sh
	cybrpk/tests/run.sh

clean:
	rm -f l66 cybrpk/cybrpk

.PHONY: all test clean

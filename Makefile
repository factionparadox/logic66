# Builds LOGIC 66 and cybrpk.
#
#   make          build l66, then cybrpk, init and the programs in apps with it
#   make needs    install what the compositor is built with, on Debian and MX
#   make wc       build the compositor, which needs wlroots 0.18, and Krail, music and view
#   make desktop  build all of that, ready for cybrpk to put in a system
#   make kernel   make Mondas's own kernel, which takes from ten minutes to an hour or two
#   make qt       build the look for Qt programs
#   make test     build both and run every test
#   make clean    remove what was built
CC     ?= cc
CFLAGS ?= -O2 -Wall -Wextra

# Programs that fill a terminal, and those that only print.
APPS = gern files edit link shav readout talon tool sound guide player light ask
# What looks after devices and seats.
KEEPERS = keepers/seats keepers/devices keepers/enclose keepers/envoy keepers/scribe
# These use libraries, so they are made with the desktop.
LINKED = krail music view

all: l66 cybrpk/cybrpk init/init $(APPS:%=apps/%) $(KEEPERS)

# l66 is written in LOGIC 66. The one in C is only here to make the first copy of it, so that
# everything can be started from nothing but a C compiler. runtime.s is held inside both, so a
# change to it needs a new build.
l66-1: stage1/l66.c stage1/runtime.s
	$(CC) -std=c11 $(CFLAGS) -Wa,-Istage1 -o $@ $<

l66: l66-1 $(wildcard compiler/*.l66) lib/text.l66 stage1/runtime.s
	./l66-1 build compiler/l66.l66 $@

cybrpk/cybrpk: cybrpk/build.sh cybrpk/fetch.sh cybrpk/words.sh cybrpk/helpers.nix cybrpk/theirs.txt l66 $(wildcard cybrpk/*.l66) $(wildcard lib/*.l66)
	./l66 build cybrpk/cybrpk.l66

init/init: l66 $(wildcard init/*.l66) $(wildcard lib/*.l66)
	./l66 build init/init.l66

apps/%: apps/%.l66 l66 $(wildcard lib/*.l66)
	./l66 build $<

net/tunnel: net/tunnel.l66 net/tunnel.h l66 $(wildcard lib/*.l66)
	./l66 build $<

apps/music: apps/music.h lib/bus.h
apps/view: apps/view.h

# These use C as well, and take all they need of it with them.
apps/talon: apps/talon.l66 apps/logic.l66 apps/commands.l66 apps/processes.l66 apps/widths.l66 apps/talon.h l66 $(wildcard lib/*.l66)
	./l66 build $< $@ -static
apps/light: apps/light.l66 lib/bus.h l66 $(wildcard lib/*.l66)
	./l66 build $< $@ -static
apps/player: apps/player.l66 lib/bus.h l66 $(wildcard lib/*.l66)
	./l66 build $< $@ -static
apps/tool: apps/tool.l66 apps/tool.h l66 $(wildcard lib/*.l66)
	./l66 build $< $@ -static

keepers/devices: keepers/sorts.l66
keepers/enclose keepers/envoy: lib/bus.h
keepers/%: keepers/%.l66 keepers/%.h l66 $(wildcard lib/*.l66)
	./l66 build $< $@ -static

# Everything that Mondas WC is built with and uses, on Debian 13, MX 25 and the like.
NEEDS = build-essential pkg-config libwlroots-0.18-dev libxcb1-dev libxcb-ewmh-dev libxcb-icccm4-dev \
	libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev libfreetype-dev libfontconfig-dev libpng-dev zlib1g-dev libjpeg-dev libwebp-dev \
	libsndfile1-dev libpulse-dev poppler-utils libdrm-dev libinput-dev \
	libdbus-1-dev libcrypt-dev libegl-mesa0 libgl1-mesa-dri xkb-data xwayland foot grim \
	mtools fdisk e2fsprogs kmod squashfs-tools xorriso
needs:
	sudo apt-get install -y $(NEEDS)

# Not part of `all`, since not everyone has wlroots.
wc: wc/mondas-wc $(LINKED:%=apps/%) net/tunnel

desktop: have-needs all wc boot/start.efi

# Say so at the start if something has to be installed first, and not halfway through.
have-needs:
	@missing=; for p in $(NEEDS); do dpkg-query -W -f '$${db:Status-Abbrev}' $$p 2>/dev/null | grep -q '^.i' || missing="$$missing $$p"; done; \
	if [ -n "$$missing" ] && command -v dpkg >/dev/null; then \
		echo; echo " REFUSED"; echo " -------"; echo; echo "    Missing.  $$missing"; echo "    Remedy.    make needs"; echo; exit 1; fi

# What a computer's firmware runs. It isn't a program for Linux, so nothing of what C
# usually brings along may be in it.
BOOT_FLAGS = -std=gnu11 -Os -Wall -Wextra -ffreestanding -fpic -fvisibility=hidden -fshort-wchar -fno-stack-protector \
	-fno-asynchronous-unwind-tables -fcf-protection=none -mno-red-zone -mgeneral-regs-only
boot/start.efi: boot/start.c boot/head.s boot/start.ld
	$(CC) $(BOOT_FLAGS) -c boot/start.c -o boot/start.o
	as --64 boot/head.s -o boot/head.o
	ld -T boot/start.ld -o $@ boot/head.o boot/start.o

# wlroots' own headers ask for these, which are made from the protocols themselves.
PROTOCOLS = wc/xdg-shell-protocol.h wc/cursor-shape-v1-protocol.h wc/pointer-constraints-unstable-v1-protocol.h
wc/%-protocol.h:
	wayland-scanner server-header "$$(find "$$(pkg-config --variable=pkgdatadir wayland-protocols)" -name '$*.xml')" $@

wc/mondas-wc: l66 $(wildcard wc/*.l66) wc/wlroots.h wc/daily.h wc/lettering.h wc/tube.h $(PROTOCOLS) $(wildcard lib/*.l66)
	./l66 build wc/mondas-wc.l66

# The terminal is a program for Wayland, so it needs the other half of each protocol, and
# what goes between the two.
TALKS = tablet-v2 xdg-shell cursor-shape-v1 fractional-scale-v1 primary-selection-unstable-v1 viewporter xdg-decoration-unstable-v1
apps/made/%.h:
	@mkdir -p apps/made
	@from="$$(find "$$(pkg-config --variable=pkgdatadir wayland-protocols)" -name '$*.xml' -o -name '$*-unstable-v2.xml' -o -name '$*-v2.xml' | sort -r | head -1)"; \
	wayland-scanner client-header "$$from" $@ && wayland-scanner private-code "$$from" apps/made/$*.c && echo '#include "$*.c"' >> $@

apps/krail: apps/krail.l66 apps/cells.l66 apps/pictures.l66 apps/pictures.h apps/widths.l66 apps/window.l66 apps/window.h apps/shapes.h wc/tube.h l66 \
		$(TALKS:%=apps/made/%.h) $(wildcard lib/*.l66)
	./l66 build $<

# Mondas's own kernel. It only has to be made once, and again when kernel/parts.l66 changes.
KERNEL_NEEDS = build-essential flex bison bc libelf-dev libssl-dev kmod zstd xz-utils curl
kernel-needs:
	sudo apt-get install -y $(KERNEL_NEEDS)

kernel/kernel: kernel/kernel.l66 kernel/parts.l66 l66 $(wildcard lib/*.l66)
	./l66 build $<

kernel: kernel/kernel
	@missing=; for p in $(KERNEL_NEEDS); do dpkg-query -W -f '$${db:Status-Abbrev}' $$p 2>/dev/null | grep -q '^.i' || missing="$$missing $$p"; done; \
	if [ -n "$$missing" ] && command -v dpkg >/dev/null; then \
		echo; echo " REFUSED"; echo " -------"; echo; echo "    Missing.  $$missing"; echo "    Remedy.    make kernel-needs"; echo; exit 1; fi
	kernel/kernel make

# The look for Qt programs. Each half needs that version's files for building with.
qt: wc/share/qt5/styles/mondas.so wc/share/qt6/styles/mondas.so

wc/share/qt%/styles/mondas.so: wc/qt/mondas.cpp wc/qt/mondas.json
	@if pkg-config --exists Qt$*Widgets; then \
		mkdir -p $(@D) && \
		$$(pkg-config --variable=$(if $(filter 5,$*),host_bins,libexecdir) Qt$*Core)/moc wc/qt/mondas.cpp -o $(@D)/mondas.moc && \
		$(CXX) -std=c++17 -O2 -fPIC -shared -I$(@D) $$(pkg-config --cflags Qt$*Widgets) wc/qt/mondas.cpp -o $@ \
			$$(pkg-config --libs Qt$*Widgets) && rm $(@D)/mondas.moc; \
	else echo "Qt $* isn't here to build with, so its programs keep their own look"; fi

test: all
	tests/run.sh
	tests/stages.sh
	apps/tests/run.py
	keepers/tests/run.py
	keepers/tests/enclose.py
	keepers/tests/envoy.py
	keepers/tests/scribe.py
	cybrpk/tests/run.sh

clean:
	rm -f l66 l66-1 cybrpk/cybrpk init/init $(APPS:%=apps/%) $(LINKED:%=apps/%) net/tunnel $(KEEPERS) apps/made/*.[ch] wc/mondas-wc wc/*-protocol.h wc/share/qt?/styles/mondas.so boot/*.o boot/start.efi kernel/kernel

.PHONY: all needs wc desktop qt test clean have-needs kernel kernel-needs

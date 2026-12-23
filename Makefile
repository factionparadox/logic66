# Builds LOGIC 66 and cybrpk.
#
#   make          build l66, then cybrpk, init, files and edit with it
#   make needs    install what the compositor is built with, on Debian and MX
#   make wc       build the compositor, which needs wlroots 0.18
#   make desktop  build all of that, ready for cybrpk to put in a system
#   make qt       build the look for Qt programs
#   make test     build both and run every test
#   make clean    remove what was built
CC     ?= cc
CFLAGS ?= -O2 -Wall -Wextra

all: l66 cybrpk/cybrpk init/init apps/files apps/edit apps/link

# runtime.s is held inside l66, so a change to either needs a new build.
l66: stage1/l66.c stage1/runtime.s
	$(CC) -std=c11 $(CFLAGS) -Wa,-Istage1 -o $@ $<

cybrpk/cybrpk: l66 $(wildcard cybrpk/*.l66) $(wildcard lib/*.l66)
	./l66 build cybrpk/cybrpk.l66

init/init: l66 init/init.l66 $(wildcard lib/*.l66)
	./l66 build init/init.l66

apps/%: apps/%.l66 l66 $(wildcard lib/*.l66)
	./l66 build $<

# Everything that Mondas WC is built with and uses, on Debian 13, MX 25 and the like.
NEEDS = build-essential pkg-config libwlroots-0.18-dev libxcb1-dev libxcb-ewmh-dev libxcb-icccm4-dev \
	libwayland-dev wayland-protocols libxkbcommon-dev libfreetype-dev libdrm-dev libinput-dev \
	libdbus-1-dev libcrypt-dev libegl-mesa0 libgl1-mesa-dri xkb-data xwayland foot grim
needs:
	sudo apt-get install -y $(NEEDS)

# Not part of `all`, since not everyone has wlroots.
wc: wc/mondas-wc

desktop: all wc

# wlroots' own headers ask for these, which are made from the protocols themselves.
PROTOCOLS = wc/xdg-shell-protocol.h wc/cursor-shape-v1-protocol.h wc/pointer-constraints-unstable-v1-protocol.h
wc/%-protocol.h:
	wayland-scanner server-header "$$(find "$$(pkg-config --variable=pkgdatadir wayland-protocols)" -name '$*.xml')" $@

wc/mondas-wc: l66 $(wildcard wc/*.l66) wc/wlroots.h wc/daily.h wc/lettering.h $(PROTOCOLS) $(wildcard lib/*.l66)
	./l66 build wc/mondas-wc.l66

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
	apps/tests/run.py
	cybrpk/tests/run.sh

clean:
	rm -f l66 cybrpk/cybrpk init/init apps/files apps/edit apps/link wc/mondas-wc wc/*-protocol.h wc/share/qt?/styles/mondas.so

.PHONY: all needs wc desktop qt test clean

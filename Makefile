CC     ?= cc
CFLAGS ?= -O2 -g -Wall -Wextra -std=c11 -D_POSIX_C_SOURCE=200809L -fno-math-errno
LDLIBS ?= -lm

PREFIX    ?= $(HOME)/.local
BINDIR    ?= $(PREFIX)/bin
LADSPADIR ?= $(PREFIX)/lib/ladspa
CONFDIR   ?= $(HOME)/.config/huruecho/presets

SRC  = src/huruecho_dsp.c src/huruecho_presets.c \
       glue/glue_spectrum.c glue/glue_shared.c glue/glue_ladspa.c
HDRS = src/huruecho_dsp.h glue/glue_spectrum.h glue/glue_shared.h glue/glue_ladspa.h

all: huruecho huruecho.so tools/echo_harness tools/shared_lifecycle_check tools/he_smooth_check tools/he_fs_check

huruecho: src/huruecho_cli.c $(SRC) $(HDRS)
	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ src/huruecho_cli.c $(SRC) $(LDLIBS)

huruecho.so: src/huruecho_ladspa.c $(SRC) src/huruecho_shared.c $(HDRS) \
             src/huruecho_shared.h src/ladspa_min.h
	$(CC) $(CFLAGS) -Isrc -Iglue -fPIC -shared -o $@ src/huruecho_ladspa.c $(SRC) \
	    src/huruecho_shared.c $(LDLIBS)

tools/echo_harness: tools/echo_harness.c $(SRC) $(HDRS)
	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ tools/echo_harness.c $(SRC) $(LDLIBS)

# Loads huruecho.so the way PipeWire does: descriptor, bit-identical to CLI,
# live shared-file parametrisation, bypass transparent, meters move.
tools/he_host_check: tools/he_host_check.c $(SRC) src/huruecho_shared.c \
                     $(HDRS) src/huruecho_shared.h src/ladspa_min.h
	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ tools/he_host_check.c $(SRC) \
	    src/huruecho_shared.c -ldl $(LDLIBS)

tools/shared_lifecycle_check: tools/shared_lifecycle_check.c $(SRC) \
        src/huruecho_shared.c $(HDRS) src/huruecho_shared.h
	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ tools/shared_lifecycle_check.c $(SRC) \
	    src/huruecho_shared.c $(LDLIBS)

tools/he_smooth_check: tools/he_smooth_check.c $(SRC) $(HDRS)
	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ tools/he_smooth_check.c $(SRC) $(LDLIBS)

# Includes the DSP source to reach the static spring/wow tables; do not link
# $(SRC) as well or the symbols would be duplicated.
tools/he_fs_check: tools/he_fs_check.c src/huruecho_presets.c $(HDRS)
	$(CC) $(CFLAGS) -Isrc -o $@ tools/he_fs_check.c src/huruecho_presets.c $(LDLIBS)

install: all
	install -Dm755 huruecho $(BINDIR)/huruecho
	install -Dm755 huruecho.so $(LADSPADIR)/huruecho.so
	install -Dm755 bin/huruecho-ctl $(BINDIR)/huruecho-ctl
	mkdir -p $(CONFDIR)
	install -m 644 presets/*.echo $(CONFDIR)/

install-gui:
	bin/gui-build
	install -d $(BINDIR) $(DATADIR)/applications $(ICONDIR)
	install -m 755 build/huruecho-gui $(BINDIR)/huruecho-gui
	install -m 644 pkgbuild/huruecho-gui.desktop $(DATADIR)/applications/huruecho-gui.desktop
	install -m 644 pkgbuild/huruecho-gui.svg $(ICONDIR)/huruecho-gui.svg

check: all tools/he_host_check
	./tools/echo_harness
	./tools/he_smooth_check
	./tools/shared_lifecycle_check
	./tools/he_fs_check
	./tools/he_host_check

clean:
	rm -f huruecho huruecho.so tools/echo_harness tools/he_host_check \
	      tools/shared_lifecycle_check tools/he_smooth_check tools/he_fs_check
	rm -rf build

DATADIR   ?= $(PREFIX)/share
ICONDIR   ?= $(DATADIR)/icons/hicolor/scalable/apps

.PHONY: all install install-gui clean

# fat - lightweight X11 terminal
# See LICENSE file for copyright and license details.
.POSIX:

include config.mk

SRC = st.c x.c graphics.c trail.c
OBJ = $(SRC:.c=.o)
CSRC = fatconf.c theme.c
COBJ = $(CSRC:.c=.o)
HDR = arg.h st.h win.h graphics.h trail.h fatconf.h
CHDR = fatconf.h theme.h
TESTS = tests/trail.c tests/smoke.py tests/ime.py tests/settings.py\
	tests/fatconf.py tests/themes.py tests/themes/*
TERMS = fat fat-mono fat-256color fat-meta fat-meta-256color fat-bs fat-bs-256color
ICONSIZES = 16 24 32 48 64 128 256
ICONDIR = $(PREFIX)/share/icons/hicolor
APPSDIR = $(PREFIX)/share/applications

PKG_MISSING := $(shell for p in $(PKGS); do $(PKG_CONFIG) --exists $$p 2>/dev/null || echo $$p; done)

all: check-deps fat fatconf

check-deps:
	@if [ -n "$(PKG_MISSING)" ]; then \
		echo "Cannot build: missing development packages."; \
		echo "  $(PKG_MISSING)"; \
		echo ""; \
		echo "Fedora / RHEL:"; \
		echo "  sudo dnf install libX11-devel libXft-devel libXrender-devel \\"; \
		echo "    fontconfig-devel freetype-devel libpng-devel zlib-devel"; \
		echo ""; \
		echo "Debian / Ubuntu:"; \
		echo "  sudo apt install libx11-dev libxft-dev libxrender-dev \\"; \
		echo "    libfontconfig-dev libfreetype-dev libpng-dev zlib1g-dev"; \
		exit 1; \
	fi

config.h:
	cp config.def.h config.h

.c.o:
	$(CC) $(STCFLAGS) -c $<

st.o: st.h win.h graphics.h
x.o: config.h $(HDR) icon.h
graphics.o: graphics.h
trail.o: trail.h
$(OBJ): config.mk

fat: $(OBJ)
	$(CC) -o $@ $(OBJ) $(STLDFLAGS)

fatconf.o: fatconf.c $(CHDR) config.mk
theme.o: theme.c theme.h fatconf.h config.mk

$(COBJ):
	$(CC) $(STCPPFLAGS_FONTCONF) $(CPPFLAGS) $(CFLAGS) -c $(@:.o=.c)

fatconf: $(COBJ)
	$(CC) -o $@ $(COBJ) $(STLDFLAGS_FONTCONF)

check: tests/trail-test
	./tests/trail-test

tests/trail-test: tests/trail.c trail.c trail.h config.mk
	$(CC) $(CPPFLAGS) $(CFLAGS) -I. -o $@ tests/trail.c trail.c -lm $(LDFLAGS)

check-x11: fat check
	xvfb-run -a python3 tests/smoke.py ./fat
	python3 tests/ime.py ./fat

check-settings: fat fatconf
	xvfb-run -a python3 tests/settings.py ./fat ./fatconf
	python3 tests/fatconf.py ./fatconf
	xvfb-run -a python3 tests/themes.py ./fat ./fatconf

clean:
	rm -f fat fatconf $(OBJ) $(COBJ) tests/trail-test\
		fat-$(VERSION).tar.gz

dist: clean
	mkdir -p fat-$(VERSION)/tests fat-$(VERSION)/docs fat-$(VERSION)/icons\
		fat-$(VERSION)/tools
	cp README.md README.zh-CN.md CHANGELOG.md LICENSE Makefile config.mk\
		config.def.h fat.info fat.1 fatconf.1 fat.desktop icon.h $(HDR) $(SRC)\
		$(CHDR) $(CSRC) fat-$(VERSION)
	cp docs/faq.md docs/screenshot.jpg docs/image-preview.jpg\
		docs/demo.gif docs/upstream-legacy.txt fat-$(VERSION)/docs
	cp icons/fat.svg icons/fat-*.png fat-$(VERSION)/icons
	cp tools/mkicon.py fat-$(VERSION)/tools
	cp $(TESTS) fat-$(VERSION)/tests
	tar -cf - fat-$(VERSION) | gzip > fat-$(VERSION).tar.gz
	rm -rf fat-$(VERSION)

install: fat
	mkdir -p "$(DESTDIR)$(PREFIX)/bin" "$(DESTDIR)$(MANPREFIX)/man1"\
		"$(DESTDIR)$(TERMINFO)" "$(DESTDIR)$(APPSDIR)"\
		"$(DESTDIR)$(ICONDIR)/scalable/apps"
	cp -f fat "$(DESTDIR)$(PREFIX)/bin/fat"
	chmod 755 "$(DESTDIR)$(PREFIX)/bin/fat"
	cp -f fatconf "$(DESTDIR)$(PREFIX)/bin/fatconf"
	chmod 755 "$(DESTDIR)$(PREFIX)/bin/fatconf"
	sed "s/VERSION/$(VERSION)/g" < fat.1 > "$(DESTDIR)$(MANPREFIX)/man1/fat.1"
	chmod 644 "$(DESTDIR)$(MANPREFIX)/man1/fat.1"
	sed "s/VERSION/$(VERSION)/g" < fatconf.1 > "$(DESTDIR)$(MANPREFIX)/man1/fatconf.1"
	chmod 644 "$(DESTDIR)$(MANPREFIX)/man1/fatconf.1"
	tic -x -o "$(DESTDIR)$(TERMINFO)" fat.info
	cp -f fat.desktop "$(DESTDIR)$(APPSDIR)/fat.desktop"
	chmod 644 "$(DESTDIR)$(APPSDIR)/fat.desktop"
	cp -f icons/fat.svg "$(DESTDIR)$(ICONDIR)/scalable/apps/fat.svg"
	for size in $(ICONSIZES); do \
		mkdir -p "$(DESTDIR)$(ICONDIR)/$${size}x$${size}/apps"; \
		cp -f "icons/fat-$$size.png"\
			"$(DESTDIR)$(ICONDIR)/$${size}x$${size}/apps/fat.png" || exit 1; \
	done

uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/bin/fat" "$(DESTDIR)$(PREFIX)/bin/fatconf"\
		"$(DESTDIR)$(MANPREFIX)/man1/fat.1"\
		"$(DESTDIR)$(MANPREFIX)/man1/fatconf.1"\
		"$(DESTDIR)$(APPSDIR)/fat.desktop"\
		"$(DESTDIR)$(ICONDIR)/scalable/apps/fat.svg"
	for entry in $(TERMS); do \
		rm -f "$(DESTDIR)$(TERMINFO)/f/$$entry" "$(DESTDIR)$(TERMINFO)/66/$$entry" || exit 1; \
	done
	for size in $(ICONSIZES); do \
		rm -f "$(DESTDIR)$(ICONDIR)/$${size}x$${size}/apps/fat.png" || exit 1; \
	done

.PHONY: all check-deps clean dist install uninstall check check-x11 check-settings

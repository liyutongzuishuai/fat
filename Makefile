# fat - lightweight X11 terminal
# See LICENSE file for copyright and license details.
.POSIX:

include config.mk

SRC = st.c x.c graphics.c trail.c
OBJ = $(SRC:.c=.o)
HDR = arg.h st.h win.h graphics.h trail.h
TESTS = tests/trail.c tests/smoke.py tests/ime.py
TERMS = fat fat-mono fat-256color fat-meta fat-meta-256color fat-bs fat-bs-256color

all: fat

config.h:
	cp config.def.h config.h

.c.o:
	$(CC) $(STCFLAGS) -c $<

st.o: st.h win.h graphics.h
x.o: config.h $(HDR)
graphics.o: graphics.h
trail.o: trail.h
$(OBJ): config.mk

fat: $(OBJ)
	$(CC) -o $@ $(OBJ) $(STLDFLAGS)

check: tests/trail-test
	./tests/trail-test

tests/trail-test: tests/trail.c trail.c trail.h config.mk
	$(CC) $(CPPFLAGS) $(CFLAGS) -I. -o $@ tests/trail.c trail.c -lm $(LDFLAGS)

check-x11: fat check
	xvfb-run -a python3 tests/smoke.py ./fat
	python3 tests/ime.py ./fat

clean:
	rm -f fat $(OBJ) tests/trail-test fat-$(VERSION).tar.gz

dist: clean
	mkdir -p fat-$(VERSION)/tests fat-$(VERSION)/docs
	cp README.md README.zh-CN.md CHANGELOG.md LICENSE Makefile config.mk\
		config.def.h fat.info fat.1 $(HDR) $(SRC) fat-$(VERSION)
	cp docs/faq.md docs/preview.png docs/upstream-legacy.txt fat-$(VERSION)/docs
	cp $(TESTS) fat-$(VERSION)/tests
	tar -cf - fat-$(VERSION) | gzip > fat-$(VERSION).tar.gz
	rm -rf fat-$(VERSION)

install: fat
	mkdir -p "$(DESTDIR)$(PREFIX)/bin" "$(DESTDIR)$(MANPREFIX)/man1"\
		"$(DESTDIR)$(TERMINFO)"
	cp -f fat "$(DESTDIR)$(PREFIX)/bin/fat"
	chmod 755 "$(DESTDIR)$(PREFIX)/bin/fat"
	sed "s/VERSION/$(VERSION)/g" < fat.1 > "$(DESTDIR)$(MANPREFIX)/man1/fat.1"
	chmod 644 "$(DESTDIR)$(MANPREFIX)/man1/fat.1"
	tic -x -o "$(DESTDIR)$(TERMINFO)" fat.info

uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/bin/fat" "$(DESTDIR)$(MANPREFIX)/man1/fat.1"
	for entry in $(TERMS); do \
		rm -f "$(DESTDIR)$(TERMINFO)/f/$$entry" "$(DESTDIR)$(TERMINFO)/66/$$entry" || exit 1; \
	done

.PHONY: all clean dist install uninstall check check-x11

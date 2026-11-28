# fat version
VERSION = 0.2.0

# Customize below to fit your system

# paths
PREFIX = /usr/local
MANPREFIX = $(PREFIX)/share/man
TERMINFO = $(PREFIX)/share/terminfo

X11INC = /usr/X11R6/include
X11LIB = /usr/X11R6/lib

PKG_CONFIG = pkg-config

# includes and libs
PKGS = x11 xft xrender fontconfig freetype2 libpng zlib
INCS = -I$(X11INC) `$(PKG_CONFIG) --cflags $(PKGS)`
LIBS = -L$(X11LIB) `$(PKG_CONFIG) --libs $(PKGS)` -lutil -lm -lrt

# flags
STCPPFLAGS = -DVERSION=\"$(VERSION)\" -D_XOPEN_SOURCE=600
STCFLAGS = $(INCS) $(STCPPFLAGS) $(CPPFLAGS) $(CFLAGS)
STLDFLAGS = $(LIBS) $(LDFLAGS)

# OpenBSD (libraries such as libpng may require PKG_CONFIG_PATH):
#CPPFLAGS = -D_BSD_SOURCE
#LIBS = -L$(X11LIB) `$(PKG_CONFIG) --libs $(PKGS)` -lutil -lm
#MANPREFIX = $(PREFIX)/man

# Override on the make command line to change optimization or add debug flags.
CFLAGS = -O2

# compiler and linker
# CC = c99

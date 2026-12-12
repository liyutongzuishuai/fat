# fat version
VERSION = 0.2.1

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
STCPPFLAGS = -DVERSION=\"$(VERSION)\" -D_XOPEN_SOURCE=600 -D_DEFAULT_SOURCE
STCFLAGS = $(INCS) $(STCPPFLAGS) $(CPPFLAGS) $(CFLAGS)
STLDFLAGS = $(LIBS) $(LDFLAGS)

# The settings interface uses fontconfig only, so it builds without X11.
STCPPFLAGS_FONTCONF = $(STCPPFLAGS) `$(PKG_CONFIG) --cflags fontconfig`
STLDFLAGS_FONTCONF = `$(PKG_CONFIG) --libs fontconfig` -lm $(LDFLAGS)

# OpenBSD (libraries such as libpng may require PKG_CONFIG_PATH):
#CPPFLAGS = -D_BSD_SOURCE
#LIBS = -L$(X11LIB) `$(PKG_CONFIG) --libs $(PKGS)` -lutil -lm
#MANPREFIX = $(PREFIX)/man

# Override on the make command line to change optimization or add debug flags.
CFLAGS = -O2

# compiler and linker
# CC = c99

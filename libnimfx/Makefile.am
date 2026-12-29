lib_LTLIBRARIES = libnimfx.la

# The server and nimfx-doctor speak the protocol too, but other programs must not.
noinst_LTLIBRARIES = libnimfx-protocol.la

BUILT_SOURCES = \
	nimfx-enum-types.c \
	nimfx-enum-types-private.h \
	$(NULL)

libnimfx_protocol_la_SOURCES = \
	nimfx-protocol.c \
	nimfx-protocol-private.h \
	$(NULL)
libnimfx_protocol_la_CFLAGS = $(libnimfx_la_CFLAGS)

libnimfx_la_SOURCES = \
	nimfx.h \
	nimfx-engine-settings-private.h \
	nimfx-events.c \
	nimfx-events.h \
	nimfx-gnome-private.h \
	nimfx-shortcuts-private.h \
	nimfx-im.c \
	nimfx-im.h \
	nimfx-key-syms.h \
	nimfx-macros.h \
	nimfx-profile.c \
	nimfx-profile-private.h \
	nimfx-types.c \
	nimfx-types.h \
	nimfx-utils.c \
	nimfx-utils.h \
	nimfx-xkb-private.h \
	$(BUILT_SOURCES) \
	$(NULL)

libnimfx_la_CFLAGS = \
	$(EXTRA_CFLAGS) \
	-fvisibility=hidden \
	-I$(top_srcdir)/libnimfx \
	-DNIMFX_COMPILATION \
	-DG_LOG_DOMAIN=\"nimfx\" \
	$(LIBNIMFX_DEPS_CFLAGS)

libnimfx_la_LDFLAGS = -version-info $(LIBNIMFX_LT_VERSION)
libnimfx_la_LIBADD  = libnimfx-protocol.la $(LIBNIMFX_DEPS_LIBS)

nimfxincludedir = $(includedir)/nimfx
nimfxinclude_HEADERS = \
	nimfx.h \
	nimfx-events.h \
	nimfx-im.h \
	nimfx-key-syms.h \
	nimfx-macros.h \
	nimfx-types.h \
	nimfx-utils.h \
	$(NULL)

nimfx-enum-types-private.h: nimfx-key-syms.h \
	                          nimfx-types.h \
	                          nimfx-enum-types-private.h.template
	$(AM_V_GEN) glib-mkenums --identifier-prefix Nimfx \
	                         --template $(srcdir)/nimfx-enum-types-private.h.template \
	                           $(srcdir)/nimfx-key-syms.h $(srcdir)/nimfx-types.h \
	                         > nimfx-enum-types-private.h

nimfx-enum-types.c: nimfx-key-syms.h \
	                  nimfx-types.h \
	                  nimfx-enum-types.c.template
	$(AM_V_GEN) glib-mkenums --identifier-prefix Nimfx \
	                         --template $(srcdir)/nimfx-enum-types.c.template \
	                           $(srcdir)/nimfx-key-syms.h $(srcdir)/nimfx-types.h \
	                         > nimfx-enum-types.c

pkgconfigdir = $(libdir)/pkgconfig
pkgconfig_DATA = nimfx.pc

EXTRA_DIST = nimfx.pc.in libnimfx.symbols \
	nimfx-enum-types-private.h.template nimfx-enum-types.c.template

# libnimfx.symbols lists what programs can use. The test fails if the library
# exports anything else.
TEST_EXTENSIONS = .symbols
SYMBOLS_LOG_COMPILER = $(top_srcdir)/tests/check-symbols.sh

# The tests of the client modules use these too.
noinst_HEADERS = nimfx-test-schemas.h nimfx-test-server.h

check_PROGRAMS = test-keys test-protocol test-im test-im-peercred
TESTS = $(check_PROGRAMS) libnimfx.symbols
test_keys_SOURCES = test-keys.c
test_keys_CFLAGS = $(libnimfx_la_CFLAGS)
test_keys_LDADD = libnimfx.la $(LIBNIMFX_DEPS_LIBS)
test_protocol_SOURCES = test-protocol.c
test_protocol_CFLAGS = $(libnimfx_la_CFLAGS)
test_protocol_LDADD = libnimfx-protocol.la libnimfx.la $(LIBNIMFX_DEPS_LIBS)
test_im_SOURCES = test-im.c
test_im_CFLAGS = $(libnimfx_la_CFLAGS)
test_im_LDADD = libnimfx-protocol.la libnimfx.la $(LIBNIMFX_DEPS_LIBS)
test_im_peercred_SOURCES = test-im-peercred.c nimfx-utils.c nimfx-types.c nimfx-profile.c nimfx-enum-types.c
test_im_peercred_CFLAGS = $(libnimfx_la_CFLAGS) -I$(srcdir)
test_im_peercred_LDADD = libnimfx-protocol.la $(LIBNIMFX_DEPS_LIBS)

install-data-hook:
	rm -f $(DESTDIR)$(libdir)/libnimfx.la

uninstall-hook:
	-rm    -f $(DESTDIR)$(libdir)/libnimfx.so $(DESTDIR)$(libdir)/libnimfx.so.2 $(DESTDIR)$(libdir)/libnimfx.so.2.*
	-rmdir -p $(DESTDIR)$(nimfxincludedir)

CLEANFILES = $(BUILT_SOURCES)

DISTCLEANFILES = Makefile.in

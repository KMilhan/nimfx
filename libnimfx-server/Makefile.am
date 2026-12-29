# The library for the daemon and for the modules that it loads.
lib_LTLIBRARIES = libnimfx-server.la
# Unit tests link this one, because they also use functions that modules cannot.
noinst_LTLIBRARIES = libnimfx-server-private.la

libnimfx_server_private_la_SOURCES = \
	nimfx-candidates.c \
	nimfx-candidates.h \
	nimfx-candidates-private.h \
	nimfx-engine.c \
	nimfx-engine.h \
	nimfx-engine-private.h \
	nimfx-module.c \
	nimfx-module-private.h \
	nimfx-modules.h \
	nimfx-popup.c \
	nimfx-popup.h \
	nimfx-server.c \
	nimfx-server.h \
	nimfx-server-private.h \
	nimfx-service.c \
	nimfx-service.h \
	nimfx-service-ic.c \
	nimfx-service-ic.h \
	nimfx-service-ic-private.h \
	$(NULL)

libnimfx_server_private_la_CFLAGS = \
	$(EXTRA_CFLAGS) \
	-fvisibility=hidden \
	-I$(top_srcdir)/libnimfx \
	-I$(top_srcdir)/libnimfx-server \
	-DNIMFX_COMPILATION \
	-DG_LOG_DOMAIN=\"nimfx\" \
	-DNIMFX_MODULE_DIR=\"$(libdir)/nimfx/modules\" \
	-DNIMFX_SERVICE_MODULE_DIR=\"$(libdir)/nimfx/modules/services\" \
	$(LIBNIMFX_SERVER_DEPS_CFLAGS)

libnimfx_server_private_la_LIBADD = $(top_builddir)/libnimfx/libnimfx.la $(LIBNIMFX_SERVER_DEPS_LIBS)

libnimfx_server_la_SOURCES =
libnimfx_server_la_LDFLAGS = -version-info $(LIBNIMFX_SERVER_LT_VERSION)
libnimfx_server_la_LIBADD  = libnimfx-server-private.la

nimfxincludedir = $(includedir)/nimfx
nimfxinclude_HEADERS = \
	nimfx-candidates.h \
	nimfx-engine.h \
	nimfx-modules.h \
	nimfx-popup.h \
	nimfx-server.h \
	nimfx-service.h \
	nimfx-service-ic.h \
	$(NULL)

pkgconfigdir = $(libdir)/pkgconfig
pkgconfig_DATA = nimfx-server.pc

gsettings_SCHEMAS = org.nimfx.gschema.xml
@GSETTINGS_RULES@

EXTRA_DIST = nimfx-server.pc.in libnimfx-server.symbols $(gsettings_SCHEMAS)

# libnimfx-server.symbols lists what modules can use. The test fails if the
# library exports anything else.
TEST_EXTENSIONS = .symbols
SYMBOLS_LOG_COMPILER = $(top_srcdir)/tests/check-symbols.sh

noinst_HEADERS = nimfx-test-ic.h

check_PROGRAMS = test-server test-server-start
TESTS = $(check_PROGRAMS) libnimfx-server.symbols
test_server_SOURCES = test-server.c nimfx-test-ic.h
test_server_CFLAGS  = \
	$(libnimfx_server_private_la_CFLAGS) \
	-DSCHEMA_SRCDIR=\"$(abs_srcdir)\"
test_server_LDADD   = libnimfx-server-private.la
test_server_start_SOURCES = \
	test-server-start.c \
	$(libnimfx_server_private_la_SOURCES)
test_server_start_CFLAGS = \
	$(EXTRA_CFLAGS) \
	-fvisibility=hidden \
	-I$(top_srcdir)/libnimfx \
	-I$(top_srcdir)/libnimfx-server \
	-DNIMFX_COMPILATION \
	-DG_LOG_DOMAIN=\"nimfx\" \
	-DNIMFX_MODULE_DIR=\"/nonexistent\" \
	-DNIMFX_SERVICE_MODULE_DIR=\"/nonexistent\" \
	-DSCHEMA_SRCDIR=\"$(abs_srcdir)\" \
	$(LIBNIMFX_SERVER_DEPS_CFLAGS)
test_server_start_LDADD = $(top_builddir)/libnimfx/libnimfx.la $(LIBNIMFX_SERVER_DEPS_LIBS)

install-data-hook:
	rm -f $(DESTDIR)$(libdir)/libnimfx-server.la

uninstall-hook:
	-rm    -f $(DESTDIR)$(libdir)/libnimfx-server.so*
	-rmdir -p $(DESTDIR)$(libdir)/nimfx
	-rmdir -p $(DESTDIR)$(nimfxincludedir)

DISTCLEANFILES = Makefile.in

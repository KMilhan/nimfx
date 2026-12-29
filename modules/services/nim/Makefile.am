moduledir = $(libdir)/nimfx/modules/services
module_LTLIBRARIES = libnimfx-nim.la

libnimfx_nim_la_SOURCES = \
	nimfx-nim.c \
	nimfx-nim.h \
	nimfx-nim-ic.c \
	nimfx-nim-ic.h \
	nimfx-connection.c \
	nimfx-connection.h \
	$(NULL)

libnimfx_nim_la_CFLAGS = \
	$(EXTRA_CFLAGS) \
	-I$(top_srcdir)/libnimfx \
	-I$(top_srcdir)/libnimfx-server \
	-DG_LOG_DOMAIN=\"nimfx\" \
	$(NIMFX_NIM_DEPS_CFLAGS)

libnimfx_nim_la_LDFLAGS = -avoid-version -module $(NIMFX_NIM_DEPS_LIBS)
libnimfx_nim_la_LIBADD  = $(top_builddir)/libnimfx/libnimfx-protocol.la $(top_builddir)/libnimfx-server/libnimfx-server.la $(top_builddir)/libnimfx/libnimfx.la

check_PROGRAMS = test-nim-ic test-nim-connection test-nim-service
TESTS = $(check_PROGRAMS)
test_nim_ic_SOURCES = test-nim-ic.c nimfx-nim-ic.c nimfx-connection.c
test_nim_ic_CFLAGS = \
	$(libnimfx_nim_la_CFLAGS) \
	-DSCHEMA_SRCDIR=\"$(abs_top_srcdir)/libnimfx-server\"
test_nim_ic_LDADD = \
	$(top_builddir)/libnimfx/libnimfx-protocol.la \
	$(top_builddir)/libnimfx-server/libnimfx-server-private.la \
	$(NIMFX_NIM_DEPS_LIBS)
test_nim_connection_SOURCES = test-nim-connection.c nimfx-nim-ic.c
test_nim_connection_CFLAGS = $(test_nim_ic_CFLAGS) -I$(srcdir)
test_nim_connection_LDADD = $(test_nim_ic_LDADD)
test_nim_service_SOURCES = test-nim-service.c nimfx-nim-ic.c nimfx-connection.c
test_nim_service_CFLAGS = $(test_nim_ic_CFLAGS) -I$(srcdir)
test_nim_service_LDADD = $(test_nim_ic_LDADD)

DISTCLEANFILES = Makefile.in

install-data-hook:
	chmod -x $(DESTDIR)$(moduledir)/libnimfx-nim.so
	rm    -f $(DESTDIR)$(moduledir)/libnimfx-nim.la

uninstall-hook:
	 rm    -f $(DESTDIR)$(moduledir)/libnimfx-nim.so
	-rmdir -p $(DESTDIR)$(moduledir)

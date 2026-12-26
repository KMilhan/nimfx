moduledir = $(libdir)/nimfx/modules/services
module_LTLIBRARIES = libnimfx-popup.la

libnimfx_popup_la_SOURCES = \
	nimfx-popup-window.c \
	nimfx-popup-position.h \
	$(NULL)

libnimfx_popup_la_CFLAGS = \
	$(EXTRA_CFLAGS) \
	-I$(top_srcdir)/libnimfx \
	-I$(top_srcdir)/libnimfx-server \
	-I$(top_builddir)/libnimfx \
	-DG_LOG_DOMAIN=\"nimfx\" \
	$(NIMFX_POPUP_DEPS_CFLAGS)

libnimfx_popup_la_LDFLAGS = -avoid-version -module $(NIMFX_POPUP_DEPS_LIBS)
libnimfx_popup_la_LIBADD  = \
	$(top_builddir)/libnimfx-server/libnimfx-server.la \
	$(top_builddir)/libnimfx/libnimfx.la

check_PROGRAMS = test-popup-position test-popup-window
TESTS = $(check_PROGRAMS)

test_popup_position_SOURCES = test-popup-position.c nimfx-popup-position.h
test_popup_position_CFLAGS  = $(libnimfx_popup_la_CFLAGS)
test_popup_position_LDADD   = \
	$(top_builddir)/libnimfx-server/libnimfx-server-private.la \
	$(NIMFX_POPUP_DEPS_LIBS)

test_popup_window_SOURCES = test-popup-window.c
test_popup_window_CFLAGS  = $(libnimfx_popup_la_CFLAGS) -DNIMFX_COMPILATION
test_popup_window_LDADD   = $(test_popup_position_LDADD)

DISTCLEANFILES = Makefile.in

install-data-hook:
	chmod -x $(DESTDIR)$(moduledir)/libnimfx-popup.so
	rm    -f $(DESTDIR)$(moduledir)/libnimfx-popup.la

uninstall-hook:
	 rm    -f $(DESTDIR)$(moduledir)/libnimfx-popup.so
	-rmdir -p $(DESTDIR)$(moduledir)

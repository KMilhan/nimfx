bin_PROGRAMS = nimfx

dist_man_MANS = nimfx.1

EXTRA_DIST = nimfx-autostart.desktop.in

applicationsdir        = $(datadir)/applications
dist_applications_DATA = nimfx-kwin.desktop

autostartdir   = $(sysconfdir)/xdg/autostart
autostart_DATA = nimfx-autostart.desktop

nimfx-autostart.desktop: nimfx-autostart.desktop.in $(top_srcdir)/po/LINGUAS
	$(AM_V_GEN) $(MSGFMT) --desktop --template $(srcdir)/nimfx-autostart.desktop.in -d $(top_srcdir)/po -o $@

AM_CFLAGS = \
	$(EXTRA_CFLAGS) \
	-I$(top_srcdir)/libnimfx \
	-I$(top_srcdir)/libnimfx-server \
	-DNIMFX_COMPILATION \
	-DNIMFX_LOCALE_DIR=\"$(localedir)\" \
	-DG_LOG_DOMAIN=\"nimfx\"

nimfx_SOURCES = nimfx.c
nimfx_CFLAGS = \
	$(LIBNIMFX_DEPS_CFLAGS) \
	$(NIMFX_DEPS_CFLAGS) \
	$(AM_CFLAGS)

nimfx_LDADD   = $(top_builddir)/libnimfx-server/libnimfx-server.la $(top_builddir)/libnimfx/libnimfx.la $(NIMFX_DEPS_LIBS)

check_PROGRAMS = test-nimfx
TESTS = $(check_PROGRAMS)
test_nimfx_SOURCES = test-nimfx.c
test_nimfx_CFLAGS = $(nimfx_CFLAGS) -I$(srcdir) -DSCHEMA_SRCDIR=\"$(abs_top_srcdir)/libnimfx-server\"
test_nimfx_LDADD = $(nimfx_LDADD)

DISTCLEANFILES = Makefile.in nimfx-autostart.desktop

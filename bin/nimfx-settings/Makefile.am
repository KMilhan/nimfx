bin_PROGRAMS = nimfx-settings

bin_SCRIPTS = nimfx-settings-wrapper

EXTRA_DIST = \
	$(gsettings_SCHEMAS) \
	nimfx-settings-wrapper \
	nimfx-settings.desktop.in

dist_man_MANS = nimfx-settings.1

applicationsdir   = $(datadir)/applications
applications_DATA = nimfx-settings.desktop

nimfx-settings.desktop: nimfx-settings.desktop.in $(top_srcdir)/po/LINGUAS
	$(AM_V_GEN) $(MSGFMT) --desktop --template $(srcdir)/nimfx-settings.desktop.in -d $(top_srcdir)/po -o $@

gsettings_SCHEMAS = org.nimfx.settings.gschema.xml
@GSETTINGS_RULES@

AM_CFLAGS = \
	$(EXTRA_CFLAGS) \
	-I$(top_srcdir)/bin/nimfx-doctor \
	-I$(top_srcdir)/libnimfx \
	-DNIMFX_COMPILATION \
	-DNIMFX_LOCALE_DIR=\"$(localedir)\" \
	-DNIMFX_MODULE_DIR=\"$(libdir)/nimfx/modules\" \
	-DG_LOG_DOMAIN=\"nimfx\"

nimfx_settings_SOURCES = \
	nimfx-settings.c \
	nimfx-settings-helpers.h \
	nimfx-settings-status.c \
	nimfx-settings-status.h
nimfx_settings_CFLAGS = \
	$(NIMFX_SETTINGS_DEPS_CFLAGS) \
	$(AM_CFLAGS)

nimfx_settings_LDFLAGS = $(NIMFX_SETTINGS_DEPS_LIBS)
nimfx_settings_LDADD   = $(top_builddir)/bin/nimfx-doctor/libnimfx-doctor.la $(top_builddir)/libnimfx/libnimfx.la

check_PROGRAMS = \
	test-nimfx-settings \
	test-nimfx-settings-status \
	test-nimfx-settings-window
TESTS = $(check_PROGRAMS)
AM_TESTS_ENVIRONMENT = @AM_TESTS_ENVIRONMENT@ NIMFX_SETTINGS_WRAPPER='$(srcdir)/nimfx-settings-wrapper'; export NIMFX_SETTINGS_WRAPPER; NIMFX_SETTINGS_BIN='$(builddir)/nimfx-settings'; export NIMFX_SETTINGS_BIN;

test_nimfx_settings_SOURCES = test-nimfx-settings.c nimfx-settings-helpers.h
test_nimfx_settings_CFLAGS = $(nimfx_settings_CFLAGS)
test_nimfx_settings_LDADD = \
	$(top_builddir)/libnimfx/libnimfx.la \
	$(NIMFX_SETTINGS_DEPS_LIBS)

# These two are skipped without a display.
test_nimfx_settings_status_SOURCES = \
	test-nimfx-settings-status.c \
	nimfx-settings-status.c \
	nimfx-settings-status.h
test_nimfx_settings_status_CFLAGS = $(nimfx_settings_CFLAGS)
test_nimfx_settings_status_LDADD = \
	$(top_builddir)/bin/nimfx-doctor/libnimfx-doctor.la \
	$(NIMFX_SETTINGS_DEPS_LIBS)

test_nimfx_settings_window_SOURCES = \
	test-nimfx-settings-window.c \
	nimfx-settings-helpers.h \
	nimfx-settings-status.c \
	nimfx-settings-status.h
test_nimfx_settings_window_CFLAGS = $(nimfx_settings_CFLAGS)
test_nimfx_settings_window_LDADD = \
	$(nimfx_settings_LDADD) \
	$(NIMFX_SETTINGS_DEPS_LIBS)

DISTCLEANFILES = Makefile.in nimfx-settings.desktop

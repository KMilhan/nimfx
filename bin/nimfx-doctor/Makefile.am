bin_PROGRAMS = nimfx-doctor

# nimfx-settings makes the same checks and changes.
noinst_LTLIBRARIES = libnimfx-doctor.la

dist_man_MANS = nimfx-doctor.1

AM_CFLAGS = \
	$(EXTRA_CFLAGS) \
	-I$(top_srcdir)/libnimfx \
	-DNIMFX_COMPILATION \
	-DNIMFX_LOCALE_DIR=\"$(localedir)\" \
	-DNIMFX_IBUS_COMPONENT=\"$(datadir)/ibus/component/nimfx.xml\" \
	-DNIMFX_IBUS_EXEC=\"$(libexecdir)/nimfx-ibus\" \
	-DG_LOG_DOMAIN=\"nimfx\" \
	$(LIBNIMFX_DEPS_CFLAGS)

libnimfx_doctor_la_SOURCES = \
	nimfx-doctor-checks.c \
	nimfx-doctor-checks.h \
	nimfx-doctor-helpers.h \
	nimfx-doctor-shortcuts.c \
	nimfx-login.c \
	nimfx-login.h

libnimfx_doctor_la_LIBADD = \
	$(top_builddir)/libnimfx/libnimfx-protocol.la \
	$(top_builddir)/libnimfx/libnimfx.la \
	$(LIBNIMFX_DEPS_LIBS)

if HAVE_IBUS
AM_CFLAGS += -DHAVE_IBUS $(IM_NIMFX_IBUS_DEPS_CFLAGS)
libnimfx_doctor_la_LIBADD += $(IM_NIMFX_IBUS_DEPS_LIBS)
endif

LDADD = libnimfx-doctor.la

nimfx_doctor_SOURCES = nimfx-doctor.c

check_PROGRAMS = test-nimfx-doctor test-nimfx-login
TESTS = $(check_PROGRAMS)

test_nimfx_doctor_SOURCES = test-nimfx-doctor.c
test_nimfx_login_SOURCES = test-nimfx-login.c

DISTCLEANFILES = Makefile.in

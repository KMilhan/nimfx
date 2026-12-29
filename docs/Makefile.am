DOC_MODULE = nimfx

DOC_MAIN_SGML_FILE = $(DOC_MODULE)-docs.xml

DOC_SOURCE_DIR = \
	$(top_srcdir)/libnimfx \
	$(top_srcdir)/libnimfx-server \
	$(top_srcdir)/bin

MKDB_OPTIONS = --xml-mode --output-format=xml --name-space=nimfx

SCAN_OPTIONS = --rebuild-types

HFILE_GLOB = \
	$(top_srcdir)/libnimfx/*.h \
	$(top_srcdir)/libnimfx-server/*.h

CFILE_GLOB = \
	$(top_srcdir)/libnimfx/*.c \
	$(top_srcdir)/libnimfx-server/*.c \
	$(top_srcdir)/bin/nimfx/nimfx.c \
	$(top_srcdir)/bin/nimfx-doctor/nimfx-doctor.c \
	$(top_srcdir)/bin/nimfx-settings/nimfx-settings.c

# Everything that is not installed
IGNORE_HFILES = \
	nimfx-candidates-private.h \
	nimfx-doctor-checks.h \
	nimfx-doctor-helpers.h \
	nimfx-engine-private.h \
	nimfx-engine-settings-private.h \
	nimfx-enum-types-private.h \
	nimfx-gnome-private.h \
	nimfx-login.h \
	nimfx-module-private.h \
	nimfx-profile-private.h \
	nimfx-protocol-private.h \
	nimfx-server-private.h \
	nimfx-service-ic-private.h \
	nimfx-settings-helpers.h \
	nimfx-settings-status.h \
	nimfx-shortcuts-private.h \
	nimfx-test-ic.h \
	nimfx-test-schemas.h \
	nimfx-test-server.h \
	nimfx-xkb-private.h

GTKDOC_LIBS = \
	$(top_builddir)/libnimfx-server/libnimfx-server.la \
	$(top_builddir)/libnimfx/libnimfx.la

include $(top_srcdir)/gtk-doc.make

EXTRA_DIST += memory-safety.md

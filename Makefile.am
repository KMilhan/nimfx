AUTOMAKE_OPTIONS = foreign
EXTRA_DIST = Changelog.md tests/check-symbols.sh

# "." comes first, so that install-data-local runs before anything is installed.
SUBDIRS = . libnimfx libnimfx-server modules bin po data docs

ACLOCAL_AMFLAGS = -I m4

DISTCLEANFILES = \
	Makefile.in \
	po/Makefile.in.in \
	INSTALL \
	aclocal.m4 \
	config.h.in \
	config.h.in~ \
	configure \
	gtk-doc.make

distclean-local:
	rm -rf autom4te.cache build-aux m4

# nimf and nimfx must not be installed together. A nimfx package removes nimf,
# but "make install" can only stop.
install-data-local:
	@if test -z "$(DESTDIR)"; then \
		for nimf in $(bindir)/nimf /usr/local/bin/nimf /usr/bin/nimf; do \
			if test -e "$$nimf"; then \
				echo "Error: $$nimf exists. Uninstall nimf before you install nimfx." >&2; \
				exit 1; \
			fi; \
		done; \
	fi

update-gtk-im-cache:
if HAVE_GTK3
	if test -z "$(DESTDIR)" && test "x$(GTK_QUERY_IMMODULES3)" != "xno"; then \
		$(GTK_QUERY_IMMODULES3) --update-cache; \
	fi
endif

update-gtk-icon-cache:
	(cd data/icons && $(MAKE) update-gtk-icon-cache)

imsettingsdir = $(sysconfdir)/X11/xinit/xinput.d
nodist_imsettings_DATA = nimfx.conf
EXTRA_DIST = nimfx.conf.in
CLEANFILES = nimfx.conf

nimfx.conf: $(srcdir)/nimfx.conf.in Makefile
	$(AM_V_GEN)sed 's|[@]bindir[@]|$(bindir)|g' $< > $@

DISTCLEANFILES = Makefile.in

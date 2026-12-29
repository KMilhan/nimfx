SUBDIRS = icons apparmor-abstractions

if WITH_IM_CONFIG_DATA
  SUBDIRS += im-config
endif

if WITH_IMSETTINGS_DATA
  SUBDIRS += imsettings
endif

configdir = $(sysconfdir)/input.d

dist_config_DATA = nimfx.conf

DISTCLEANFILES = Makefile.in

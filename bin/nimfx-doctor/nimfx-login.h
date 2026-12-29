/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-login.h
 * This file is part of Nimfx.
 *
 * Nimfx is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published
 * by the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Nimfx is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program;  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef __NIMFX_LOGIN_H__
#define __NIMFX_LOGIN_H__

#include <glib.h>

/* Has the variables that select Nimfx. The package installs it. */
#define NIMFX_ENVIRONMENT_FILE "/etc/input.d/nimfx.conf"

/* Loads systemd environment.d values safely in POSIX sh without word-splitting
 * or pathname expansion on quoted values, and succeeds if the generator is absent. */
#define NIMFX_EXPORT_ENVIRONMENT \
  "if [ -x /usr/lib/systemd/user-environment-generators/30-systemd-environment-d-generator ]; then " \
  "case $- in *a*) eval \"$(/usr/lib/systemd/user-environment-generators/30-systemd-environment-d-generator)\";; " \
  "*) set -a; eval \"$(/usr/lib/systemd/user-environment-generators/30-systemd-environment-d-generator)\"; set +a;; esac; fi"

/* The files in the home directory that select Nimfx for new login sessions.
 * system_root is the prefix of the system files: "" except in tests. */

gboolean nimfx_login_is_selected    (const gchar *system_root);
gboolean nimfx_login_select         (const gchar *system_root);
void     nimfx_login_deselect       (const gchar *system_root);

/* Whether ~/.xinputrc is one of these files */
gboolean nimfx_login_uses_im_config (const gchar *system_root);

#endif /* __NIMFX_LOGIN_H__ */

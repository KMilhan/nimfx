/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-doctor.c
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

#include "config.h"
#include "nimfx-doctor-checks.h"
#include <glib/gi18n.h>
#include <locale.h>
#include <stdlib.h>
#include <unistd.h>

/**
 * SECTION:nimfx-doctor
 * @title: nimfx-doctor
 * @section_id: nimfx-doctor
 */

/**
 * PROGRAM:nimfx-doctor
 * @short_description: Checks the setup of Nimfx
 * @synopsis: nimfx-doctor [*OPTIONS*...]
 * @see_also: nimfx(1), nimfx-settings(1)
 * @-h, --help: Show help messages
 * @--fix: Set up your account for Nimfx
 * @--version: Show version
 *
 * nimfx-doctor finds the reasons why programs do not use Nimfx, and says what you can
 * do. With --fix, it does what it can do itself. It does not change lines that you
 * wrote in your own files. nimfx-settings shows the same results in a window.
 *
 * Returns: 0 if Nimfx is ready, non-zero if there are problems or if you need to log in
 * again
 */
int
main (int argc, char **argv)
{
  g_autoptr(GError) error      = NULL;
  gboolean          is_version = FALSE;
  gboolean          fix        = FALSE;

  GOptionEntry entries[] = {
    {"fix",     0, 0, G_OPTION_ARG_NONE, &fix, N_("Set up your account for Nimfx"), NULL},
    {"version", 0, 0, G_OPTION_ARG_NONE, &is_version, N_("Version"), NULL},
    {NULL}
  };

  setlocale (LC_ALL, "");
#if ENABLE_NLS
  bindtextdomain (GETTEXT_PACKAGE, NIMFX_LOCALE_DIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);
#endif

  g_autoptr(GOptionContext) context = g_option_context_new (NULL);

  g_option_context_set_summary (context, _("Finds the reasons why programs do not use Nimfx."));
  g_option_context_add_main_entries (context, entries, GETTEXT_PACKAGE);

  if (!g_option_context_parse (context, &argc, &argv, &error))
  {
    g_printerr ("%s\n", error->message);
    return EXIT_FAILURE;
  }

  if (is_version)
  {
    g_print ("%s %s\n", g_get_prgname (), PACKAGE_VERSION);
    return EXIT_SUCCESS;
  }

  /* It would check and change the files of root. */
  if (geteuid () == 0)
  {
    g_printerr ("%s\n", _("Run nimfx-doctor without sudo."));
    return EXIT_FAILURE;
  }

  g_autoptr(NimfxDoctorReport) report = nimfx_doctor_run ("", fix ? NIMFX_DOCTOR_ALL_CHANGES : 0);
  g_autofree gchar            *text   = nimfx_doctor_report_to_text (report);

  g_print ("%s", text);

  return report->n_problems == 0 && !report->needs_login ? EXIT_SUCCESS : EXIT_FAILURE;
}

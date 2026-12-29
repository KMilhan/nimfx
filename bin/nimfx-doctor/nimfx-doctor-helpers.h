/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-doctor-helpers.h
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

#ifndef __NIMFX_DOCTOR_HELPERS_H__
#define __NIMFX_DOCTOR_HELPERS_H__

#include <gio/gio.h>
#include <glib/gstdio.h>

typedef enum
{
  NIMFX_DOCTOR_SERVER_IS_GONE,
  NIMFX_DOCTOR_SERVER_IS_SILENT,
  NIMFX_DOCTOR_SERVER_ANSWERS
} NimfxDoctorServerState;

NimfxDoctorServerState nimfx_doctor_ask_server (gchar **version);
gchar *nimfx_doctor_shortcut_conflicts (GSettings *general);

static inline gboolean
has_program (const gchar *name)
{
  g_autofree gchar *path = g_find_program_in_path (name);

  return path != NULL;
}

/* Returns what the program prints, or NULL if it is missing or fails. */
static inline gchar *
run_program (const gchar *const *argv)
{
  g_autofree gchar *output = NULL;
  gint              status = 0;

  if (!g_spawn_sync (NULL, (gchar **) argv, NULL,
                     G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL,
                     &output, NULL, &status, NULL) ||
      !g_spawn_check_wait_status (status, NULL))
    return NULL;

  return g_steal_pointer (&output);
}

/* Renames a file that the user may have written. Returns the new path, or NULL.
 * imsettings uses the name .bak too, so an older backup can exist. */
static inline gchar *
back_up_file (const gchar *path)
{
  g_autofree gchar *backup = g_strconcat (path, ".bak", NULL);

  for (guint i = 1; g_file_test (backup, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK); i++)
  {
    g_free (backup);
    backup = g_strdup_printf ("%s.bak.%u", path, i);
  }

  return g_rename (path, backup) == 0 ? g_steal_pointer (&backup) : NULL;
}

#endif /* __NIMFX_DOCTOR_HELPERS_H__ */

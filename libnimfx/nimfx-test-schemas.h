/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#ifndef __NIMFX_TEST_SCHEMAS_H__
#define __NIMFX_TEST_SCHEMAS_H__

#include <gio/gio.h>
#include <glib/gstdio.h>

/* Makes the schemas of a source directory available, with settings that only this
 * process sees. Returns the directory for nimfx_test_remove_schemas (). */
G_GNUC_UNUSED static gchar *
nimfx_test_use_schemas (const gchar *source_dir)
{
  g_autoptr(GError) error       = NULL;
  gchar            *dir         = g_dir_make_tmp ("nimfx-test-XXXXXX", &error);
  gint              wait_status = 0;
  const gchar      *argv[]      = { "glib-compile-schemas", "--targetdir", dir, source_dir, NULL };

  g_assert_no_error (error);
  g_spawn_sync (NULL, (gchar **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                &wait_status, &error);
  g_assert_no_error (error);
  g_assert_cmpint (wait_status, ==, 0);
  g_setenv ("GSETTINGS_SCHEMA_DIR", dir, TRUE);
  g_setenv ("GSETTINGS_BACKEND", "memory", TRUE);

  return dir;
}

/* Frees dir. */
G_GNUC_UNUSED static void
nimfx_test_remove_schemas (gchar *dir)
{
  g_autofree gchar *compiled = g_build_filename (dir, "gschemas.compiled", NULL);

  g_unlink (compiled);
  g_rmdir (dir);
  g_free (dir);
}

#endif /* __NIMFX_TEST_SCHEMAS_H__ */

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nimfx-settings.c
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

#include "nimfx-settings-helpers.h"
#include "nimfx-xkb-private.h"
#include <errno.h>
#include <glib/gstdio.h>
#include <locale.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static gchar *self_exe = NULL;

static void
test_strv_set (void)
{
  const struct
  {
    const gchar *items;
    const gchar *item;
    gboolean     is_present;
    const gchar *result;
  } cases[] = {
    { "",         "a", TRUE,  "a"     },
    { ",",        "a", TRUE,  "a"     },
    { "a,b,a,,b", "a", TRUE,  "a,b"   },
    { "a,b,a,,b", "c", TRUE,  "a,b,c" },
    { "a,b,a,,b", "",  TRUE,  "a,b"   },
    { "a,b,a,,b", "a", FALSE, "b"     },
    { "a,b,a,,b", "c", FALSE, "a,b"   },
    { "a,b,a,,b", "",  FALSE, "a,b"   },
    { "a",        "a", FALSE, ""      }
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    g_auto(GStrv)     items  = g_strsplit (cases[i].items, ",", -1);
    g_auto(GStrv)     result = nimfx_settings_strv_set ((const gchar *const *) items,
                                                        cases[i].item, cases[i].is_present);
    g_autofree gchar *text   = g_strjoinv (",", result);

    g_assert_cmpstr (text, ==, cases[i].result);
  }
}

static gboolean
check_wait_status (gint wait_status, GError **error)
{
  return g_spawn_check_wait_status (wait_status, error);
}

static gboolean
compile_schemas (const gchar *schema_dir, const gchar *xml, GError **error)
{
  gchar *xml_path;
  gchar *compiler;
  gchar *argv[4];
  gint   wait_status = 0;
  gboolean ok;

  if (g_mkdir_with_parents (schema_dir, 0700) != 0)
  {
    g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno),
                 "Failed to create %s", schema_dir);
    return FALSE;
  }

  xml_path = g_build_filename (schema_dir, "test.gschema.xml", NULL);
  ok = g_file_set_contents (xml_path, xml, -1, error);
  g_free (xml_path);
  if (!ok)
    return FALSE;

  compiler = g_find_program_in_path ("glib-compile-schemas");
  if (compiler == NULL)
    return FALSE;

  argv[0] = compiler;
  argv[1] = (gchar *) schema_dir;
  argv[2] = NULL;

  ok = g_spawn_sync (NULL, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL,
                       NULL, NULL, &wait_status, error) &&
       check_wait_status (wait_status, error);
  g_free (compiler);
  return ok;
}

static gboolean
compile_test_schemas (const gchar *schema_dir, GError **error)
{
  const gchar *nimfx_xml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<schemalist>\n"
    "  <schema id=\"org.nimfx\" path=\"/org/nimfx/\">\n"
    "    <key type=\"as\" name=\"hidden-active-engines\">\n"
    "      <default>['']</default>\n"
    "    </key>\n"
    "  </schema>\n"
    "  <schema id=\"org.nimfx.engines\" path=\"/org/nimfx/engines/\">\n"
    "    <key type=\"s\" name=\"default-engine\">\n"
    "      <default>'nimfx-system-keyboard'</default>\n"
    "    </key>\n"
    "  </schema>\n"
    "  <schema id=\"org.nimfx.engines.test-engine\" path=\"/org/nimfx/engines/test-engine/\">\n"
    "    <key type=\"s\" name=\"hidden-schema-name\">\n"
    "      <default>'Zulu'</default>\n"
    "    </key>\n"
    "    <key type=\"b\" name=\"active-engine\">\n"
    "      <default>false</default>\n"
    "    </key>\n"
    "  </schema>\n"
    "  <schema id=\"org.nimfx.engines.a\" path=\"/org/nimfx/engines/a/\">\n"
    "    <key type=\"s\" name=\"hidden-schema-name\">\n"
    "      <default>'Tamil'</default>\n"
    "    </key>\n"
    "  </schema>\n"
    "  <schema id=\"org.nimfx.engines.x\" path=\"/org/nimfx/engines/x/\">\n"
    "    <key type=\"s\" name=\"hidden-schema-name\">\n"
    "      <default>'Breton'</default>\n"
    "    </key>\n"
    "  </schema>\n"
    "</schemalist>\n";

  return compile_schemas (schema_dir, nimfx_xml, error);
}

static void
remove_tree (const gchar *path)
{
  GDir *dir = g_dir_open (path, 0, NULL);

  if (dir != NULL)
  {
    const gchar *name;

    while ((name = g_dir_read_name (dir)) != NULL)
    {
      gchar *child = g_build_filename (path, name, NULL);
      if (g_file_test (child, G_FILE_TEST_IS_DIR) &&
          !g_file_test (child, G_FILE_TEST_IS_SYMLINK))
        remove_tree (child);
      else
        g_unlink (child);
      g_free (child);
    }
    g_dir_close (dir);
  }

  g_rmdir (path);
}

static void
assert_active_engines (GSettings   *general,
                       const gchar *expected)
{
  g_auto(GStrv)     engine_ids = g_settings_get_strv (general, "hidden-active-engines");
  g_autofree gchar *text       = g_strjoinv (",", engine_ids);

  g_assert_cmpstr (text, ==, expected);
}

static gint
run_gsettings_child_mode (const gchar *mode)
{
  GSettings        *general;
  GSettings        *engines;
  GSettings        *engine;
  g_autofree gchar *default_id = NULL;

  if (g_strcmp0 (mode, "dirs-absent") == 0)
  {
    g_assert_false (nimfx_settings_default_dirs_have_schema ("org.nimfx"));
    return 0;
  }

  if (g_strcmp0 (mode, "dirs-present") == 0)
  {
    g_assert_true (nimfx_settings_default_dirs_have_schema ("org.nimfx"));
    return 0;
  }

  if (g_strcmp0 (mode, "engines") == 0)
  {
    const gchar *const    names[] = { "Breton", "Tamil", "Zulu" };
    g_autoptr(GPtrArray)  list    = nimfx_settings_list_engines ();

    g_assert_cmpuint (list->len, ==, G_N_ELEMENTS (names));
    for (guint i = 0; i < list->len; i++)
    {
      NimfxSettingsEngine *item = g_ptr_array_index (list, i);

      g_assert_cmpstr (item->name, ==, names[i]);
      g_assert_true (nimfx_settings_engine_has_switch (item) ==
                     g_str_equal (item->id, "test-engine"));
    }
    return 0;
  }

  general = nimfx_settings_open ("org.nimfx");
  engines = nimfx_settings_open ("org.nimfx.engines");
  engine  = nimfx_settings_open ("org.nimfx.engines.test-engine");
  g_assert_nonnull (general);
  g_assert_nonnull (engines);
  g_assert_nonnull (engine);
  g_assert_null (nimfx_settings_open ("org.nimfx.other"));

  /* The second call changes nothing. */
  for (gint i = 0; i < 2; i++)
  {
    nimfx_settings_set_engine_active ("test-engine", TRUE);
    g_assert_true (g_settings_get_boolean (engine, "active-engine"));
    assert_active_engines (general, "test-engine");
  }

  g_settings_set_string (engines, "default-engine", "test-engine");
  nimfx_settings_set_engine_active ("test-engine", FALSE);
  g_assert_false (g_settings_get_boolean (engine, "active-engine"));
  assert_active_engines (general, "");

  /* A language that is off cannot be the default. */
  default_id = g_settings_get_string (engines, "default-engine");
  g_assert_cmpstr (default_id, ==, "nimfx-system-keyboard");

  g_object_unref (engine);
  g_object_unref (engines);
  g_object_unref (general);
  return 0;
}

static void
run_child_with_env (const gchar *mode, gchar **envp)
{
  gchar   *argv[4];
  gchar   *stderr_buf = NULL;
  gint     wait_status = 0;
  GError  *error = NULL;
  gboolean ok;

  argv[0] = self_exe;
  argv[1] = (gchar *) "--child";
  argv[2] = (gchar *) mode;
  argv[3] = NULL;

  ok = g_spawn_sync (NULL, argv, envp, G_SPAWN_DEFAULT, NULL, NULL,
                       NULL, &stderr_buf, &wait_status, &error);
  if (!ok || !check_wait_status (wait_status, &error))
  {
    g_test_message ("child mode '%s' failed: %s\nstderr: %s",
                    mode, error ? error->message : "unknown",
                    stderr_buf ? stderr_buf : "");
    g_assert_not_reached ();
  }

  g_clear_error (&error);
  g_free (stderr_buf);
}

static void
test_set_engine_active_sync (void)
{
  gchar  *compiler;
  gchar  *tmp_root;
  gchar  *schema_dir;
  gchar  *other_dir;
  gchar  *empty_dir;
  gchar **envp;
  GError *error = NULL;

  compiler = g_find_program_in_path ("glib-compile-schemas");
  if (compiler == NULL)
  {
    g_test_skip ("glib-compile-schemas not found");
    return;
  }
  g_free (compiler);

  tmp_root = g_dir_make_tmp ("nimfx-settings-test-XXXXXX", &error);
  g_assert_no_error (error);
  schema_dir = g_build_filename (tmp_root, "glib-2.0", "schemas", NULL);
  empty_dir = g_build_filename (tmp_root, "empty", NULL);
  g_assert_cmpint (g_mkdir_with_parents (empty_dir, 0700), ==, 0);
  g_assert_true (compile_test_schemas (schema_dir, &error));
  g_assert_no_error (error);

  /* Test direct schema dir with memory backend. */
  envp = g_get_environ ();
  envp = g_environ_setenv (envp, "GSETTINGS_BACKEND", "memory", TRUE);
  envp = g_environ_setenv (envp, "GSETTINGS_SCHEMA_DIR", schema_dir, TRUE);
  run_child_with_env ("sync", envp);
  run_child_with_env ("engines", envp);
  g_strfreev (envp);

  /* The user has installed the schemas, and GSETTINGS_SCHEMA_DIR has only other ones. */
  other_dir = g_build_filename (tmp_root, "other", NULL);
  g_assert_true (compile_schemas (other_dir, "<schemalist><schema id='org.other' path='/org/other/'>"
                                             "</schema></schemalist>", &error));
  g_assert_no_error (error);
  envp = g_get_environ ();
  envp = g_environ_setenv (envp, "GSETTINGS_BACKEND", "memory", TRUE);
  envp = g_environ_setenv (envp, "GSETTINGS_SCHEMA_DIR", other_dir, TRUE);
  envp = g_environ_setenv (envp, "XDG_DATA_HOME", tmp_root, TRUE);
  envp = g_environ_setenv (envp, "XDG_DATA_DIRS", empty_dir, TRUE);
  run_child_with_env ("sync", envp);
  g_strfreev (envp);

  /* Test XDG_DATA_DIRS fallback without GSETTINGS_SCHEMA_DIR. */
  envp = g_get_environ ();
  envp = g_environ_unsetenv (envp, "GSETTINGS_SCHEMA_DIR");
  envp = g_environ_setenv (envp, "GSETTINGS_BACKEND", "memory", TRUE);
  envp = g_environ_setenv (envp, "XDG_DATA_HOME", empty_dir, TRUE);
  envp = g_environ_setenv (envp, "XDG_DATA_DIRS", tmp_root, TRUE);
  run_child_with_env ("sync", envp);
  run_child_with_env ("dirs-present", envp);
  g_strfreev (envp);

  /* Test default dir probe reports absent when XDG dirs contain no org.nimfx. */
  envp = g_get_environ ();
  envp = g_environ_unsetenv (envp, "GSETTINGS_SCHEMA_DIR");
  envp = g_environ_setenv (envp, "XDG_DATA_HOME", empty_dir, TRUE);
  envp = g_environ_setenv (envp, "XDG_DATA_DIRS", empty_dir, TRUE);
  run_child_with_env ("dirs-absent", envp);
  g_strfreev (envp);

  remove_tree (tmp_root);
  g_free (empty_dir);
  g_free (other_dir);
  g_free (schema_dir);
  g_free (tmp_root);
}

static void
test_group_title_markup (void)
{
  gchar *markup = nimfx_settings_format_group_title_markup ("A & B <C>");

  g_assert_cmpstr (markup, ==,
                   "<span weight=\"bold\" size=\"large\">A &amp; B &lt;C&gt;</span>");
  g_free (markup);
}

static gchar *
write_executable (const gchar *dir, const gchar *name, const gchar *body)
{
  gchar  *path = g_build_filename (dir, name, NULL);
  GError *error = NULL;

  g_assert_true (g_file_set_contents (path, body, -1, &error));
  g_assert_no_error (error);
  g_assert_cmpint (g_chmod (path, 0755), ==, 0);
  return path;
}

static void
copy_wrapper (const gchar *src, const gchar *dst_dir, gchar **out_path)
{
  gchar  *contents = NULL;
  gsize   len = 0;
  gchar  *dst = g_build_filename (dst_dir, "nimfx-settings-wrapper", NULL);
  GError *error = NULL;

  g_assert_true (g_file_get_contents (src, &contents, &len, &error));
  g_assert_no_error (error);
  g_assert_true (g_file_set_contents (dst, contents, len, &error));
  g_assert_no_error (error);
  g_assert_cmpint (g_chmod (dst, 0755), ==, 0);
  g_free (contents);
  *out_path = dst;
}

static guint
count_lines (const gchar *path)
{
  gchar  *contents = NULL;
  gchar **lines;
  guint   count = 0;

  if (!g_file_get_contents (path, &contents, NULL, NULL))
    return 0;

  lines = g_strsplit (contents, "\n", -1);
  for (gint i = 0; lines[i] != NULL; i++)
    if (lines[i][0] != '\0')
      count++;

  g_strfreev (lines);
  g_free (contents);
  return count;
}

static void
test_wrapper (void)
{
  const gchar *wrapper_src = g_getenv ("NIMFX_SETTINGS_WRAPPER");
  gchar       *tmp_root;
  gchar       *wrapper_dir;
  gchar       *sibling_dir;
  gchar       *evil_cwd;
  gchar       *fake_bin;
  gchar       *wrapper_copy;
  gchar       *sibling_wrapper;
  gchar       *evil_marker;
  gchar       *path_marker;
  gchar       *sibling_marker;
  gchar       *sig_log;
  gchar       *cli_log;
  gchar       *script;
  gchar       *path_env;
  gchar      **envp;
  gchar       *argv[3];
  gchar       *stderr_buf = NULL;
  gint         wait_status = 0;
  GError      *error = NULL;

  if (wrapper_src == NULL)
    wrapper_src = "nimfx-settings-wrapper";
  if (!g_file_test (wrapper_src, G_FILE_TEST_EXISTS))
  {
    g_test_skip ("nimfx-settings-wrapper not found (set NIMFX_SETTINGS_WRAPPER)");
    return;
  }

  tmp_root = g_dir_make_tmp ("nimfx-wrapper-test-XXXXXX", &error);
  g_assert_no_error (error);
  wrapper_dir = g_build_filename (tmp_root, "wrapper", NULL);
  sibling_dir = g_build_filename (tmp_root, "sibling", NULL);
  evil_cwd = g_build_filename (tmp_root, "evil", NULL);
  fake_bin = g_build_filename (tmp_root, "bin", NULL);
  g_assert_cmpint (g_mkdir_with_parents (wrapper_dir, 0700), ==, 0);
  g_assert_cmpint (g_mkdir_with_parents (sibling_dir, 0700), ==, 0);
  g_assert_cmpint (g_mkdir_with_parents (evil_cwd, 0700), ==, 0);
  g_assert_cmpint (g_mkdir_with_parents (fake_bin, 0700), ==, 0);

  copy_wrapper (wrapper_src, wrapper_dir, &wrapper_copy);
  copy_wrapper (wrapper_src, sibling_dir, &sibling_wrapper);

  evil_marker = g_build_filename (tmp_root, "evil-ran", NULL);
  path_marker = g_build_filename (tmp_root, "path-ran", NULL);
  sibling_marker = g_build_filename (tmp_root, "sibling-ran", NULL);
  sig_log = g_build_filename (tmp_root, "sig-log", NULL);
  cli_log = g_build_filename (tmp_root, "cli-log", NULL);

  script = g_strdup_printf ("#!/bin/sh\ntouch '%s'\nexit 0\n", evil_marker);
  g_free (write_executable (evil_cwd, "nimfx-settings", script));
  g_free (script);

  script = g_strdup_printf ("#!/bin/sh\ntouch '%s'\nexit 0\n", path_marker);
  g_free (write_executable (fake_bin, "nimfx-settings", script));
  g_free (script);

  path_env = g_strdup_printf ("%s:/usr/bin:/bin", fake_bin);
  envp = g_get_environ ();
  envp = g_environ_setenv (envp, "PATH", path_env, TRUE);

  /* Case 1: must NOT execute ./nimfx-settings from CWD. */
  argv[0] = wrapper_copy;
  argv[1] = NULL;
  g_assert_true (g_spawn_sync (evil_cwd, argv, envp, G_SPAWN_DEFAULT, NULL, NULL,
                               NULL, &stderr_buf, &wait_status, &error));
  g_assert_no_error (error);
  g_assert_true (check_wait_status (wait_status, &error));
  g_assert_false (g_file_test (evil_marker, G_FILE_TEST_EXISTS));
  g_assert_true (g_file_test (path_marker, G_FILE_TEST_EXISTS));
  g_clear_pointer (&stderr_buf, g_free);

  /* Case 2: prefers sibling executable over PATH. */
  g_unlink (path_marker);
  script = g_strdup_printf ("#!/bin/sh\ntouch '%s'\nexit 0\n", sibling_marker);
  g_free (write_executable (sibling_dir, "nimfx-settings", script));
  g_free (script);

  argv[0] = sibling_wrapper;
  argv[1] = NULL;
  g_assert_true (g_spawn_sync (evil_cwd, argv, envp, G_SPAWN_DEFAULT, NULL, NULL,
                               NULL, &stderr_buf, &wait_status, &error));
  g_assert_no_error (error);
  g_assert_true (check_wait_status (wait_status, &error));
  g_assert_true (g_file_test (sibling_marker, G_FILE_TEST_EXISTS));
  g_assert_false (g_file_test (path_marker, G_FILE_TEST_EXISTS));
  g_assert_false (g_file_test (evil_marker, G_FILE_TEST_EXISTS));
  g_clear_pointer (&stderr_buf, g_free);

  /* Case 3: does NOT retry on signal exit status 143 (SIGTERM). */
  script = g_strdup_printf ("#!/bin/sh\necho run >> '%s'\nexit 143\n", sig_log);
  g_free (write_executable (sibling_dir, "nimfx-settings", script));
  g_free (script);

  argv[0] = sibling_wrapper;
  argv[1] = NULL;
  g_assert_true (g_spawn_sync (evil_cwd, argv, envp, G_SPAWN_DEFAULT, NULL, NULL,
                               NULL, &stderr_buf, &wait_status, &error));
  g_assert_no_error (error);
  g_assert_true (WIFEXITED (wait_status));
  g_assert_cmpint (WEXITSTATUS (wait_status), ==, 143);
  g_assert_cmpuint (count_lines (sig_log), ==, 1);
  g_clear_pointer (&stderr_buf, g_free);

  /* Case 4: does NOT retry on CLI usage error and preserves stderr. */
  script = g_strdup_printf (
    "#!/bin/sh\necho run >> '%s'\necho 'Unknown option --bogus' >&2\nexit 1\n",
    cli_log);
  g_free (write_executable (sibling_dir, "nimfx-settings", script));
  g_free (script);

  argv[0] = sibling_wrapper;
  argv[1] = (gchar *) "--bogus";
  argv[2] = NULL;
  g_assert_true (g_spawn_sync (evil_cwd, argv, envp, G_SPAWN_DEFAULT, NULL, NULL,
                               NULL, &stderr_buf, &wait_status, &error));
  g_assert_no_error (error);
  g_assert_true (WIFEXITED (wait_status));
  g_assert_cmpint (WEXITSTATUS (wait_status), ==, 1);
  g_assert_cmpuint (count_lines (cli_log), ==, 1);
  g_assert_nonnull (stderr_buf);
  g_assert_nonnull (strstr (stderr_buf, "Unknown option --bogus"));
  g_clear_pointer (&stderr_buf, g_free);

  g_strfreev (envp);
  g_free (path_env);
  g_free (cli_log);
  g_free (sig_log);
  g_free (sibling_marker);
  g_free (path_marker);
  g_free (evil_marker);
  g_free (sibling_wrapper);
  g_free (wrapper_copy);
  g_free (fake_bin);
  g_free (evil_cwd);
  g_free (sibling_dir);
  g_free (wrapper_dir);
  remove_tree (tmp_root);
  g_free (tmp_root);
}

static void
test_xkb_join_options (void)
{
  const gchar *const empty_opts[] = { NULL };
  const gchar *const blank_opts[] = { "", "", NULL };
  const gchar *const mixed_opts[] = { "ctrl:nocaps", "", "korean:ralt_hangul", NULL };
  gchar *joined;

  joined = nimfx_xkb_join_options (NULL);
  g_assert_cmpstr (joined, ==, "");
  g_free (joined);

  joined = nimfx_xkb_join_options (empty_opts);
  g_assert_cmpstr (joined, ==, "");
  g_free (joined);

  joined = nimfx_xkb_join_options (blank_opts);
  g_assert_cmpstr (joined, ==, "");
  g_free (joined);

  joined = nimfx_xkb_join_options (mixed_opts);
  g_assert_cmpstr (joined, ==, "ctrl:nocaps,korean:ralt_hangul");
  g_free (joined);
}

static void
test_xkb_label (void)
{
  const gchar *po =
    "msgid \"\"\n"
    "msgstr \"Content-Type: text/plain; charset=UTF-8\\n\"\n"
    "msgid \"Ctrl position\"\n"
    "msgstr \"Ctrl 위치\"\n";

  g_assert_cmpstr (nimfx_settings_xkb_label (NULL, "ctrl"), ==, "ctrl");
  g_assert_cmpstr (nimfx_settings_xkb_label ("", "ctrl"), ==, "ctrl");
  g_assert_cmpstr (nimfx_settings_xkb_label ("Unknown group", "ctrl"), ==, "Unknown group");

  /* gettext ignores LANGUAGE in the C locales. */
  if (setlocale (LC_ALL, "ko_KR.UTF-8") == NULL &&
      setlocale (LC_ALL, "en_US.UTF-8") == NULL)
  {
    g_test_skip ("needs the ko_KR.UTF-8 or en_US.UTF-8 locale");
    return;
  }

  gchar *dir = g_dir_make_tmp ("nimfx-xkb-label-XXXXXX", NULL);
  gchar *messages = g_build_filename (dir, "ko", "LC_MESSAGES", NULL);
  gchar *po_path = g_build_filename (dir, "ko.po", NULL);
  gchar *mo_path = g_build_filename (messages, NIMFX_SETTINGS_XKB_DOMAIN ".mo", NULL);
  gchar *argv[] = { "msgfmt", "-o", mo_path, po_path, NULL };
  gint   status = 0;

  g_assert_cmpint (g_mkdir_with_parents (messages, 0700), ==, 0);
  g_assert_true (g_file_set_contents (po_path, po, -1, NULL));
  g_assert_true (g_spawn_sync (NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL,
                               NULL, NULL, NULL, &status, NULL));
  g_assert_true (check_wait_status (status, NULL));

  g_setenv ("LANGUAGE", "ko", TRUE);
  bindtextdomain (NIMFX_SETTINGS_XKB_DOMAIN, dir);
  bind_textdomain_codeset (NIMFX_SETTINGS_XKB_DOMAIN, "UTF-8");
  g_assert_cmpstr (nimfx_settings_xkb_label ("Ctrl position", "ctrl"), ==, "Ctrl 위치");
  g_unsetenv ("LANGUAGE");
  setlocale (LC_ALL, "C");

  g_unlink (mo_path);
  g_unlink (po_path);
  g_rmdir (messages);
  gchar *language = g_build_filename (dir, "ko", NULL);
  g_rmdir (language);
  g_rmdir (dir);
  g_free (language);
  g_free (mo_path);
  g_free (po_path);
  g_free (messages);
  g_free (dir);
}

static void
test_key_label (void)
{
  const struct { const gchar *value; const gchar *label; } keys[] = {
    { "Hangul",                 "Hangul"         },
    { "<Control> space",        "Ctrl+Space"     },
    { "<Control> <Mod1> space", "Ctrl+Alt+Space" },
    { "<Mod4> space",           "Super+Space"    },
    { "",                       ""               }
  };

  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
  {
    g_autofree gchar *label = nimfx_settings_get_key_label (keys[i].value);

    g_assert_cmpstr (label, ==, keys[i].label);
  }

  g_autofree gchar *null_label = nimfx_settings_key_label (NULL, "fallback");
  g_assert_cmpstr (null_label, ==, "fallback");

  NimfxKey zero = { NIMFX_CONTROL_MASK, 0 };
  g_autofree gchar *zero_label = nimfx_settings_key_label (&zero, "raw");
  g_assert_cmpstr (zero_label, ==, "raw");

  NimfxKey locked_hangul = { NIMFX_LOCK_MASK | NIMFX_MOD2_MASK, GDK_KEY_Hangul };
  g_autofree gchar *hangul_label = nimfx_settings_key_label (&locked_hangul, "raw");
  g_assert_cmpstr (hangul_label, ==, "Hangul");

  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*NotAValidKey*");
  g_autofree gchar *invalid_label = nimfx_settings_get_key_label ("NotAValidKey");
  g_test_assert_expected_messages ();
  g_assert_cmpstr (invalid_label, ==, "NotAValidKey");
}

static void
test_headless_help (void)
{
  const gchar      *bin        = g_getenv ("NIMFX_SETTINGS_BIN");
  g_autofree gchar *stdout_buf = NULL;
  g_autofree gchar *stderr_buf = NULL;
  gint              status     = 0;
  g_autoptr(GError) error      = NULL;
  gchar           **envp;

  if (bin == NULL)
    bin = "./nimfx-settings";
  if (!g_file_test (bin, G_FILE_TEST_IS_EXECUTABLE))
  {
    g_test_skip ("nimfx-settings binary not found");
    return;
  }

  envp = g_get_environ ();
  envp = g_environ_unsetenv (envp, "DISPLAY");
  envp = g_environ_unsetenv (envp, "WAYLAND_DISPLAY");
  envp = g_environ_unsetenv (envp, "DBUS_SESSION_BUS_ADDRESS");

  gchar *argv[] = { (gchar *) bin, (gchar *) "--help", NULL };
  g_assert_true (g_spawn_sync (NULL, argv, envp, G_SPAWN_DEFAULT, NULL, NULL,
                               &stdout_buf, &stderr_buf, &status, &error));
  g_strfreev (envp);
  g_assert_no_error (error);
  g_assert_true (WIFEXITED (status));
  g_assert_cmpint (WEXITSTATUS (status), ==, 0);
  g_assert_nonnull (strstr (stdout_buf, "Usage:"));
  g_assert_null (strstr (stderr_buf, "cannot open display"));
  g_assert_null (strstr (stderr_buf, "Gtk-WARNING"));
}

static void
test_gdk_backend_env (void)
{
  if (g_test_subprocess ())
  {
    g_setenv ("DISPLAY", ":0", TRUE);
    g_unsetenv ("WAYLAND_DISPLAY");
    g_unsetenv ("GDK_BACKEND");
    nimfx_settings_configure_gdk_backend ();
    g_assert_cmpstr (g_getenv ("GDK_BACKEND"), ==, "x11");

    g_setenv ("GDK_BACKEND", "wayland", TRUE);
    nimfx_settings_configure_gdk_backend ();
    g_assert_cmpstr (g_getenv ("GDK_BACKEND"), ==, "wayland");

    g_setenv ("WAYLAND_DISPLAY", "wayland-0", TRUE);
    g_unsetenv ("GDK_BACKEND");
    nimfx_settings_configure_gdk_backend ();
    g_assert_null (g_getenv ("GDK_BACKEND"));
    return;
  }

  g_test_trap_subprocess (NULL, 0, 0);
  g_test_trap_assert_passed ();
}

int
main (int argc, char **argv)
{
  self_exe = argv[0];

  if (argc == 3 && g_strcmp0 (argv[1], "--child") == 0)
    return run_gsettings_child_mode (argv[2]);

  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

  g_test_add_func ("/nimfx-settings/strv-set", test_strv_set);
  g_test_add_func ("/nimfx-settings/set-engine-active-sync", test_set_engine_active_sync);
  g_test_add_func ("/nimfx-settings/group-title-markup", test_group_title_markup);
  g_test_add_func ("/nimfx-settings/wrapper", test_wrapper);
  g_test_add_func ("/nimfx-settings/xkb-join-options", test_xkb_join_options);
  g_test_add_func ("/nimfx-settings/xkb-label", test_xkb_label);
  g_test_add_func ("/nimfx-settings/key-label", test_key_label);
  g_test_add_func ("/nimfx-settings/headless-help", test_headless_help);
  g_test_add_func ("/nimfx-settings/gdk-backend-env", test_gdk_backend_env);

  return g_test_run ();
}

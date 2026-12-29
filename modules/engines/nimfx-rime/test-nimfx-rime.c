/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nimfx-rime.c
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
#include <gio/gio.h>
#include "nimfx-test-ic.h"
/* For on_notification (), which librime calls from its threads. */
#include "nimfx-rime.c"

#define ENGINE_ID "nimfx-rime"

static GSettings *settings;

static NimfxTestIC *
program_new (void)
{
  return nimfx_test_ic_new (module_get_type (), ENGINE_ID);
}

static NimfxCandidates *
get_candidates (NimfxTestIC *program)
{
  return nimfx_service_ic_get_candidates (NIMFX_SERVICE_IC (program));
}

static RimeSessionId
get_session (NimfxTestIC *program)
{
  return NIMFX_RIME (nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (program)))->session_id;
}

static void
run_main_loop (void)
{
  while (g_main_context_iteration (NULL, FALSE))
    ;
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
      g_autofree gchar *child = g_build_filename (path, name, NULL);
      if (g_file_test (child, G_FILE_TEST_IS_DIR) &&
          !g_file_test (child, G_FILE_TEST_IS_SYMLINK))
        remove_tree (child);
      else
        g_unlink (child);
    }

    g_dir_close (dir);
  }

  g_rmdir (path);
}

/* After the installation, Rime needs some seconds for its dictionaries. A program
 * that starts before that must get Chinese afterwards. This test comes first. */
static void
test_first_start (void)
{
  NimfxTestIC *program = program_new ();

  g_assert_false (nimfx_test_ic_press (program, 'n', 0));
  shared.api->join_maintenance_thread ();
  g_assert_true (nimfx_test_ic_press (program, 'n', 0));
  nimfx_test_ic_reset (program);

  nimfx_test_ic_free (program);
}

static void
test_compose (void)
{
  NimfxTestIC    *program = program_new ();
  NimfxServiceIC *ic      = NIMFX_SERVICE_IC (program);
  gint            cursor_pos;

  nimfx_test_ic_type (program, "nihao");
  g_assert_cmpstr (program->preedit, ==, "你好");
  g_assert_cmpint (program->cursor_pos, ==, 2);
  g_assert_cmpuint (program->attrs[0]->end_index, ==, 2);
  g_assert_cmpuint (nimfx_candidates_get_length (get_candidates (program)), >, 1);
  g_assert_cmpint (nimfx_candidates_get_selected (get_candidates (program)), ==, 0);

  nimfx_service_ic_set_use_preedit (ic, FALSE);
  g_assert_cmpstr (nimfx_service_ic_get_popup_text (ic, &cursor_pos), ==, "ni hao");
  g_assert_cmpint (cursor_pos, ==, 6);
  nimfx_service_ic_set_use_preedit (ic, TRUE);

  g_string_truncate (program->log, 0);
  g_assert_true (nimfx_test_ic_press (program, ' ', 0));
  nimfx_test_ic_assert_log (program, "commit(你好) preedit(,0) end");
  g_assert_cmpuint (nimfx_candidates_get_length (get_candidates (program)), ==, 0);

  nimfx_test_ic_free (program);
}

static void
test_programs_are_independent (void)
{
  NimfxTestIC *one = program_new ();
  NimfxTestIC *two = program_new ();

  nimfx_test_ic_type (one, "ni");
  nimfx_test_ic_type (two, "hao");
  nimfx_test_ic_reset (two);
  nimfx_test_ic_type (one, "hao ");
  g_assert_cmpstr (one->text->str, ==, "你好");
  g_assert_cmpstr (two->text->str, ==, "");

  nimfx_test_ic_free (two);
  nimfx_test_ic_type (one, "hao ");
  g_assert_cmpstr (one->text->str, ==, "你好好");

  nimfx_test_ic_free (one);
}

static void
test_candidates (void)
{
  NimfxTestIC     *program    = program_new ();
  NimfxServiceIC  *ic         = NIMFX_SERVICE_IC (program);
  NimfxCandidates *candidates = get_candidates (program);

  nimfx_service_ic_go_to_page (ic, 3);
  nimfx_service_ic_select_candidate (ic, 0);
  nimfx_test_ic_assert_log (program, "");

  nimfx_test_ic_type (program, "shi");
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 1);
  g_assert_cmpuint (nimfx_candidates_get_n_pages (candidates), ==, 2);

  /* Rime shows only whether there is another page. */
  nimfx_service_ic_go_to_page (ic, 999);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 2);
  g_assert_cmpuint (nimfx_candidates_get_n_pages (candidates), ==, 3);
  nimfx_service_ic_go_to_page (ic, 3);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 3);
  nimfx_service_ic_go_to_page (ic, 0);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 1);

  nimfx_service_ic_go_to_page (ic, 2);

  g_autofree gchar *second = g_strdup (nimfx_candidates_get_text (candidates, 1));

  nimfx_service_ic_select_candidate (ic, 99);
  g_assert_cmpstr (program->text->str, ==, "");
  nimfx_service_ic_select_candidate (ic, 1);
  g_assert_cmpstr (program->text->str, ==, second);
  g_assert_cmpstr (program->preedit, ==, "");
  g_assert_cmpuint (nimfx_candidates_get_length (candidates), ==, 0);

  nimfx_test_ic_free (program);
}

static void
test_escape_and_reset (void)
{
  NimfxTestIC *program = program_new ();

  for (gint i = 0; i < 2; i++)
  {
    nimfx_test_ic_type (program, "ni");
    g_string_truncate (program->log, 0);
    if (i == 0)
      nimfx_test_ic_reset (program);
    else
      g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Escape, 0));
    nimfx_test_ic_assert_log (program, "preedit(,0) end");
    g_assert_cmpuint (nimfx_candidates_get_length (get_candidates (program)), ==, 0);
  }

  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Escape, 0));

  /* A shortcut with this key is for the program. */
  nimfx_test_ic_type (program, "ni");
  g_string_truncate (program->log, 0);
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Escape, NIMFX_CONTROL_MASK));
  nimfx_test_ic_assert_log (program, "");

  nimfx_test_ic_free (program);
}

/* The program needs the keys that Rime does not use. */
static void
test_unused_keys (void)
{
  NimfxTestIC *program = program_new ();

  for (shared.is_wayland = FALSE; shared.is_wayland <= TRUE; shared.is_wayland++)
  {
    nimfx_test_ic_type (program, "ni");
    g_assert_false (nimfx_test_ic_press (program, 'c', NIMFX_CONTROL_MASK));
    /* The text would change under the composition. */
    g_assert_cmpint (nimfx_test_ic_press (program, NIMFX_KEY_F9, 0), ==, shared.is_wayland);
    /* Bare modifiers and XF86 media keys must never be swallowed on Wayland. */
    g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Control_L, 0));
    g_assert_false (nimfx_test_ic_press (program, 0x1008ff13, 0));
    /* Super (Mod4) shortcuts must pass through rather than being typed into Rime. */
    g_assert_false (nimfx_test_ic_press (program, 'a', NIMFX_MOD4_MASK));
    g_assert_false (nimfx_test_ic_press (program, '1', NIMFX_MOD4_MASK));
    nimfx_test_ic_reset (program);

    /* Num Lock (Mod2) must not disable Rime key bindings. */
    nimfx_test_ic_type (program, "shi");
    g_assert_cmpuint (nimfx_candidates_get_page (get_candidates (program)), ==, 1);
    g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Page_Down, NIMFX_MOD2_MASK));
    g_assert_cmpuint (nimfx_candidates_get_page (get_candidates (program)), ==, 2);
    g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Escape, NIMFX_MOD2_MASK));
    g_assert_cmpstr (program->preedit, ==, "");

    /* F4 switcher followed by Escape closes the switcher without clearing composition. */
    nimfx_test_ic_type (program, "ni");
    if (nimfx_test_ic_press (program, NIMFX_KEY_F4, NIMFX_MOD2_MASK))
    {
      g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Escape, 0));
      g_assert_cmpstr (program->preedit, ==, "你");
    }
    nimfx_test_ic_reset (program);

    shared.api->set_option (get_session (program), "ascii_mode", True);
    g_assert_false (nimfx_test_ic_press (program, 'a', 0));
    g_assert_false (nimfx_test_ic_press (program, '1', 0));
    g_assert_false (nimfx_test_ic_press (program, ' ', 0));
    shared.api->set_option (get_session (program), "ascii_mode", False);
  }

  shared.is_wayland = FALSE;
  nimfx_test_ic_free (program);
}

static gpointer
notify (gpointer value)
{
  on_notification (NULL, 0, "option", value);

  return NULL;
}

/* The menu of Rime changes the option in one session only. */
static void
test_simplification (void)
{
  NimfxTestIC *one = program_new ();
  NimfxTestIC *two = program_new ();

  nimfx_test_ic_type (one, "xue");
  g_assert_cmpstr (one->preedit, ==, "学");
  nimfx_test_ic_reset (one);
  nimfx_test_ic_type (two, "x");
  nimfx_test_ic_reset (two);

  shared.api->set_option (get_session (two), SIMPLIFICATION, False);
  run_main_loop ();
  g_assert_false (g_settings_get_boolean (settings, SIMPLIFICATION));
  g_assert_cmpstr (nimfx_engine_get_icon_name (nimfx_service_ic_get_engine (
                     NIMFX_SERVICE_IC (one))), ==, "nimfx-rime-traditional");
  nimfx_test_ic_type (one, "xue");
  g_assert_cmpstr (one->preedit, ==, "學");
  nimfx_test_ic_reset (one);

  /* A new session has the option too. */
  NimfxTestIC *three = program_new ();

  nimfx_test_ic_type (three, "xue");
  run_main_loop ();
  g_assert_cmpstr (three->preedit, ==, "學");
  g_assert_false (g_settings_get_boolean (settings, SIMPLIFICATION));
  nimfx_test_ic_free (three);

  /* A program can end while its session still notifies. */
  g_settings_set_boolean (settings, SIMPLIFICATION, TRUE);
  nimfx_test_ic_free (two);
  run_main_loop ();
  g_assert_true (g_settings_get_boolean (settings, SIMPLIFICATION));
  nimfx_test_ic_type (one, "xue");
  g_assert_cmpstr (one->preedit, ==, "学");
  nimfx_test_ic_free (one);
}

static gpointer
notify_until_stopped (gpointer data)
{
  while (!g_atomic_int_get ((gint *) data))
  {
    notify ("simplification");
    notify ("!simplification");
    g_usleep (100);
  }

  return NULL;
}

static void
test_notifications_from_threads (void)
{
  gint stop = 0;

  g_thread_join (g_thread_new ("notify", notify, "!simplification"));
  g_assert_true (g_settings_get_boolean (settings, SIMPLIFICATION));
  run_main_loop ();
  g_assert_false (g_settings_get_boolean (settings, SIMPLIFICATION));

  GThread *thread = g_thread_new ("notify", notify_until_stopped, &stop);

  for (gint i = 0; i < 20; i++)
  {
    NimfxTestIC *program = program_new ();

    nimfx_test_ic_type (program, "ni");
    nimfx_test_ic_free (program);
    g_main_context_iteration (NULL, FALSE);
  }

  g_atomic_int_set (&stop, 1);
  g_thread_join (thread);
  run_main_loop ();
  g_settings_reset (settings, SIMPLIFICATION);
  run_main_loop ();
}

#ifdef HAVE_RIME_SET_LOG_HANDLER
static void
quiet_rime_log_handler (G_GNUC_UNUSED void        *user_data,
                        G_GNUC_UNUSED RimeLogLevel level,
                        G_GNUC_UNUSED const char  *file,
                        G_GNUC_UNUSED int          line,
                        G_GNUC_UNUSED const char  *message)
{
}
#endif

int
main (int argc, char **argv)
{
  gchar            *schemas       = nimfx_test_use_schemas (SCHEMA_SRCDIR);
  g_autofree gchar *root          = g_dir_make_tmp ("nimfx-test-rime-XXXXXX", NULL);
  g_autofree gchar *user_data_dir = g_build_filename (root, "nimfx", "rime", NULL);
  g_autofree gchar *custom_yaml   = g_build_filename (user_data_dir, "default.custom.yaml", NULL);

  g_test_init (&argc, &argv, NULL);

  if (!g_file_test (SHARED_DATA_DIR "/luna_pinyin.schema.yaml", G_FILE_TEST_EXISTS))
  {
    g_test_message ("The data of Rime is not installed in " SHARED_DATA_DIR);
    nimfx_test_remove_schemas (schemas);
    remove_tree (root);
    return 77;
  }

  g_setenv ("XDG_CONFIG_HOME", root, TRUE);
  g_setenv ("TMPDIR", root, TRUE); /* For the logs of librime */

  /* One schema only, because its dictionaries take time. */
  g_assert_cmpint (g_mkdir_with_parents (user_data_dir, 0700), ==, 0);
  g_assert_true (g_file_set_contents (custom_yaml, "patch:\n"
                                                   "  schema_list:\n"
                                                   "    - schema: luna_pinyin\n", -1, NULL));
#ifdef HAVE_RIME_SET_LOG_HANDLER
  if (RIME_API_AVAILABLE (rime_get_api (), set_log_handler))
    rime_get_api ()->set_log_handler (quiet_rime_log_handler, NULL);
#endif

  settings = g_settings_new ("org.nimfx.engines.nimfx-rime");

  NimfxEngineClass *class =
    g_type_class_ref (nimfx_test_register_engine (module_register_type, module_get_type));

  class->load (settings);
  g_test_add_func ("/rime/first-start", test_first_start);
  g_test_add_func ("/rime/compose", test_compose);
  g_test_add_func ("/rime/programs-are-independent", test_programs_are_independent);
  g_test_add_func ("/rime/candidates", test_candidates);
  g_test_add_func ("/rime/escape-and-reset", test_escape_and_reset);
  g_test_add_func ("/rime/unused-keys", test_unused_keys);
  g_test_add_func ("/rime/simplification", test_simplification);
  g_test_add_func ("/rime/notifications-from-threads", test_notifications_from_threads);

  int status = g_test_run ();

  class->unload ();
  g_type_class_unref (class);
  g_object_unref (settings);
  nimfx_test_remove_schemas (schemas);
  remove_tree (root);

  return status;
}

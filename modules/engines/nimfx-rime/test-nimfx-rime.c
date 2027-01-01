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
  /* A test selected with -p may run without /rime/first-start. */
  shared.api->join_maintenance_thread ();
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
  NimfxTestIC *program = nimfx_test_ic_new (module_get_type (), ENGINE_ID);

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

static void
test_simplification_during_composition (void)
{
  NimfxTestIC *program = program_new ();

  nimfx_test_ic_type (program, "xue");
  g_assert_cmpstr (program->preedit, ==, "学");
  g_settings_set_boolean (settings, SIMPLIFICATION, FALSE);
  run_main_loop ();
  g_assert_cmpstr (program->preedit, ==, "學");
  g_assert_cmpstr (nimfx_candidates_get_text (get_candidates (program), 0), ==, "學");
  g_assert_true (nimfx_test_ic_press (program, ' ', 0));
  g_assert_cmpstr (program->text->str, ==, "學");
  g_settings_reset (settings, SIMPLIFICATION);
  run_main_loop ();

  nimfx_test_ic_free (program);
}

static void
test_reset_during_preedit (void)
{
  NimfxTestIC *program = program_new ();

  nimfx_test_ic_type (program, "xue");
  program->on_next_preedit = nimfx_service_ic_reset;
  g_settings_set_boolean (settings, SIMPLIFICATION, FALSE);
  run_main_loop ();
  g_assert_null (program->on_next_preedit);
  g_assert_cmpstr (program->preedit, ==, "");
  g_assert_cmpuint (nimfx_candidates_get_length (get_candidates (program)), ==, 0);
  g_settings_reset (settings, SIMPLIFICATION);
  run_main_loop ();

  program->on_next_preedit = nimfx_service_ic_reset;
  nimfx_test_ic_type (program, "n");
  g_assert_null (program->on_next_preedit);
  g_assert_cmpstr (program->preedit, ==, "");
  g_assert_cmpuint (nimfx_candidates_get_length (get_candidates (program)), ==, 0);
  nimfx_test_ic_type (program, "nihao ");
  g_assert_cmpstr (program->text->str, ==, "你好");

  nimfx_test_ic_free (program);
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

static RimeApi *orig_rime_api;
static char    *saved_preview;

static Bool
get_context_no_preview (RimeSessionId session_id, RimeContext *context)
{
  Bool ok = orig_rime_api->get_context (session_id, context);
  if (ok)
  {
    saved_preview = context->commit_text_preview;
    context->commit_text_preview = NULL;
  }
  return ok;
}

static Bool
free_context_restore_preview (RimeContext *context)
{
  context->commit_text_preview = saved_preview;
  saved_preview = NULL;
  return orig_rime_api->free_context (context);
}

static void
test_preedit_without_preview (void)
{
  NimfxTestIC *program = program_new ();
  RimeApi mock_api = *shared.api;
  orig_rime_api = shared.api;
  mock_api.get_context = get_context_no_preview;
  mock_api.free_context = free_context_restore_preview;
  shared.api = &mock_api;

  nimfx_test_ic_type (program, "ni");
  g_assert_cmpstr (program->preedit, ==, "ni");
  g_assert_cmpint (program->cursor_pos, ==, 2);

  shared.api = orig_rime_api;
  orig_rime_api = NULL;
  nimfx_test_ic_reset (program);
  nimfx_test_ic_free (program);
}

static void
test_translate_modifiers (void)
{
  NimfxEvent ev = { .key = { NIMFX_EVENT_KEY_PRESS, NIMFX_MOD4_MASK | NIMFX_META_MASK, 'a', 0 } };
  int mask = translate_modifiers (&ev);
  g_assert_true ((mask & NIMFX_SUPER_MASK) != 0);
  g_assert_true ((mask & NIMFX_MOD1_MASK) != 0);
  g_assert_false ((mask & NIMFX_RELEASE_MASK) != 0);

  ev.key.type = NIMFX_EVENT_KEY_RELEASE;
  ev.key.state = NIMFX_HYPER_MASK | NIMFX_SHIFT_MASK;
  mask = translate_modifiers (&ev);
  g_assert_true ((mask & NIMFX_SUPER_MASK) != 0);
  g_assert_true ((mask & NIMFX_SHIFT_MASK) != 0);
  g_assert_true ((mask & NIMFX_RELEASE_MASK) != 0);
}

static void
record_handled (G_GNUC_UNUSED NimfxServiceIC *ic,
                gboolean                      handled,
                gpointer                      user_data)
{
  *(gboolean *) user_data = handled;
}

static void
test_key_release_forwarding (void)
{
  NimfxTestIC *program = program_new ();
  NimfxServiceIC *ic = NIMFX_SERVICE_IC (program);
  NimfxEvent rel = { .key = { NIMFX_EVENT_KEY_RELEASE, 0, 'n', 0 } };
  gboolean handled = TRUE;

  /* Without an active session, release is ignored without creating a session. */
  nimfx_service_ic_filter_event (ic, &rel, record_handled, &handled);
  g_assert_false (handled);
  g_assert_cmpuint (get_session (program), ==, 0);

  nimfx_test_ic_type (program, "ni");
  g_assert_cmpuint (get_session (program), !=, 0);
  nimfx_service_ic_filter_event (ic, &rel, record_handled, &handled);
  nimfx_test_ic_reset (program);
  nimfx_test_ic_free (program);
}

static void
test_modifier_and_media_keys (void)
{
  const guint32 keys[] = {
    NIMFX_KEY_Shift_L, NIMFX_KEY_Shift_R,
    NIMFX_KEY_Control_L, NIMFX_KEY_Control_R,
    NIMFX_KEY_Caps_Lock, NIMFX_KEY_Shift_Lock,
    NIMFX_KEY_Meta_L, NIMFX_KEY_Meta_R,
    NIMFX_KEY_Alt_L, NIMFX_KEY_Alt_R,
    NIMFX_KEY_Super_L, NIMFX_KEY_Super_R,
    NIMFX_KEY_ISO_Level3_Shift, NIMFX_KEY_Scroll_Lock,
    NIMFX_KEY_Print, 0xff7f, 0xffed, 0xffee, 0x1008ff13
  };
  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
    g_assert_true (is_modifier_or_media_key (keys[i]));
  g_assert_false (is_modifier_or_media_key ('a'));
}

static int mock_process_key_calls;
static Bool
mock_process_key_ignore_escape (RimeSessionId id, int keycode, int mask)
{
  mock_process_key_calls++;
  if (keycode == NIMFX_KEY_Escape)
    return False;
  return orig_rime_api->process_key (id, keycode, mask);
}

static void
test_escape_fallback_reset (void)
{
  NimfxTestIC *program = program_new ();
  nimfx_test_ic_type (program, "ni");
  g_assert_cmpstr (program->preedit, ==, "你");

  RimeApi mock_api = *shared.api;
  orig_rime_api = shared.api;
  mock_api.process_key = mock_process_key_ignore_escape;
  shared.api = &mock_api;
  mock_process_key_calls = 0;

  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Escape, 0));
  g_assert_cmpstr (program->preedit, ==, "");
  g_assert_cmpint (mock_process_key_calls, >=, 2);

  shared.api = orig_rime_api;
  orig_rime_api = NULL;
  nimfx_test_ic_free (program);
}

static void
test_go_to_page_api_and_empty_break (void)
{
  NimfxTestIC *program = program_new ();
  NimfxServiceIC *ic = NIMFX_SERVICE_IC (program);
  NimfxCandidates *c = get_candidates (program);

  /* Runtime fallback when change_page == NULL uses Page_Down / Page_Up. */
  nimfx_test_ic_type (program, "shi");
  g_assert_cmpuint (nimfx_candidates_get_page (c), ==, 1);

  RimeApi mock_api = *shared.api;
  orig_rime_api = shared.api;
#ifdef HAVE_RIME_CHANGE_PAGE
  mock_api.change_page = NULL;
#endif
  shared.api = &mock_api;
  nimfx_service_ic_go_to_page (ic, 2);
  g_assert_cmpuint (nimfx_candidates_get_page (c), ==, 2);
  nimfx_service_ic_go_to_page (ic, 1);
  g_assert_cmpuint (nimfx_candidates_get_page (c), ==, 1);
  shared.api = orig_rime_api;
  orig_rime_api = NULL;

  /* Empty candidate list breaks paging loop cleanly. */
  nimfx_test_ic_reset (program);
  nimfx_service_ic_go_to_page (ic, 5);
  g_assert_cmpuint (nimfx_candidates_get_length (c), ==, 0);
  nimfx_test_ic_free (program);
}

static void
test_wayland_env_detection (void)
{
  if (g_test_subprocess ())
  {
    g_unsetenv ("XDG_SESSION_TYPE");
    g_unsetenv ("WAYLAND_DISPLAY");
    g_unsetenv ("NIMFX_WAYLAND_SOCKET");
    g_unsetenv ("WAYLAND_SOCKET");
    g_assert_false (is_wayland_environment ());

    g_setenv ("XDG_SESSION_TYPE", "wayland", TRUE);
    g_assert_true (is_wayland_environment ());
    g_unsetenv ("XDG_SESSION_TYPE");

    g_setenv ("WAYLAND_DISPLAY", "wayland-0", TRUE);
    g_assert_true (is_wayland_environment ());
    g_unsetenv ("WAYLAND_DISPLAY");

    g_setenv ("NIMFX_WAYLAND_SOCKET", "9", TRUE);
    g_assert_true (is_wayland_environment ());
    g_unsetenv ("NIMFX_WAYLAND_SOCKET");

    g_setenv ("WAYLAND_SOCKET", "10", TRUE);
    g_assert_true (is_wayland_environment ());
    g_unsetenv ("WAYLAND_SOCKET");

    g_setenv ("WAYLAND_DISPLAY", "", TRUE);
    g_assert_false (is_wayland_environment ());
    return;
  }

  g_test_trap_subprocess (NULL, 0, 0);
  g_test_trap_assert_passed ();
}

static void
test_deploy_failure_warning (void)
{
  RIME_STRUCT (RimeTraits, traits);
  init_rime_traits (&traits, "/tmp/rime-test");
  g_assert_cmpstr (traits.app_name, ==, "rime.nimfx");
  g_assert_cmpstr (traits.distribution_code_name, ==, "nimfx-rime");

  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*rime.nimfx.WARNING*");
  on_notification (NULL, 0, "deploy", "failure");
  g_test_assert_expected_messages ();
}

static void
test_super_hyper_passthrough (void)
{
  NimfxTestIC *program = program_new ();
  g_assert_false (nimfx_test_ic_press (program, 'a', NIMFX_MOD4_MASK));
  g_assert_false (nimfx_test_ic_press (program, 'a', NIMFX_SUPER_MASK));
  g_assert_false (nimfx_test_ic_press (program, 'a', NIMFX_HYPER_MASK));
  g_assert_cmpstr (program->preedit, ==, "");
  nimfx_test_ic_free (program);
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
  g_test_add_func ("/rime/simplification-during-composition", test_simplification_during_composition);
  g_test_add_func ("/rime/reset-during-preedit", test_reset_during_preedit);
  g_test_add_func ("/rime/notifications-from-threads", test_notifications_from_threads);
  g_test_add_func ("/rime/preedit-without-preview", test_preedit_without_preview);
  g_test_add_func ("/rime/translate-modifiers", test_translate_modifiers);
  g_test_add_func ("/rime/key-release-forwarding", test_key_release_forwarding);
  g_test_add_func ("/rime/modifier-and-media-keys", test_modifier_and_media_keys);
  g_test_add_func ("/rime/escape-fallback-reset", test_escape_fallback_reset);
  g_test_add_func ("/rime/go-to-page-api-and-empty-break", test_go_to_page_api_and_empty_break);
  g_test_add_func ("/rime/wayland-env-detection", test_wayland_env_detection);
  g_test_add_func ("/rime/deploy-failure-warning", test_deploy_failure_warning);
  g_test_add_func ("/rime/super-hyper-passthrough", test_super_hyper_passthrough);

  int status = g_test_run ();

  class->unload ();
  g_type_class_unref (class);
  g_object_unref (settings);
  nimfx_test_remove_schemas (schemas);
  remove_tree (root);

  return status;
}

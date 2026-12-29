/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-gtk4-im.c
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

#include "im-nimfx-gtk4.c"
#include "nimfx-test-server.h"
#include "test-type-module.h"

static GTypeModule *test_module;

/* A text field that uses the input method */
typedef struct
{
  GtkIMContext *context;
  GString      *log;
  /* What it answers when the input method asks for the text */
  gboolean      gives_text;
  const gchar  *text;
  gint          len;
  gint          cursor;
  gint          anchor;
} Field;

static void
on_field_commit (G_GNUC_UNUSED GtkIMContext *context,
                 const gchar                *text,
                 Field                      *field)
{
  g_string_append_printf (field->log, "commit(%s) ", text);
}

static gboolean
on_field_retrieve_surrounding (GtkIMContext *context,
                               Field        *field)
{
  g_string_append (field->log, "retrieve ");
  /* Without the checks of GTK, which do not let wrong values through. */
  nimfx_gtk4_im_context_set_surrounding_with_selection (context, field->text, field->len,
                                                        field->cursor, field->anchor);
  return field->gives_text;
}

static gboolean
on_field_delete_surrounding (G_GNUC_UNUSED GtkIMContext *context,
                             gint                        offset,
                             gint                        n_chars,
                             Field                      *field)
{
  g_string_append_printf (field->log, "delete(%d,%d) ", offset, n_chars);
  return TRUE;
}

static Field *
field_new (void)
{
  Field *field = g_new0 (Field, 1);

  field->context = g_object_new (NIMFX_GTK4_TYPE_IM_CONTEXT, NULL);
  field->log     = g_string_new (NULL);
  field->text    = "";
  g_signal_connect (field->context, "commit", G_CALLBACK (on_field_commit), field);
  g_signal_connect (field->context, "retrieve-surrounding",
                    G_CALLBACK (on_field_retrieve_surrounding), field);
  g_signal_connect (field->context, "delete-surrounding",
                    G_CALLBACK (on_field_delete_surrounding), field);

  return field;
}

static void
field_free (Field *field)
{
  g_object_unref (field->context);
  g_string_free (field->log, TRUE);
  g_free (field);
}

#define assert_seen(field, expected) G_STMT_START { \
  g_assert_cmpstr (g_strchomp ((field)->log->str), ==, expected); \
  g_string_truncate ((field)->log, 0); \
} G_STMT_END

/* GTK has no public function that makes a key event. */
static gboolean
press (Field *field,
       gchar  key)
{
  NimfxEvent event = { .key = { NIMFX_EVENT_KEY_PRESS, 0, key, 0 } };

  return nimfx_im_filter_event (NIMFX_GTK4_IM_CONTEXT (field->context)->im, &event);
}

static void
test_dynamic_type_registration (void)
{
  GType type = NIMFX_GTK4_TYPE_IM_CONTEXT;
  g_assert_true (g_type_is_a (type, GTK_TYPE_IM_CONTEXT));
  g_assert_true (g_type_get_plugin (type) == G_TYPE_PLUGIN (test_module));
}

/* GTK counts bytes and the server counts characters. The server commits the number
 * of characters that it got and the place of the cursor. */
static void
test_surrounding_text (void)
{
  const gchar      *mixed  = "a한😀b";
  TestServer       *server = test_server_start (TEST_SERVER_NORMAL);
  Field            *field  = field_new ();
  g_autofree gchar *text   = NULL;
  gint              cursor = -1;
  gint              anchor = -1;

  gtk_im_context_focus_in (field->context);

  field->gives_text = TRUE;
  field->text       = mixed;
  field->len        = -1;
  field->cursor     = 8;
  field->anchor     = 1;
  g_assert_true (press (field, '?'));
  assert_seen (field, "retrieve commit(4,3)");

  /* GTK itself asks too, for example for its own compose sequences. */
  g_assert_true (gtk_im_context_get_surrounding_with_selection (field->context, &text,
                                                                &cursor, &anchor));
  g_assert_cmpstr (text, ==, mixed);
  g_assert_cmpint (cursor, ==, 8);
  g_assert_cmpint (anchor, ==, 1);
  assert_seen (field, "retrieve");

  /* Only a part of the text, and a cursor outside it */
  field->len    = 4;
  field->cursor = field->anchor = 99;
  press (field, '?');
  assert_seen (field, "retrieve commit(2,2)");

  field->len    = -1;
  field->cursor = field->anchor = -5;
  press (field, '?');
  assert_seen (field, "retrieve commit(4,0)");

  field->text = NULL;
  press (field, '?');
  assert_seen (field, "retrieve commit(none)");

  /* A field that does not support this, or a password */
  field->text       = "";
  field->gives_text = FALSE;
  press (field, '?');
  assert_seen (field, "retrieve commit(none)");

  field_free (field);
  test_server_stop (server);
}

static NimfxStatus
delete_surrounding (G_GNUC_UNUSED guint32 key,
                    GByteArray           *reply)
{
  guint start = nimfx_begin_action (reply, NIMFX_ACTION_DELETE_SURROUNDING);

  nimfx_put_uint32 (reply, -2);
  nimfx_put_uint32 (reply, 1);
  nimfx_end_action (reply, start);
  test_server_put_text (reply, NIMFX_ACTION_COMMIT, "漢");

  return NIMFX_STATUS_HANDLED;
}

static void
test_delete_surrounding (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  Field      *field  = field_new ();

  test_server_answer_key = delete_surrounding;
  gtk_im_context_focus_in (field->context);
  g_assert_true (press (field, '<'));
  assert_seen (field, "delete(-2,1) commit(漢)");
  test_server_answer_key = NULL;

  field_free (field);
  test_server_stop (server);
}

static void
test_null_event_and_no_surface_cursor (void)
{
  TestServer  *server = test_server_start (TEST_SERVER_NORMAL);
  Field       *field  = field_new ();
  GdkRectangle area   = { 12, 34, 2, 16 };

  gtk_im_context_focus_in (field->context);
  g_assert_false (nimfx_gtk4_im_context_filter_keypress (field->context, NULL));
  gtk_im_context_set_cursor_location (field->context, &area);
  gtk_im_context_set_client_widget (field->context, NULL);
  press (field, 'a');
  test_server_assert_requests (server, "hello A.create A.focus-in A.key(a)", TRUE);

  field_free (field);
  test_server_stop (server);
}

static void
test_password_purpose (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  Field      *field  = field_new ();

  /* The purpose of a field counts once the field has the focus. */
  gtk_im_context_focus_in (field->context);
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);
  gtk_im_context_focus_out (field->context);
  g_object_set (field->context, "input-purpose", GTK_INPUT_PURPOSE_PASSWORD, NULL);
  gtk_im_context_focus_in (field->context);
  test_server_assert_requests (server, "A.focus-out A.password(1) A.focus-in", FALSE);

  g_object_set (field->context, "input-purpose", GTK_INPUT_PURPOSE_FREE_FORM, NULL);
  g_object_set (field->context, "input-purpose", GTK_INPUT_PURPOSE_PIN, NULL);
  test_server_assert_requests (server, "A.password(0) A.password(1)", FALSE);

  field_free (field);
  test_server_stop (server);
}

static void
test_beep_headless (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  Field      *field  = field_new ();

  on_beep (NIMFX_GTK4_IM_CONTEXT (field->context)->im, NIMFX_GTK4_IM_CONTEXT (field->context));
  g_object_run_dispose (G_OBJECT (field->context));
  on_beep (NULL, NIMFX_GTK4_IM_CONTEXT (field->context));

  field_free (field);
  test_server_stop (server);
}

static void
test_password_purpose_dispose_and_drop (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  Field      *field  = field_new ();

  gtk_im_context_focus_in (field->context);
  g_object_run_dispose (G_OBJECT (field->context));
  g_object_set (field->context, "input-purpose", GTK_INPUT_PURPOSE_PASSWORD, NULL);
  field_free (field);
  test_server_stop (server);
}

static void
test_compose_preedit_null_str (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  Field      *field  = field_new ();
  NimfxGtk4IMContext *ctx = NIMFX_GTK4_IM_CONTEXT (field->context);

  ctx->compose = NIMFX_GTK_COMPOSE_ACTIVE;
  gtk_im_context_get_preedit_string (field->context, NULL, NULL, NULL);
  ctx->compose = NIMFX_GTK_COMPOSE_IDLE;

  field_free (field);
  test_server_stop (server);
}

static void
test_io_module_unload_noop (void)
{
  g_io_module_unload (NULL);
}

int
main (int argc, char **argv)
{
  test_server_init ();

  /* Avoid initializing EGL/Mesa caches when running under LeakSanitizer. */
  g_unsetenv ("DISPLAY");
  g_unsetenv ("WAYLAND_DISPLAY");
  g_setenv ("GSK_RENDERER", "cairo", TRUE);
  g_setenv ("GDK_DISABLE", "gl,vulkan", TRUE);
  test_hide_installed_modules (test_server_directory);

  g_test_init (&argc, &argv, NULL);
  gtk_init_check ();

  test_module = test_type_module_new ();
  nimfx_gtk4_im_context_register_type (test_module);

  g_test_add_func ("/gtk4/im/dynamic-type", test_dynamic_type_registration);
  g_test_add_func ("/gtk4/im/surrounding-text", test_surrounding_text);
  g_test_add_func ("/gtk4/im/delete-surrounding", test_delete_surrounding);
  g_test_add_func ("/gtk4/im/null-event-and-no-surface-cursor",
                   test_null_event_and_no_surface_cursor);
  g_test_add_func ("/gtk4/im/password-purpose", test_password_purpose);
  g_test_add_func ("/gtk4/im/beep-headless", test_beep_headless);
  g_test_add_func ("/gtk4/im/password-purpose-dispose-and-drop",
                   test_password_purpose_dispose_and_drop);
  g_test_add_func ("/gtk4/im/compose-preedit-null-str", test_compose_preedit_null_str);
  g_test_add_func ("/gtk4/im/io-module-unload-noop", test_io_module_unload_noop);
  gint status = g_test_run ();

  test_server_exit ();
  return status;
}

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-ibus-preedit.c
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

#define main nimfx_ibus_main
#include "nimfx-ibus.c"
#undef main
#include <sys/socket.h>
#include <unistd.h>
#include "nimfx-test-server.h"

static void
test_ibus_preedit_character_offsets (void)
{
  NimfxPreeditAttr a0 = { NIMFX_PREEDIT_ATTR_UNDERLINE, 0, 1 };
  NimfxPreeditAttr *attrs[] = { &a0, NULL };
  guint cursor = 99;

  IBusText *text = g_object_ref_sink (
    nimfx_ibus_build_preedit_text ("한", attrs, 1, &cursor));
  g_assert_cmpstr (ibus_text_get_text (text), ==, "한");
  g_assert_cmpuint (cursor, ==, 1);

  IBusAttrList *list = ibus_text_get_attributes (text);
  g_assert_nonnull (list);
  IBusAttribute *attr0 = ibus_attr_list_get (list, 0);
  g_assert_nonnull (attr0);
  g_assert_cmpuint (attr0->type, ==, IBUS_ATTR_TYPE_UNDERLINE);
  g_assert_cmpuint (attr0->value, ==, IBUS_ATTR_UNDERLINE_SINGLE);
  g_assert_cmpuint (attr0->start_index, ==, 0);
  g_assert_cmpuint (attr0->end_index, ==, 1);
  g_assert_null (ibus_attr_list_get (list, 1));
  g_object_unref (text);
}

static void
test_ibus_preedit_clamping_and_filtering (void)
{
  NimfxPreeditAttr u0       = { NIMFX_PREEDIT_ATTR_UNDERLINE, 0, 99 };
  NimfxPreeditAttr h0       = { NIMFX_PREEDIT_ATTR_HIGHLIGHT, 1, 2 };
  NimfxPreeditAttr empty    = { NIMFX_PREEDIT_ATTR_UNDERLINE, 0, 0 };
  NimfxPreeditAttr inverted = { NIMFX_PREEDIT_ATTR_UNDERLINE, 2, 1 };
  NimfxPreeditAttr *attrs[] = { &u0, &h0, &empty, &inverted, NULL };
  guint cursor = 0;

  IBusText *text = g_object_ref_sink (
    nimfx_ibus_build_preedit_text ("日本語", attrs, 99, &cursor));
  g_assert_cmpuint (cursor, ==, 3);

  IBusAttrList *list = ibus_text_get_attributes (text);
  IBusAttribute *a0 = ibus_attr_list_get (list, 0);
  IBusAttribute *a1 = ibus_attr_list_get (list, 1);
  g_assert_nonnull (a0);
  g_assert_nonnull (a1);
  g_assert_null (ibus_attr_list_get (list, 2));

  g_assert_cmpuint (a0->value, ==, IBUS_ATTR_UNDERLINE_SINGLE);
  g_assert_cmpuint (a0->start_index, ==, 0);
  g_assert_cmpuint (a0->end_index, ==, 3);

  g_assert_cmpuint (a1->value, ==, IBUS_ATTR_UNDERLINE_DOUBLE);
  g_assert_cmpuint (a1->start_index, ==, 1);
  g_assert_cmpuint (a1->end_index, ==, 2);
  g_object_unref (text);

  /* Negative cursor, NULL text, and NULL attrs are handled safely. */
  cursor = 99;
  text = g_object_ref_sink (
    nimfx_ibus_build_preedit_text (NULL, attrs, -5, &cursor));
  g_assert_cmpstr (ibus_text_get_text (text), ==, "");
  g_assert_cmpuint (cursor, ==, 0);
  IBusAttrList *empty_list = ibus_text_get_attributes (text);
  g_assert_true (empty_list == NULL || ibus_attr_list_get (empty_list, 0) == NULL);
  g_object_unref (text);

  cursor = 0;
  text = g_object_ref_sink (
    nimfx_ibus_build_preedit_text ("a한😀b", NULL, 3, &cursor));
  g_assert_cmpstr (ibus_text_get_text (text), ==, "a한😀b");
  g_assert_cmpuint (cursor, ==, 3);
  empty_list = ibus_text_get_attributes (text);
  g_assert_true (empty_list == NULL || ibus_attr_list_get (empty_list, 0) == NULL);
  g_object_unref (text);

  /* start_index past n_chars is skipped; end_index == G_MAXUINT clamps to n_chars. */
  NimfxPreeditAttr past_end = { NIMFX_PREEDIT_ATTR_UNDERLINE, 10, 20 };
  NimfxPreeditAttr huge     = { NIMFX_PREEDIT_ATTR_HIGHLIGHT, 1, G_MAXUINT };
  NimfxPreeditAttr *mixed_attrs[] = { &past_end, &huge, NULL };
  cursor = 0;
  text = g_object_ref_sink (
    nimfx_ibus_build_preedit_text ("a한😀b", mixed_attrs, 4, &cursor));
  g_assert_cmpuint (cursor, ==, 4);
  list = ibus_text_get_attributes (text);
  a0 = ibus_attr_list_get (list, 0);
  g_assert_nonnull (a0);
  g_assert_cmpuint (a0->value, ==, IBUS_ATTR_UNDERLINE_DOUBLE);
  g_assert_cmpuint (a0->start_index, ==, 1);
  g_assert_cmpuint (a0->end_index, ==, 4);
  g_assert_null (ibus_attr_list_get (list, 1));
  g_object_unref (text);
}

static void
on_void_signal (G_GNUC_UNUSED NimfxIM *im, gpointer user_data)
{
  guint *count = user_data;
  (*count)++;
}

static void
on_commit_signal (G_GNUC_UNUSED NimfxIM *im,
                  G_GNUC_UNUSED const gchar *text,
                  gpointer user_data)
{
  guint *count = user_data;
  (*count)++;
}

static gboolean
on_retrieve_signal (G_GNUC_UNUSED NimfxIM *im, gpointer user_data)
{
  guint *count = user_data;
  (*count)++;
  return TRUE;
}

static gboolean
on_delete_signal (G_GNUC_UNUSED NimfxIM *im,
                  G_GNUC_UNUSED gint offset,
                  G_GNUC_UNUSED gint n_chars,
                  gpointer user_data)
{
  guint *count = user_data;
  (*count)++;
  return TRUE;
}

static void
test_ibus_clear_im_disconnects_signals (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  NimfxIM *im = nimfx_im_new ();
  NimfxIM *retained = g_object_ref (im);
  guint owner_calls = 0;
  guint other_calls = 0;

  g_signal_connect (im, "commit", G_CALLBACK (on_commit_signal), &owner_calls);
  g_signal_connect (im, "preedit-changed", G_CALLBACK (on_void_signal), &owner_calls);
  g_signal_connect (im, "preedit-end", G_CALLBACK (on_void_signal), &owner_calls);
  g_signal_connect (im, "retrieve-surrounding", G_CALLBACK (on_retrieve_signal), &owner_calls);
  g_signal_connect (im, "delete-surrounding", G_CALLBACK (on_delete_signal), &owner_calls);
  g_signal_connect (im, "commit", G_CALLBACK (on_commit_signal), &other_calls);

  nimfx_ibus_clear_im (&im, &owner_calls);
  g_assert_null (im);

  /* Emitting signals while an external ref keeps NimfxIM alive must not reach
   * the disconnected owner's handlers, while leaving other listeners intact. */
  gboolean handled = FALSE;
  g_signal_emit_by_name (retained, "commit", "a");
  g_signal_emit_by_name (retained, "preedit-changed");
  g_signal_emit_by_name (retained, "preedit-end");
  g_signal_emit_by_name (retained, "retrieve-surrounding", &handled);
  g_assert_false (handled);
  g_signal_emit_by_name (retained, "delete-surrounding", -1, 1, &handled);
  g_assert_false (handled);

  g_assert_cmpuint (owner_calls, ==, 0);
  g_assert_cmpuint (other_calls, ==, 1);

  nimfx_ibus_clear_im (&im, &owner_calls);
  nimfx_ibus_clear_im (NULL, &owner_calls);

  g_object_unref (retained);
  test_server_stop (server);
}

static void
set_surrounding_text (IBusEngine  *engine,
                      const gchar *string)
{
  IBusText *text = g_object_ref_sink (ibus_text_new_from_string (string));

  IBUS_ENGINE_GET_CLASS (engine)->set_surrounding_text (engine, text, 1, 1);
  g_object_unref (text);
}

/* The Hanja key asks for the text around the cursor each time. */
static void
test_ibus_surrounding_text (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  IBusEngine *engine = g_object_new (nimfx_ibus_engine_get_type (), "engine-name", "nimfx",
                                     "object-path", "/nimfx", NULL);
  NimfxIM    *im     = ((NimfxIBusEngine *) engine)->im;
  NimfxEvent  key    = { .key = { NIMFX_EVENT_KEY_PRESS, 0, '?', 0 } };
  IBusText   *text   = NULL;
  guint       cursor = 0, anchor = 0;

  /* There is no bus here. IBus leaks a text that it cannot send. */
  g_signal_handlers_disconnect_by_func (im, commit, engine);
  for (gint i = 0; i < 2; i++)
    g_test_expect_message ("IBUS", G_LOG_LEVEL_CRITICAL, "*connection != NULL*");

  engine->client_capabilities = IBUS_CAP_SURROUNDING_TEXT;
  set_surrounding_text (engine, "가나");
  g_assert_true (nimfx_im_filter_event (im, &key));

  ibus_engine_get_surrounding_text (engine, &text, &cursor, &anchor);
  g_test_assert_expected_messages ();
  g_assert_cmpstr (ibus_text_get_text (text), ==, "가나");
  g_object_add_weak_pointer (G_OBJECT (text), (gpointer *) &text);
  g_object_unref (text);

  /* Nobody keeps the old text. */
  set_surrounding_text (engine, "다");
  g_assert_null (text);

  g_object_unref (engine);
  test_server_stop (server);
}

typedef struct
{
  GMutex     mutex;
  GPtrArray *names;
} SignalRecorder;

static SignalRecorder *
signal_recorder_new (void)
{
  SignalRecorder *rec = g_new0 (SignalRecorder, 1);
  g_mutex_init (&rec->mutex);
  rec->names = g_ptr_array_new_with_free_func (g_free);
  return rec;
}

static void
signal_recorder_clear (SignalRecorder *rec)
{
  g_mutex_lock (&rec->mutex);
  g_ptr_array_set_size (rec->names, 0);
  g_mutex_unlock (&rec->mutex);
}

static void
signal_recorder_free (SignalRecorder *rec)
{
  g_ptr_array_unref (rec->names);
  g_mutex_clear (&rec->mutex);
  g_free (rec);
}

static GDBusMessage *
record_dbus_signal (G_GNUC_UNUSED GDBusConnection *connection,
                    GDBusMessage                  *message,
                    gboolean                       incoming,
                    gpointer                       user_data)
{
  SignalRecorder *rec = user_data;
  if (!incoming && g_dbus_message_get_message_type (message) == G_DBUS_MESSAGE_TYPE_SIGNAL)
  {
    const gchar *member = g_dbus_message_get_member (message);
    if (member)
    {
      g_mutex_lock (&rec->mutex);
      g_ptr_array_add (rec->names, g_strdup (member));
      g_mutex_unlock (&rec->mutex);
    }
  }
  return message;
}

typedef struct
{
  GDBusConnection *conn;
  gboolean         done;
} ConnSlot;

static void
on_peer_conn_ready (G_GNUC_UNUSED GObject *source,
                    GAsyncResult          *res,
                    gpointer               user_data)
{
  ConnSlot *slot = user_data;
  g_autoptr(GError) error = NULL;
  slot->conn = g_dbus_connection_new_finish (res, &error);
  g_assert_no_error (error);
  slot->done = TRUE;
}

static void
create_peer_connections (GDBusConnection **server_out,
                         GDBusConnection **client_out)
{
  int fds[2];
  g_autoptr(GError) error = NULL;
  g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM, 0, fds), ==, 0);
  g_autoptr(GSocket) s0 = g_socket_new_from_fd (fds[0], &error);
  g_assert_no_error (error);
  g_autoptr(GSocket) s1 = g_socket_new_from_fd (fds[1], &error);
  g_assert_no_error (error);
  g_autoptr(GSocketConnection) c0 = g_socket_connection_factory_create_connection (s0);
  g_autoptr(GSocketConnection) c1 = g_socket_connection_factory_create_connection (s1);

  ConnSlot srv_slot = { 0 };
  ConnSlot cli_slot = { 0 };

  g_dbus_connection_new (G_IO_STREAM (c0),
                         "0123456789abcdef0123456789abcdef",
                         G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_SERVER |
                         G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_ALLOW_ANONYMOUS,
                         NULL, NULL, on_peer_conn_ready, &srv_slot);
  g_dbus_connection_new (G_IO_STREAM (c1),
                         NULL,
                         G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT,
                         NULL, NULL, on_peer_conn_ready, &cli_slot);

  gint64 deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
  while (!srv_slot.done || !cli_slot.done)
  {
    g_assert_cmpint (g_get_monotonic_time (), <, deadline);
    g_main_context_iteration (NULL, TRUE);
  }

  *server_out = srv_slot.conn;
  *client_out = cli_slot.conn;
}

static IBusEngine *
create_peer_engine (GDBusConnection **server_out,
                    GDBusConnection **client_out,
                    SignalRecorder  **recorder_out,
                    guint            *filter_id_out)
{
  create_peer_connections (server_out, client_out);
  *recorder_out = signal_recorder_new ();
  *filter_id_out = g_dbus_connection_add_filter (*server_out, record_dbus_signal,
                                                 *recorder_out, NULL);

  return g_object_ref_sink (g_object_new (nimfx_ibus_engine_get_type (), "engine-name", "nimfx",
                                          "object-path", "/org/freedesktop/IBus/Engine/1",
                                          "connection", *server_out, NULL));
}

static void
close_peer_engine (IBusEngine *engine, GDBusConnection *srv, GDBusConnection *cli,
                   SignalRecorder *recorder, guint filter_id)
{
  ibus_object_destroy (IBUS_OBJECT (engine));
  g_object_unref (engine);
  g_dbus_connection_flush_sync (srv, NULL, NULL);
  g_dbus_connection_close_sync (cli, NULL, NULL);
  g_dbus_connection_close_sync (srv, NULL, NULL);
  g_dbus_connection_remove_filter (srv, filter_id);
  while (g_main_context_iteration (NULL, FALSE))
    ;
  g_object_unref (cli);
  g_object_unref (srv);
  signal_recorder_free (recorder);
}

static guint
count_signal_named (SignalRecorder *recorder, const gchar *name)
{
  guint n = 0;
  g_mutex_lock (&recorder->mutex);
  for (guint i = 0; i < recorder->names->len; i++)
    if (g_str_equal (g_ptr_array_index (recorder->names, i), name))
      n++;
  g_mutex_unlock (&recorder->mutex);
  return n;
}

static void
remember_commit (G_GNUC_UNUSED NimfxIM *im, const gchar *text, GString *answer)
{
  g_string_assign (answer, text);
}

static void
test_ibus_surrounding_after_focus_change (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  GDBusConnection *srv = NULL, *cli = NULL;
  SignalRecorder *signals = NULL;
  guint filter_id = 0;
  IBusEngine *engine = create_peer_engine (&srv, &cli, &signals, &filter_id);
  IBusEngineClass *klass = IBUS_ENGINE_GET_CLASS (engine);
  NimfxIBusEngine *self = (NimfxIBusEngine *) engine;
  g_autoptr(GString) answer = g_string_new (NULL);
  g_signal_connect (self->im, "commit", G_CALLBACK (remember_commit), answer);

  engine->client_capabilities = IBUS_CAP_SURROUNDING_TEXT;
  klass->focus_in (engine);
  set_surrounding_text (engine, "가나");
  g_assert_true (klass->process_key_event (engine, '?', 0, 0));
  g_assert_cmpstr (answer->str, ==, "2,1");

  /* The next editor has yet to answer RequireSurroundingText. */
  klass->focus_out (engine);
  klass->focus_in (engine);
  g_assert_true (klass->process_key_event (engine, '?', 0, 0));
  g_assert_cmpstr (answer->str, ==, "0,0");

  set_surrounding_text (engine, "다");
  g_assert_true (klass->process_key_event (engine, '?', 0, 0));
  g_assert_cmpstr (answer->str, ==, "1,1");

  klass->disable (engine);
  klass->enable (engine);
  klass->focus_in (engine);
  g_assert_true (klass->process_key_event (engine, '?', 0, 0));
  g_assert_cmpstr (answer->str, ==, "0,0");

  close_peer_engine (engine, srv, cli, signals, filter_id);
  test_server_stop (server);
}

static void
test_ibus_preedit_commit_and_focus_out (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  GDBusConnection *srv = NULL, *cli = NULL;
  SignalRecorder *signals = NULL;
  guint filter_id = 0;
  IBusEngine *engine = create_peer_engine (&srv, &cli, &signals, &filter_id);
  NimfxIBusEngine *self = (NimfxIBusEngine *) engine;

  engine->client_capabilities = IBUS_CAP_PREEDIT_TEXT;
  IBUS_ENGINE_GET_CLASS (engine)->focus_in (engine);
  g_assert_true (IBUS_ENGINE_GET_CLASS (engine)->process_key_event (engine, 'a', 30, 0));
  g_assert_true (self->preedit_visible);
  g_dbus_connection_flush_sync (srv, NULL, NULL);
  g_assert_cmpuint (count_signal_named (signals, "UpdatePreeditText"), >=, 1);

  /* focus_out suppresses duplicate late CommitText while preedit_visible is TRUE. */
  signal_recorder_clear (signals);
  IBUS_ENGINE_GET_CLASS (engine)->focus_out (engine);
  g_dbus_connection_flush_sync (srv, NULL, NULL);
  g_assert_false (self->preedit_visible);
  g_assert_cmpuint (count_signal_named (signals, "CommitText"), ==, 0);

  close_peer_engine (engine, srv, cli, signals, filter_id);
  test_server_stop (server);
}

static void
test_ibus_disable_preserves_commit (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  GDBusConnection *srv = NULL, *cli = NULL;
  SignalRecorder *signals = NULL;
  guint filter_id = 0;
  IBusEngine *engine = create_peer_engine (&srv, &cli, &signals, &filter_id);
  NimfxIBusEngine *self = (NimfxIBusEngine *) engine;

  engine->client_capabilities = IBUS_CAP_PREEDIT_TEXT;
  IBUS_ENGINE_GET_CLASS (engine)->focus_in (engine);
  g_assert_true (IBUS_ENGINE_GET_CLASS (engine)->process_key_event (engine, 'a', 30, 0));
  g_assert_true (self->preedit_visible);

  signal_recorder_clear (signals);
  IBUS_ENGINE_GET_CLASS (engine)->disable (engine);
  g_dbus_connection_flush_sync (srv, NULL, NULL);
  g_assert_false (self->preedit_visible);
  g_assert_cmpuint (count_signal_named (signals, "CommitText"), ==, 1);

  close_peer_engine (engine, srv, cli, signals, filter_id);
  test_server_stop (server);
}

static void
test_ibus_delete_surrounding_validation (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  GDBusConnection *srv = NULL, *cli = NULL;
  SignalRecorder *signals = NULL;
  guint filter_id = 0;
  IBusEngine *engine = create_peer_engine (&srv, &cli, &signals, &filter_id);
  NimfxIBusEngine *self = (NimfxIBusEngine *) engine;

  engine->client_capabilities = 0;
  g_assert_false (delete_surrounding (self->im, -1, 1, engine));
  engine->client_capabilities = IBUS_CAP_SURROUNDING_TEXT;
  g_assert_false (delete_surrounding (self->im, -1, 0, engine));
  g_assert_false (delete_surrounding (self->im, -1, -2, engine));
  g_assert_true (delete_surrounding (self->im, -2, 1, engine));

  close_peer_engine (engine, srv, cli, signals, filter_id);
  test_server_stop (server);
}

static void
test_ibus_key_repeat (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  GDBusConnection *srv = NULL, *cli = NULL;
  SignalRecorder *signals = NULL;
  guint filter_id = 0;
  IBusEngine *engine = create_peer_engine (&srv, &cli, &signals, &filter_id);
  IBusEngineClass *klass = IBUS_ENGINE_GET_CLASS (engine);

  klass->focus_in (engine);
  klass->process_key_event (engine, ' ', 57, IBUS_SHIFT_MASK);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);
  klass->process_key_event (engine, ' ', 57, 0);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_REPEAT);
  klass->process_key_event (engine, ' ', 57, IBUS_RELEASE_MASK);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_RELEASE);
  klass->process_key_event (engine, ' ', 57, 0);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);

  klass->focus_out (engine);
  klass->focus_in (engine);
  klass->process_key_event (engine, ' ', 57, IBUS_SHIFT_MASK);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);
  klass->disable (engine);
  klass->enable (engine);
  klass->process_key_event (engine, ' ', 57, IBUS_SHIFT_MASK);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);

  /* Virtual keyboards may supply no hardware code. */
  klass->process_key_event (engine, ' ', 0, 0);
  klass->process_key_event (engine, ' ', 0, 0);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);

  close_peer_engine (engine, srv, cli, signals, filter_id);
  test_server_stop (server);
}

static void
test_ibus_process_key_event_translation (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  GDBusConnection *srv = NULL, *cli = NULL;
  SignalRecorder *signals = NULL;
  guint filter_id = 0;
  IBusEngine *engine = create_peer_engine (&srv, &cli, &signals, &filter_id);

  IBUS_ENGINE_GET_CLASS (engine)->focus_in (engine);
  IBUS_ENGINE_GET_CLASS (engine)->process_key_event (
    engine, 'a', 30, IBUS_SHIFT_MASK | IBUS_RELEASE_MASK);
  NimfxEventKey k = test_server_get_last_key (server);
  g_assert_cmpint (k.type, ==, NIMFX_EVENT_KEY_RELEASE);
  g_assert_cmpuint (k.hardware_keycode, ==, 38);
  g_assert_cmpuint (k.keyval, ==, 'a');
  g_assert_true ((k.state & NIMFX_SHIFT_MASK) != 0);
  g_assert_false ((k.state & IBUS_RELEASE_MASK) != 0);

  /* Overflowing keycode clamps to 0. */
  IBUS_ENGINE_GET_CLASS (engine)->process_key_event (engine, 'b', G_MAXUINT, 0);
  k = test_server_get_last_key (server);
  g_assert_cmpuint (k.hardware_keycode, ==, 0);

  close_peer_engine (engine, srv, cli, signals, filter_id);
  test_server_stop (server);
}

static void
test_ibus_factory_lifecycle (void)
{
  GDBusConnection *srv = NULL;
  GDBusConnection *cli = NULL;

  create_peer_connections (&srv, &cli);

  IBusFactory *factory = g_object_ref_sink (ibus_factory_new (srv));
  ibus_factory_add_engine (factory, "nimfx", nimfx_ibus_engine_get_type ());
  ibus_object_destroy (IBUS_OBJECT (factory));
  g_object_unref (factory);
  g_dbus_connection_close_sync (cli, NULL, NULL);
  g_dbus_connection_close_sync (srv, NULL, NULL);
  g_object_unref (cli);
  g_object_unref (srv);
}

int
main (int argc, char **argv)
{
  test_server_init ();
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/ibus/preedit/character-offsets",
                   test_ibus_preedit_character_offsets);
  g_test_add_func ("/ibus/preedit/clamping-and-filtering",
                   test_ibus_preedit_clamping_and_filtering);
  g_test_add_func ("/ibus/dispose/disconnects-signals",
                   test_ibus_clear_im_disconnects_signals);
  g_test_add_func ("/ibus/surrounding-text", test_ibus_surrounding_text);
  g_test_add_func ("/ibus/surrounding-after-focus-change",
                   test_ibus_surrounding_after_focus_change);
  g_test_add_func ("/ibus/preedit-commit-and-focus-out",
                   test_ibus_preedit_commit_and_focus_out);
  g_test_add_func ("/ibus/disable-preserves-commit", test_ibus_disable_preserves_commit);
  g_test_add_func ("/ibus/delete-surrounding-validation",
                   test_ibus_delete_surrounding_validation);
  g_test_add_func ("/ibus/process-key-event-translation",
                   test_ibus_process_key_event_translation);
  g_test_add_func ("/ibus/key-repeat", test_ibus_key_repeat);
  g_test_add_func ("/ibus/factory-lifecycle", test_ibus_factory_lifecycle);

  gint status = g_test_run ();
  test_server_exit ();
  return status;
}

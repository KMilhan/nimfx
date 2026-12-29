/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */


/* NimfxIM in a program */

#include "nimfx-test-server.h"

static gchar *original_path;

/* Longer than any call takes on a busy machine, and well below the time that a program
 * waits for a server that hangs */
#define PROMPT_TIME (G_TIME_SPAN_SECOND / 2)

/* What the program sees */
typedef struct
{
  NimfxIM     *im;
  GString     *log;
  const gchar *text;   /* for the server, with the cursor in the middle */
  guint        asked;
} Program;

static void
on_preedit_start (G_GNUC_UNUSED NimfxIM *im,
                  Program               *program)
{
  g_string_append (program->log, "start ");
}

static void
on_preedit_changed (NimfxIM *im,
                    Program *program)
{
  g_autofree gchar  *text  = NULL;
  NimfxPreeditAttr **attrs = NULL;
  gint               cursor;

  nimfx_im_get_preedit_string (im, &text, &attrs, &cursor);
  g_assert_cmpint (cursor, ==, g_utf8_strlen (text, -1));
  if (*text)
    g_assert_cmpint (attrs[0]->end_index, ==, cursor);
  nimfx_preedit_attr_freev (attrs);
  g_string_append_printf (program->log, "preedit(%s) ", text);
}

static void
on_preedit_end (G_GNUC_UNUSED NimfxIM *im,
                Program               *program)
{
  g_string_append (program->log, "end ");
}

static void
on_commit (G_GNUC_UNUSED NimfxIM *im,
           const gchar           *text,
           Program               *program)
{
  g_string_append_printf (program->log, "commit(%s) ", text);
}

static gboolean
on_retrieve_surrounding (NimfxIM *im,
                         Program *program)
{
  program->asked++;
  if (program->text == NULL)
    return FALSE;

  nimfx_im_set_surrounding (im, program->text, -1, g_utf8_strlen (program->text, -1) / 2);
  return TRUE;
}

static Program *
program_new (void)
{
  Program *program = g_new0 (Program, 1);

  program->im  = nimfx_im_new ();
  program->log = g_string_new (NULL);
  g_signal_connect (program->im, "preedit-start",   G_CALLBACK (on_preedit_start),   program);
  g_signal_connect (program->im, "preedit-changed", G_CALLBACK (on_preedit_changed), program);
  g_signal_connect (program->im, "preedit-end",     G_CALLBACK (on_preedit_end),     program);
  g_signal_connect (program->im, "commit",          G_CALLBACK (on_commit),          program);
  g_signal_connect (program->im, "retrieve-surrounding",
                    G_CALLBACK (on_retrieve_surrounding), program);

  return program;
}

static void
program_free (Program *program)
{
  g_clear_object (&program->im);
  g_string_free (program->log, TRUE);
  g_free (program);
}

static gboolean
press (Program *program,
       gchar    key)
{
  NimfxEvent event = { .key = { NIMFX_EVENT_KEY_PRESS, 0, key, 0 } };

  return nimfx_im_filter_event (program->im, &event);
}

#define assert_seen(program, expected) G_STMT_START { \
  g_assert_cmpstr (g_strchomp ((program)->log->str), ==, expected); \
  g_string_truncate ((program)->log, 0); \
} G_STMT_END

static void
run_main_loop (void)
{
  while (g_main_context_iteration (NULL, FALSE))
    ;
}

/* A program that has the focus and is connected */
static Program *
program_with_focus (TestServer *server)
{
  Program *program = program_new ();

  nimfx_im_focus_in (program->im);
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);

  return program;
}

/* A program without a GLib main loop, such as one that uses Qt without GLib, must
 * work as well. */
static void
test_one_answer_for_each_key (void)
{
  TestServer *server  = test_server_start (TEST_SERVER_NORMAL);
  Program    *program = program_new ();

  nimfx_im_focus_in (program->im);
  g_assert_false (press (program, ' '));
  g_assert_true (press (program, 'a'));
  assert_seen (program, "start preedit(a)");
  g_assert_true (press (program, 'b'));
  g_assert_true (press (program, ' '));
  assert_seen (program, "preedit(ab) commit(ab) preedit() end");
  test_server_assert_requests (server, "hello A.create A.focus-in "
                                       "A.key( ) A.key(a) A.key(b) A.key( )", FALSE);

  press (program, 'c');
  nimfx_im_reset (program->im);
  press (program, 'd');
  nimfx_im_focus_out (program->im);
  assert_seen (program, "start preedit(c) commit(c) preedit() end "
                        "start preedit(d) commit(d) preedit() end");
  test_server_assert_requests (server, "A.key(c) A.reset A.key(d) A.focus-out", FALSE);

  program_free (program);
  test_server_stop (server);
}

static void
test_unchanged_values_are_sent_once (void)
{
  const NimfxRectangle first   = { 10, 20, 0, 18 };
  const NimfxRectangle second  = { 24, 20, 0, 18 };
  TestServer          *server  = test_server_start (TEST_SERVER_NORMAL);
  Program             *program = program_with_focus (server);

  nimfx_im_set_cursor_location (program->im, &first);
  nimfx_im_set_cursor_location (program->im, &first);
  nimfx_im_set_cursor_location (program->im, &second);
  nimfx_im_set_cursor_location (program->im, &second);
  nimfx_im_set_cursor_location (program->im, &first);
  test_server_assert_requests (server, "A.cursor(10) A.cursor(24) A.cursor(10)", FALSE);

  /* Toolkits set this with each focus change. */
  nimfx_im_set_password_mode (program->im, FALSE);
  nimfx_im_set_password_mode (program->im, TRUE);
  nimfx_im_set_password_mode (program->im, 2);
  nimfx_im_set_password_mode (program->im, FALSE);
  test_server_assert_requests (server, "A.password(1) A.password(0)", FALSE);
  nimfx_im_set_use_preedit (program->im, TRUE);
  nimfx_im_set_use_preedit (program->im, FALSE);
  nimfx_im_set_use_preedit (program->im, FALSE);
  test_server_assert_requests (server, "A.use-preedit(0)", FALSE);

  program_free (program);
  test_server_stop (server);
}

/* GNOME gives an IBus engine 4 seconds to start, and at login the server can need
 * most of that. */
static void
test_no_wait_without_a_server (void)
{
  gint64   start   = g_get_monotonic_time ();
  Program *program = program_new ();

  nimfx_im_focus_in (program->im);
  g_assert_false (press (program, 'a'));
  nimfx_im_reset (program->im);
  nimfx_im_focus_out (program->im);
  g_assert_cmpint (g_get_monotonic_time () - start, <, PROMPT_TIME);
  assert_seen (program, "");

  program_free (program);
}

/* The server can start late, or start again after a crash or an update. */
static void
test_new_server_gets_the_state (void)
{
  const NimfxRectangle area     = { 10, 20, 0, 18 };
  Program             *program  = program_new ();
  Program             *inactive = program_new ();

  nimfx_im_set_use_preedit (program->im, FALSE);
  nimfx_im_set_password_mode (program->im, TRUE);
  nimfx_im_set_cursor_location (program->im, &area);
  nimfx_im_focus_in (program->im);
  nimfx_im_focus_in (inactive->im);
  nimfx_im_focus_out (inactive->im);

  for (guint i = 0; i < 2; i++)
  {
    TestServer *server = test_server_start (TEST_SERVER_NORMAL);
    gint64    deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
    guint          len = 0;

    /* The order of the contexts is not defined. */
    while (len < strlen ("hello A.create A.use-preedit(0) A.password(1) A.cursor(10) "
                         "A.focus-in B.create "))
    {
      g_assert_cmpint (g_get_monotonic_time (), <, deadline);
      g_main_context_iteration (NULL, FALSE);
      g_usleep (1000);
      g_mutex_lock (&server->mutex);
      len = server->log->len;
      g_mutex_unlock (&server->mutex);
    }
    g_mutex_lock (&server->mutex);
    g_assert_true (g_str_equal (server->log->str,
                                "hello A.create A.use-preedit(0) A.password(1) A.cursor(10) "
                                "A.focus-in B.create ") ||
                   g_str_equal (server->log->str,
                                "hello A.create B.create B.use-preedit(0) B.password(1) "
                                "B.cursor(10) B.focus-in "));
    g_mutex_unlock (&server->mutex);
    test_server_stop (server);
    run_main_loop ();
  }

  program_free (program);
  program_free (inactive);
}

static void
test_surrounding_text (void)
{
  TestServer       *server  = test_server_start (TEST_SERVER_NORMAL);
  Program          *program = program_with_focus (server);
  g_autoptr(GString) longer = g_string_new (NULL);

  while (longer->len < 15000)
    g_string_append (longer, "가나다라마");

  /* Most keys do not need it. */
  press (program, 'a');
  press (program, ' ');
  g_assert_cmpuint (program->asked, ==, 0);
  g_string_truncate (program->log, 0);

  g_assert_true (press (program, '?'));
  assert_seen (program, "commit(none)");
  program->text = "가나다라";
  press (program, '?');
  assert_seen (program, "commit(4,2)");
  program->text = "";
  press (program, '?');
  assert_seen (program, "commit(0,0)");
  program->text = longer->str;
  press (program, '?');
  assert_seen (program, "commit(2000,1000)");
  g_assert_cmpuint (program->asked, ==, 4);

  program_free (program);
  test_server_stop (server);
}

static void
test_events_and_unknown_actions (void)
{
  TestServer *server   = test_server_start (TEST_SERVER_NORMAL);
  Program    *program  = program_with_focus (server);
  gint64      deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;

  /* For example a click on a candidate */
  g_assert_false (press (program, '+'));
  while (program->log->len == 0 && g_get_monotonic_time () < deadline)
  {
    g_main_context_iteration (NULL, FALSE);
    g_usleep (1000);
  }
  assert_seen (program, "commit(later)");

  g_assert_true (press (program, 'a'));
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*not valid*");
  g_assert_true (press (program, '*'));
  g_test_assert_expected_messages ();
  assert_seen (program, "start preedit(a) commit(ok)");

  program_free (program);
  test_server_stop (server);
}

static void
reset_in_handler (NimfxIM                    *im,
                  G_GNUC_UNUSED const gchar *text,
                  G_GNUC_UNUSED gpointer     user_data)
{
  nimfx_im_reset (im);
}

static void
focus_out_in_handler (NimfxIM                    *im,
                      G_GNUC_UNUSED const gchar *text,
                      G_GNUC_UNUSED gpointer     user_data)
{
  nimfx_im_focus_out (im);
}

static void
type_in_other_program (G_GNUC_UNUSED NimfxIM     *im,
                       G_GNUC_UNUSED const gchar *text,
                       Program                   *other)
{
  nimfx_im_focus_in (other->im);
  g_assert_true (press (other, 'x'));
}

static gboolean
dispose_in_handler (NimfxIM                *im,
                    G_GNUC_UNUSED gpointer  user_data)
{
  g_object_run_dispose (G_OBJECT (im));

  return TRUE;
}

static void
drop_program (G_GNUC_UNUSED NimfxIM     *im,
              G_GNUC_UNUSED const gchar *text,
              Program                   *program)
{
  g_clear_object (&program->im);
}

/* The handlers of a program call this library again. */
static void
test_calls_from_handlers (void)
{
  TestServer *server  = test_server_start (TEST_SERVER_NORMAL);
  Program    *program = program_with_focus (server);
  Program    *other   = program_new ();
  gulong      handler;

  test_server_assert_requests (server, "B.create", FALSE);

  /* Many programs do this. It must not end the next composition. */
  handler = g_signal_connect (program->im, "commit", G_CALLBACK (reset_in_handler), NULL);
  press (program, 'a');
  press (program, ' ');
  assert_seen (program, "start preedit(a) commit(a) preedit() end");
  test_server_assert_requests (server, "A.key(a) A.key( )", FALSE);
  g_signal_handler_disconnect (program->im, handler);

  /* What is left of the first answer comes before the second answer. */
  handler = g_signal_connect (program->im, "commit", G_CALLBACK (focus_out_in_handler), NULL);
  press (program, 'a');
  press (program, ' ');
  assert_seen (program, "start preedit(a) commit(a) preedit() end");
  test_server_assert_requests (server, "A.key(a) A.key( ) A.focus-out", FALSE);
  g_signal_handler_disconnect (program->im, handler);

  handler = g_signal_connect (program->im, "commit", G_CALLBACK (type_in_other_program), other);
  press (program, 'a');
  press (program, ' ');
  assert_seen (program, "start preedit(a) commit(a) preedit() end");
  assert_seen (other, "start preedit(x)");
  test_server_assert_requests (server, "A.key(a) A.key( ) B.focus-in B.key(x)", FALSE);
  g_signal_handler_disconnect (program->im, handler);

  g_signal_connect (program->im, "commit", G_CALLBACK (drop_program), program);
  press (program, 'a');
  press (program, ' ');
  g_assert_null (program->im);
  test_server_assert_requests (server, "A.key(a) A.key( ) A.destroy", FALSE);

  /* This is the last context, so the connection goes with it. */
  g_signal_handlers_disconnect_by_func (other->im, on_retrieve_surrounding, other);
  g_signal_connect (other->im, "retrieve-surrounding", G_CALLBACK (dispose_in_handler), NULL);
  g_assert_false (press (other, '?'));
  test_server_assert_requests (server, "B.key(?) B.destroy", FALSE);

  program_free (program);
  program_free (other);
  test_server_stop (server);
}

/* The program must not hang with the server, and must not lose the text. */
static void
test_server_hangs (void)
{
  TestServer *server  = test_server_start (TEST_SERVER_NORMAL);
  Program    *program = program_with_focus (server);

  press (program, 'a');
  test_server_assert_requests (server, "A.key(a)", FALSE);
  g_string_truncate (program->log, 0);
  g_atomic_int_set (&server->behavior, TEST_SERVER_HANGS);
  g_usleep (20000);

  gint64 start = g_get_monotonic_time ();
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*does not answer*");
  g_assert_false (press (program, 'b'));
  g_test_assert_expected_messages ();
  g_assert_cmpint (g_get_monotonic_time () - start, >, G_TIME_SPAN_SECOND);
  g_assert_cmpint (g_get_monotonic_time () - start, <, 2 * G_TIME_SPAN_SECOND);
  assert_seen (program, "preedit() end commit(a)");

  /* Only once */
  start = g_get_monotonic_time ();
  g_assert_false (press (program, 'c'));
  nimfx_im_reset (program->im);
  nimfx_im_focus_out (program->im);
  nimfx_im_focus_in (program->im);
  nimfx_im_set_password_mode (program->im, TRUE);
  g_assert_cmpint (g_get_monotonic_time () - start, <, PROMPT_TIME);
  assert_seen (program, "");

  /* The old answers must not be taken for answers to new keys. */
  g_atomic_int_set (&server->behavior, TEST_SERVER_NORMAL);
  test_server_assert_requests (server, "A.key(b) hello A.create A.password(1) A.focus-in", TRUE);
  g_assert_false (press (program, ' '));
  g_assert_true (press (program, 'd'));
  assert_seen (program, "start preedit(d)");

  program_free (program);
  test_server_stop (server);
}

static void
test_server_hangs_from_the_start (void)
{
  TestServer *server  = test_server_start (TEST_SERVER_HANGS);
  Program    *program = program_new ();
  gint64      start   = g_get_monotonic_time ();

  nimfx_im_focus_in (program->im);
  g_assert_cmpint (g_get_monotonic_time () - start, <, PROMPT_TIME);
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*does not answer*");
  g_assert_false (press (program, 'a'));
  g_test_assert_expected_messages ();
  g_assert_cmpint (g_get_monotonic_time () - start, <, 2 * G_TIME_SPAN_SECOND);
  start = g_get_monotonic_time ();
  g_assert_false (press (program, 'a'));
  g_assert_cmpint (g_get_monotonic_time () - start, <, PROMPT_TIME);

  g_atomic_int_set (&server->behavior, TEST_SERVER_NORMAL);
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);
  g_assert_true (press (program, 'a'));

  program_free (program);
  test_server_stop (server);
}

typedef struct
{
  Program    *program;
  TestServer *server;
} NewServer;

static void
type_with_new_server (NimfxIM                    *im,
                      G_GNUC_UNUSED const gchar *text,
                      NewServer                  *new_server)
{
  g_signal_handlers_disconnect_by_func (im, type_with_new_server, new_server);
  new_server->server = test_server_start (TEST_SERVER_NORMAL);
  g_assert_true (press (new_server->program, 'c'));
}

static void
test_server_ends_while_composing (void)
{
  TestServer       *server     = test_server_start (TEST_SERVER_NORMAL);
  Program          *program    = program_with_focus (server);
  NewServer         new_server = { program, NULL };
  g_autofree gchar *text       = NULL;

  press (program, 'a');
  test_server_stop (server);
  g_assert_false (press (program, 'b'));
  assert_seen (program, "start preedit(a) preedit() end commit(a)");

  server = test_server_start (TEST_SERVER_NORMAL);
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);
  g_assert_true (press (program, 'c'));
  assert_seen (program, "start preedit(c)");

  /* The handler for the text of the old server already types the next one. */
  test_server_stop (server);
  g_signal_connect (program->im, "commit", G_CALLBACK (type_with_new_server), &new_server);
  g_assert_false (press (program, 'b'));
  assert_seen (program, "preedit() end commit(c) start preedit(c)");
  nimfx_im_get_preedit_string (program->im, &text, NULL, NULL);
  g_assert_cmpstr (text, ==, "c");

  program_free (program);
  test_server_stop (new_server.server);
}

/* An update replaces the server or the library, but not both in programs that run. */
static void
test_versions_do_not_match (gconstpointer behavior)
{
  TestServer *server  = test_server_start (GPOINTER_TO_INT (behavior));
  Program    *program = program_new ();
  gint64      start   = g_get_monotonic_time ();

  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*log out and log in again*");
  g_assert_false (press (program, 'a'));
  g_test_assert_expected_messages ();

  /* It neither tries nor warns again and again. */
  for (guint i = 0; i < 10; i++)
    g_assert_false (press (program, 'a'));
  nimfx_im_focus_in (program->im);
  run_main_loop ();
  g_assert_cmpint (g_get_monotonic_time () - start, <, G_TIME_SPAN_SECOND);
  test_server_assert_requests (server, "hello", TRUE);
  test_server_stop (server);

  /* Until another server comes. */
  server = test_server_start (TEST_SERVER_NORMAL);
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);
  g_assert_true (press (program, 'a'));

  program_free (program);
  test_server_stop (server);
}

/* The program was busy when the old socket closed. The next key belongs to
 * the server that already listens on the new socket. */
static void
test_replaced_socket (gconstpointer data)
{
  gboolean    greeting = GPOINTER_TO_INT (data);
  TestServer *server   = test_server_start (greeting ? TEST_SERVER_HANGS : TEST_SERVER_NORMAL);
  Program    *program  = greeting ? program_new () : program_with_focus (server);

  test_server_stop (server);
  server = test_server_start (TEST_SERVER_NORMAL);
  g_assert_true (press (program, 'a'));
  g_assert_true (press (program, 'b'));
  assert_seen (program, "start preedit(a) preedit(ab)");

  /* An earlier send can also have detected the closed socket. */
  test_server_stop (server);
  NimfxRectangle area = { 5, 10, 1, 16 };
  nimfx_im_set_cursor_location (program->im, &area);
  server = test_server_start (TEST_SERVER_NORMAL);
  g_assert_true (press (program, 'c'));
  assert_seen (program, "preedit() end commit(ab) start preedit(c)");

  program_free (program);
  test_server_stop (server);
}

static void
fill_output (TestServer *server, Program *program)
{
  g_atomic_int_set (&server->behavior, TEST_SERVER_HANGS);
  g_usleep (20000);
  for (gint i = 1; i <= 2000; i++)
  {
    NimfxRectangle area = { i, 10, 1, 16 };
    nimfx_im_set_cursor_location (program->im, &area);
  }
}

static void
test_pending_output (void)
{
  TestServer *server  = test_server_start (TEST_SERVER_NORMAL);
  Program    *program = program_with_focus (server);

  fill_output (server, program);
  g_atomic_int_set (&server->behavior, TEST_SERVER_NORMAL);

  /* No further library call helps the main loop send the last cursor position. */
  gint64 deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
  gboolean delivered = FALSE;
  while (!delivered && g_get_monotonic_time () < deadline)
  {
    g_main_context_iteration (NULL, FALSE);
    g_usleep (1000);
    g_mutex_lock (&server->mutex);
    delivered = g_str_has_suffix (server->log->str, "A.cursor(2000) ");
    g_mutex_unlock (&server->mutex);
  }
  g_assert_true (delivered);

  program_free (program);
  test_server_stop (server);
}

static void
wait_in_handler (NimfxIM *im, TestServer *server)
{
  g_signal_handlers_disconnect_by_func (im, wait_in_handler, server);
  test_server_stop (server);
  run_main_loop ();

  g_autofree gchar *text = NULL;
  nimfx_im_get_preedit_string (im, &text, NULL, NULL);
  g_assert_cmpstr (text, ==, "");
}

/* A modal dialog can keep the handler on the stack during a restart. */
static void
test_nested_main_loop (void)
{
  TestServer *server  = test_server_start (TEST_SERVER_NORMAL);
  Program    *program = program_with_focus (server);

  g_signal_connect (program->im, "preedit-changed", G_CALLBACK (wait_in_handler), server);
  g_assert_true (press (program, 'a'));
  assert_seen (program, "start preedit(a) preedit() end commit(a)");
  program_free (program);
}

static void
type_after_preedit_end (NimfxIM *im, NewServer *next)
{
  g_signal_handlers_disconnect_by_func (im, type_after_preedit_end, next);
  next->server = test_server_start (TEST_SERVER_NORMAL);
  g_assert_true (press (next->program, 'z'));
  g_assert_true (press (next->program, ' '));
}

static void
test_reentry_during_recovery (void)
{
  TestServer *server  = test_server_start (TEST_SERVER_NORMAL);
  Program    *program = program_with_focus (server);
  NewServer   next    = { program, NULL };

  g_assert_true (press (program, 'a'));
  g_signal_connect (program->im, "preedit-end", G_CALLBACK (type_after_preedit_end), &next);
  test_server_stop (server);
  g_assert_false (press (program, 'b'));
  assert_seen (program, "start preedit(a) preedit() end commit(a) "
                        "start preedit(z) commit(z) preedit() end");
  program_free (program);
  test_server_stop (next.server);
}

static TestServer *event_server;

static NimfxStatus
send_candidate (guint32 key, G_GNUC_UNUSED GByteArray *reply)
{
  g_assert_cmpuint (key, ==, '!');
  GByteArray *event = nimfx_message_new (NIMFX_MESSAGE_EVENT, event_server->icids[0], 0);
  test_server_put_text (event, NIMFX_ACTION_COMMIT, "candidate");
  nimfx_channel_send (event_server->channel, event);
  return NIMFX_STATUS_HANDLED;
}

static gpointer
read_in_thread (gpointer data)
{
  return GINT_TO_POINTER (press (data, '!'));
}

static gint waiting;

static NimfxStatus
delay_reply (guint32 key, G_GNUC_UNUSED GByteArray *reply)
{
  g_assert_cmpuint (key, ==, '!');
  g_atomic_int_set (&waiting, TRUE);
  while (g_atomic_int_get (&waiting))
    g_usleep (1000);
  return NIMFX_STATUS_HANDLED;
}

static void
test_output_during_request (void)
{
  test_server_answer_key = delay_reply;
  TestServer *server  = test_server_start (TEST_SERVER_NORMAL);
  Program    *program = program_with_focus (server);

  fill_output (server, program);
  GThread *thread = g_thread_new ("reader", read_in_thread, program);
  g_atomic_int_set (&server->behavior, TEST_SERVER_NORMAL);
  gint64 deadline = g_get_monotonic_time () + G_TIME_SPAN_SECOND;
  while (!g_atomic_int_get (&waiting) && g_get_monotonic_time () < deadline)
    g_usleep (1000);
  g_assert_true (g_atomic_int_get (&waiting));

  /* The server has read all the requests. The writable socket must no longer
   * wake the main loop while the other thread waits for its reply. */
  guint turns = 0;
  while (turns < 100 && g_main_context_iteration (NULL, FALSE))
    turns++;

  g_atomic_int_set (&waiting, FALSE);
  g_assert_true (GPOINTER_TO_INT (g_thread_join (thread)));
  g_assert_cmpuint (turns, <, 100);
  program_free (program);
  test_server_stop (server);
  test_server_answer_key = NULL;
}

/* Another thread reads a message for this input field. It must not run this
 * field's handlers, even when the connection ends. */
static void
test_other_reader (gconstpointer data)
{
  gboolean    restart = GPOINTER_TO_INT (data);
  TestServer *server  = test_server_start (TEST_SERVER_NORMAL);
  Program    *program = program_with_focus (server);
  Program    *other   = program_new ();

  test_server_assert_requests (server, "B.create", FALSE);
  if (restart)
  {
    g_assert_true (press (program, 'b'));
    assert_seen (program, "start preedit(b)");
    test_server_stop (server);
  }
  else
  {
    event_server = server;
    test_server_answer_key = send_candidate;
  }

  GThread *thread = g_thread_new ("reader", read_in_thread, other);
  g_assert_cmpint (GPOINTER_TO_INT (g_thread_join (thread)), ==, !restart);
  assert_seen (program, "");

  if (restart)
    server = test_server_start (TEST_SERVER_NORMAL);

  g_assert_true (press (program, 'z'));
  g_assert_true (press (program, ' '));
  run_main_loop ();
  if (restart)
    assert_seen (program, "preedit() end commit(b) start preedit(z) commit(z) preedit() end");
  else
    assert_seen (program, "commit(candidate) start preedit(z) commit(z) preedit() end");

  program_free (program);
  program_free (other);
  test_server_stop (server);
  test_server_answer_key = NULL;
  event_server = NULL;
}

#define N_THREADS 4

static gpointer
type_in_thread (gpointer data)
{
  Program *program = data;

  for (guint i = 0; i < 200; i++)
  {
    g_assert_true (press (program, 'a' + i % 26));
    g_assert_true (press (program, ' '));
    g_autofree gchar *expected = g_strdup_printf ("start preedit(%c) commit(%c) preedit() end",
                                                  'a' + i % 26, 'a' + i % 26);
    assert_seen (program, expected);
  }

  return NULL;
}

static void
test_threads (void)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  Program    *programs[N_THREADS];
  GThread    *threads[N_THREADS];

  for (guint i = 0; i < N_THREADS; i++)
    programs[i] = program_new ();
  for (guint i = 0; i < N_THREADS; i++)
    threads[i] = g_thread_new ("typing", type_in_thread, programs[i]);
  for (guint i = 0; i < N_THREADS; i++)
    g_thread_join (threads[i]);
  for (guint i = 0; i < N_THREADS; i++)
    program_free (programs[i]);

  test_server_stop (server);
}

typedef struct
{
  GMutex   mutex;
  GCond    cond;
  gboolean started;
  gboolean finished;
  NimfxIM *im;
  GThread *thread;
} ResetThreadData;

static gpointer
reset_from_other_thread (gpointer user_data)
{
  ResetThreadData *data = user_data;

  g_mutex_lock (&data->mutex);
  data->started = TRUE;
  g_cond_signal (&data->cond);
  g_mutex_unlock (&data->mutex);

  nimfx_im_reset (data->im);
  g_atomic_int_set (&data->finished, TRUE);
  return NULL;
}

static void
on_commit_block_other_thread (NimfxIM                    *im,
                              G_GNUC_UNUSED const gchar  *text,
                              gpointer                    user_data)
{
  ResetThreadData *data = user_data;

  data->im = im;
  data->thread = g_thread_new ("reset-thread", reset_from_other_thread, data);
  g_mutex_lock (&data->mutex);
  while (!data->started)
    g_cond_wait (&data->cond, &data->mutex);
  g_mutex_unlock (&data->mutex);

  g_usleep (20 * G_TIME_SPAN_MILLISECOND);
  /* Another thread must block on lock_context instead of being suppressed. */
  g_assert_false (g_atomic_int_get (&data->finished));
}

typedef struct
{
  gint     depth;
  gboolean reset_after_inner;
} NestedCommitData;

static void
on_commit_nested (NimfxIM                    *im,
                  G_GNUC_UNUSED const gchar  *text,
                  gpointer                    user_data)
{
  NestedCommitData *data = user_data;

  if (data->depth == 0)
  {
    data->depth++;
    g_signal_emit_by_name (im, "commit", "inner");
    data->depth--;
    /* Restoring previous committing_thread keeps outer-commit suppression active. */
    nimfx_im_reset (im);
    data->reset_after_inner = TRUE;
  }
}

static void
test_reset_during_commit_threads_and_nesting (void)
{
  TestServer      *server  = test_server_start (TEST_SERVER_NORMAL);
  Program         *program = program_with_focus (server);
  ResetThreadData  tdata   = { 0 };
  NestedCommitData ndata   = { 0 };
  gulong           hid;

  g_mutex_init (&tdata.mutex);
  g_cond_init (&tdata.cond);
  hid = g_signal_connect (program->im, "commit",
                          G_CALLBACK (on_commit_block_other_thread), &tdata);
  g_assert_true (press (program, 'a'));
  g_assert_true (press (program, ' '));
  g_signal_handler_disconnect (program->im, hid);

  gint64 deadline = g_get_monotonic_time () + 2 * G_TIME_SPAN_SECOND;
  while (!g_atomic_int_get (&tdata.finished) && g_get_monotonic_time () < deadline)
    g_usleep (1000);
  g_assert_true (g_atomic_int_get (&tdata.finished));
  if (tdata.thread)
    g_thread_join (tdata.thread);
  test_server_assert_requests (server, "A.key(a) A.key( ) A.reset", FALSE);
  g_cond_clear (&tdata.cond);
  g_mutex_clear (&tdata.mutex);

  hid = g_signal_connect (program->im, "commit", G_CALLBACK (on_commit_nested), &ndata);
  g_assert_true (press (program, 'b'));
  g_assert_true (press (program, ' '));
  g_signal_handler_disconnect (program->im, hid);
  g_assert_true (ndata.reset_after_inner);
  test_server_assert_requests (server, "A.key(b) A.key( )", FALSE);

  program_free (program);
  test_server_stop (server);
}

static void
test_crash_during_greeting_does_not_refuse_stale_socket (void)
{
  struct sockaddr_un address  = { AF_UNIX, "" };
  gint               listener = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  g_assert_cmpint (listener, >=, 0);
  g_strlcpy (address.sun_path, test_server_path, sizeof address.sun_path);
  g_assert_cmpint (bind (listener, (struct sockaddr *) &address, sizeof address), ==, 0);
  g_assert_cmpint (listen (listener, 1), ==, 0);
  g_assert_cmpint (g_chmod (test_server_path, 0600), ==, 0);

  Program *program = program_new ();
  nimfx_im_focus_in (program->im);
  gint accepted = accept (listener, NULL, NULL);
  g_assert_cmpint (accepted, >=, 0);
  close (accepted);
  close (listener);

  /* Must not log "log out and log in again" when listener closed during GREETING. */
  g_assert_false (press (program, 'a'));
  g_assert_cmpint (g_unlink (test_server_path), ==, 0);

  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  gint64      deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
  gboolean    typed = FALSE;
  while (!typed && g_get_monotonic_time () < deadline)
  {
    run_main_loop ();
    typed = press (program, 'a');
    if (!typed)
      g_usleep (5000);
  }
  g_assert_true (typed);

  program_free (program);
  test_server_stop (server);
}

static void
test_no_spawn_in_foreign_runtime_dir (void)
{
  const gchar *foreign_mode = g_getenv ("NIMFX_TEST_RUNTIME_MODE");

  if (g_test_subprocess ())
  {
    g_autofree gchar *base    = g_dir_make_tmp ("nimfx-spawn-XXXXXX", NULL);
    g_autofree gchar *bin     = g_build_filename (base, "bin", NULL);
    g_autofree gchar *marker  = g_build_filename (base, "spawned", NULL);
    g_autofree gchar *fake    = g_build_filename (bin, "nimfx", NULL);
    g_autofree gchar *script  = g_strdup_printf ("#!/bin/sh\n: > '%s'\n", marker);
    g_autofree gchar *foreign = NULL;
    g_autofree gchar *own     = g_build_filename (base, "own-rt", NULL);
    gboolean          is_foreign = g_strcmp0 (foreign_mode, "foreign") == 0;

    g_assert_cmpint (g_mkdir (bin, 0700), ==, 0);
    g_assert_true (g_file_set_contents (fake, script, -1, NULL));
    g_assert_cmpint (g_chmod (fake, 0755), ==, 0);
    g_setenv ("PATH", bin, TRUE);

    if (is_foreign)
    {
      if (geteuid () == 0)
      {
        foreign = g_build_filename (base, "foreign", NULL);
        g_assert_cmpint (g_mkdir (foreign, 0755), ==, 0);
        g_assert_cmpint (chown (foreign, 65534, 65534), ==, 0);
      }
      else
      {
        foreign = g_strdup ("/tmp");
      }
      g_setenv ("XDG_RUNTIME_DIR", foreign, TRUE);
    }
    else
    {
      g_assert_cmpint (g_mkdir (own, 0700), ==, 0);
      g_setenv ("XDG_RUNTIME_DIR", own, TRUE);
    }

    NimfxIM *im = nimfx_im_new ();
    g_usleep (100 * G_TIME_SPAN_MILLISECOND);
    if (is_foreign)
      g_assert_false (g_file_test (marker, G_FILE_TEST_EXISTS));
    else
      g_assert_true (g_file_test (marker, G_FILE_TEST_EXISTS));
    g_object_unref (im);

    g_unlink (marker);
    g_unlink (fake);
    g_rmdir (bin);
    g_rmdir (own);
    if (foreign && geteuid () == 0)
      g_rmdir (foreign);
    g_rmdir (base);
    return;
  }

  g_autofree gchar *saved_path = g_strdup (g_getenv ("PATH"));
  g_setenv ("PATH", original_path, TRUE);
  g_setenv ("NIMFX_TEST_RUNTIME_MODE", "foreign", TRUE);
  g_test_trap_subprocess (NULL, 0, 0);
  g_test_trap_assert_passed ();

  g_setenv ("NIMFX_TEST_RUNTIME_MODE", "own", TRUE);
  g_test_trap_subprocess (NULL, 0, 0);
  g_setenv ("PATH", saved_path, TRUE);
  g_test_trap_assert_passed ();
  g_unsetenv ("NIMFX_TEST_RUNTIME_MODE");
}

int
main (int argc, char **argv)
{
  original_path = g_strdup (g_getenv ("PATH"));
  test_server_init ();
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/im/one-answer-for-each-key", test_one_answer_for_each_key);
  g_test_add_func ("/im/unchanged-values-are-sent-once", test_unchanged_values_are_sent_once);
  g_test_add_func ("/im/no-wait-without-a-server", test_no_wait_without_a_server);
  g_test_add_func ("/im/new-server-gets-the-state", test_new_server_gets_the_state);
  g_test_add_func ("/im/surrounding-text", test_surrounding_text);
  g_test_add_func ("/im/events-and-unknown-actions", test_events_and_unknown_actions);
  g_test_add_func ("/im/calls-from-handlers", test_calls_from_handlers);
  g_test_add_func ("/im/server-hangs", test_server_hangs);
  g_test_add_func ("/im/server-hangs-from-the-start", test_server_hangs_from_the_start);
  g_test_add_func ("/im/server-ends-while-composing", test_server_ends_while_composing);
  g_test_add_data_func ("/im/server-from-before-the-greeting",
                        GINT_TO_POINTER (TEST_SERVER_BEFORE_GREETING), test_versions_do_not_match);
  g_test_add_data_func ("/im/server-of-another-version",
                        GINT_TO_POINTER (TEST_SERVER_OTHER_VERSION), test_versions_do_not_match);
  g_test_add_data_func ("/im/replaced-during-greeting", GINT_TO_POINTER (TRUE), test_replaced_socket);
  g_test_add_data_func ("/im/replaced-while-ready", GINT_TO_POINTER (FALSE), test_replaced_socket);
  g_test_add_func ("/im/output-during-request", test_output_during_request);
  g_test_add_func ("/im/pending-output", test_pending_output);
  g_test_add_func ("/im/nested-main-loop", test_nested_main_loop);
  g_test_add_func ("/im/reentry-during-recovery", test_reentry_during_recovery);
  g_test_add_data_func ("/im/other-reader-event", GINT_TO_POINTER (FALSE), test_other_reader);
  g_test_add_data_func ("/im/other-reader-restart", GINT_TO_POINTER (TRUE), test_other_reader);
  g_test_add_func ("/im/threads", test_threads);
  g_test_add_func ("/im/reset-during-commit-threads-and-nesting",
                   test_reset_during_commit_threads_and_nesting);
  g_test_add_func ("/im/crash-during-greeting",
                   test_crash_during_greeting_does_not_refuse_stale_socket);
  g_test_add_func ("/im/no-spawn-in-foreign-runtime-dir",
                   test_no_spawn_in_foreign_runtime_dir);
  gint status = g_test_run ();

  test_server_exit ();
  g_free (original_path);
  return status;
}

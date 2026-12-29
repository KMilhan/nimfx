/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nim-ic.c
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


/* Programs that talk to the server through a socket, as the library does */

#include "config.h"
#include "nimfx-nim-ic.h"
#include "nimfx-test-ic.h"
#include <sys/socket.h>

#define N_ATTRS 6000

/* Composes letters and enters them with the space bar. "?" enters the text before
 * the cursor again, "!" gets its answer later, "L" enters a long text and "P"
 * composes one. */
typedef struct
{
  NimfxEngine parent_instance;
  GString    *text;
} TestEngine;

typedef struct
{
  NimfxEngineClass parent_class;
} TestEngineClass;

static GType test_engine_get_type (void);
G_DEFINE_TYPE (TestEngine, test_engine, NIMFX_TYPE_ENGINE)

static gchar *
get_long_text (void)
{
  GString *text = g_string_new (NULL);

  /* More than a socket takes at once, and more than 16 bits can count. */
  while (text->len < 900000)
    g_string_append (text, "가나다라");

  return g_string_free (text, FALSE);
}

/* The program's end of a connection. Neither end waits, so both can be in this
 * thread. */
typedef struct
{
  NimfxChannel    *channel;
  NimfxConnection *connection; /* NULL after the server has closed it */
} Program;

static NimfxServer    *server;
static gboolean        dispose_ic_in_reset = FALSE;
static NimfxServiceIC *reset_target_ic = NULL;

static void
on_closed (NimfxConnection *connection,
           gpointer         user_data)
{
  Program *program = user_data;

  g_assert_true (program->connection == connection);
  nimfx_connection_free (connection);
  program->connection = NULL;
}

static void
test_engine_reset (NimfxEngine *engine)
{
  TestEngine *self = (TestEngine *) engine;

  if (dispose_ic_in_reset && reset_target_ic)
  {
    dispose_ic_in_reset = FALSE;
    g_object_run_dispose (G_OBJECT (reset_target_ic));
  }

  if (self->text->len > 0)
    nimfx_engine_commit (engine, self->text->str);
  g_string_truncate (self->text, 0);
  nimfx_engine_set_preedit (engine, "", NULL, 0);
}

static void
compose_long_text (NimfxEngine *engine)
{
  g_autofree gchar *text  = get_long_text ();
  NimfxPreeditAttr *attrs[N_ATTRS + 1] = { NULL };

  for (guint i = 0; i < N_ATTRS; i++)
    attrs[i] = nimfx_preedit_attr_new (NIMFX_PREEDIT_ATTR_UNDERLINE, i, i + 1);

  nimfx_engine_set_preedit (engine, text, attrs, 70000);
  for (guint i = 0; i < N_ATTRS; i++)
    nimfx_preedit_attr_free (attrs[i]);
}

static NimfxEventResult
test_engine_filter_event (NimfxEngine      *engine,
                          const NimfxEvent *event)
{
  TestEngine       *self   = (TestEngine *) engine;
  g_autofree gchar *text   = NULL;
  const gchar      *surrounding;
  gint              cursor;

  switch (event->key.keyval)
  {
    case '!':
      return NIMFX_EVENT_PENDING;
    case '?':
      surrounding = nimfx_engine_get_surrounding (engine, &cursor);
      if (surrounding == NULL)
        return NIMFX_EVENT_NOT_HANDLED;
      text = g_utf8_substring (surrounding, 0, cursor);
      nimfx_engine_delete_surrounding (engine, -cursor, cursor);
      nimfx_engine_commit (engine, text);
      nimfx_engine_beep (engine);
      return NIMFX_EVENT_HANDLED;
    case 'L':
      text = get_long_text ();
      nimfx_engine_commit (engine, text);
      return NIMFX_EVENT_HANDLED;
    case 'P':
      compose_long_text (engine);
      return NIMFX_EVENT_HANDLED;
    case ' ':
      if (self->text->len == 0)
        return NIMFX_EVENT_NOT_HANDLED;
      test_engine_reset (engine);
      return NIMFX_EVENT_HANDLED;
    default:
      if (event->key.keyval < 'a' || event->key.keyval > 'z')
        return NIMFX_EVENT_NOT_HANDLED;
      g_string_append_c (self->text, event->key.keyval);
      nimfx_engine_set_preedit (engine, self->text->str, NULL, self->text->len);
      return NIMFX_EVENT_HANDLED;
  }
}

static gboolean
test_engine_needs_surrounding (G_GNUC_UNUSED NimfxEngine *engine,
                               const NimfxEvent          *event)
{
  return event->key.type == NIMFX_EVENT_KEY_PRESS && event->key.keyval == '?';
}

static void
test_engine_init (TestEngine *self)
{
  self->text = g_string_new (NULL);
}

static void
test_engine_finalize (GObject *object)
{
  g_string_free (((TestEngine *) object)->text, TRUE);
  G_OBJECT_CLASS (test_engine_parent_class)->finalize (object);
}

static void
test_engine_class_init (TestEngineClass *class)
{
  NimfxEngineClass *engine_class = NIMFX_ENGINE_CLASS (class);

  G_OBJECT_CLASS (class)->finalize = test_engine_finalize;
  engine_class->filter_event       = test_engine_filter_event;
  engine_class->needs_surrounding  = test_engine_needs_surrounding;
  engine_class->reset              = test_engine_reset;
}

static Program *
program_connect (void)
{
  Program *program = g_new0 (Program, 1);
  gint     fds[2];

  g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM, 0, fds), ==, 0);
  program->channel    = nimfx_channel_new (fds[0]);
  program->connection = nimfx_connection_new (fds[1], on_closed, program);

  return program;
}

static void
program_free (Program *program)
{
  if (program->connection)
    nimfx_connection_free (program->connection);
  g_clear_pointer (&program->channel, nimfx_channel_free);
  g_free (program);

  /* No context stays behind. */
  g_assert_cmpuint (server->priv->ics->len, ==, 0);
}

static void
run_main_loop (void)
{
  while (g_main_context_iteration (NULL, FALSE))
    ;
}

static void
describe_actions (GString     *log,
                  NimfxReader *body)
{
  NimfxReader action;
  guint16     type;

  while (nimfx_get_action (body, &type, &action))
  {
    g_autofree gchar *text = NULL;
    gint              number;

    switch (type)
    {
      case NIMFX_ACTION_PREEDIT_START:
        g_string_append (log, " start");
        break;
      case NIMFX_ACTION_PREEDIT_CHANGED:
        text = nimfx_get_text (&action);
        g_string_append_printf (log, " preedit(%s,%d)", text,
                                (gint) nimfx_get_uint32 (&action));
        g_assert_cmpuint (action.left % 12, ==, 0);
        break;
      case NIMFX_ACTION_PREEDIT_END:
        g_string_append (log, " end");
        break;
      case NIMFX_ACTION_COMMIT:
        text = nimfx_get_text (&action);
        g_string_append_printf (log, " commit(%s)", text);
        break;
      case NIMFX_ACTION_DELETE_SURROUNDING:
        number = (gint) nimfx_get_uint32 (&action);
        g_string_append_printf (log, " delete(%d,%d)", number,
                                (gint) nimfx_get_uint32 (&action));
        break;
      case NIMFX_ACTION_BEEP:
        g_string_append (log, " beep");
        break;
      default:
        g_assert_not_reached ();
    }
    g_assert_false (action.failed);
  }
  g_assert_false (body->failed);
}

/* Returns everything that the server has sent, for example "1:handled commit(a), " */
static gchar *
receive_all (Program *program)
{
  static const gchar *const status_names[] = { "no", "handled", "needs-text", "unsupported" };
  GString                  *log = g_string_new (NULL);
  NimfxMessage             *message;

  run_main_loop ();
  nimfx_channel_receive (program->channel);

  while ((message = nimfx_channel_take (program->channel)))
  {
    if (log->len > 0)
      g_string_append (log, ", ");

    if (message->type == NIMFX_MESSAGE_HELLO_REPLY)
    {
      guint16           version = nimfx_get_uint16 (&message->body);
      g_autofree gchar *package = nimfx_get_text (&message->body);

      g_assert_cmpuint (message->serial, ==, NIMFX_PROTOCOL_MAGIC);
      g_assert_cmpstr (package, ==, PACKAGE_VERSION);
      g_string_append_printf (log, "version %u", version);
    }
    else if (message->type == NIMFX_MESSAGE_REPLY)
    {
      g_assert_cmpuint (message->serial, !=, 0);
      g_string_append_printf (log, "%u:%s", message->serial,
                              status_names[nimfx_get_uint32 (&message->body)]);
      describe_actions (log, &message->body);
    }
    else
    {
      g_assert_cmpuint (message->type, ==, NIMFX_MESSAGE_EVENT);
      g_assert_cmpuint (message->serial, ==, 0);
      g_string_append_printf (log, "event(%u)", message->icid);
      describe_actions (log, &message->body);
    }
    nimfx_message_free (message);
  }

  return g_string_free (log, FALSE);
}

#define assert_received(program, expected) G_STMT_START { \
  g_autofree gchar *received = receive_all (program); \
  g_assert_cmpstr (received, ==, expected); \
} G_STMT_END

static void
send_hello (Program *program,
            guint16  lowest,
            guint16  highest)
{
  GByteArray *message = nimfx_message_new (NIMFX_MESSAGE_HELLO, 0, NIMFX_PROTOCOL_MAGIC);

  nimfx_put_uint16 (message, lowest);
  nimfx_put_uint16 (message, highest);
  nimfx_channel_send (program->channel, message);
}

static void
send_request (Program *program,
              guint16  type,
              guint16  icid,
              guint32  serial)
{
  nimfx_channel_send (program->channel, nimfx_message_new (type, icid, serial));
}

static void
send_flag (Program *program,
           guint16  type,
           guint16  icid,
           guint32  serial,
           gboolean value)
{
  GByteArray *message = nimfx_message_new (type, icid, serial);

  nimfx_put_uint32 (message, value);
  nimfx_channel_send (program->channel, message);
}

/* A text of NULL means that the server may ask for it. */
static void
send_event (Program       *program,
            guint16        icid,
            guint32        serial,
            NimfxEventKey  key,
            const gchar   *text,
            gint           cursor)
{
  GByteArray *message = nimfx_message_new (NIMFX_MESSAGE_FILTER_EVENT, icid, serial);

  nimfx_put_uint32 (message, key.type);
  nimfx_put_uint32 (message, key.state);
  nimfx_put_uint32 (message, key.keyval);
  nimfx_put_uint32 (message, key.hardware_keycode);
  nimfx_put_uint32 (message, text ? NIMFX_SURROUNDING_TEXT : NIMFX_SURROUNDING_UNKNOWN);
  if (text)
  {
    nimfx_put_text (message, text);
    nimfx_put_uint32 (message, cursor);
  }
  nimfx_channel_send (program->channel, message);
}

static void
send_key (Program     *program,
          guint16      icid,
          guint32      serial,
          gchar        key,
          const gchar *text,
          gint         cursor)
{
  NimfxEventKey press = { NIMFX_EVENT_KEY_PRESS, 0, key, 0 };

  send_event (program, icid, serial, press, text, cursor);
}

/* A program with context 1, which has the focus */
static Program *
program_new (void)
{
  Program *program = program_connect ();

  send_hello (program, NIMFX_PROTOCOL_MIN_VERSION, NIMFX_PROTOCOL_MAX_VERSION);
  send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, 1, 0);
  send_request (program, NIMFX_MESSAGE_FOCUS_IN, 1, 0);
  assert_received (program, "version 1");

  return program;
}

static NimfxServiceIC *
get_last_context (void)
{
  return g_ptr_array_index (server->priv->ics, server->priv->ics->len - 1);
}

static void
test_greeting (void)
{
  const struct { guint16 lowest, highest; const gchar *answer; gboolean open; } cases[] = {
    { 1, 1,      "version 1", TRUE  },
    { 0, 0xffff, "version 1", TRUE  }, /* A newer program that can still do ours */
    { 2, 3,      "version 0", FALSE },
    { 0, 0,      "version 0", FALSE }
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    Program *program = program_connect ();

    send_hello (program, cases[i].lowest, cases[i].highest);
    assert_received (program, cases[i].answer);
    g_assert_cmpint (program->connection != NULL, ==, cases[i].open);
    program_free (program);
  }

  /* A request before the greeting, and a greeting without versions */
  for (guint i = 0; i < 2; i++)
  {
    Program *program = program_connect ();

    send_request (program, i ? NIMFX_MESSAGE_HELLO : NIMFX_MESSAGE_CREATE_CONTEXT, 0,
                  NIMFX_PROTOCOL_MAGIC);
    assert_received (program, "");
    g_assert_null (program->connection);
    program_free (program);
  }
}

static void
test_one_reply_for_each_request (void)
{
  Program    *program = program_new ();
  GByteArray *message;

  send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, 2, 10);
  send_request (program, NIMFX_MESSAGE_FOCUS_IN, 2, 11);
  send_flag (program, NIMFX_MESSAGE_SET_USE_PREEDIT, 2, 12, TRUE);
  send_flag (program, NIMFX_MESSAGE_SET_PASSWORD_MODE, 2, 13, FALSE);
  message = nimfx_message_new (NIMFX_MESSAGE_SET_CURSOR_LOCATION, 2, 14);
  nimfx_put_uint32 (message, (guint32) -5);
  nimfx_put_uint32 (message, 6);
  nimfx_put_uint32 (message, 0);
  nimfx_put_uint32 (message, 18);
  nimfx_channel_send (program->channel, message);
  send_key (program, 2, 15, '.', NULL, 0);
  send_request (program, NIMFX_MESSAGE_RESET, 2, 16);
  send_request (program, NIMFX_MESSAGE_FOCUS_OUT, 2, 17);
  assert_received (program, "10:handled, 11:handled, 12:handled, 13:handled, 14:handled, "
                            "15:no, 16:handled, 17:handled");
  g_assert_cmpint (nimfx_service_ic_get_cursor_location (get_last_context ())->x, ==, -5);

  /* What the program must do comes with the answer, in the order of the engine. */
  send_key (program, 1, 20, 'a', NULL, 0);
  send_key (program, 1, 21, 'b', NULL, 0);
  send_key (program, 1, 22, ' ', NULL, 0);
  assert_received (program, "20:handled start preedit(a,1), 21:handled preedit(ab,2), "
                            "22:handled commit(ab) preedit(,0) end");
  send_key (program, 1, 23, 'c', NULL, 0);
  send_request (program, NIMFX_MESSAGE_FOCUS_OUT, 1, 24);
  assert_received (program, "23:handled start preedit(c,1), "
                            "24:handled commit(c) preedit(,0) end");

  /* A program that does not wait for an answer still gets the text. */
  send_key (program, 1, 0, 'd', NULL, 0);
  send_request (program, NIMFX_MESSAGE_RESET, 1, 0);
  assert_received (program, "event(1) start, event(1) preedit(d,1), event(1) commit(d), "
                            "event(1) preedit(,0), event(1) end");

  send_request (program, NIMFX_MESSAGE_DESTROY_CONTEXT, 2, 30);
  assert_received (program, "30:handled");
  g_assert_cmpuint (server->priv->ics->len, ==, 1);
  program_free (program);
}

/* A click on a candidate, or a language that the user selects in the tray */
static void
test_actions_without_a_request (void)
{
  Program        *program = program_new ();
  NimfxServiceIC *ic      = get_last_context ();

  NIMFX_SERVICE_IC_GET_CLASS (ic)->emit_commit (ic, "late");
  assert_received (program, "event(1) commit(late)");
  program_free (program);
}

static void
test_slow_engine (void)
{
  Program        *program = program_new ();
  NimfxServiceIC *ic      = get_last_context ();
  NimfxEngine    *engine  = nimfx_service_ic_get_engine (ic);

  /* Later keys wait for the first one, and other contexts do not. */
  send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, 2, 0);
  send_key (program, 1, 1, '!', NULL, 0);
  send_key (program, 1, 2, 'a', NULL, 0);
  send_key (program, 1, 3, '.', NULL, 0);
  send_key (program, 2, 4, 'z', NULL, 0);
  assert_received (program, "4:handled start preedit(z,1)");
  nimfx_engine_commit (engine, "slow");
  assert_received (program, "");
  nimfx_engine_finish_event (engine, TRUE);
  assert_received (program, "1:handled commit(slow), 2:handled start preedit(a,1), 3:no");

  /* The program waits for the answer to the reset. The keys are answered first. */
  send_key (program, 1, 5, '!', NULL, 0);
  send_key (program, 1, 6, 'b', NULL, 0);
  send_request (program, NIMFX_MESSAGE_RESET, 1, 7);
  assert_received (program, "5:handled, 6:handled, 7:handled commit(a) preedit(,0) end");
  nimfx_engine_finish_event (engine, TRUE);
  assert_received (program, "");

  /* The key is answered although this test still has a reference. */
  g_object_ref (ic);
  send_key (program, 1, 8, '!', NULL, 0);
  send_request (program, NIMFX_MESSAGE_DESTROY_CONTEXT, 1, 0);
  assert_received (program, "8:handled");
  g_assert_finalize_object (ic);
  program_free (program);
}

static void
test_key_repeat (gconstpointer data)
{
  Program        *program  = program_new ();
  NimfxServiceIC *ic       = get_last_context ();
  NimfxLanguage  *language = nimfx_test_add_language (server, "test-language",
                                                      test_engine_get_type ());
  NimfxEventKey   space    = { NIMFX_EVENT_KEY_PRESS, NIMFX_SHIFT_MASK, ' ',
                              GPOINTER_TO_UINT (data) };
  NimfxEventKey   letter   = { NIMFX_EVENT_KEY_REPEAT, 0, 'a', 38 };
  NimfxEventKey   question = { NIMFX_EVENT_KEY_REPEAT, 0, '?', 61 };

  send_event (program, 1, 1, space, NULL, 0);
  space.type = NIMFX_EVENT_KEY_REPEAT;
  send_event (program, 1, 2, space, NULL, 0);
  space.state = 0;
  send_event (program, 1, 3, space, NULL, 0);
  assert_received (program, "1:handled, 2:handled, 3:handled");
  g_assert_cmpstr (nimfx_service_ic_get_engine_id (ic), ==, "test-language");

  space.type = NIMFX_EVENT_KEY_RELEASE;
  space.state = NIMFX_SHIFT_MASK;
  send_event (program, 1, 4, space, NULL, 0);
  space.type = NIMFX_EVENT_KEY_PRESS;
  send_event (program, 1, 5, space, NULL, 0);
  assert_received (program, "4:handled, 5:handled");
  g_assert_cmpstr (nimfx_service_ic_get_engine_id (ic), ==, NIMFX_SYSTEM_KEYBOARD_ID);

  send_key (program, 1, 6, 'a', NULL, 0);
  send_event (program, 1, 7, letter, NULL, 0);
  send_event (program, 1, 8, question, NULL, 0);
  assert_received (program, "6:handled start preedit(a,1), 7:handled preedit(aa,2), 8:needs-text");

  program_free (program);
  g_ptr_array_remove (server->priv->languages, language);
}

static void
test_surrounding_text (void)
{
  Program *program = program_new ();

  send_key (program, 1, 1, '?', NULL, 0);
  assert_received (program, "1:needs-text");
  send_key (program, 1, 2, '?', "가나다", 2);
  assert_received (program, "2:handled delete(-2,2) commit(가나) beep");

  /* The program cannot be asked again if it does not want an answer. */
  send_key (program, 1, 0, '?', NULL, 0);
  assert_received (program, "");
  /* The text of an earlier key is out of date. */
  send_key (program, 1, 3, '.', "old", 3);
  send_key (program, 1, 4, 'a', NULL, 0);
  send_key (program, 1, 5, '?', NULL, 0);
  assert_received (program, "3:no, 4:handled start preedit(a,1), 5:needs-text");
  program_free (program);
}

static void
test_invalid_requests (void)
{
  Program    *program = program_new ();
  GByteArray *message;

  send_request (program, 99, 1, 1);
  send_request (program, 99, 1, 0);
  send_request (program, NIMFX_MESSAGE_FILTER_EVENT, 1, 2);
  assert_received (program, "1:unsupported, 2:unsupported");

  /* A key that is neither pressed nor released */
  message = nimfx_message_new (NIMFX_MESSAGE_FILTER_EVENT, 1, 3);
  for (guint i = 0; i < 5; i++)
    nimfx_put_uint32 (message, 77);
  nimfx_channel_send (program->channel, message);
  /* A text that is shorter than it says */
  message = nimfx_message_new (NIMFX_MESSAGE_FILTER_EVENT, 1, 4);
  for (guint i = 0; i < 4; i++)
    nimfx_put_uint32 (message, 0);
  nimfx_put_uint32 (message, NIMFX_SURROUNDING_TEXT);
  nimfx_put_uint32 (message, 1000);
  nimfx_channel_send (program->channel, message);
  assert_received (program, "3:unsupported, 4:unsupported");

  /* A switch without a position must not turn anything off. */
  send_flag (program, NIMFX_MESSAGE_SET_PASSWORD_MODE, 1, 0, TRUE);
  send_request (program, NIMFX_MESSAGE_SET_PASSWORD_MODE, 1, 9);
  send_request (program, NIMFX_MESSAGE_SET_USE_PREEDIT, 1, 10);
  send_request (program, NIMFX_MESSAGE_SET_CURSOR_LOCATION, 1, 11);
  send_key (program, 1, 12, 'a', NULL, 0);
  assert_received (program, "9:unsupported, 10:unsupported, 11:unsupported, 12:no");
  g_assert_true (nimfx_service_ic_get_use_preedit (get_last_context ()));
  send_flag (program, NIMFX_MESSAGE_SET_PASSWORD_MODE, 1, 0, FALSE);

  /* The program must not wait for a context that does not exist. */
  send_request (program, NIMFX_MESSAGE_RESET, 50, 5);
  send_key (program, 50, 6, 'a', NULL, 0);
  send_request (program, NIMFX_MESSAGE_DESTROY_CONTEXT, 50, 0);
  assert_received (program, "5:no, 6:no");

  /* A context that already exists starts from the beginning. */
  send_key (program, 1, 7, 'a', NULL, 0);
  send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, 1, 0);
  send_key (program, 1, 8, 'b', NULL, 0);
  assert_received (program, "7:handled start preedit(a,1), 8:handled start preedit(b,1)");
  g_assert_cmpuint (server->priv->ics->len, ==, 1);
  program_free (program);
}

static NimfxMessage *
receive_long_message (Program *program)
{
  gint64        deadline = g_get_monotonic_time () + 10 * G_TIME_SPAN_SECOND;
  NimfxMessage *message;

  while ((message = nimfx_channel_take (program->channel)) == NULL)
  {
    g_assert_cmpint (g_get_monotonic_time (), <, deadline);
    g_assert_false (program->channel->broken);
    g_main_context_iteration (NULL, FALSE);
    nimfx_channel_receive (program->channel);
  }
  g_assert_cmpuint (nimfx_get_uint32 (&message->body), ==, NIMFX_STATUS_HANDLED);

  return message;
}

static void
test_long_texts (void)
{
  Program          *program = program_new ();
  g_autofree gchar *text    = get_long_text ();
  NimfxReader       action;
  guint16           type;

  send_key (program, 1, 1, 'L', NULL, 0);
  send_key (program, 1, 2, 'P', NULL, 0);

  g_autoptr(NimfxMessage) first = receive_long_message (program);
  g_assert_true (nimfx_get_action (&first->body, &type, &action));
  g_assert_cmpuint (type, ==, NIMFX_ACTION_COMMIT);
  g_autofree gchar *committed = nimfx_get_text (&action);
  g_assert_cmpstr (committed, ==, text);
  g_assert_false (nimfx_get_action (&first->body, &type, &action));

  g_autoptr(NimfxMessage) second = receive_long_message (program);
  g_assert_true (nimfx_get_action (&second->body, &type, &action));
  g_assert_cmpuint (type, ==, NIMFX_ACTION_PREEDIT_START);
  g_assert_true (nimfx_get_action (&second->body, &type, &action));
  g_assert_cmpuint (type, ==, NIMFX_ACTION_PREEDIT_CHANGED);
  g_autofree gchar *preedit = nimfx_get_text (&action);
  g_assert_cmpstr (preedit, ==, text);
  g_assert_cmpuint (nimfx_get_uint32 (&action), ==, 70000);
  for (guint i = 0; i < N_ATTRS; i++)
  {
    g_assert_cmpuint (nimfx_get_uint32 (&action), ==, NIMFX_PREEDIT_ATTR_UNDERLINE);
    g_assert_cmpuint (nimfx_get_uint32 (&action), ==, i);
    g_assert_cmpuint (nimfx_get_uint32 (&action), ==, i + 1);
  }
  g_assert_false (action.failed);
  g_assert_cmpuint (action.left, ==, 0);

  /* The server waits for the program once more. */
  send_key (program, 1, 3, 'L', NULL, 0);
  g_autoptr(NimfxMessage) third = receive_long_message (program);
  g_assert_cmpuint (third->serial, ==, 3);

  program_free (program);
}

/* A program that hangs must not stop the server for the other programs. */
static void
test_program_does_not_read (void)
{
  Program *hanging = program_new ();
  Program *other   = program_new ();
  gint64   start   = g_get_monotonic_time ();

  for (guint i = 1; hanging->connection; i++)
  {
    send_key (hanging, 1, i, 'L', NULL, 0);
    send_key (other, 1, i, '.', NULL, 0);
    g_autofree gchar *expected = g_strdup_printf ("%u:no", i);
    assert_received (other, expected);
    g_assert_cmpuint (i, <, 50);
  }
  g_assert_cmpint (g_get_monotonic_time () - start, <, 5 * G_TIME_SPAN_SECOND);
  g_assert_nonnull (other->connection);
  g_assert_cmpuint (server->priv->ics->len, ==, 1);

  program_free (other);
  program_free (hanging);
}

/* Nothing more arrives from this program, so only a failed answer tells that it
 * does not listen any more. */
static void
test_program_stops_reading (void)
{
  Program *program = program_new ();
  gchar    buffer[4096];

  send_key (program, 1, 1, 'L', NULL, 0);
  run_main_loop ();
  g_assert_nonnull (program->connection);

  /* This makes room for the rest of the answer. */
  while (recv (program->channel->fd, buffer, sizeof buffer, MSG_DONTWAIT) > 0)
    ;
  g_assert_cmpint (shutdown (program->channel->fd, SHUT_RD), ==, 0);
  run_main_loop ();
  g_assert_null (program->connection);
  program_free (program);
}

static void
test_program_ends (void)
{
  Program *program = program_new ();
  Program *other   = program_new ();

  send_key (program, 1, 1, 'a', NULL, 0);
  send_key (program, 1, 2, '!', NULL, 0);
  send_key (program, 1, 3, 'b', NULL, 0);
  assert_received (program, "1:handled start preedit(a,1)");
  g_clear_pointer (&program->channel, nimfx_channel_free);
  run_main_loop ();
  g_assert_null (program->connection);
  g_free (program);

  g_assert_cmpuint (server->priv->ics->len, ==, 1);
  send_key (other, 1, 1, 'a', NULL, 0);
  assert_received (other, "1:handled start preedit(a,1)");
  program_free (other);
}

static void
drain_replies (Program *program)
{
  NimfxMessage *message;

  run_main_loop ();
  if (program->channel == NULL)
    return;
  nimfx_channel_receive (program->channel);
  while ((message = nimfx_channel_take (program->channel)))
    nimfx_message_free (message);
}

static void
test_max_contexts_per_connection (void)
{
  Program *program = program_connect ();

  send_hello (program, NIMFX_PROTOCOL_MIN_VERSION, NIMFX_PROTOCOL_MAX_VERSION);
  drain_replies (program);
  g_assert_nonnull (program->connection);

  for (guint16 id = 1; id <= 4096; id++)
  {
    send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, id, 0);
    if (id % 64 == 0 || id == 4096)
      drain_replies (program);
  }
  g_assert_nonnull (program->connection);
  g_assert_cmpuint (server->priv->ics->len, ==, 4096);

  /* Re-creating an existing icid does not count against the cap. */
  send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, 1, 0);
  drain_replies (program);
  g_assert_nonnull (program->connection);
  g_assert_cmpuint (server->priv->ics->len, ==, 4096);

  /* Destroying one slot allows creating a new icid. */
  send_request (program, NIMFX_MESSAGE_DESTROY_CONTEXT, 4096, 0);
  send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, 4097, 0);
  drain_replies (program);
  g_assert_nonnull (program->connection);
  g_assert_cmpuint (server->priv->ics->len, ==, 4096);

  /* Exceeding 4096 disconnects the client cleanly. */
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*too many input contexts*");
  send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, 4098, 0);
  drain_replies (program);
  g_test_assert_expected_messages ();
  g_assert_null (program->connection);
  program_free (program);
}

static void
test_broken_channel_stops_processing_chunk (void)
{
  Program *program = program_connect ();

  /* Incompatible HELLO followed immediately by CREATE and FILTER in one chunk. */
  send_hello (program, 2, 3);
  send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, 1, 1);
  send_key (program, 1, 2, 'a', NULL, 0);
  assert_received (program, "version 0");
  g_assert_null (program->connection);
  program_free (program);

  /* 4097th CREATE_CONTEXT followed by FILTER in the same chunk stops immediately. */
  program = program_connect ();
  send_hello (program, NIMFX_PROTOCOL_MIN_VERSION, NIMFX_PROTOCOL_MAX_VERSION);
  drain_replies (program);
  for (guint16 id = 1; id <= 4096; id++)
  {
    send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, id, 0);
    if (id % 64 == 0 || id == 4096)
      drain_replies (program);
  }
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*too many input contexts*");
  send_request (program, NIMFX_MESSAGE_CREATE_CONTEXT, 4097, 0);
  send_key (program, 1, 99, 'a', NULL, 0);
  assert_received (program, "");
  g_test_assert_expected_messages ();
  g_assert_null (program->connection);
  program_free (program);
}

static void
test_set_use_preedit_during_pending_key (void)
{
  Program *program = program_new ();

  send_key (program, 1, 1, 'a', NULL, 0);
  assert_received (program, "1:handled start preedit(a,1)");
  send_key (program, 1, 2, '!', NULL, 0);
  assert_received (program, "");

  send_flag (program, NIMFX_MESSAGE_SET_USE_PREEDIT, 1, 3, FALSE);
  assert_received (program, "3:handled preedit(,0) end");
  send_flag (program, NIMFX_MESSAGE_SET_USE_PREEDIT, 1, 4, TRUE);
  assert_received (program, "4:handled start preedit(a,1)");

  nimfx_engine_finish_event (nimfx_service_ic_get_engine (g_ptr_array_index (server->priv->ics, 0)),
                             TRUE);
  assert_received (program, "2:handled");
  program_free (program);
}

static void
test_nim_ic_dispose_reentrancy_and_post_dispose (void)
{
  Program        *program = program_new ();
  NimfxServiceIC *ic      = g_object_ref (g_ptr_array_index (server->priv->ics, 0));

  send_key (program, 1, 1, '!', NULL, 0);
  run_main_loop ();
  send_request (program, NIMFX_MESSAGE_DESTROY_CONTEXT, 1, 2);
  assert_received (program, "2:handled, 1:handled");

  /* Post-dispose emissions must safely no-op when connection == NULL. */
  NIMFX_SERVICE_IC_GET_CLASS (ic)->emit_commit (ic, "after");
  NIMFX_SERVICE_IC_GET_CLASS (ic)->emit_beep (ic);
  g_assert_finalize_object (ic);
  program_free (program);

  /* Disposing the IC reentrantly inside RESET must not UAF. */
  program = program_new ();
  ic = g_ptr_array_index (server->priv->ics, 0);
  reset_target_ic = ic;
  dispose_ic_in_reset = TRUE;
  send_request (program, NIMFX_MESSAGE_RESET, 1, 10);
  run_main_loop ();
  g_assert_false (dispose_ic_in_reset);
  g_assert_nonnull (program->connection);
  reset_target_ic = NULL;
  program_free (program);
}

static void
test_has_device_pixels (void)
{
  Program        *program = program_new ();
  NimfxServiceIC *ic      = g_ptr_array_index (server->priv->ics, 0);

  g_assert_true (NIMFX_SERVICE_IC_GET_CLASS (ic)->has_device_pixels);
  program_free (program);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);

  gchar *schema_dir = nimfx_test_use_schemas (SCHEMA_SRCDIR);

  server = g_object_new (NIMFX_TYPE_SERVER, NULL);
  nimfx_test_add_language (server, NIMFX_SYSTEM_KEYBOARD_ID, test_engine_get_type ());

  g_test_add_func ("/nim/greeting", test_greeting);
  g_test_add_func ("/nim/one-reply-for-each-request", test_one_reply_for_each_request);
  g_test_add_func ("/nim/actions-without-a-request", test_actions_without_a_request);
  g_test_add_func ("/nim/slow-engine", test_slow_engine);
  g_test_add_data_func ("/nim/key-repeat", GUINT_TO_POINTER (65), test_key_repeat);
  g_test_add_data_func ("/nim/virtual-repeat", GUINT_TO_POINTER (0), test_key_repeat);
  g_test_add_func ("/nim/surrounding-text", test_surrounding_text);
  g_test_add_func ("/nim/invalid-requests", test_invalid_requests);
  g_test_add_func ("/nim/long-texts", test_long_texts);
  g_test_add_func ("/nim/program-does-not-read", test_program_does_not_read);
  g_test_add_func ("/nim/program-stops-reading", test_program_stops_reading);
  g_test_add_func ("/nim/program-ends", test_program_ends);
  g_test_add_func ("/nim/max-contexts", test_max_contexts_per_connection);
  g_test_add_func ("/nim/broken-channel-stops-chunk", test_broken_channel_stops_processing_chunk);
  g_test_add_func ("/nim/set-use-preedit-pending", test_set_use_preedit_during_pending_key);
  g_test_add_func ("/nim/dispose-reentrancy", test_nim_ic_dispose_reentrancy_and_post_dispose);
  g_test_add_func ("/nim/has-device-pixels", test_has_device_pixels);
  gint status = g_test_run ();

  g_assert_finalize_object (server);
  nimfx_test_remove_schemas (schema_dir);
  return status;
}

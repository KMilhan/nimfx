/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */


#ifndef __NIMFX_TEST_SERVER_H__
#define __NIMFX_TEST_SERVER_H__

#include "nimfx.h"
#include "nimfx-protocol-private.h"
#include <errno.h>
#include <glib/gstdio.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* For unit tests of programs that use NimfxIM: a server that runs in a thread of
 * the test and records the requests. A test links libnimfx-protocol.la. */

typedef enum
{
  TEST_SERVER_NORMAL,
  TEST_SERVER_HANGS,           /* reads nothing and answers nothing */
  TEST_SERVER_BEFORE_GREETING, /* closes the connection like the server of an old version */
  TEST_SERVER_OTHER_VERSION    /* knows only other versions of the protocol */
} TestServerBehavior;

/* The server composes the letters of each context, and commits them with a space.
 * "?" commits how much of the text it got. "*" has an answer from the future. "+"
 * makes the server send an event after the answer. A test can answer other keys. */
typedef struct
{
  gint          listener;   /* The thread closes it. */
  GThread      *thread;
  gint          stop;
  gint          behavior;
  GMutex        mutex;
  GString        *log;        /* The requests. "A" is the context that came first. */
  NimfxRectangle  last_cursor;
  NimfxEventKey   last_key;
  NimfxChannel   *channel;
  guint16       icids[8];
  GString      *texts[8];
} TestServer;

typedef NimfxStatus (*TestServerAnswer) (guint32     key,
                                         GByteArray *reply);

static TestServerAnswer test_server_answer_key;
static gchar           *test_server_directory;
static gchar           *test_server_path;

static void
test_server_log (TestServer  *server,
                 const gchar *format,
                 ...)
{
  va_list args;

  va_start (args, format);
  g_mutex_lock (&server->mutex);
  g_string_append_vprintf (server->log, format, args);
  g_string_append_c (server->log, ' ');
  g_mutex_unlock (&server->mutex);
  va_end (args);
}

static void
test_server_put_text (GByteArray  *message,
                      guint16      type,
                      const gchar *text)
{
  guint start = nimfx_begin_action (message, type);

  nimfx_put_text (message, text);
  if (type == NIMFX_ACTION_PREEDIT_CHANGED)
  {
    nimfx_put_uint32 (message, g_utf8_strlen (text, -1));
    nimfx_put_uint32 (message, NIMFX_PREEDIT_ATTR_UNDERLINE);
    nimfx_put_uint32 (message, 0);
    nimfx_put_uint32 (message, g_utf8_strlen (text, -1));
  }
  nimfx_end_action (message, start);
}

static void
test_server_put_action (GByteArray *message,
                        guint16     type)
{
  nimfx_end_action (message, nimfx_begin_action (message, type));
}

static void
test_server_commit (GString    *text,
                    GByteArray *message)
{
  if (text->len == 0)
    return;

  test_server_put_text (message, NIMFX_ACTION_COMMIT, text->str);
  test_server_put_text (message, NIMFX_ACTION_PREEDIT_CHANGED, "");
  test_server_put_action (message, NIMFX_ACTION_PREEDIT_END);
  g_string_truncate (text, 0);
}

static NimfxStatus
test_server_handle_key (TestServer  *server,
                        gchar        name,
                        GString     *text,
                        NimfxReader *body,
                        GByteArray  *reply)
{
  guint32               type  = nimfx_get_uint32 (body);
  G_GNUC_UNUSED guint32 state = nimfx_get_uint32 (body);
  guint32               key   = nimfx_get_uint32 (body);
  G_GNUC_UNUSED guint32 code  = nimfx_get_uint32 (body);
  guint32         surrounding = nimfx_get_uint32 (body);
  g_autofree gchar     *given = NULL;

  g_assert_false (body->failed);
  g_mutex_lock (&server->mutex);
  server->last_key = (NimfxEventKey) { (NimfxEventType) type, state, key, code };
  g_mutex_unlock (&server->mutex);
  test_server_log (server, type == NIMFX_EVENT_KEY_REPEAT ? "%c.repeat(%c)" : "%c.key(%c)",
                   name, key);

  if (key >= 'a' && key <= 'z')
  {
    if (text->len == 0)
      test_server_put_action (reply, NIMFX_ACTION_PREEDIT_START);
    g_string_append_c (text, key);
    test_server_put_text (reply, NIMFX_ACTION_PREEDIT_CHANGED, text->str);
    return NIMFX_STATUS_HANDLED;
  }

  switch (key)
  {
    case ' ':
      if (text->len == 0)
        return NIMFX_STATUS_NOT_HANDLED;
      test_server_commit (text, reply);
      return NIMFX_STATUS_HANDLED;
    case '?':
      if (surrounding == NIMFX_SURROUNDING_UNKNOWN)
        return NIMFX_STATUS_NEEDS_SURROUNDING;
      if (surrounding == NIMFX_SURROUNDING_TEXT)
      {
        g_autofree gchar *before = nimfx_get_text (body);
        g_assert_nonnull (before);
        given = g_strdup_printf ("%ld,%d", g_utf8_strlen (before, -1),
                                 (gint) nimfx_get_uint32 (body));
      }
      test_server_put_text (reply, NIMFX_ACTION_COMMIT, given ? given : "none");
      return NIMFX_STATUS_HANDLED;
    case '*':
      test_server_put_action (reply, 0);
      test_server_put_action (reply, 200);
      test_server_put_action (reply, NIMFX_ACTION_COMMIT); /* has no text */
      test_server_put_text (reply, NIMFX_ACTION_COMMIT, "ok");
      return NIMFX_STATUS_HANDLED;
    default:
      return test_server_answer_key ? test_server_answer_key (key, reply)
                                    : NIMFX_STATUS_NOT_HANDLED;
  }
}

static void
test_server_answer (TestServer   *server,
                    NimfxMessage *message)
{
  guint    index = 0;
  gboolean is_on;

  if (message->type == NIMFX_MESSAGE_HELLO)
  {
    gint behavior = g_atomic_int_get (&server->behavior);

    test_server_log (server, "hello");
    if (behavior == TEST_SERVER_BEFORE_GREETING)
    {
      server->channel->broken = TRUE;
      return;
    }

    GByteArray *reply = nimfx_message_new (NIMFX_MESSAGE_HELLO_REPLY, 0, NIMFX_PROTOCOL_MAGIC);
    nimfx_put_uint16 (reply, behavior == TEST_SERVER_OTHER_VERSION ? 0 : 1);
    nimfx_put_text (reply, "test");
    nimfx_channel_send (server->channel, reply);
    return;
  }

  while (server->icids[index] && server->icids[index] != message->icid)
    g_assert_cmpuint (++index, <, G_N_ELEMENTS (server->icids));

  gchar name = 'A' + index;

  if (message->type == NIMFX_MESSAGE_CREATE_CONTEXT)
  {
    g_assert_cmpuint (server->icids[index], ==, 0);
    server->icids[index] = message->icid;
    server->texts[index] = g_string_new (NULL);
  }
  g_assert_cmpuint (server->icids[index], !=, 0);

  GString     *text   = server->texts[index];
  GByteArray  *reply  = nimfx_message_new (NIMFX_MESSAGE_REPLY, message->icid, message->serial);
  NimfxStatus  status = NIMFX_STATUS_HANDLED;
  gboolean     event  = FALSE;

  nimfx_put_uint32 (reply, 0);

  switch (message->type)
  {
    case NIMFX_MESSAGE_CREATE_CONTEXT:
      test_server_log (server, "%c.create", name);
      break;
    case NIMFX_MESSAGE_DESTROY_CONTEXT:
      test_server_log (server, "%c.destroy", name);
      break;
    case NIMFX_MESSAGE_FILTER_EVENT:
      event  = message->data[8] == '+';
      status = test_server_handle_key (server, name, text, &message->body, reply);
      break;
    case NIMFX_MESSAGE_RESET:
      test_server_log (server, "%c.reset", name);
      test_server_commit (text, reply);
      break;
    case NIMFX_MESSAGE_FOCUS_IN:
      test_server_log (server, "%c.focus-in", name);
      break;
    case NIMFX_MESSAGE_FOCUS_OUT:
      test_server_log (server, "%c.focus-out", name);
      test_server_commit (text, reply);
      break;
    case NIMFX_MESSAGE_SET_CURSOR_LOCATION:
    {
      guint32 x = nimfx_get_uint32 (&message->body);
      guint32 y = nimfx_get_uint32 (&message->body);
      guint32 w = nimfx_get_uint32 (&message->body);
      guint32 h = nimfx_get_uint32 (&message->body);

      g_mutex_lock (&server->mutex);
      server->last_cursor = (NimfxRectangle) { (gint) x, (gint) y, (gint) w, (gint) h };
      g_mutex_unlock (&server->mutex);
      test_server_log (server, "%c.cursor(%d)", name, (gint) x);
      break;
    }
    case NIMFX_MESSAGE_SET_USE_PREEDIT:
      is_on = nimfx_get_uint32 (&message->body);
      test_server_log (server, "%c.use-preedit(%d)", name, is_on);
      /* From now on, the popup shows the text. */
      if (!is_on && text->len > 0)
      {
        test_server_put_text (reply, NIMFX_ACTION_PREEDIT_CHANGED, "");
        test_server_put_action (reply, NIMFX_ACTION_PREEDIT_END);
      }
      break;
    case NIMFX_MESSAGE_SET_PASSWORD_MODE:
      is_on = nimfx_get_uint32 (&message->body);
      test_server_log (server, "%c.password(%d)", name, is_on);
      if (is_on)
        test_server_commit (text, reply);
      break;
    default:
      g_assert_not_reached ();
  }

  memcpy (reply->data + sizeof (NimfxHeader), &status, sizeof status);
  if (message->serial)
    nimfx_channel_send (server->channel, reply);
  else
    g_byte_array_unref (reply);

  if (event)
  {
    GByteArray *later = nimfx_message_new (NIMFX_MESSAGE_EVENT, message->icid, 0);
    test_server_put_text (later, NIMFX_ACTION_COMMIT, "later");
    nimfx_channel_send (server->channel, later);
  }
}

static void
test_server_drop_connection (TestServer *server)
{
  g_clear_pointer (&server->channel, nimfx_channel_free);
  for (guint i = 0; i < G_N_ELEMENTS (server->icids); i++)
  {
    server->icids[i] = 0;
    if (server->texts[i])
      g_string_free (server->texts[i], TRUE);
    server->texts[i] = NULL;
  }
}

static gpointer
test_server_run (gpointer data)
{
  TestServer *server   = (TestServer *) data;
  const gint  listener = server->listener;

  while (!g_atomic_int_get (&server->stop))
  {
    struct pollfd poll_fd = { server->channel ? server->channel->fd : listener, POLLIN, 0 };

    if (g_atomic_int_get (&server->behavior) == TEST_SERVER_HANGS || poll (&poll_fd, 1, 5) <= 0)
    {
      g_usleep (1000);
      continue;
    }

    if (server->channel == NULL)
    {
      gint fd = accept (listener, NULL, NULL);
      g_assert_cmpint (fd, >=, 0);
      server->channel = nimfx_channel_new (fd);
      continue;
    }

    NimfxMessage *message;

    nimfx_channel_receive (server->channel);
    while ((message = nimfx_channel_take (server->channel)))
    {
      test_server_answer (server, message);
      nimfx_message_free (message);
    }
    if (server->channel->broken)
      test_server_drop_connection (server);
  }

  test_server_drop_connection (server);
  close (listener);
  return NULL;
}

/* Call this first in main (), because GLib reads XDG_RUNTIME_DIR only once. */
static inline void
test_server_init (void)
{
  g_autofree gchar *true_path = g_find_program_in_path ("true");
  g_assert_nonnull (true_path);

  test_server_directory = g_dir_make_tmp ("nimfx-test-XXXXXX", NULL);
  g_assert_nonnull (test_server_directory);
  g_setenv ("XDG_RUNTIME_DIR", test_server_directory, TRUE);

  g_autofree gchar *runtime = g_build_filename (test_server_directory, "nimfx", NULL);
  g_autofree gchar *bin     = g_build_filename (test_server_directory, "bin", NULL);
  g_autofree gchar *program = g_build_filename (bin, "nimfx", NULL);

  g_assert_cmpint (g_mkdir (runtime, 0700), ==, 0);
  test_server_path = g_build_filename (runtime, "socket", NULL);

  /* A program without a server starts one. This stands in for a server that has
   * started but does not listen yet. */
  g_assert_cmpint (g_mkdir (bin, 0700), ==, 0);
  g_assert_cmpint (symlink (true_path, program), ==, 0);
  g_setenv ("PATH", bin, TRUE);
}

static inline void
test_server_exit (void)
{
  g_autofree gchar *runtime = g_build_filename (test_server_directory, "nimfx", NULL);
  g_autofree gchar *bin     = g_build_filename (test_server_directory, "bin", NULL);
  g_autofree gchar *program = g_build_filename (bin, "nimfx", NULL);

  g_unlink (program);
  g_rmdir (bin);
  g_rmdir (runtime);
  g_rmdir (test_server_directory);
  g_clear_pointer (&test_server_path, g_free);
  g_clear_pointer (&test_server_directory, g_free);
}

static inline gint
test_server_listen (void)
{
  struct sockaddr_un address  = { AF_UNIX, "" };
  gint               listener = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  if (g_strlcpy (address.sun_path, test_server_path, sizeof address.sun_path) >= sizeof address.sun_path)
    g_error ("The test socket path is too long: %s", test_server_path);
  if (listener < 0 || bind (listener, (struct sockaddr *) &address, sizeof address) != 0 ||
      listen (listener, 5) != 0)
    g_error ("There is no socket for the test: %s", g_strerror (errno));
  /* Like the real server. The client also notices the server by this change. */
  g_assert_cmpint (g_chmod (test_server_path, 0600), ==, 0);

  return listener;
}

static inline TestServer *
test_server_start (TestServerBehavior behavior)
{
  TestServer *server = g_new0 (TestServer, 1);

  g_mutex_init (&server->mutex);
  server->log      = g_string_new (NULL);
  server->behavior = behavior;
  server->listener = test_server_listen ();
  server->thread   = g_thread_new ("server", test_server_run, server);

  return server;
}

static inline void
test_server_stop (TestServer *server)
{
  g_atomic_int_set (&server->stop, TRUE);
  g_thread_join (server->thread);
  g_assert_cmpint (g_unlink (test_server_path), ==, 0);
  g_string_free (server->log, TRUE);
  g_mutex_clear (&server->mutex);
  g_free (server);
}

static inline NimfxRectangle G_GNUC_UNUSED
test_server_get_last_cursor (TestServer *server)
{
  NimfxRectangle rect;

  g_mutex_lock (&server->mutex);
  rect = server->last_cursor;
  g_mutex_unlock (&server->mutex);
  return rect;
}

static inline NimfxEventKey G_GNUC_UNUSED
test_server_get_last_key (TestServer *server)
{
  NimfxEventKey key;

  g_mutex_lock (&server->mutex);
  key = server->last_key;
  g_mutex_unlock (&server->mutex);
  return key;
}

/* Waits until the server has got exactly these requests, with or without the
 * main loop of the program. */
static inline void
test_server_assert_requests (TestServer  *server,
                             const gchar *expected,
                             gboolean     run_main_loop)
{
  gint64            deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
  g_autofree gchar *found    = NULL;

  while (g_strcmp0 (found, expected) != 0 && g_get_monotonic_time () < deadline)
  {
    if (run_main_loop)
      g_main_context_iteration (NULL, FALSE);
    g_usleep (1000);
    g_free (found);
    g_mutex_lock (&server->mutex);
    found = g_strchomp (g_strdup (server->log->str));
    g_mutex_unlock (&server->mutex);
  }

  g_assert_cmpstr (found, ==, expected);
  g_mutex_lock (&server->mutex);
  g_string_truncate (server->log, 0);
  g_mutex_unlock (&server->mutex);
}

#endif /* __NIMFX_TEST_SERVER_H__ */

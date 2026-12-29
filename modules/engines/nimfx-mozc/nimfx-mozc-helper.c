/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-mozc-helper.c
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

#include "nimfx-profile-private.h"
#include "nimfx-mozc-helper.h"
#include <gio/gio.h>
#include <gio/gunixinputstream.h>
#include <gio/gunixoutputstream.h>
#include <glib-unix.h>
#include <signal.h>
#include <string.h>

#define READ_SIZE        4096
#define TIMER_MS         50
#define MAX_BUFFER_SIZE  (4 * 1024 * 1024)
#define MAX_QUICK_EXITS  2

typedef struct
{
  NimfxMozcSession  *session;
  gchar             *tokens;
  gint64             deadline;
  GError            *error;    /* Set if there will be no reply */
  NimfxMozcReplyFunc callback; /* NULL if nobody needs the reply */
  gpointer           user_data;
} Key;

typedef enum
{
  EXPECT_NOTHING,
  EXPECT_GREETING,
  EXPECT_NEW_SESSION,
  EXPECT_KEY,
  EXPECT_DELETION
} Expected;

struct _NimfxMozcSession
{
  NimfxMozcHelper *helper;
  gint             id; /* 0 if the helper has no session for this one */
};

struct _NimfxMozcHelper
{
  gchar            *program;
  gint              key_timeout_ms;
  gint              start_timeout_ms;
  gint              retry_delay_ms;
  gint64            retry_time;
  GError           *failure;

  GSubprocess      *process;
  GSource          *output;
  GString          *buffer;
  GSource          *timer;
  gboolean              has_started; /* It has answered a key. */
  gboolean              is_late;     /* A key could not wait for the start. */
  gboolean              write_failed;
  NimfxMozcHelperError  write_error_code;
  gchar                *write_error_message;
  guint                 consecutive_exits;

  Expected          expected;    /* The reply that comes next */
  gint64            deadline;
  gint              event_id;
  Key              *sent_key;    /* NULL also if nobody needs the reply */
  NimfxMozcSession *new_session;

  GQueue            keys;        /* Not sent yet */
  GArray           *unused_ids;  /* Sessions that the helper can delete */
  GPtrArray        *sessions;
};

G_DEFINE_QUARK (nimfx-mozc-helper-error-quark, nimfx_mozc_helper_error)

static void
clear_source (GSource **source)
{
  if (*source)
    g_source_destroy (*source);

  g_clear_pointer (source, g_source_unref);
}

static void
helper_stop (NimfxMozcHelper *helper)
{
  clear_source (&helper->output);
  clear_source (&helper->timer);

  if (helper->process)
    g_subprocess_force_exit (helper->process);

  g_clear_object (&helper->process);
  g_string_truncate (helper->buffer, 0);
  g_array_set_size (helper->unused_ids, 0);
  helper->expected     = EXPECT_NOTHING;
  helper->new_session  = NULL;
  helper->has_started  = FALSE;
  helper->is_late      = FALSE;
  helper->write_failed = FALSE;
  g_clear_pointer (&helper->write_error_message, g_free);

  for (guint i = 0; i < helper->sessions->len; i++)
    ((NimfxMozcSession *) g_ptr_array_index (helper->sessions, i))->id = 0;
}

/* Frees the key. The reply is NULL if the key has an error. */
static void
key_finish (Key                 *key,
            const NimfxMozcSexp *reply)
{
  if (key->callback)
    key->callback (reply, key->error, key->user_data);

  g_clear_error (&key->error);
  g_free (key->tokens);
  g_free (key);
}

/* For g_queue_find_custom (), which looks for 0. */
static gint
key_has_no_error (gconstpointer                key,
                  G_GNUC_UNUSED gconstpointer user_data)
{
  return ((const Key *) key)->error == NULL;
}

/* Gives up the keys of a session, or of all sessions if it is NULL. */
static void
helper_drop_keys (NimfxMozcHelper  *helper,
                  NimfxMozcSession *session,
                  const GError     *error)
{
  GList *link;

  if (helper->sent_key && (session == NULL || helper->sent_key->session == session))
    g_queue_push_head (&helper->keys, g_steal_pointer (&helper->sent_key));

  for (link = helper->keys.head; link; link = link->next)
  {
    Key *key = link->data;

    if (key->error == NULL && (session == NULL || key->session == session))
      key->error = g_error_copy (error);
  }

  /* A callback can add keys and free sessions, so this starts again each time. */
  while ((link = g_queue_find_custom (&helper->keys, NULL, key_has_no_error)))
  {
    Key *key = link->data;

    g_queue_delete_link (&helper->keys, link);
    key_finish (key, NULL);
  }
}

/* A failure that costs time must not repeat with every key, but a single exit
 * after a working session is cheap to notice. Repeated exits before the helper
 * answers any key escalate to FAILED so broken binaries enter the backoff. */
static void
helper_fail (NimfxMozcHelper     *helper,
             NimfxMozcHelperError code,
             const gchar         *reason)
{
  gboolean had_started = helper->has_started;

  if (code == NIMFX_MOZC_HELPER_ERROR_LOST)
  {
    if (had_started)
      helper->consecutive_exits = 0;
    else if (++helper->consecutive_exits >= MAX_QUICK_EXITS)
      code = NIMFX_MOZC_HELPER_ERROR_FAILED;
  }

  g_autoptr(GError) error = g_error_new_literal (NIMFX_MOZC_HELPER_ERROR, code, reason);

  g_warning ("nimfx-mozc: %s: %s", helper->program, reason);
  helper_stop (helper);

  if (code != NIMFX_MOZC_HELPER_ERROR_LOST)
  {
    helper->retry_time = g_get_monotonic_time () +
                         helper->retry_delay_ms * G_TIME_SPAN_MILLISECOND;
    g_clear_error (&helper->failure);
    helper->failure = g_error_copy (error);
  }

  helper_drop_keys (helper, NULL, error);
}

/* The helper forgets what was typed in this session. */
static void
session_close (NimfxMozcSession    *session,
               NimfxMozcHelperError code,
               const gchar         *reason)
{
  g_autoptr(GError) error  = g_error_new_literal (NIMFX_MOZC_HELPER_ERROR, code, reason);
  NimfxMozcHelper  *helper = session->helper;

  if (session->id != 0)
    g_array_append_val (helper->unused_ids, session->id);
  if (helper->new_session == session)
    helper->new_session = NULL;

  session->id = 0;
  helper_drop_keys (helper, session, error);
}

/* The key deadline includes the queue and CreateSession. Only a command that
 * exceeds its own deadline stops the helper for all sessions. */
static void
helper_expire_keys (NimfxMozcHelper *helper)
{
  gint64 now = g_get_monotonic_time ();

  for (;;)
  {
    Key *key = helper->sent_key ? helper->sent_key : g_queue_peek_head (&helper->keys);

    if (key == NULL || now < key->deadline)
      return;

    /* A late reply can contain text that the program has already entered. */
    if (helper->has_started)
      session_close (key->session, NIMFX_MOZC_HELPER_ERROR_BUSY, "the key waited too long");
    else
    {
      helper->is_late = TRUE;
      session_close (key->session, NIMFX_MOZC_HELPER_ERROR_STARTING, "the helper still starts");
    }
  }
}

static gboolean
helper_has_exited (NimfxMozcHelper *helper)
{
  return helper->process && g_subprocess_get_identifier (helper->process) == NULL;
}

static gboolean
on_timer (gpointer user_data)
{
  NimfxMozcHelper *helper = user_data;
  GSource         *self   = helper->timer;

  /* mozc_server inherits the pipe of the helper. While the server runs, the end
   * of the helper does not close the pipe. */
  if (helper->write_failed)
  {
    NimfxMozcHelperError code    = helper->write_error_code;
    g_autofree gchar    *message = g_steal_pointer (&helper->write_error_message);

    helper_fail (helper, code, message ? message : "write to helper failed");
  }
  else if (helper_has_exited (helper))
    helper_fail (helper, NIMFX_MOZC_HELPER_ERROR_LOST, "the process exited");
  else if (g_get_monotonic_time () >= helper->deadline)
    helper_fail (helper, NIMFX_MOZC_HELPER_ERROR_FAILED, "timed out waiting for a reply");
  else
    helper_expire_keys (helper);

  return helper->timer == self ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static void
helper_expect (NimfxMozcHelper *helper,
               Expected         expected)
{
  /* The first key starts mozc_server, which can take long after a login. */
  gint timeout_ms = helper->has_started ? helper->key_timeout_ms : helper->start_timeout_ms;

  helper->expected = expected;
  helper->deadline = g_get_monotonic_time () + timeout_ms * G_TIME_SPAN_MILLISECOND;

  if (helper->timer)
    return;

  helper->timer = g_timeout_source_new (TIMER_MS);
  g_source_set_callback (helper->timer, on_timer, helper, NULL);
  g_source_attach (helper->timer, NULL);
}

G_GNUC_PRINTF (3, 4)
static void
helper_send (NimfxMozcHelper *helper,
             Expected         expected,
             const gchar     *format,
             ...)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_MOZC_REQUEST, 0);
  g_autoptr(GString) line = g_string_new (NULL);
  va_list            args;

  g_string_append_printf (line, "(%d ", ++helper->event_id);
  va_start (args, format);
  g_string_append_vprintf (line, format, args);
  va_end (args);
  g_string_append_printf (line, ")\n");

  /* Only one command is in flight at a time, so a small line fits into the pipe
   * without blocking. If the write fails, arm an immediate timer so callbacks
   * still run asynchronously after the caller returns. */
  GOutputStream    *stdin_pipe  = g_subprocess_get_stdin_pipe (helper->process);
  g_autoptr(GError) write_error = NULL;
  gssize            written     = g_pollable_output_stream_write_nonblocking (
    G_POLLABLE_OUTPUT_STREAM (stdin_pipe), line->str, line->len, NULL, &write_error);

  helper_expect (helper, expected);

  if (written != (gssize) line->len)
  {
    gboolean broken_pipe = helper_has_exited (helper) ||
                           g_error_matches (write_error, G_IO_ERROR, G_IO_ERROR_BROKEN_PIPE);

    helper->write_failed     = TRUE;
    helper->write_error_code = broken_pipe ? NIMFX_MOZC_HELPER_ERROR_LOST
                                           : NIMFX_MOZC_HELPER_ERROR_FAILED;
    g_free (helper->write_error_message);
    helper->write_error_message = g_strdup (broken_pipe
                                              ? "the process exited"
                                              : (write_error ? write_error->message
                                                             : "short write to helper pipe"));
    clear_source (&helper->timer);
    helper->timer = g_timeout_source_new (0);
    g_source_set_callback (helper->timer, on_timer, helper, NULL);
    g_source_attach (helper->timer, NULL);
  }
}

/* Sends the next command if the helper has answered the last one. */
static void
helper_continue (NimfxMozcHelper *helper)
{
  Key *key = g_queue_peek_head (&helper->keys);

  if (helper->process == NULL || helper->write_failed || helper->expected != EXPECT_NOTHING)
    return;

  if (key && key->session->id != 0)
  {
    helper->sent_key = g_queue_pop_head (&helper->keys);
    helper_send (helper, EXPECT_KEY, "SendKey %d %s", key->session->id, key->tokens);
  }
  else if (key)
  {
    helper->new_session = key->session;
    helper_send (helper, EXPECT_NEW_SESSION, "CreateSession");
  }
  else if (helper->unused_ids->len > 0)
  {
    guint last = helper->unused_ids->len - 1;
    gint  id   = g_array_index (helper->unused_ids, gint, last);

    g_array_set_size (helper->unused_ids, last);
    helper_send (helper, EXPECT_DELETION, "DeleteSession %d", id);
  }
  else
  {
    clear_source (&helper->timer);
  }
}

static gboolean
reply_is_valid (NimfxMozcHelper     *helper,
                const NimfxMozcSexp *reply)
{
  if (helper->expected == EXPECT_GREETING)
    return nimfx_mozc_sexp_lookup (reply, "mozc-emacs-helper") != NULL;

  return helper->expected != EXPECT_NOTHING &&
         nimfx_mozc_sexp_lookup (reply, "error") == NULL &&
         nimfx_mozc_sexp_get_int (reply, "emacs-event-id", -1) == helper->event_id &&
         nimfx_mozc_sexp_get_int (reply, "emacs-session-id", 0) > 0;
}

static void
helper_take_reply (NimfxMozcHelper *helper,
                   const gchar     *line)
{
  g_autoptr(NimfxMozcSexp) reply    = nimfx_mozc_sexp_parse (line);
  Expected                 expected = helper->expected;

  if (reply == NULL || !reply_is_valid (helper, reply))
  {
    helper_fail (helper, NIMFX_MOZC_HELPER_ERROR_FAILED,
                 reply ? "unexpected reply" : "malformed reply");
    return;
  }

  gint id = nimfx_mozc_sexp_get_int (reply, "emacs-session-id", 0);

  /* The reply can arrive after the deadline and before the next timer tick. */
  helper_expire_keys (helper);
  helper->expected = EXPECT_NOTHING;
  helper->is_late  = FALSE;

  if (expected == EXPECT_NEW_SESSION && helper->new_session)
  {
    helper->new_session->id = id;
    helper->new_session     = NULL;
  }
  else if (expected == EXPECT_NEW_SESSION)
  {
    g_array_append_val (helper->unused_ids, id);
  }
  else if (expected == EXPECT_KEY)
  {
    helper->has_started       = TRUE;
    helper->consecutive_exits = 0;
    g_clear_error (&helper->failure);

    if (helper->sent_key)
      key_finish (g_steal_pointer (&helper->sent_key), reply);
  }

  helper_continue (helper);
}

static gchar *
buffer_take_line (GString  *buffer,
                  gboolean *has_embedded_nul)
{
  gchar *newline = memchr (buffer->str, '\n', buffer->len);

  if (newline == NULL)
    return NULL;

  gsize  len  = (gsize) (newline - buffer->str);
  gchar *line = NULL;

  *has_embedded_nul = memchr (buffer->str, '\0', len) != NULL;
  if (!*has_embedded_nul)
    line = g_strndup (buffer->str, len);

  g_string_erase (buffer, 0, len + 1);

  return line;
}

static gboolean
on_output (G_GNUC_UNUSED gint         fd,
           G_GNUC_UNUSED GIOCondition condition,
           gpointer                   user_data)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_MOZC_READ, 0);
  NimfxMozcHelper  *helper = user_data;
  g_autoptr(GError) error  = NULL;
  gchar             chunk[READ_SIZE];
  gchar            *line;
  gssize            size;

  size = g_pollable_input_stream_read_nonblocking (
    G_POLLABLE_INPUT_STREAM (g_subprocess_get_stdout_pipe (helper->process)),
    chunk, sizeof chunk, NULL, &error);

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
    return G_SOURCE_CONTINUE;

  if (size <= 0)
  {
    helper_fail (helper, NIMFX_MOZC_HELPER_ERROR_LOST,
                 error ? error->message : "the process exited");
    return G_SOURCE_REMOVE;
  }

  if (helper->buffer->len + (gsize) size > MAX_BUFFER_SIZE)
  {
    helper_fail (helper, NIMFX_MOZC_HELPER_ERROR_FAILED, "reply is too large");
    return G_SOURCE_REMOVE;
  }

  g_string_append_len (helper->buffer, chunk, size);

  while (helper->process != NULL)
  {
    gboolean has_embedded_nul = FALSE;

    line = buffer_take_line (helper->buffer, &has_embedded_nul);
    if (has_embedded_nul)
    {
      helper_fail (helper, NIMFX_MOZC_HELPER_ERROR_FAILED, "malformed reply");
      return G_SOURCE_REMOVE;
    }
    if (line == NULL)
      break;

    helper_take_reply (helper, line);
    g_free (line);
  }

  return helper->process ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static gboolean
helper_start (NimfxMozcHelper *helper,
              GError         **error)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_MOZC_START, 0);
  g_autoptr(GError) spawn_error = NULL;

  if (helper->process)
    return TRUE;

  if (g_get_monotonic_time () < helper->retry_time)
  {
    g_propagate_error (error, g_error_copy (helper->failure));
    return FALSE;
  }

  /* mozc_server creates only the last path level of its profile directory.
   * Without this parent it exits silently and SendKey fails 40 seconds later. */
  g_mkdir_with_parents (g_get_user_config_dir (), 0700);

  helper->process = g_subprocess_new (G_SUBPROCESS_FLAGS_STDIN_PIPE |
                                      G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                      G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                                      &spawn_error, helper->program, NULL);

  if (helper->process == NULL)
  {
    helper_fail (helper,
                 g_error_matches (spawn_error, G_SPAWN_ERROR, G_SPAWN_ERROR_NOENT) ?
                   NIMFX_MOZC_HELPER_ERROR_NOT_FOUND : NIMFX_MOZC_HELPER_ERROR_FAILED,
                 spawn_error->message);
    g_propagate_error (error, g_error_copy (helper->failure));
    return FALSE;
  }

  GInputStream  *stream       = g_subprocess_get_stdout_pipe (helper->process);
  GOutputStream *stdin_stream = g_subprocess_get_stdin_pipe (helper->process);

  g_unix_set_fd_nonblocking (
    g_unix_output_stream_get_fd (G_UNIX_OUTPUT_STREAM (stdin_stream)), TRUE, NULL);

  helper->output = g_unix_fd_source_new (
    g_unix_input_stream_get_fd (G_UNIX_INPUT_STREAM (stream)), G_IO_IN | G_IO_HUP | G_IO_ERR);
  g_source_set_callback (helper->output, G_SOURCE_FUNC (on_output), helper, NULL);
  g_source_attach (helper->output, NULL);
  helper_expect (helper, EXPECT_GREETING);

  return TRUE;
}

/**
 * nimfx_mozc_helper_new:
 * @program: the helper executable, searched in PATH
 * @key_timeout_ms: how long one key may wait for its reply
 * @start_timeout_ms: how long the helper and its server may need to start
 * @retry_delay_ms: how long to wait before a new attempt after a failure
 *
 * The process starts with the first key.
 */
NimfxMozcHelper *
nimfx_mozc_helper_new (const gchar *program,
                       gint         key_timeout_ms,
                       gint         start_timeout_ms,
                       gint         retry_delay_ms)
{
  NimfxMozcHelper *helper = g_new0 (NimfxMozcHelper, 1);

  /* A write to a dead helper must fail and not end the server. */
  signal (SIGPIPE, SIG_IGN);

  helper->program          = g_strdup (program);
  helper->key_timeout_ms   = key_timeout_ms;
  helper->start_timeout_ms = start_timeout_ms;
  helper->retry_delay_ms   = retry_delay_ms;
  helper->buffer           = g_string_new (NULL);
  helper->unused_ids       = g_array_new (FALSE, FALSE, sizeof (gint));
  helper->sessions         = g_ptr_array_new ();
  g_queue_init (&helper->keys);

  return helper;
}

/* Free the sessions first. */
void
nimfx_mozc_helper_free (NimfxMozcHelper *helper)
{
  g_return_if_fail (helper->sessions->len == 0);

  helper_stop (helper);
  g_clear_error (&helper->failure);
  g_string_free (helper->buffer, TRUE);
  g_array_unref (helper->unused_ids);
  g_ptr_array_unref (helper->sessions);
  g_free (helper->program);
  g_free (helper);
}

NimfxMozcSession *
nimfx_mozc_session_new (NimfxMozcHelper *helper)
{
  NimfxMozcSession *session = g_new0 (NimfxMozcSession, 1);

  session->helper = helper;
  g_ptr_array_add (helper->sessions, session);

  return session;
}

/* The callbacks of its keys are not called any more. */
void
nimfx_mozc_session_free (NimfxMozcSession *session)
{
  NimfxMozcHelper *helper = session->helper;

  nimfx_mozc_session_cancel (session);
  session_close (session, NIMFX_MOZC_HELPER_ERROR_LOST, "the session has ended");
  g_ptr_array_remove (helper->sessions, session);
  g_free (session);
  helper_continue (helper);
}

/* Returns FALSE if the helper does not know what was typed in this session. */
gboolean
nimfx_mozc_session_is_open (NimfxMozcSession *session)
{
  if (helper_has_exited (session->helper))
    helper_fail (session->helper, NIMFX_MOZC_HELPER_ERROR_LOST, "the process exited");

  return session->id != 0;
}

/**
 * nimfx_mozc_session_send_key:
 * @session: a #NimfxMozcSession
 * @tokens: the arguments of SendKey
 * @callback: (nullable): called once with the reply, after this function
 * @user_data: data for @callback
 * @error: return location for a #NimfxMozcHelperError
 *
 * Returns: %FALSE if the helper takes no keys now. Then @callback is not called.
 */
gboolean
nimfx_mozc_session_send_key (NimfxMozcSession  *session,
                             const gchar       *tokens,
                             NimfxMozcReplyFunc callback,
                             gpointer           user_data,
                             GError           **error)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_MOZC_KEY, 0);
  NimfxMozcHelper *helper = session->helper;

  if (!helper_start (helper, error))
    return FALSE;

  /* The user has waited for one key. The next ones go to the program at once. */
  if (helper->is_late)
  {
    g_set_error_literal (error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_STARTING,
                         "the helper still starts");
    return FALSE;
  }

  Key *key = g_new0 (Key, 1);

  key->session   = session;
  key->tokens    = g_strdup (tokens);
  key->deadline  = g_get_monotonic_time () + helper->key_timeout_ms * G_TIME_SPAN_MILLISECOND;
  key->callback  = callback;
  key->user_data = user_data;
  g_queue_push_tail (&helper->keys, key);
  helper_continue (helper);

  return TRUE;
}

/* The helper still gets the keys, but their callbacks are not called any more.
 * Returns TRUE if the helper has a key to answer. */
gboolean
nimfx_mozc_session_cancel (NimfxMozcSession *session)
{
  NimfxMozcHelper *helper  = session->helper;
  gboolean         waiting = FALSE;

  if (helper->sent_key && helper->sent_key->session == session)
  {
    helper->sent_key->callback = NULL;
    waiting = TRUE;
  }

  for (GList *link = helper->keys.head; link; link = link->next)
  {
    Key *key = link->data;

    if (key->session == session)
    {
      key->callback = NULL;
      waiting |= key->error == NULL;
    }
  }

  return waiting;
}

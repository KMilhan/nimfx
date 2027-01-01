/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-im.c
 * This file is part of Nimfx.
 *
 * Copyright (C) 2015-2019 Hodong Kim <cogniti@gmail.com>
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

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "nimfx-profile-private.h"
#include "nimfx-im.h"
#include "nimfx-protocol-private.h"
#include "nimfx-utils.h"
#include <errno.h>
#include <gio/gio.h>
#include <glib-unix.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

/* The server answers within milliseconds, and an engine that waits for another
 * program gives up after one second. After this time the server hangs, and the
 * program must go on without it. */
#define REPLY_TIMEOUT_MS 1500

/* Engines look at the text next to the cursor only. */
#define MAX_SURROUNDING_CHARS 1000

enum {
  PREEDIT_START,
  PREEDIT_END,
  PREEDIT_CHANGED,
  COMMIT,
  RETRIEVE_SURROUNDING,
  DELETE_SURROUNDING,
  BEEP,
  LAST_SIGNAL
};

static guint im_signals[LAST_SIGNAL] = { 0 };

typedef enum
{
  DISCONNECTED,
  GREETING, /* Waits for NIMFX_MESSAGE_HELLO_REPLY. */
  READY
} ConnectionState;

/* All contexts of a program share one connection. The mutex protects everything
 * here and the private data of the contexts. It is never held while handlers of
 * the program run, because they call this library again. */
static struct
{
  GMutex          mutex;
  GHashTable     *contexts; /* icid, NimfxIM without a reference */
  guint16         last_icid;
  gchar          *path;
  GFileMonitor   *monitor;

  ConnectionState state;
  NimfxChannel   *channel;
  GSource        *source;
  GSource        *output;
  guint32         last_serial;
  /* FALSE after the server did not answer in time. Until it answers again, keys
   * go to the program at once. */
  gboolean        patient;
  /* Identity at connect time. The pathname can already name another server
   * when the old one closes the connection. */
  struct stat     socket_info;
  gboolean        refused;
} connection = { .patient = TRUE };

typedef struct
{
  guint              type;
  gchar             *text;
  NimfxPreeditAttr **attrs;
  gint               cursor_pos;
  gint               offset;
  gint               n_chars;
} Action;

/* The types in the protocol have 16 bits. */
#define ACTION_KEEP_PREEDIT 0x10000
#define ACTION_INVALID      0x10001

struct _NimfxIMPrivate
{
  guint16            icid;
  /* Any thread can read the socket. Only the caller or the default main loop
   * delivers this context's actions, in the order in which they arrived. */
  GQueue             actions;
  GThread           *dispatching;
  GCond              idle;
  guint              source;
  GWeakRef           self;
  /* The preedit as the program has seen it. */
  gchar             *preedit_string;
  NimfxPreeditAttr **preedit_attrs;
  gint               cursor_pos;
  gint               committing;
  GThread           *committing_thread;
  /* Sent to each new server context. */
  gboolean           focused;
  gboolean           use_preedit;
  gboolean           password_mode;
  gboolean           has_cursor_area;
  NimfxRectangle     cursor_area;
  /* The answer to retrieve-surrounding. */
  gchar             *surrounding_text;
  gint               surrounding_cursor;
};

G_DEFINE_TYPE_WITH_PRIVATE (NimfxIM, nimfx_im, G_TYPE_OBJECT);

static void
action_free (Action *action)
{
  g_free (action->text);
  nimfx_preedit_attr_freev (action->attrs);
  g_free (action);
}

static Action *
action_new (guint type)
{
  Action *action = g_new0 (Action, 1);

  action->type = type;
  return action;
}

static gboolean on_actions (gpointer id);

static void
schedule_actions (NimfxIM *im)
{
  /* A signal handler can run a nested main loop while it waits for us. */
  if (im->priv->source)
    return;

  /* Run now. If a request holds the mutex, give the main loop time to sleep
   * before it tries again. */
  g_autoptr(GSource) source = g_timeout_source_new (10);
  g_source_set_ready_time (source, 0);
  g_source_set_callback (source, on_actions, GUINT_TO_POINTER (im->priv->icid), NULL);
  im->priv->source = g_source_attach (source, NULL);
}

static NimfxPreeditAttr **
read_preedit_attrs (NimfxReader *reader)
{
  gsize              n_attrs = reader->left / (3 * sizeof (guint32));
  NimfxPreeditAttr **attrs   = g_new0 (NimfxPreeditAttr *, n_attrs + 1);

  for (gsize i = 0; i < n_attrs; i++)
  {
    attrs[i] = g_new0 (NimfxPreeditAttr, 1);
    attrs[i]->type        = nimfx_get_uint32 (reader);
    attrs[i]->start_index = nimfx_get_uint32 (reader);
    attrs[i]->end_index   = nimfx_get_uint32 (reader);
  }

  return attrs;
}

static void
queue_actions (guint16 icid, NimfxReader *reader, gboolean asynchronous)
{
  NimfxIM    *im = g_hash_table_lookup (connection.contexts, GUINT_TO_POINTER (icid));
  NimfxReader data;
  guint16     type;

  while (im && nimfx_get_action (reader, &type, &data))
  {
    Action *action = action_new (type);

    switch (type)
    {
      case NIMFX_ACTION_PREEDIT_CHANGED:
        action->text       = nimfx_get_text (&data);
        action->cursor_pos = (gint) nimfx_get_uint32 (&data);
        action->attrs      = read_preedit_attrs (&data);
        break;
      case NIMFX_ACTION_COMMIT:
        action->text       = nimfx_get_text (&data);
        break;
      case NIMFX_ACTION_DELETE_SURROUNDING:
        action->offset     = (gint) nimfx_get_uint32 (&data);
        action->n_chars    = (gint) nimfx_get_uint32 (&data);
        break;
      default:
        break;
    }

    if (data.failed)
    {
      g_warning ("The server sent an action of type %d that is not valid", type);
      action->type = ACTION_INVALID;
    }

    g_queue_push_tail (&im->priv->actions, action);
  }

  if (im && asynchronous)
    schedule_actions (im);
}

/* Profiled separately from the toolkit handlers that the emission runs. */
#define EMIT_PROFILED(type, ...) G_STMT_START { \
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_CLIENT_SIGNAL, type); \
  g_signal_emit (__VA_ARGS__); \
} G_STMT_END

/* Takes ownership of the text and the attributes. */
static void
change_preedit (NimfxIM *im, gchar *text, NimfxPreeditAttr **attrs, gint cursor_pos)
{
  {
    NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_CLIENT_STATE, NIMFX_ACTION_PREEDIT_CHANGED);
    g_mutex_lock (&connection.mutex);
    g_free (im->priv->preedit_string);
    nimfx_preedit_attr_freev (im->priv->preedit_attrs);
    im->priv->preedit_string = text;
    im->priv->preedit_attrs  = attrs;
    im->priv->cursor_pos     = cursor_pos;
    g_mutex_unlock (&connection.mutex);
  }

  EMIT_PROFILED (NIMFX_ACTION_PREEDIT_CHANGED, im, im_signals[PREEDIT_CHANGED], 0);
}

static void
commit (NimfxIM *im, const gchar *text)
{
  GThread *previous = g_atomic_pointer_get (&im->priv->committing_thread);

  g_atomic_pointer_set (&im->priv->committing_thread, g_thread_self ());
  g_atomic_int_inc (&im->priv->committing);
  EMIT_PROFILED (NIMFX_ACTION_COMMIT, im, im_signals[COMMIT], 0, text);
  g_atomic_int_add (&im->priv->committing, -1);
  g_atomic_pointer_set (&im->priv->committing_thread, previous);
}

/* Queue both signals before changing the preedit. A handler of either signal
 * can already type the next character on a new connection. */
static void
keep_preedit (NimfxIM *im)
{
  Action *last = action_new (NIMFX_ACTION_COMMIT);

  last->text = g_strdup (im->priv->preedit_string);
  g_queue_push_head (&im->priv->actions, last);
  g_queue_push_head (&im->priv->actions, action_new (NIMFX_ACTION_PREEDIT_END));
}

/* A handler can call the library again. A different thread must first let
 * the current handler finish, without blocking the other input fields. */
static void
lock_context (NimfxIM *im)
{
  g_mutex_lock (&connection.mutex);
  while (im->priv->dispatching && im->priv->dispatching != g_thread_self ())
    g_cond_wait (&im->priv->idle, &connection.mutex);
}

static void
dispatch_and_unlock (NimfxIM *im)
{
  NimfxIMPrivate *priv = im->priv;
  gboolean        outer = priv->dispatching == NULL;
  Action         *action;

  priv->dispatching = g_thread_self ();
  while ((action = g_queue_pop_head (&priv->actions)))
  {
    gboolean handled = FALSE;

    if (action->type == ACTION_KEEP_PREEDIT)
    {
      if (*priv->preedit_string == '\0')
      {
        action_free (action);
        continue;
      }
      keep_preedit (im);
      action->type  = NIMFX_ACTION_PREEDIT_CHANGED;
      action->text  = g_strdup ("");
      action->attrs = g_new0 (NimfxPreeditAttr *, 1);
    }

    g_mutex_unlock (&connection.mutex);
    switch (action->type)
    {
      case NIMFX_ACTION_PREEDIT_START:
        EMIT_PROFILED (action->type, im, im_signals[PREEDIT_START], 0);
        break;
      case NIMFX_ACTION_PREEDIT_CHANGED:
        change_preedit (im, g_steal_pointer (&action->text),
                        g_steal_pointer (&action->attrs), action->cursor_pos);
        break;
      case NIMFX_ACTION_PREEDIT_END:
        EMIT_PROFILED (action->type, im, im_signals[PREEDIT_END], 0);
        break;
      case NIMFX_ACTION_COMMIT:
        commit (im, action->text);
        break;
      case NIMFX_ACTION_DELETE_SURROUNDING:
        EMIT_PROFILED (action->type, im, im_signals[DELETE_SURROUNDING], 0,
                       action->offset, action->n_chars, &handled);
        break;
      case NIMFX_ACTION_BEEP:
        EMIT_PROFILED (action->type, im, im_signals[BEEP], 0);
        break;
      default:
        g_debug ("Action %d is skipped", action->type);
        break;
    }

    action_free (action);
    g_mutex_lock (&connection.mutex);
  }

  if (priv->source)
    g_clear_handle_id (&priv->source, g_source_remove);

  if (outer)
  {
    priv->dispatching = NULL;
    g_cond_broadcast (&priv->idle);
  }
  g_mutex_unlock (&connection.mutex);
}

static gboolean
on_actions (gpointer id)
{
  if (!g_mutex_trylock (&connection.mutex))
    return G_SOURCE_CONTINUE;

  NimfxIM *context = connection.contexts ? g_hash_table_lookup (connection.contexts, id) : NULL;
  g_autoptr(GObject) retained = NULL;

  if (context && !g_source_is_destroyed (g_main_current_source ()))
  {
    context->priv->source = 0;
    /* A dispatcher on another thread drains the queue when its handler returns. */
    if (!context->priv->dispatching || context->priv->dispatching == g_thread_self ())
      retained = g_weak_ref_get (&context->priv->self);
  }

  if (retained)
    dispatch_and_unlock (context);
  else
    g_mutex_unlock (&connection.mutex);

  return G_SOURCE_REMOVE;
}

/* A program that sudo started uses the server of the user who logged in. In a
 * container the login user can be someone else, or unknown. */
static gboolean
is_own_socket (const struct stat *info)
{
  g_autofree gchar *text = NULL;
  gchar            *end;

  if (info->st_uid == geteuid ())
    return TRUE;

  if (!g_file_get_contents ("/proc/self/loginuid", &text, NULL, NULL))
    return FALSE;

  guint64 uid = g_ascii_strtoull (text, &end, 10);

  return end != text && uid == info->st_uid;
}

/* The functions from here on are called with the mutex. */

typedef struct
{
  guint32     serial;
  gboolean    answered;
  NimfxStatus status;
} Request;

static gboolean
on_output (G_GNUC_UNUSED gint         fd,
           G_GNUC_UNUSED GIOCondition condition,
           G_GNUC_UNUSED gpointer     user_data)
{
  if (!g_mutex_trylock (&connection.mutex))
    return G_SOURCE_CONTINUE;

  gboolean pending = FALSE;
  if (!g_source_is_destroyed (g_main_current_source ()))
  {
    pending = nimfx_channel_flush (connection.channel) &&
              nimfx_channel_has_output (connection.channel);
    if (!pending)
      g_clear_pointer (&connection.output, g_source_unref);
  }

  g_mutex_unlock (&connection.mutex);
  return pending;
}

static void
remove_source (GSource *source)
{
  g_source_destroy (source);
  g_source_unref (source);
}

static void
watch_output (void)
{
  if (connection.output || !nimfx_channel_has_output (connection.channel))
    return;

  connection.output = g_unix_fd_source_new (connection.channel->fd, G_IO_OUT);
  g_source_set_callback (connection.output, G_SOURCE_FUNC (on_output), NULL, NULL);
  g_source_attach (connection.output, NULL);
}

static void
send_message (GByteArray *message)
{
  /* Cursor and focus changes have no reply to wait for. */
  if (nimfx_channel_send (connection.channel, message))
    watch_output ();
}

static void
send_simple (NimfxIM *im, guint16 type, guint32 serial)
{
  send_message (nimfx_message_new (type, im->priv->icid, serial));
}

static void
send_flag (NimfxIM *im, guint16 type, guint32 serial, gboolean value)
{
  GByteArray *message = nimfx_message_new (type, im->priv->icid, serial);

  nimfx_put_uint32 (message, value);
  send_message (message);
}

static void
send_cursor_location (NimfxIM *im)
{
  GByteArray *message = nimfx_message_new (NIMFX_MESSAGE_SET_CURSOR_LOCATION,
                                           im->priv->icid, 0);

  nimfx_put_uint32 (message, im->priv->cursor_area.x);
  nimfx_put_uint32 (message, im->priv->cursor_area.y);
  nimfx_put_uint32 (message, im->priv->cursor_area.width);
  nimfx_put_uint32 (message, im->priv->cursor_area.height);
  send_message (message);
}

/* Gives the server a new context with everything that this one was told. */
static void
create_context (NimfxIM *im)
{
  send_simple (im, NIMFX_MESSAGE_CREATE_CONTEXT, 0);

  if (!im->priv->use_preedit)
    send_flag (im, NIMFX_MESSAGE_SET_USE_PREEDIT, 0, FALSE);
  if (im->priv->password_mode)
    send_flag (im, NIMFX_MESSAGE_SET_PASSWORD_MODE, 0, TRUE);
  if (im->priv->has_cursor_area)
    send_cursor_location (im);
  if (im->priv->focused)
    send_simple (im, NIMFX_MESSAGE_FOCUS_IN, 0);
}

static void
disconnect_from_server (void)
{
  GHashTableIter iter;
  gpointer       im;

  g_clear_pointer (&connection.source, remove_source);
  g_clear_pointer (&connection.output, remove_source);
  g_clear_pointer (&connection.channel, nimfx_channel_free);

  if (connection.state == READY)
  {
    g_hash_table_iter_init (&iter, connection.contexts);
    while (g_hash_table_iter_next (&iter, NULL, &im))
    {
      NimfxIM *context = im;
      g_queue_push_tail (&context->priv->actions, action_new (ACTION_KEEP_PREEDIT));
      schedule_actions (context);
    }
  }

  connection.state = DISCONNECTED;
}

static gboolean
same_socket (const struct stat *info)
{
  return info->st_dev          == connection.socket_info.st_dev &&
         info->st_ino          == connection.socket_info.st_ino &&
         info->st_ctim.tv_sec  == connection.socket_info.st_ctim.tv_sec &&
         info->st_ctim.tv_nsec == connection.socket_info.st_ctim.tv_nsec;
}

/* Only spawn the daemon when the runtime directory belongs to our own user,
 * so a GUI program run under sudo never starts a root daemon in the desktop
 * user's runtime directory. */
static gboolean
is_own_runtime_dir (void)
{
  struct stat info;

  return stat (g_get_user_runtime_dir (), &info) == 0 && info.st_uid == geteuid ();
}

/* Returns TRUE if the socket path still has a listening server. Used to tell a
 * live pre-greeting server apart from a crashed server's stale socket file. */
static gboolean
socket_is_listening (const gchar *path)
{
  struct sockaddr_un address = { .sun_family = AF_UNIX };

  if (path == NULL ||
      g_strlcpy (address.sun_path, path, sizeof address.sun_path) >= sizeof address.sun_path)
    return FALSE;

  gint fd = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

  if (fd < 0)
    return FALSE;

  gboolean alive = connect (fd, (struct sockaddr *) &address, sizeof address) == 0 ||
                   errno == EAGAIN || errno == EINPROGRESS;

  close (fd);

  return alive;
}

/* This program and the server come from different versions of Nimfx. */
static void
refuse_server (gboolean explicit_mismatch)
{
  struct stat info;
  gboolean    same = connection.path && stat (connection.path, &info) == 0 && same_socket (&info);

  connection.refused = same && (explicit_mismatch || socket_is_listening (connection.path));
  disconnect_from_server ();

  if (connection.refused)
    g_warning ("Nimfx was updated. To type with Nimfx in this program, "
               "log out and log in again.");
}

static void
handle_hello_reply (NimfxReader *body)
{
  guint16 version = nimfx_get_uint16 (body);

  if (body->failed ||
      version < NIMFX_PROTOCOL_MIN_VERSION || version > NIMFX_PROTOCOL_MAX_VERSION)
  {
    refuse_server (TRUE);
    return;
  }

  GHashTableIter iter;
  gpointer       im;

  connection.state   = READY;
  connection.patient = TRUE;

  g_hash_table_iter_init (&iter, connection.contexts);
  while (g_hash_table_iter_next (&iter, NULL, &im))
    create_context (im);
}

/* Handles what has arrived. The request is NULL if nobody waits for an answer. */
static void
handle_incoming (Request *request)
{
  NimfxMessage *message;

  nimfx_channel_receive (connection.channel);

  while (connection.channel && (message = nimfx_channel_take (connection.channel)))
  {
    NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_CLIENT_DISPATCH, message->type);

    if (connection.state == GREETING && message->type == NIMFX_MESSAGE_HELLO_REPLY)
    {
      handle_hello_reply (&message->body);
    }
    else if (connection.state == READY && message->type == NIMFX_MESSAGE_EVENT)
    {
      queue_actions (message->icid, &message->body, TRUE);
    }
    else if (connection.state == READY && message->type == NIMFX_MESSAGE_REPLY &&
             request && message->serial == request->serial)
    {
      request->answered = TRUE;
      request->status   = nimfx_get_uint32 (&message->body);
      queue_actions (message->icid, &message->body, FALSE);
    }
    else
    {
      g_debug ("A message of type %d is skipped", message->type);
    }

    nimfx_message_free (message);
  }

  if (connection.channel == NULL || !connection.channel->broken)
    return;

  /* A server from before the greeting does not know our first message and closes
   * the connection. */
  if (connection.state == GREETING)
    refuse_server (FALSE);
  else
    disconnect_from_server ();
}

static gboolean
on_incoming (G_GNUC_UNUSED gint         fd,
             G_GNUC_UNUSED GIOCondition condition,
             G_GNUC_UNUSED gpointer     user_data)
{
  /* The thread that has the mutex reads this message itself. */
  if (!g_mutex_trylock (&connection.mutex))
    return G_SOURCE_CONTINUE;

  if (!g_source_is_destroyed (g_main_current_source ()))
    handle_incoming (NULL);

  g_mutex_unlock (&connection.mutex);
  return G_SOURCE_CONTINUE;
}

/* Sends HELLO without waiting for the answer. FALSE means the caller may
 * need to start a server. */
static gboolean
connect_to_server (void)
{
  struct sockaddr_un address = { .sun_family = AF_UNIX };
  struct stat        info;

  if (connection.state != DISCONNECTED)
    return TRUE;

  /* A handler can dispose of the last context while a function still uses it. */
  if (connection.path == NULL)
    return FALSE;

  if (g_strlcpy (address.sun_path, connection.path, sizeof address.sun_path) >=
      sizeof address.sun_path)
    return TRUE;

  if (stat (connection.path, &info) != 0)
    return FALSE;

  if (!is_own_socket (&info))
  {
    g_debug ("%s belongs to another user", connection.path);
    return TRUE;
  }

  if (connection.refused && same_socket (&info))
    return TRUE;

  gint fd = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

  if (fd < 0)
  {
    g_warning ("Cannot create a socket: %s", g_strerror (errno));
    return TRUE;
  }

  if (connect (fd, (struct sockaddr *) &address, sizeof address) != 0)
  {
    gint error = errno;

    g_debug ("Cannot connect to %s: %s", connection.path, g_strerror (error));
    close (fd);

    /* EAGAIN means that a server is there, but takes no more connections. */
    return error == EAGAIN;
  }

#ifdef SO_PEERCRED
  struct ucred cred;
  socklen_t    cred_len = sizeof cred;

  if (getsockopt (fd, SOL_SOCKET, SO_PEERCRED, &cred, &cred_len) != 0 ||
      cred_len != sizeof cred || cred.uid != info.st_uid)
  {
    g_debug ("%s peer credentials rejected", connection.path);
    close (fd);
    return TRUE;
  }
#endif

  GByteArray *hello = nimfx_message_new (NIMFX_MESSAGE_HELLO, 0, NIMFX_PROTOCOL_MAGIC);

  nimfx_put_uint16 (hello, NIMFX_PROTOCOL_MIN_VERSION);
  nimfx_put_uint16 (hello, NIMFX_PROTOCOL_MAX_VERSION);

  if (!same_socket (&info))
    connection.patient = TRUE;
  connection.socket_info = info;
  connection.refused = FALSE;
  connection.channel = nimfx_channel_new (fd);
  connection.state   = GREETING;
  send_message (hello);

  connection.source = g_unix_fd_source_new (fd, G_IO_IN | G_IO_HUP | G_IO_ERR);
  g_source_set_callback (connection.source, G_SOURCE_FUNC (on_incoming), NULL, NULL);
  g_source_set_can_recurse (connection.source, TRUE);
  g_source_attach (connection.source, NULL);

  return TRUE;
}

/* Waits for the answer to the request, or for the greeting if request is NULL.
 * The program stands still here, so this never takes longer than the timeout. */
static void
wait_for_server (Request *request)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_WAIT, 0);
  gint64 deadline = g_get_monotonic_time () + REPLY_TIMEOUT_MS * G_TIME_SPAN_MILLISECOND;

  /* This thread polls for writes until it gets the reply. A second watch
   * would keep waking the main loop on a socket that is already writable. */
  g_clear_pointer (&connection.output, remove_source);
  while (connection.channel &&
         (request ? !request->answered : connection.state == GREETING))
  {
    gint64        left    = deadline - g_get_monotonic_time ();
    struct pollfd poll_fd = { .fd = connection.channel->fd, .events = POLLIN };

    if (left <= 0)
    {
      g_warning ("The input method server does not answer");
      connection.patient = FALSE;

      /* Its late answers belong to no request any more. The new connection
       * shows when the server works again. */
      if (request)
      {
        disconnect_from_server ();
        connect_to_server ();
      }

      break;
    }

    if (nimfx_channel_has_output (connection.channel))
      poll_fd.events |= POLLOUT;

    if (poll (&poll_fd, 1, (left + 999) / 1000) <= 0)
      continue;

    if (poll_fd.revents & POLLOUT)
      nimfx_channel_flush (connection.channel);
    if (poll_fd.revents & ~POLLOUT)
      handle_incoming (request);
  }

  if (connection.channel)
    watch_output ();
}

/* Without a running main loop, the old connection can still look ready.
 * Drain it before sending a key. Once sent, a key cannot safely be retried. */
static gboolean
connection_ended (void)
{
  struct pollfd fd = { .fd = connection.channel->fd };

  return connection.channel->broken || (poll (&fd, 1, 0) > 0 && (fd.revents & (POLLHUP | POLLERR)));
}

static gboolean
prepare_connection (gboolean wait_for_greeting)
{
  while (connection.channel && connection_ended ())
    handle_incoming (NULL);

  connect_to_server ();

  if (connection.state == GREETING)
  {
    handle_incoming (NULL);
    if (wait_for_greeting && connection.patient)
      wait_for_server (NULL);
  }

  return connection.state == READY;
}

/* Starts a request that the server answers. Requests with the serial number 0
 * get no answer. */
static Request
request_new (void)
{
  if (++connection.last_serial == 0)
    connection.last_serial = 1;

  return (Request) { .serial = connection.last_serial, .status = NIMFX_STATUS_NOT_HANDLED };
}

static void
spawn_server (void)
{
  g_autoptr(GError) error = NULL;

  /* Returns when the server has gone to the background, before it listens. */
  if (!g_spawn_command_line_sync ("nimfx", NULL, NULL, NULL, &error))
    g_debug ("Cannot start the server: %s", error->message);
}

static void
on_socket_file_changed (G_GNUC_UNUSED GFileMonitor *monitor,
                        G_GNUC_UNUSED GFile        *file,
                        G_GNUC_UNUSED GFile        *other_file,
                        GFileMonitorEvent           event_type,
                        G_GNUC_UNUSED gpointer      user_data)
{
  /* The file appears before the server listens on it. The server then sets the
   * file mode, so the second event covers a connection that came too early. */
  if (event_type != G_FILE_MONITOR_EVENT_CREATED &&
      event_type != G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED)
    return;

  g_mutex_lock (&connection.mutex);

  /* The last context can go while this waits for the mutex. */
  if (connection.monitor)
    connect_to_server ();

  g_mutex_unlock (&connection.mutex);
}

/* The functions from here on are called without the mutex. */

/* Sends a request without a body and waits for its answer. */
static void
request_simple (NimfxIM *im, guint16 type)
{
  Request request = request_new ();

  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_CLIENT_REQUEST, type);
  send_simple (im, type, request.serial);
  wait_for_server (&request);
}

static void
request_flag (NimfxIM *im, guint16 type, gboolean value)
{
  Request request = request_new ();

  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_CLIENT_REQUEST, type);
  send_flag (im, type, request.serial, value);
  wait_for_server (&request);
}

/**
 * nimfx_im_focus_out:
 * @im: a #NimfxIM
 *
 * Notifies the input method that the caller has lost focus. The input method
 * commits the text that is being composed before this function returns.
 */
void
nimfx_im_focus_out (NimfxIM *im)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_IM (im));

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (im));

  lock_context (im);
  im->priv->focused = FALSE;
  if (prepare_connection (FALSE))
    request_simple (im, NIMFX_MESSAGE_FOCUS_OUT);
  dispatch_and_unlock (im);
}

/**
 * nimfx_im_set_cursor_location:
 * @im: a #NimfxIM
 * @area: new location
 *
 * Notifies the input method that a change in cursor position has been made. The
 * location is the position of a window position in root window coordinates.
 * A location equal to the last one sent to the input method is not sent again.
 */
void
nimfx_im_set_cursor_location (NimfxIM              *im,
                              const NimfxRectangle *area)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_IM (im));
  g_return_if_fail (area != NULL);

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (im));

  g_mutex_lock (&connection.mutex);
  if (!im->priv->has_cursor_area ||
      memcmp (&im->priv->cursor_area, area, sizeof *area) != 0)
  {
    im->priv->cursor_area     = *area;
    im->priv->has_cursor_area = TRUE;
    if (connection.state == READY)
      send_cursor_location (im);
  }
  g_mutex_unlock (&connection.mutex);
}

/**
 * nimfx_im_set_use_preedit:
 * @im: a #NimfxIM
 * @use_preedit: whether the input method should use an on-the-spot input style
 *
 * If @use_preedit is %FALSE (default is %TRUE), then the input method may use
 * some other input styles, such as over-the-spot, off-the-spot or root-window.
 */
void
nimfx_im_set_use_preedit (NimfxIM  *im,
                          gboolean  use_preedit)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_IM (im));

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (im));

  use_preedit = !!use_preedit;
  lock_context (im);
  if (im->priv->use_preedit != use_preedit)
  {
    im->priv->use_preedit = use_preedit;
    if (connection.state == READY)
      request_flag (im, NIMFX_MESSAGE_SET_USE_PREEDIT, use_preedit);
  }
  dispatch_and_unlock (im);
}

/**
 * nimfx_im_set_password_mode:
 * @im: a #NimfxIM
 * @password_mode: whether the focused field takes a password
 *
 * While @password_mode is %TRUE (default is %FALSE), keys reach the application
 * as the system keyboard types them. The language that the user selected comes
 * back when it is %FALSE again.
 */
void
nimfx_im_set_password_mode (NimfxIM  *im,
                            gboolean  password_mode)
{
  g_debug (G_STRLOC ": %s: %d", G_STRFUNC, password_mode);

  g_return_if_fail (NIMFX_IS_IM (im));

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (im));

  password_mode = !!password_mode;
  lock_context (im);
  /* Toolkits call this on every focus change, so skip needless requests. */
  if (im->priv->password_mode != password_mode)
  {
    im->priv->password_mode = password_mode;
    if (connection.state == READY)
      request_flag (im, NIMFX_MESSAGE_SET_PASSWORD_MODE, password_mode);
  }
  dispatch_and_unlock (im);
}

/**
 * nimfx_im_set_surrounding:
 * @im: a #NimfxIM
 * @text: surrounding text
 * @len: the byte length of @text, or -1 if @text is nul-terminated.
 * @cursor_index: the character index of the cursor within @text.
 *
 * Sets surrounding text to input method. Call this function in a handler of
 * #NimfxIM::retrieve-surrounding, and return %TRUE from that handler. At other
 * times the input method does not use the text.
 */
void
nimfx_im_set_surrounding (NimfxIM    *im,
                          const char *text,
                          gint        len,
                          gint        cursor_index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_IM (im));
  g_return_if_fail (text != NULL);
  g_return_if_fail (len >= -1);

  if (!g_utf8_validate (text, len, NULL))
  {
    g_debug ("The surrounding text is not valid");
    return;
  }

  glong n_chars = g_utf8_strlen (text, len);
  glong cursor  = CLAMP (cursor_index, 0, n_chars);
  glong start   = MAX (cursor - MAX_SURROUNDING_CHARS, 0);
  glong end     = MIN (cursor + MAX_SURROUNDING_CHARS, n_chars);

  g_mutex_lock (&connection.mutex);
  g_free (im->priv->surrounding_text);
  im->priv->surrounding_text   = g_utf8_substring (text, start, end);
  im->priv->surrounding_cursor = cursor - start;
  g_mutex_unlock (&connection.mutex);
}

/**
 * nimfx_im_focus_in:
 * @im: a #NimfxIM
 *
 * Notifies the input method that the caller has gained focus.
 */
void
nimfx_im_focus_in (NimfxIM *im)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_IM (im));

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (im));

  lock_context (im);
  if (prepare_connection (FALSE))
    send_simple (im, NIMFX_MESSAGE_FOCUS_IN, 0);
  /* A new connection sends this after the greeting. */
  im->priv->focused = TRUE;
  dispatch_and_unlock (im);
}

/**
 * nimfx_im_get_preedit_string:
 * @im:         a #NimfxIM
 * @str:        (out) (transfer full): location to store the retrieved
 *              string. The string retrieved must be freed with g_free().
 * @attrs:      (out) (transfer full): location to store the retrieved
 *              attribute array. When you are done with this array, you
 *              must free it with nimfx_preedit_attr_freev().
 * @cursor_pos: (out) (transfer full): location to store position of cursor (in
 *              characters) within the preedit string.
 *
 * Retrieve the current preedit string, an array of attributes to apply to the
 * string and position of cursor within the preedit string from the input
 * method.
 */
void
nimfx_im_get_preedit_string (NimfxIM            *im,
                             gchar             **str,
                             NimfxPreeditAttr ***attrs,
                             gint               *cursor_pos)
{
  g_debug (G_STRLOC ":%s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_IM (im));

  g_mutex_lock (&connection.mutex);

  if (str)
    *str = g_strdup (im->priv->preedit_string);

  if (attrs)
    *attrs = nimfx_preedit_attrs_copy (im->priv->preedit_attrs);

  if (cursor_pos)
    *cursor_pos = im->priv->cursor_pos;

  g_mutex_unlock (&connection.mutex);
}

/**
 * nimfx_im_reset:
 * @im: a #NimfxIM
 *
 * Reset the input method. The input method commits the text that is being
 * composed before this function returns.
 */
void
nimfx_im_reset (NimfxIM *im)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_IM (im));

  /* Many programs reset the input method each time they get a text. By then the
   * next syllable has already begun, and it must stay in the preedit. */
  if (g_atomic_int_get (&im->priv->committing) > 0 &&
      g_atomic_pointer_get (&im->priv->committing_thread) == g_thread_self ())
    return;

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (im));

  lock_context (im);
  if (prepare_connection (FALSE))
    request_simple (im, NIMFX_MESSAGE_RESET);
  dispatch_and_unlock (im);
}

static NimfxStatus
filter_event (NimfxIM          *im,
              const NimfxEvent *event,
              NimfxSurrounding  surrounding)
{
  NimfxStatus status = NIMFX_STATUS_NOT_HANDLED;

  {
    NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_CLIENT_LOCK, 0);
    lock_context (im);
  }

  if (prepare_connection (TRUE))
  {
    NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_CLIENT_REQUEST, NIMFX_MESSAGE_FILTER_EVENT);
    Request     request = request_new ();
    GByteArray *message = nimfx_message_new (NIMFX_MESSAGE_FILTER_EVENT,
                                             im->priv->icid, request.serial);

    /* The handler can return TRUE and give no text. */
    if (surrounding == NIMFX_SURROUNDING_TEXT && im->priv->surrounding_text == NULL)
      surrounding = NIMFX_SURROUNDING_NONE;

    nimfx_put_uint32 (message, event->key.type);
    nimfx_put_uint32 (message, event->key.state);
    nimfx_put_uint32 (message, event->key.keyval);
    nimfx_put_uint32 (message, event->key.hardware_keycode);
    nimfx_put_uint32 (message, surrounding);

    if (surrounding == NIMFX_SURROUNDING_TEXT)
    {
      nimfx_put_text   (message, im->priv->surrounding_text);
      nimfx_put_uint32 (message, im->priv->surrounding_cursor);
      g_clear_pointer  (&im->priv->surrounding_text, g_free);
    }

    send_message (message);
    wait_for_server (&request);
    status = request.status;
  }

  dispatch_and_unlock (im);

  return status;
}

/* Asks the program for the text around the cursor. */
static NimfxSurrounding
retrieve_surrounding (NimfxIM *im)
{
  gboolean handled = FALSE;

  g_mutex_lock (&connection.mutex);
  g_clear_pointer (&im->priv->surrounding_text, g_free);
  g_mutex_unlock (&connection.mutex);

  EMIT_PROFILED (NIMFX_MESSAGE_FILTER_EVENT, im, im_signals[RETRIEVE_SURROUNDING], 0, &handled);

  return handled ? NIMFX_SURROUNDING_TEXT : NIMFX_SURROUNDING_NONE;
}

/**
 * nimfx_im_filter_event:
 * @im: a #NimfxIM
 * @event: a #NimfxEvent
 *
 * Let the input method handle the @event. If the input method hangs, this
 * function returns %FALSE after a short time.
 *
 * Returns: %TRUE if the input method handled the @event.
 */
gboolean
nimfx_im_filter_event (NimfxIM    *im,
                       NimfxEvent *event)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_CLIENT_FILTER, event ? event->key.type : -1);
  g_debug (G_STRLOC ":%s", G_STRFUNC);

  g_return_val_if_fail (NIMFX_IS_IM (im), FALSE);
  g_return_val_if_fail (event != NULL, FALSE);

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (im));

  NimfxStatus status = filter_event (im, event, NIMFX_SURROUNDING_UNKNOWN);

  if (status == NIMFX_STATUS_NEEDS_SURROUNDING)
    status = filter_event (im, event, retrieve_surrounding (im));

  return status == NIMFX_STATUS_HANDLED;
}

/**
 * nimfx_im_new:
 *
 * Creates a new #NimfxIM. This function starts the input method server if it
 * does not run, and does not wait for it.
 *
 * Several threads can use input contexts at the same time, but each thread needs its
 * own. Most signals are emitted while a function of this library runs. After a click on
 * a candidate, for example, no function runs, and the thread with the default main
 * context emits them.
 *
 * Returns: a new #NimfxIM
 */
NimfxIM *
nimfx_im_new ()
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return g_object_new (NIMFX_TYPE_IM, NULL);
}

static void
nimfx_im_init (NimfxIM *im)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  im->priv = nimfx_im_get_instance_private (im);
  g_weak_ref_init (&im->priv->self, im);
  g_cond_init (&im->priv->idle);
  im->priv->use_preedit    = TRUE;
  im->priv->preedit_string = g_strdup ("");
  im->priv->preedit_attrs  = g_new0 (NimfxPreeditAttr *, 1);

  g_mutex_lock (&connection.mutex);

  if (connection.contexts == NULL)
  {
    connection.contexts = g_hash_table_new (g_direct_hash, g_direct_equal);
    connection.path     = nimfx_get_socket_path ();

    g_autoptr(GFile) file = g_file_new_for_path (connection.path);

    connection.monitor = g_file_monitor_file (file, G_FILE_MONITOR_NONE, NULL, NULL);
    if (connection.monitor)
    {
      g_file_monitor_set_rate_limit (connection.monitor, 250);
      g_signal_connect (connection.monitor, "changed",
                        G_CALLBACK (on_socket_file_changed), NULL);
    }
  }

  if (g_hash_table_size (connection.contexts) == G_MAXUINT16)
  {
    g_critical ("This program has too many input contexts");
    g_mutex_unlock (&connection.mutex);
    return;
  }

  do
    im->priv->icid = ++connection.last_icid;
  while (im->priv->icid == 0 ||
         g_hash_table_contains (connection.contexts, GUINT_TO_POINTER (im->priv->icid)));

  g_hash_table_insert (connection.contexts, GUINT_TO_POINTER (im->priv->icid), im);

  if (connection.state == READY)
    create_context (im);
  else if (!connect_to_server () && is_own_runtime_dir ())
    spawn_server ();

  g_mutex_unlock (&connection.mutex);
}

static void
nimfx_im_dispose (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxIM *im = NIMFX_IM (object);

  g_mutex_lock (&connection.mutex);

  if (connection.contexts &&
      g_hash_table_lookup (connection.contexts, GUINT_TO_POINTER (im->priv->icid)) == im)
  {
    if (im->priv->source)
      g_clear_handle_id (&im->priv->source, g_source_remove);
    g_queue_clear_full (&im->priv->actions, (GDestroyNotify) action_free);
    g_hash_table_remove (connection.contexts, GUINT_TO_POINTER (im->priv->icid));

    if (connection.state == READY)
      send_simple (im, NIMFX_MESSAGE_DESTROY_CONTEXT, 0);

    if (g_hash_table_size (connection.contexts) == 0)
    {
      disconnect_from_server ();
      g_clear_pointer (&connection.contexts, g_hash_table_unref);
      g_clear_pointer (&connection.path, g_free);

      if (connection.monitor)
      {
        g_signal_handlers_disconnect_by_func (connection.monitor,
                                              on_socket_file_changed, NULL);
        g_file_monitor_cancel (connection.monitor);
        g_clear_object (&connection.monitor);
      }
    }
  }

  g_mutex_unlock (&connection.mutex);

  G_OBJECT_CLASS (nimfx_im_parent_class)->dispose (object);
}

static void
nimfx_im_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxIM *im = NIMFX_IM (object);

  g_free (im->priv->preedit_string);
  nimfx_preedit_attr_freev (im->priv->preedit_attrs);
  g_free (im->priv->surrounding_text);
  g_cond_clear (&im->priv->idle);
  g_weak_ref_clear (&im->priv->self);

  G_OBJECT_CLASS (nimfx_im_parent_class)->finalize (object);
}

static void
nimfx_im_class_init (NimfxIMClass *klass)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->dispose  = nimfx_im_dispose;
  object_class->finalize = nimfx_im_finalize;

  /**
   * NimfxIM::preedit-start:
   * @im: a #NimfxIM
   *
   * The #NimfxIM::preedit-start signal is emitted when a new preediting
   * sequence starts.
   */
  im_signals[PREEDIT_START] =
    g_signal_new (g_intern_static_string ("preedit-start"),
                  G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST,
                  G_STRUCT_OFFSET (NimfxIMClass, preedit_start),
                  NULL, NULL, NULL,
                  G_TYPE_NONE, 0);

  /**
   * NimfxIM::preedit-end:
   * @im: a #NimfxIM
   *
   * The #NimfxIM::preedit-end signal is emitted when a preediting sequence has
   * been completed or canceled.
   */
  im_signals[PREEDIT_END] =
    g_signal_new (g_intern_static_string ("preedit-end"),
                  G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST,
                  G_STRUCT_OFFSET (NimfxIMClass, preedit_end),
                  NULL, NULL, NULL,
                  G_TYPE_NONE, 0);

  /**
   * NimfxIM::preedit-changed:
   * @im: a #NimfxIM
   *
   * The #NimfxIM::preedit-changed signal is emitted whenever the preedit
   * sequence has been changed.
   */
  im_signals[PREEDIT_CHANGED] =
    g_signal_new (g_intern_static_string ("preedit-changed"),
                  G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST,
                  G_STRUCT_OFFSET (NimfxIMClass, preedit_changed),
                  NULL, NULL, NULL,
                  G_TYPE_NONE, 0);

  /**
   * NimfxIM::commit:
   * @im: a #NimfxIM
   * @text: text to commit
   *
   * The #NimfxIM::commit signal is emitted when a complete input sequence has
   * been entered by the user.
   */
  im_signals[COMMIT] =
    g_signal_new (g_intern_static_string ("commit"),
                  G_OBJECT_CLASS_TYPE (klass),
                  G_SIGNAL_RUN_LAST,
                  G_STRUCT_OFFSET (NimfxIMClass, commit),
                  NULL, NULL, NULL,
                  G_TYPE_NONE, 1,
                  G_TYPE_STRING);

  /**
   * NimfxIM::retrieve-surrounding:
   * @im: a #NimfxIM
   *
   * The #NimfxIM::retrieve-surrounding signal is emitted when the input method
   * requires the text surrounding the cursor. The callback should set the
   * input method surrounding text by calling the nimfx_im_set_surrounding()
   * method.
   *
   * Returns: %TRUE if the signal was handled.
   */
  im_signals[RETRIEVE_SURROUNDING] =
    g_signal_new (g_intern_static_string ("retrieve-surrounding"),
                  G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST,
                  G_STRUCT_OFFSET (NimfxIMClass, retrieve_surrounding),
                  g_signal_accumulator_true_handled, NULL, NULL,
                  G_TYPE_BOOLEAN, 0);

  /**
   * NimfxIM::delete-surrounding:
   * @im: a #NimfxIM
   * @offset:  the character offset from the cursor position of the text to be
   *           deleted. A negative value indicates a position before the cursor.
   * @n_chars: the number of characters to be deleted
   *
   * The #NimfxIM::delete-surrounding signal is emitted when the input method
   * needs to delete all or part of the text surrounding the cursor.
   *
   * Returns: %TRUE if the signal was handled.
   */
  im_signals[DELETE_SURROUNDING] =
    g_signal_new (g_intern_static_string ("delete-surrounding"),
                  G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST,
                  G_STRUCT_OFFSET (NimfxIMClass, delete_surrounding),
                  g_signal_accumulator_true_handled, NULL, NULL,
                  G_TYPE_BOOLEAN, 2,
                  G_TYPE_INT,
                  G_TYPE_INT);

  /**
   * NimfxIM::beep:
   * @im: a #NimfxIM
   *
   * The #NimfxIM::beep signal is emitted when the input method needs to beep,
   * if supported.
   */
  im_signals[BEEP] =
    g_signal_new (g_intern_static_string ("beep"),
                  G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST,
                  G_STRUCT_OFFSET (NimfxIMClass, beep),
                  NULL, NULL, NULL,
                  G_TYPE_NONE, 0);
}

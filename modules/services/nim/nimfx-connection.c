/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#include "config.h"
#include "nimfx-connection.h"
#include "nimfx-nim-ic.h"
#include <glib-unix.h>

#define HANDSHAKE_TIMEOUT_SECONDS   10
#define MAX_CONTEXTS_PER_CONNECTION 4096

struct _NimfxConnection
{
  NimfxChannel          *channel;
  GSource               *input;
  GSource               *output; /* NULL while the program takes everything at once */
  guint                  handshake_timeout;
  guint16                version; /* 0 before the greeting */
  GHashTable            *ics;
  NimfxConnectionClosed  closed;
  gpointer               user_data;
};

/* The context must not use the connection any more, even if something else still
 * has a reference to it. */
static void
destroy_context (gpointer ic)
{
  g_object_run_dispose (ic);
  g_object_unref (ic);
}

static gboolean
on_output (G_GNUC_UNUSED gint         fd,
           G_GNUC_UNUSED GIOCondition condition,
           gpointer                   user_data)
{
  NimfxConnection *connection = user_data;

  if (nimfx_channel_flush (connection->channel) &&
      nimfx_channel_has_output (connection->channel))
    return G_SOURCE_CONTINUE;

  g_clear_pointer (&connection->output, g_source_unref);

  return G_SOURCE_REMOVE;
}

/* Never waits for the program. Takes ownership of the message. */
void
nimfx_connection_send (NimfxConnection *connection,
                       GByteArray      *message)
{
  if (!nimfx_channel_send (connection->channel, message) ||
      !nimfx_channel_has_output (connection->channel) || connection->output)
    return;

  connection->output = g_unix_fd_source_new (connection->channel->fd, G_IO_OUT);
  g_source_set_callback (connection->output, G_SOURCE_FUNC (on_output), connection, NULL);
  g_source_attach (connection->output, NULL);
}

static void
handle_hello (NimfxConnection *connection,
              NimfxMessage    *message)
{
  guint16 lowest  = nimfx_get_uint16 (&message->body);
  guint16 highest = nimfx_get_uint16 (&message->body);

  if (message->type != NIMFX_MESSAGE_HELLO || message->body.failed)
  {
    g_debug ("A program does not greet the server");
    connection->channel->broken = TRUE;
    return;
  }

  GByteArray *reply   = nimfx_message_new (NIMFX_MESSAGE_HELLO_REPLY, 0, NIMFX_PROTOCOL_MAGIC);
  guint16     version = MIN (highest, NIMFX_PROTOCOL_MAX_VERSION);

  if (version < MAX (lowest, NIMFX_PROTOCOL_MIN_VERSION))
    version = 0;

  nimfx_put_uint16 (reply, version);
  nimfx_put_text (reply, PACKAGE_VERSION);
  nimfx_connection_send (connection, reply);

  connection->version = version;

  if (version == 0)
  {
    g_debug ("A program knows the protocol versions %d to %d only", lowest, highest);
    connection->channel->broken = TRUE;
  }
  else
  {
    g_clear_handle_id (&connection->handshake_timeout, g_source_remove);
  }
}

static void
handle_message (NimfxConnection *connection,
                NimfxMessage    *message)
{
  if (connection->version == 0)
  {
    handle_hello (connection, message);
    return;
  }

  gpointer    icid = GUINT_TO_POINTER (message->icid);
  NimfxNimIC *nic;

  if (message->type == NIMFX_MESSAGE_CREATE_CONTEXT)
  {
    if (!g_hash_table_contains (connection->ics, icid) &&
        g_hash_table_size (connection->ics) >= MAX_CONTEXTS_PER_CONNECTION)
    {
      g_warning ("A program created too many input contexts");
      connection->channel->broken = TRUE;
      return;
    }
    g_hash_table_insert (connection->ics, icid, nimfx_nim_ic_new (message->icid, connection));
  }

  if ((nic = g_hash_table_lookup (connection->ics, icid)))
  {
    nimfx_nim_ic_handle_message (nic, message);
  }
  else if (message->serial != 0)
  {
    /* The program must not wait for a context that is gone. */
    GByteArray *reply = nimfx_message_new (NIMFX_MESSAGE_REPLY, message->icid, message->serial);

    nimfx_put_uint32 (reply, NIMFX_STATUS_NOT_HANDLED);
    nimfx_connection_send (connection, reply);
  }

  if (message->type == NIMFX_MESSAGE_DESTROY_CONTEXT)
    g_hash_table_remove (connection->ics, icid);
}

static gboolean
on_handshake_timeout (gpointer user_data)
{
  NimfxConnection *connection = user_data;

  connection->handshake_timeout = 0;
  g_debug ("A program did not complete the handshake in time");
  connection->closed (connection, connection->user_data);

  return G_SOURCE_REMOVE;
}

static gboolean
on_input (G_GNUC_UNUSED gint         fd,
          G_GNUC_UNUSED GIOCondition condition,
          gpointer                   user_data)
{
  NimfxConnection *connection = user_data;
  NimfxMessage    *message;

  nimfx_channel_receive (connection->channel);

  while (!connection->channel->broken &&
         (message = nimfx_channel_take (connection->channel)))
  {
    handle_message (connection, message);
    nimfx_message_free (message);
  }

  if (!connection->channel->broken)
    return G_SOURCE_CONTINUE;

  connection->closed (connection, connection->user_data);

  return G_SOURCE_REMOVE;
}

/* Takes ownership of the socket. closed is called when the program is gone, and
 * has to free the connection. */
NimfxConnection *
nimfx_connection_new (gint                  fd,
                      NimfxConnectionClosed closed,
                      gpointer              user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxConnection *connection = g_new0 (NimfxConnection, 1);

  connection->channel   = nimfx_channel_new (fd);
  connection->ics       = g_hash_table_new_full (g_direct_hash, g_direct_equal,
                                                 NULL, destroy_context);
  connection->closed    = closed;
  connection->user_data = user_data;

  connection->input = g_unix_fd_source_new (fd, G_IO_IN | G_IO_HUP | G_IO_ERR);
  g_source_set_callback (connection->input, G_SOURCE_FUNC (on_input), connection, NULL);
  g_source_attach (connection->input, NULL);
  connection->handshake_timeout = g_timeout_add_seconds (HANDSHAKE_TIMEOUT_SECONDS,
                                                         on_handshake_timeout, connection);

  return connection;
}

void
nimfx_connection_free (NimfxConnection *connection)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_clear_handle_id (&connection->handshake_timeout, g_source_remove);
  g_hash_table_unref (connection->ics);

  g_source_destroy (connection->input);
  g_source_unref (connection->input);

  if (connection->output)
  {
    g_source_destroy (connection->output);
    g_source_unref (connection->output);
  }

  nimfx_channel_free (connection->channel);
  g_free (connection);
}

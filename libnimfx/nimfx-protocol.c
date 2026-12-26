/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-protocol.c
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
#include "nimfx-protocol-private.h"
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* A side that does not read for so long gets disconnected. */
#define MAX_PENDING_OUTPUT (2 * NIMFX_MAX_BODY_LENGTH)

G_STATIC_ASSERT (sizeof (NimfxHeader) == 12);

/* nimfx_channel_send() fills in the length. */
GByteArray *
nimfx_message_new (guint16 type, guint16 icid, guint32 serial)
{
  NimfxHeader header = { 0, type, icid, serial };
  GByteArray *bytes  = g_byte_array_sized_new (128);

  return g_byte_array_append (bytes, (const guint8 *) &header, sizeof header);
}

void
nimfx_message_free (NimfxMessage *message)
{
  g_free (message);
}

void
nimfx_put_uint16 (GByteArray *bytes, guint16 value)
{
  g_byte_array_append (bytes, (const guint8 *) &value, sizeof value);
}

void
nimfx_put_uint32 (GByteArray *bytes, guint32 value)
{
  g_byte_array_append (bytes, (const guint8 *) &value, sizeof value);
}

void
nimfx_put_text (GByteArray *bytes, const gchar *text)
{
  gsize             length = strlen (text);
  g_autofree gchar *valid  = NULL;

  /* Engines get text from other libraries, and the reader takes UTF-8 only. */
  if (!g_utf8_validate_len (text, length, NULL))
  {
    text   = valid = g_utf8_make_valid (text, length);
    length = strlen (text);
  }

  if (length > NIMFX_MAX_TEXT_LENGTH)
  {
    const gchar *end = g_utf8_find_prev_char (text, text + NIMFX_MAX_TEXT_LENGTH + 1);

    g_warning ("A text of %" G_GSIZE_FORMAT " bytes is too long and was cut", length);
    length = end - text;
  }

  nimfx_put_uint32 (bytes, length);
  g_byte_array_append (bytes, (const guint8 *) text, length);
}

/* Returns the position that nimfx_end_action() needs. */
guint
nimfx_begin_action (GByteArray *bytes, guint16 type)
{
  nimfx_put_uint16 (bytes, type);
  nimfx_put_uint16 (bytes, 0);
  nimfx_put_uint32 (bytes, 0);

  return bytes->len;
}

void
nimfx_end_action (GByteArray *bytes, guint start)
{
  guint32 length = bytes->len - start;

  memcpy (bytes->data + start - sizeof length, &length, sizeof length);
}

void
nimfx_reader_init (NimfxReader *reader, gconstpointer data, gsize length)
{
  reader->data   = data;
  reader->left   = length;
  reader->failed = FALSE;
}

static void
nimfx_reader_fail (NimfxReader *reader)
{
  reader->left   = 0;
  reader->failed = TRUE;
}

static const guint8 *
nimfx_reader_skip (NimfxReader *reader, gsize length)
{
  if (reader->failed || length > reader->left)
  {
    nimfx_reader_fail (reader);
    return NULL;
  }

  const guint8 *data = reader->data;

  reader->data += length;
  reader->left -= length;

  return data;
}

guint16
nimfx_get_uint16 (NimfxReader *reader)
{
  guint16       value = 0;
  const guint8 *data  = nimfx_reader_skip (reader, sizeof value);

  if (data)
    memcpy (&value, data, sizeof value);

  return value;
}

guint32
nimfx_get_uint32 (NimfxReader *reader)
{
  guint32       value = 0;
  const guint8 *data  = nimfx_reader_skip (reader, sizeof value);

  if (data)
    memcpy (&value, data, sizeof value);

  return value;
}

gchar *
nimfx_get_text (NimfxReader *reader)
{
  guint32       length = nimfx_get_uint32 (reader);
  const guint8 *data   = nimfx_reader_skip (reader, length);

  if (data == NULL)
    return NULL;

  /* This also refuses a text with a NUL byte. */
  if (!g_utf8_validate_len ((const gchar *) data, length, NULL))
  {
    nimfx_reader_fail (reader);
    return NULL;
  }

  return g_strndup ((const gchar *) data, length);
}

/* Returns FALSE after the last action. */
gboolean
nimfx_get_action (NimfxReader *reader, guint16 *type, NimfxReader *data)
{
  if (reader->failed || reader->left == 0)
    return FALSE;

  *type = nimfx_get_uint16 (reader);
  nimfx_get_uint16 (reader);

  guint32       length = nimfx_get_uint32 (reader);
  const guint8 *start  = nimfx_reader_skip (reader, length);

  if (start == NULL)
    return FALSE;

  nimfx_reader_init (data, start, length);

  return TRUE;
}

/* Takes ownership of the socket. */
NimfxChannel *
nimfx_channel_new (gint fd)
{
  NimfxChannel *channel = g_new0 (NimfxChannel, 1);

  channel->fd     = fd;
  channel->input  = g_byte_array_new ();
  channel->output = g_byte_array_new ();

  return channel;
}

void
nimfx_channel_free (NimfxChannel *channel)
{
  if (channel == NULL)
    return;

  close (channel->fd);
  g_byte_array_unref (channel->input);
  g_byte_array_unref (channel->output);
  g_free (channel);
}

static gboolean receive_chunk (NimfxChannel *channel);

/* After shutdown, only the bytes already in the socket can arrive. Keep all
 * of them, even if the last message spans several reads. */
static void
nimfx_channel_break (NimfxChannel *channel)
{
  if (shutdown (channel->fd, SHUT_RDWR) == 0)
    while (receive_chunk (channel))
      ;

  channel->broken       = TRUE;
  channel->output_start = channel->output->len;
}

/* Takes ownership of the message. Returns FALSE if the connection is broken. */
gboolean
nimfx_channel_send (NimfxChannel *channel, GByteArray *message)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_SEND, ((NimfxHeader *) message->data)->type);
  guint32 length = message->len - sizeof (NimfxHeader);

  if (channel->broken)
  {
    g_byte_array_unref (message);
    return FALSE;
  }

  memcpy (message->data + G_STRUCT_OFFSET (NimfxHeader, length), &length, sizeof length);
  g_byte_array_append (channel->output, message->data, message->len);
  g_byte_array_unref (message);

  return nimfx_channel_flush (channel);
}

/* Sends what the socket takes now. Returns FALSE if the connection is broken. */
gboolean
nimfx_channel_flush (NimfxChannel *channel)
{
  while (!channel->broken && nimfx_channel_has_output (channel))
  {
    gssize sent = send (channel->fd, channel->output->data + channel->output_start,
                        channel->output->len - channel->output_start,
                        MSG_DONTWAIT | MSG_NOSIGNAL);

    if (sent >= 0)
      channel->output_start += sent;
    else if (errno == EAGAIN || errno == EWOULDBLOCK)
      break;
    else if (errno != EINTR)
      nimfx_channel_break (channel);
  }

  if (channel->output->len - channel->output_start > MAX_PENDING_OUTPUT)
    nimfx_channel_break (channel);

  /* This never moves more bytes than it has sent. */
  if (channel->output_start >= channel->output->len - channel->output_start)
  {
    g_byte_array_remove_range (channel->output, 0, channel->output_start);
    channel->output_start = 0;
  }

  return !channel->broken;
}

gboolean
nimfx_channel_has_output (NimfxChannel *channel)
{
  return channel->output->len > channel->output_start;
}

static gboolean
receive_chunk (NimfxChannel *channel)
{
  guint8 buffer[16 * 1024];
  gssize received;

  do
    received = recv (channel->fd, buffer, sizeof buffer, MSG_DONTWAIT);
  while (received < 0 && errno == EINTR);

  if (received == 0 || (received < 0 && errno != EAGAIN && errno != EWOULDBLOCK))
    channel->broken = TRUE;

  if (received <= 0)
    return FALSE;

  if (channel->input_start > 0)
  {
    g_byte_array_remove_range (channel->input, 0, channel->input_start);
    channel->input_start = 0;
  }

  g_byte_array_append (channel->input, buffer, received);
  return TRUE;
}

/* Limit each turn to one read while the peer can still send more data. */
void
nimfx_channel_receive (NimfxChannel *channel)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_RECEIVE, 0);
  receive_chunk (channel);
}

/* Returns the next complete message, or NULL. */
NimfxMessage *
nimfx_channel_take (NimfxChannel *channel)
{
  gsize       left = channel->input->len - channel->input_start;
  NimfxHeader header;

  if (left < sizeof header)
    return NULL;

  memcpy (&header, channel->input->data + channel->input_start, sizeof header);

  if (channel->greeted ? header.length > NIMFX_MAX_BODY_LENGTH :
      header.serial != NIMFX_PROTOCOL_MAGIC || header.length > NIMFX_MAX_HELLO_LENGTH)
  {
    channel->broken      = TRUE;
    channel->input_start = channel->input->len;
    return NULL;
  }

  if (left < sizeof header + header.length)
    return NULL;

  NimfxMessage *message = g_malloc (sizeof (NimfxMessage) + header.length);

  message->type   = header.type;
  message->icid   = header.icid;
  message->serial = header.serial;
  memcpy (message->data, channel->input->data + channel->input_start + sizeof header,
          header.length);
  nimfx_reader_init (&message->body, message->data, header.length);
  channel->input_start += sizeof header + header.length;
  channel->greeted = TRUE;

  return message;
}

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-protocol.c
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


#include "nimfx-protocol-private.h"
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct
{
  NimfxChannel *program;
  NimfxChannel *server;
} Pair;

/* Two connected channels. A greeted pair takes messages of any type. */
static Pair
pair_new (gboolean greeted)
{
  gint fds[2];

  g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM, 0, fds), ==, 0);

  Pair pair = { nimfx_channel_new (fds[0]), nimfx_channel_new (fds[1]) };

  pair.program->greeted = greeted;
  pair.server->greeted  = greeted;

  return pair;
}

static void
pair_free (Pair *pair)
{
  nimfx_channel_free (pair->program);
  nimfx_channel_free (pair->server);
}

static void
write_all (gint          fd,
           gconstpointer data,
           gsize         length)
{
  g_assert_cmpint (write (fd, data, length), ==, length);
}

static NimfxMessage *
receive (NimfxChannel *channel)
{
  nimfx_channel_receive (channel);

  return nimfx_channel_take (channel);
}

static void
test_round_trip (void)
{
  Pair        pair    = pair_new (FALSE);
  GByteArray *message = nimfx_message_new (NIMFX_MESSAGE_HELLO, 0, NIMFX_PROTOCOL_MAGIC);
  NimfxReader action;
  guint16     type;

  nimfx_put_uint16 (message, 3);
  nimfx_put_uint16 (message, 0xffff);
  g_assert_true (nimfx_channel_send (pair.program, message));

  g_autoptr(NimfxMessage) hello = receive (pair.server);
  g_assert_nonnull (hello);
  g_assert_cmpuint (hello->type, ==, NIMFX_MESSAGE_HELLO);
  g_assert_cmpuint (nimfx_get_uint16 (&hello->body), ==, 3);
  g_assert_cmpuint (nimfx_get_uint16 (&hello->body), ==, 0xffff);
  g_assert_false (hello->body.failed);

  message = nimfx_message_new (NIMFX_MESSAGE_EVENT, 7, 0);
  guint start = nimfx_begin_action (message, NIMFX_ACTION_COMMIT);
  nimfx_put_text (message, "日本語");
  nimfx_end_action (message, start);
  nimfx_end_action (message, nimfx_begin_action (message, NIMFX_ACTION_BEEP));
  g_assert_true (nimfx_channel_send (pair.program, message));

  g_autoptr(NimfxMessage) event = receive (pair.server);
  g_assert_nonnull (event);
  g_assert_cmpuint (event->icid, ==, 7);
  g_assert_true (nimfx_get_action (&event->body, &type, &action));
  g_assert_cmpuint (type, ==, NIMFX_ACTION_COMMIT);
  g_autofree gchar *text = nimfx_get_text (&action);
  g_assert_cmpstr (text, ==, "日本語");
  g_assert_true (nimfx_get_action (&event->body, &type, &action));
  g_assert_cmpuint (type, ==, NIMFX_ACTION_BEEP);
  g_assert_cmpuint (action.left, ==, 0);
  g_assert_false (nimfx_get_action (&event->body, &type, &action));
  g_assert_false (event->body.failed);

  g_assert_null (receive (pair.server));
  g_assert_false (pair.server->broken);
  pair_free (&pair);
}

/* The kernel can cut the stream anywhere. */
static void
test_fragments (void)
{
  Pair                  pair   = pair_new (TRUE);
  g_autoptr(GByteArray) stream = g_byte_array_new ();
  guint                 count  = 0;

  for (guint i = 0; i < 20; i++)
  {
    GByteArray *message = nimfx_message_new (NIMFX_MESSAGE_REPLY, i, i);

    for (guint j = 0; j < i; j++)
      nimfx_put_uint32 (message, j);
    guint32 length = message->len - sizeof (NimfxHeader);
    memcpy (message->data, &length, sizeof length);
    g_byte_array_append (stream, message->data, message->len);
    g_byte_array_unref (message);
  }

  for (guint i = 0; i < stream->len; i += 13)
  {
    write_all (pair.program->fd, stream->data + i, MIN (13, stream->len - i));
    nimfx_channel_receive (pair.server);

    NimfxMessage *message;
    while ((message = nimfx_channel_take (pair.server)))
    {
      g_assert_cmpuint (message->icid, ==, count);
      g_assert_cmpuint (message->body.left, ==, count * sizeof (guint32));
      for (guint j = 0; j < count; j++)
        g_assert_cmpuint (nimfx_get_uint32 (&message->body), ==, j);
      nimfx_message_free (message);
      count++;
    }
  }

  g_assert_cmpuint (count, ==, 20);
  pair_free (&pair);
}

/* Reads a text from bytes that another program sent. */
static gchar *
read_text (const gchar *bytes,
           guint32      length,
           gsize        sent,
           gboolean    *failed)
{
  g_autoptr(GByteArray) body = g_byte_array_new ();
  NimfxReader           reader;

  nimfx_put_uint32 (body, length);
  g_byte_array_append (body, (const guint8 *) bytes, sent);
  nimfx_reader_init (&reader, body->data, body->len);

  gchar *text = nimfx_get_text (&reader);

  *failed = reader.failed;
  /* After an error there is nothing to read any more. */
  if (reader.failed)
  {
    g_assert_cmpuint (reader.left, ==, 0);
    g_assert_cmpuint (nimfx_get_uint32 (&reader), ==, 0);
    g_assert_null (nimfx_get_text (&reader));
  }

  return text;
}

static void
test_invalid_bodies (void)
{
  NimfxReader reader, action;
  guint16     type;
  gboolean    failed;

  g_autofree gchar *empty = read_text ("", 0, 0, &failed);
  g_assert_cmpstr (empty, ==, "");
  g_assert_false (failed);

  g_assert_null (read_text ("abc", 4, 3, &failed));           /* too short */
  g_assert_true (failed);
  g_assert_null (read_text ("abc", G_MAXUINT32, 3, &failed));
  g_assert_true (failed);
  g_assert_null (read_text ("\xed\x95", 2, 2, &failed));       /* half a character */
  g_assert_true (failed);
  g_assert_null (read_text ("a\0b", 3, 3, &failed));
  g_assert_true (failed);

  nimfx_reader_init (&reader, "abc", 3);
  g_assert_cmpuint (nimfx_get_uint32 (&reader), ==, 0);
  g_assert_true (reader.failed);
  g_assert_cmpuint (nimfx_get_uint16 (&reader), ==, 0);

  /* An action that claims to be longer than the message */
  g_autoptr(GByteArray) body = g_byte_array_new ();
  nimfx_put_uint16 (body, NIMFX_ACTION_COMMIT);
  nimfx_put_uint16 (body, 0);
  nimfx_put_uint32 (body, 1000);
  nimfx_put_uint32 (body, 0);
  nimfx_reader_init (&reader, body->data, body->len);
  g_assert_false (nimfx_get_action (&reader, &type, &action));
  g_assert_true (reader.failed);
}

/* The other side must not make this one wait for a body that never comes, or
 * reserve memory for it. */
static void
test_invalid_headers (void)
{
  const struct { gboolean greeted; NimfxHeader header; } cases[] = {
    { TRUE,  { NIMFX_MAX_BODY_LENGTH  + 1, NIMFX_MESSAGE_RESET, 1, 1 } },
    { TRUE,  { G_MAXUINT32,                NIMFX_MESSAGE_RESET, 1, 1 } },
    { FALSE, { NIMFX_MAX_HELLO_LENGTH + 1, NIMFX_MESSAGE_HELLO, 0, NIMFX_PROTOCOL_MAGIC } },
    /* The library from before the greeting */
    { FALSE, { 4,                          NIMFX_MESSAGE_HELLO, 0, 0 } }
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    Pair pair = pair_new (cases[i].greeted);

    write_all (pair.program->fd, &cases[i].header, sizeof cases[i].header);
    g_assert_null (receive (pair.server));
    g_assert_true (pair.server->broken);
    g_assert_null (nimfx_channel_take (pair.server));
    pair_free (&pair);
  }
}

/* What a program sent before it ended still counts. Half a message does not. */
static void
test_end_of_connection (void)
{
  Pair        pair   = pair_new (TRUE);
  NimfxHeader header = { 20, NIMFX_MESSAGE_RESET, 1, 1 };

  nimfx_channel_send (pair.program, nimfx_message_new (NIMFX_MESSAGE_RESET, 1, 5));
  write_all (pair.program->fd, &header, sizeof header);
  write_all (pair.program->fd, "short", 5);
  shutdown (pair.program->fd, SHUT_RDWR);

  g_autoptr(NimfxMessage) message = receive (pair.server);
  g_assert_nonnull (message);
  g_assert_cmpuint (message->serial, ==, 5);
  g_assert_null (receive (pair.server));
  g_assert_true (pair.server->broken);

  /* Nor does a write to the closed socket end this program. */
  nimfx_channel_send (pair.server, nimfx_message_new (NIMFX_MESSAGE_REPLY, 1, 5));
  g_assert_true (pair.server->broken);
  pair_free (&pair);
}

/* The socket takes only a part of a long message at once. */
static void
test_long_message (void)
{
  Pair              pair    = pair_new (TRUE);
  gint              size    = 4096;
  GByteArray       *message = nimfx_message_new (NIMFX_MESSAGE_EVENT, 9, 0);
  g_autofree gchar *text    = g_malloc (NIMFX_MAX_TEXT_LENGTH + 1);

  for (gsize i = 0; i < NIMFX_MAX_TEXT_LENGTH; i++)
    text[i] = 'a' + i % 26;
  text[NIMFX_MAX_TEXT_LENGTH] = '\0';
  g_assert_cmpint (setsockopt (pair.program->fd, SOL_SOCKET, SO_SNDBUF, &size, sizeof size), ==, 0);

  nimfx_put_text (message, text);
  gint64 start = g_get_monotonic_time ();
  g_assert_true (nimfx_channel_send (pair.program, message));
  g_assert_cmpint (g_get_monotonic_time () - start, <, G_TIME_SPAN_SECOND / 2);
  g_assert_true (nimfx_channel_has_output (pair.program));

  NimfxMessage *received = NULL;
  while (received == NULL)
  {
    received = receive (pair.server);
    g_assert_false (pair.server->broken);
    g_assert_true (nimfx_channel_flush (pair.program));
  }
  g_assert_false (nimfx_channel_has_output (pair.program));

  g_autofree gchar *copy = nimfx_get_text (&received->body);
  g_assert_cmpstr (copy, ==, text);
  nimfx_message_free (received);
  pair_free (&pair);
}

/* A program that hangs must neither stop the server nor use up its memory. */
static void
test_other_side_does_not_read (void)
{
  Pair              pair  = pair_new (TRUE);
  g_autofree gchar *text  = g_strnfill (NIMFX_MAX_TEXT_LENGTH, 'x');
  gint64            start = g_get_monotonic_time ();
  guint             sent  = 0;

  while (!pair.program->broken)
  {
    GByteArray *message = nimfx_message_new (NIMFX_MESSAGE_EVENT, 1, 0);

    nimfx_put_text (message, text);
    nimfx_channel_send (pair.program, message);
    g_assert_cmpuint (++sent, <, 100);
  }
  g_assert_cmpint (g_get_monotonic_time () - start, <, G_TIME_SPAN_SECOND);
  pair_free (&pair);
}

/* A program that is always a little behind must not use up the memory either. */
static void
test_other_side_reads_slowly (void)
{
  Pair              pair   = pair_new (TRUE);
  gint              size   = 4096;
  gsize             length = 64 * 1024;
  g_autofree gchar *text   = g_strnfill (length, 'x');

  g_assert_cmpint (setsockopt (pair.program->fd, SOL_SOCKET, SO_SNDBUF, &size, sizeof size), ==, 0);

  for (guint i = 0; i < 200; i++)
  {
    GByteArray *message = nimfx_message_new (NIMFX_MESSAGE_EVENT, i, 0);

    nimfx_put_text (message, text);
    g_assert_true (nimfx_channel_send (pair.program, message));

    /* Two messages stay on the way. */
    while (i >= 2)
    {
      g_autoptr(NimfxMessage) received = receive (pair.server);

      g_assert_true (nimfx_channel_flush (pair.program));
      if (received != NULL)
      {
        g_assert_cmpuint (received->icid, ==, i - 2);
        g_autofree gchar *copy = nimfx_get_text (&received->body);
        g_assert_cmpstr (copy, ==, text);
        break;
      }
    }
    g_assert_cmpuint (pair.program->output->len, <, 8 * length);
  }

  pair_free (&pair);
}

/* After the connection is broken, a program that only sends must not collect the
 * messages, and the loop that waits for the socket must notice the end. */
static void
test_send_fails (void)
{
  Pair          pair    = pair_new (TRUE);
  struct pollfd poll_fd = { .fd = pair.program->fd, .events = POLLIN };

  /* This reply spans more than one read. */
  g_autofree gchar *text  = g_strnfill (32000, 'a');
  GByteArray       *reply = nimfx_message_new (NIMFX_MESSAGE_REPLY, 1, 5);
  nimfx_put_text (reply, text);
  g_assert_true (nimfx_channel_send (pair.server, reply));
  g_assert_false (nimfx_channel_has_output (pair.server));
  /* The other side goes on sending, so there is no end to read. */
  g_assert_cmpint (shutdown (pair.server->fd, SHUT_RD), ==, 0);

  for (guint i = 0; i < 3; i++)
  {
    g_assert_false (nimfx_channel_send (pair.program, nimfx_message_new (NIMFX_MESSAGE_RESET, 1, 6)));
    g_assert_false (nimfx_channel_has_output (pair.program));
    g_assert_cmpuint (pair.program->output->len, ==, 0);
  }

  g_autoptr(NimfxMessage) message = receive (pair.program);
  g_assert_nonnull (message);
  g_assert_cmpuint (message->serial, ==, 5);
  g_autofree gchar *received = nimfx_get_text (&message->body);
  g_assert_cmpstr (received, ==, text);
  g_assert_cmpint (poll (&poll_fd, 1, 0), ==, 1);
  pair_free (&pair);
}

/* Engines get text from other libraries. */
static void
test_text_of_engines (void)
{
  g_autoptr(GByteArray) body = g_byte_array_new ();
  g_autoptr(GString)    text = g_string_new (NULL);
  NimfxReader           reader;

  nimfx_put_text (body, "a\xff" "b");
  while (text->len <= NIMFX_MAX_TEXT_LENGTH)
    g_string_append (text, "가나다");
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*too long*");
  nimfx_put_text (body, text->str);
  g_test_assert_expected_messages ();

  nimfx_reader_init (&reader, body->data, body->len);
  g_autofree gchar *repaired = nimfx_get_text (&reader);
  g_assert_cmpstr (repaired, ==, "a\xef\xbf\xbd" "b");
  g_autofree gchar *cut = nimfx_get_text (&reader);
  g_assert_nonnull (cut);
  g_assert_cmpuint (strlen (cut), >, NIMFX_MAX_TEXT_LENGTH - 3);
  g_assert_cmpuint (strlen (cut), <=, NIMFX_MAX_TEXT_LENGTH);
  g_assert_true (g_str_has_prefix (text->str, cut));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/protocol/round-trip", test_round_trip);
  g_test_add_func ("/protocol/fragments", test_fragments);
  g_test_add_func ("/protocol/invalid-bodies", test_invalid_bodies);
  g_test_add_func ("/protocol/invalid-headers", test_invalid_headers);
  g_test_add_func ("/protocol/end-of-connection", test_end_of_connection);
  g_test_add_func ("/protocol/long-message", test_long_message);
  g_test_add_func ("/protocol/other-side-does-not-read", test_other_side_does_not_read);
  g_test_add_func ("/protocol/other-side-reads-slowly", test_other_side_reads_slowly);
  g_test_add_func ("/protocol/send-fails", test_send_fails);
  g_test_add_func ("/protocol/text-of-engines", test_text_of_engines);
  return g_test_run ();
}

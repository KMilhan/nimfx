/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nim-connection.c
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

#include "nimfx-connection.c"
#include "nimfx-test-ic.h"
#include <sys/socket.h>

static NimfxServer *server;
static gboolean     closed_called;
static NimfxConnection *last_conn;

static void
on_conn_closed (NimfxConnection *connection,
                G_GNUC_UNUSED gpointer user_data)
{
  closed_called = TRUE;
  g_assert_true (connection == last_conn);
  nimfx_connection_free (connection);
  last_conn = NULL;
}

static void
test_handshake_timeout (void)
{
  gint fds[2];

  /* Case 1: timer fires before HELLO -> closes connection cleanly. */
  closed_called = FALSE;
  g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM, 0, fds), ==, 0);
  last_conn = nimfx_connection_new (fds[1], on_conn_closed, NULL);
  g_assert_cmpuint (last_conn->handshake_timeout, !=, 0);
  GSource *src = g_main_context_find_source_by_id (NULL, last_conn->handshake_timeout);
  g_assert_nonnull (src);
  g_source_set_ready_time (src, 0);
  while (g_main_context_iteration (NULL, FALSE))
    ;
  g_assert_true (closed_called);
  g_assert_null (last_conn);
  close (fds[0]);

  /* Case 2: valid HELLO cancels the handshake timer. */
  closed_called = FALSE;
  g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM, 0, fds), ==, 0);
  last_conn = nimfx_connection_new (fds[1], on_conn_closed, NULL);
  guint timer_id = last_conn->handshake_timeout;
  g_assert_cmpuint (timer_id, !=, 0);

  NimfxChannel *client = nimfx_channel_new (fds[0]);
  GByteArray   *hello  = nimfx_message_new (NIMFX_MESSAGE_HELLO, 0, NIMFX_PROTOCOL_MAGIC);
  nimfx_put_uint16 (hello, NIMFX_PROTOCOL_MIN_VERSION);
  nimfx_put_uint16 (hello, NIMFX_PROTOCOL_MAX_VERSION);
  nimfx_channel_send (client, hello);
  while (g_main_context_iteration (NULL, FALSE))
    ;
  g_assert_false (closed_called);
  g_assert_cmpuint (last_conn->handshake_timeout, ==, 0);
  g_assert_null (g_main_context_find_source_by_id (NULL, timer_id));
  nimfx_connection_free (last_conn);
  last_conn = NULL;
  nimfx_channel_free (client);

  /* Case 3: freeing before HELLO removes the timer source cleanly. */
  closed_called = FALSE;
  g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM, 0, fds), ==, 0);
  last_conn = nimfx_connection_new (fds[1], on_conn_closed, NULL);
  timer_id = last_conn->handshake_timeout;
  g_assert_cmpuint (timer_id, !=, 0);
  nimfx_connection_free (last_conn);
  last_conn = NULL;
  g_assert_null (g_main_context_find_source_by_id (NULL, timer_id));
  while (g_main_context_iteration (NULL, FALSE))
    ;
  g_assert_false (closed_called);
  close (fds[0]);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
  gchar *schema_dir = nimfx_test_use_schemas (SCHEMA_SRCDIR);
  server = g_object_new (NIMFX_TYPE_SERVER, NULL);
  g_test_add_func ("/nim/connection/handshake-timeout", test_handshake_timeout);
  gint status = g_test_run ();
  g_assert_finalize_object (server);
  nimfx_test_remove_schemas (schema_dir);
  return status;
}

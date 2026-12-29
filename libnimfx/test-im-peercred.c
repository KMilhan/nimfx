/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-im-peercred.c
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

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <sys/socket.h>
#include <unistd.h>

typedef enum
{
  MOCK_PEERCRED_FAIL,
  MOCK_PEERCRED_TRUNCATED,
  MOCK_PEERCRED_WRONG_UID,
  MOCK_PEERCRED_OK
} MockPeercredMode;

static MockPeercredMode mock_mode = MOCK_PEERCRED_OK;

static int
test_getsockopt (int        sockfd,
                 int        level,
                 int        optname,
                 void      *optval,
                 socklen_t *optlen)
{
#ifdef SO_PEERCRED
  if (level == SOL_SOCKET && optname == SO_PEERCRED)
  {
    if (mock_mode == MOCK_PEERCRED_FAIL)
    {
      errno = ENOPROTOOPT;
      return -1;
    }
    if (mock_mode == MOCK_PEERCRED_TRUNCATED)
    {
      *optlen = sizeof (struct ucred) - 1;
      return 0;
    }
    struct ucred cred = { .pid = getpid (), .uid = geteuid (), .gid = getegid () };
    if (mock_mode == MOCK_PEERCRED_WRONG_UID)
      cred.uid = geteuid () + 1;
    *optlen = sizeof cred;
    *(struct ucred *) optval = cred;
    return 0;
  }
#else
  (void) mock_mode;
#endif
  return getsockopt (sockfd, level, optname, optval, optlen);
}

#define getsockopt test_getsockopt
#include "nimfx-im.c"
#undef getsockopt

#include "nimfx-test-server.h"

static void
test_connect_peercred_fail_closed (void)
{
#ifndef SO_PEERCRED
  return;
#else
  struct sockaddr_un address  = { AF_UNIX, "" };
  gint               listener = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  g_assert_cmpint (listener, >=, 0);
  g_strlcpy (address.sun_path, test_server_path, sizeof address.sun_path);
  g_assert_cmpint (bind (listener, (struct sockaddr *) &address, sizeof address), ==, 0);
  g_assert_cmpint (listen (listener, 4), ==, 0);
  g_assert_cmpint (g_chmod (test_server_path, 0600), ==, 0);

  const MockPeercredMode reject_modes[] = {
    MOCK_PEERCRED_FAIL,
    MOCK_PEERCRED_TRUNCATED,
    MOCK_PEERCRED_WRONG_UID
  };

  for (guint i = 0; i < G_N_ELEMENTS (reject_modes); i++)
  {
    mock_mode = reject_modes[i];
    g_mutex_lock (&connection.mutex);
    g_free (connection.path);
    connection.path = g_strdup (test_server_path);
    g_assert_true (connect_to_server ());
    g_assert_cmpint (connection.state, ==, DISCONNECTED);
    g_assert_null (connection.channel);
    g_mutex_unlock (&connection.mutex);
  }

  mock_mode = MOCK_PEERCRED_OK;
  g_mutex_lock (&connection.mutex);
  g_free (connection.path);
  connection.path = g_strdup (test_server_path);
  g_assert_true (connect_to_server ());
  g_assert_cmpint (connection.state, ==, GREETING);
  g_assert_nonnull (connection.channel);
  disconnect_from_server ();
  g_clear_pointer (&connection.path, g_free);
  g_mutex_unlock (&connection.mutex);

  close (listener);
  g_unlink (test_server_path);
#endif
}

int
main (int argc, char **argv)
{
  test_server_init ();
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/im/peercred-fail-closed", test_connect_peercred_fail_closed);
  gint status = g_test_run ();
  test_server_exit ();
  return status;
}

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nim-service.c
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
#include <sys/un.h>
#include <unistd.h>

typedef enum
{
  PEER_FAIL,
  PEER_SHORT,
  PEER_WRONG_UID,
  PEER_ROOT,
  PEER_SELF
} PeerMode;

static PeerMode peer_mode = PEER_SELF;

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
    if (peer_mode == PEER_FAIL)
    {
      errno = ENOPROTOOPT;
      return -1;
    }
    if (peer_mode == PEER_SHORT)
    {
      *optlen = sizeof (struct ucred) - 1;
      return 0;
    }
    struct ucred cred = { .pid = getpid (), .uid = geteuid (), .gid = getegid () };
    if (peer_mode == PEER_WRONG_UID)
      cred.uid = geteuid () + 1;
    else if (peer_mode == PEER_ROOT)
      cred.uid = 0;
    *optlen = sizeof cred;
    *(struct ucred *) optval = cred;
    return 0;
  }
#else
  (void) peer_mode;
#endif
  return getsockopt (sockfd, level, optname, optval, optlen);
}

#define getsockopt test_getsockopt
#include "nimfx-nim.c"
#undef getsockopt

typedef struct
{
  GTypeModule parent;
} TestModule;

typedef struct
{
  GTypeModuleClass parent_class;
} TestModuleClass;

G_DEFINE_TYPE (TestModule, test_module, G_TYPE_TYPE_MODULE)

static gboolean test_module_load (G_GNUC_UNUSED GTypeModule *m) { return TRUE; }
static void test_module_unload (G_GNUC_UNUSED GTypeModule *m) {}
static void test_module_init (G_GNUC_UNUSED TestModule *m) {}
static void test_module_class_init (TestModuleClass *c)
{
  G_TYPE_MODULE_CLASS (c)->load   = test_module_load;
  G_TYPE_MODULE_CLASS (c)->unload = test_module_unload;
}

static gint
connect_unix (const gchar *path)
{
  struct sockaddr_un addr = { .sun_family = AF_UNIX };
  gint               fd   = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  g_assert_cmpint (fd, >=, 0);
  g_assert_cmpuint (g_strlcpy (addr.sun_path, path, sizeof addr.sun_path), <, sizeof addr.sun_path);
  g_assert_cmpint (connect (fd, (struct sockaddr *) &addr, sizeof addr), ==, 0);
  return fd;
}

static void
pump_briefly (void)
{
  gint64 end = g_get_monotonic_time () + 20 * G_TIME_SPAN_MILLISECOND;
  while (g_get_monotonic_time () < end)
  {
    g_main_context_iteration (NULL, FALSE);
    g_usleep (1000);
  }
}

static void
test_nim_service_peercred (void)
{
#ifndef SO_PEERCRED
  return;
#else
  if (g_test_subprocess ())
  {
    g_autofree gchar *runtime = g_dir_make_tmp ("nimfx-XXXXXX", NULL);
    g_assert_nonnull (runtime);
    g_setenv ("XDG_RUNTIME_DIR", runtime, TRUE);
    g_autofree gchar *subdir = g_build_filename (runtime, "nimfx", NULL);
    g_assert_cmpint (g_mkdir_with_parents (subdir, 0700), ==, 0);

    TestModule *module = g_object_new (test_module_get_type (), NULL);
    nimfx_nim_register_type (G_TYPE_MODULE (module));

    g_autofree gchar *sock_path = nimfx_get_socket_path ();
    NimfxNim         *nim       = g_object_new (NIMFX_TYPE_NIM, NULL);
    g_assert_true (nimfx_service_start (NIMFX_SERVICE (nim)));

    const PeerMode reject[] = { PEER_FAIL, PEER_SHORT, PEER_WRONG_UID };
    for (guint i = 0; i < G_N_ELEMENTS (reject); i++)
    {
      peer_mode = reject[i];
      g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*peer credentials*");
      gint fd = connect_unix (sock_path);
      pump_briefly ();
      g_test_assert_expected_messages ();
      g_assert_cmpuint (nim->connections->len, ==, 0);
      close (fd);
    }

    const PeerMode accept_modes[] = { PEER_ROOT, PEER_SELF };
    for (guint i = 0; i < G_N_ELEMENTS (accept_modes); i++)
    {
      peer_mode = accept_modes[i];
      gint fd = connect_unix (sock_path);
      pump_briefly ();
      g_assert_cmpuint (nim->connections->len, ==, 1);
      close (fd);
      pump_briefly ();
      g_assert_cmpuint (nim->connections->len, ==, 0);
    }

    nimfx_service_stop (NIMFX_SERVICE (nim));
    g_object_unref (nim);
    g_unlink (sock_path);
    g_rmdir (subdir);
    g_rmdir (runtime);
    return;
  }

  g_test_trap_subprocess (NULL, 10 * G_TIME_SPAN_SECOND, 0);
  g_test_trap_assert_passed ();
#endif
}

static void
test_socket_path (gconstpointer data)
{
  if (!g_test_subprocess ())
  {
    g_test_trap_subprocess (NULL, 10 * G_TIME_SPAN_SECOND, 0);
    g_test_trap_assert_passed ();
    return;
  }

  gsize length = GPOINTER_TO_SIZE (data);
  gboolean fits = length < G_SIZEOF_MEMBER (struct sockaddr_un, sun_path);
  g_autofree gchar *base = g_dir_make_tmp ("nimfx-XXXXXX", NULL);
  g_assert_nonnull (base);
  gsize fixed = strlen (base) + strlen ("//nimfx/socket");
  g_assert_cmpuint (fixed, <, length);
  g_autofree gchar *padding = g_strnfill (length - fixed, 'a');
  g_autofree gchar *runtime = g_build_filename (base, padding, NULL);
  g_autofree gchar *dir = g_build_filename (runtime, "nimfx", NULL);
  g_assert_cmpint (g_mkdir_with_parents (dir, 0700), ==, 0);
  g_setenv ("XDG_RUNTIME_DIR", runtime, TRUE);

  TestModule *module = g_object_new (test_module_get_type (), NULL);
  nimfx_nim_register_type (G_TYPE_MODULE (module));
  g_autofree gchar *path = nimfx_get_socket_path ();
  g_assert_cmpuint (strlen (path), ==, length);
  NimfxService *service = g_object_new (NIMFX_TYPE_NIM, NULL);
  if (!fits)
    g_test_expect_message ("nimfx", G_LOG_LEVEL_CRITICAL, "*socket path*too long*");
  g_assert_cmpint (nimfx_service_start (service), ==, fits);
  g_test_assert_expected_messages ();
  g_assert_cmpint (nimfx_service_is_active (service), ==, fits);
  g_assert_cmpint (g_file_test (path, G_FILE_TEST_EXISTS), ==, fits);
  nimfx_service_stop (service);
  g_object_unref (service);
  if (fits)
    g_assert_cmpint (g_unlink (path), ==, 0);
  /* A truncated socket name would leave a file here. */
  g_assert_cmpint (g_rmdir (dir), ==, 0);
  g_assert_cmpint (g_rmdir (runtime), ==, 0);
  g_assert_cmpint (g_rmdir (base), ==, 0);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/nim/service/peercred", test_nim_service_peercred);
  gsize size = G_SIZEOF_MEMBER (struct sockaddr_un, sun_path);
  g_test_add_data_func ("/nim/service/longest-path", GSIZE_TO_POINTER (size - 1), test_socket_path);
  g_test_add_data_func ("/nim/service/no-room-for-nul", GSIZE_TO_POINTER (size), test_socket_path);
  g_test_add_data_func ("/nim/service/path-too-long", GSIZE_TO_POINTER (size + 1), test_socket_path);
  return g_test_run ();
}

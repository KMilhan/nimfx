/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nimfx.c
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

#include <nimfx-modules.h>

/* Loading the installed services would bind the test socket and contact the desktop. */
static gboolean start_succeeds;

static gboolean
start_test_server (NimfxServer *server)
{
  g_assert_true (NIMFX_IS_SERVER (server));
  return start_succeeds;
}

#define nimfx_server_start start_test_server
#define main nimfx_daemon_main
#include "nimfx.c"
#undef main
#undef nimfx_server_start

#include <sys/wait.h>
#include "nimfx-test-schemas.h"

static void
open_pipe (gint fds[2])
{
  if (pipe (fds) != 0)
    g_error ("Cannot open test pipe: %s", g_strerror (errno));
}

static void
remove_tree (const gchar *path)
{
  g_autoptr(GDir) dir = g_dir_open (path, 0, NULL);
  const gchar    *name;

  while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
  {
    g_autofree gchar *child = g_build_filename (path, name, NULL);

    if (g_file_test (child, G_FILE_TEST_IS_DIR) && !g_file_test (child, G_FILE_TEST_IS_SYMLINK))
      remove_tree (child);
    else
      g_unlink (child);
  }

  g_rmdir (path);
}

static gchar *
make_foreign_dir (void)
{
  if (geteuid () != 0)
    return g_strdup ("/tmp");

  gchar *dir = g_dir_make_tmp ("nimfx-foreign-XXXXXX", NULL);
  g_assert_nonnull (dir);
  g_assert_cmpint (chown (dir, 65534, 65534), ==, 0);
  return dir;
}

static void
test_watch_compositor_invalid_and_high_fd (void)
{
  gint p[2];

  g_unsetenv ("WAYLAND_SOCKET");
  g_unsetenv ("NIMFX_WAYLAND_SOCKET");
  g_assert_cmpint (watch_compositor (), ==, -1);
  g_assert_null (g_getenv ("NIMFX_WAYLAND_SOCKET"));

  g_setenv ("WAYLAND_SOCKET", "", TRUE);
  g_assert_cmpint (watch_compositor (), ==, -1);
  g_setenv ("WAYLAND_SOCKET", "not-a-number", TRUE);
  g_assert_cmpint (watch_compositor (), ==, -1);
  g_setenv ("WAYLAND_SOCKET", "999999", TRUE);
  g_assert_cmpint (watch_compositor (), ==, -1);
  g_assert_null (g_getenv ("NIMFX_WAYLAND_SOCKET"));

  open_pipe (p);
  gint high_fd = fcntl (p[0], F_DUPFD, 10);
  g_assert_cmpint (high_fd, >=, 10);
  close (p[0]);
  fcntl (high_fd, F_SETFD, 0);

  g_autofree gchar *fd_str = g_strdup_printf ("%d", high_fd);
  g_setenv ("WAYLAND_SOCKET", fd_str, TRUE);
  int dup_fd = watch_compositor ();
  g_assert_cmpint (dup_fd, >=, 3);
  g_assert_cmpint (fcntl (dup_fd, F_GETFD) & FD_CLOEXEC, ==, FD_CLOEXEC);
  g_assert_cmpint (fcntl (high_fd, F_GETFD) & FD_CLOEXEC, ==, FD_CLOEXEC);
  g_assert_null (g_getenv ("WAYLAND_SOCKET"));
  g_assert_cmpstr (g_getenv ("NIMFX_WAYLAND_SOCKET"), ==, fd_str);

  close (dup_fd);
  close (high_fd);
  close (p[1]);
  g_unsetenv ("NIMFX_WAYLAND_SOCKET");
}

static void
test_watch_compositor_relocates_stdio (void)
{
  if (g_test_subprocess ())
  {
    int         p[2];
    struct stat null_stat;
    struct stat fd0_stat;
    gchar       byte = 'X';
    gchar       got  = 0;

    g_assert_cmpint (stat ("/dev/null", &null_stat), ==, 0);
    open_pipe (p);
    g_assert_cmpint (dup2 (p[0], 0), ==, 0);
    close (p[0]);
    fcntl (0, F_SETFD, 0);

    g_setenv ("WAYLAND_SOCKET", "0", TRUE);
    int dup_fd = watch_compositor ();
    g_assert_cmpint (dup_fd, >=, 3);
    g_assert_null (g_getenv ("WAYLAND_SOCKET"));
    const gchar *wl_env = g_getenv ("NIMFX_WAYLAND_SOCKET");
    g_assert_nonnull (wl_env);
    int wl_fd = atoi (wl_env);
    g_assert_cmpint (wl_fd, >=, 3);
    g_assert_cmpint (wl_fd, !=, dup_fd);
    g_assert_cmpint (fcntl (dup_fd, F_GETFD) & FD_CLOEXEC, ==, FD_CLOEXEC);
    g_assert_cmpint (fcntl (wl_fd, F_GETFD) & FD_CLOEXEC, ==, FD_CLOEXEC);

    g_assert_cmpint (fstat (0, &fd0_stat), ==, 0);
    g_assert_true (S_ISCHR (fd0_stat.st_mode));
    g_assert_cmpuint (fd0_stat.st_rdev, ==, null_stat.st_rdev);

    g_assert_cmpint (write (p[1], &byte, 1), ==, 1);
    g_assert_cmpint (read (wl_fd, &got, 1), ==, 1);
    g_assert_cmpint (got, ==, 'X');

    close (dup_fd);
    close (wl_fd);
    close (p[1]);
    return;
  }

  g_test_trap_subprocess (NULL, 10 * G_TIME_SPAN_SECOND, 0);
  g_test_trap_assert_passed ();
}

static const gchar *self_exe;

static void
execute_lock_case (const gchar *case_name,
                   const gchar *base,
                   const gchar *rt,
                   const gchar *foreign)
{
  int lock_fd = -1;

  if (g_str_equal (case_name, "symlink-rt"))
  {
    g_test_expect_message ("nimfx", G_LOG_LEVEL_CRITICAL, "*not a directory*");
    g_assert_cmpint (lock_server (FALSE, &lock_fd), ==, LOCK_FAILED);
    g_test_assert_expected_messages ();
  }
  else if (g_str_equal (case_name, "file-rt"))
  {
    g_test_expect_message ("nimfx", G_LOG_LEVEL_CRITICAL, "*not a directory*");
    g_assert_cmpint (lock_server (FALSE, &lock_fd), ==, LOCK_FAILED);
    g_test_assert_expected_messages ();
  }
  else if (g_str_equal (case_name, "foreign-rt"))
  {
    g_assert_nonnull (foreign);
    g_test_expect_message ("nimfx", G_LOG_LEVEL_CRITICAL, "*another user*");
    g_assert_cmpint (lock_server (FALSE, &lock_fd), ==, LOCK_FAILED);
    g_test_assert_expected_messages ();
  }
  else if (g_str_equal (case_name, "symlink-subdir"))
  {
    g_test_expect_message ("nimfx", G_LOG_LEVEL_CRITICAL, "*Cannot open directory*");
    g_assert_cmpint (lock_server (FALSE, &lock_fd), ==, LOCK_FAILED);
    g_test_assert_expected_messages ();
  }
  else if (g_str_equal (case_name, "chmod-and-cloexec"))
  {
    g_autofree gchar *subdir = g_build_filename (rt, "nimfx", NULL);
    struct stat       st;
    g_assert_cmpint (lock_server (FALSE, &lock_fd), ==, LOCKED);
    g_assert_cmpint (stat (subdir, &st), ==, 0);
    g_assert_cmpuint (st.st_mode & 0777, ==, 0700);
    g_assert_cmpint (fcntl (lock_fd, F_GETFD) & FD_CLOEXEC, ==, FD_CLOEXEC);
    close (lock_fd);
  }
  else if (g_str_equal (case_name, "symlink-lock"))
  {
    g_test_expect_message ("nimfx", G_LOG_LEVEL_CRITICAL, "*Cannot open*");
    g_assert_cmpint (lock_server (FALSE, &lock_fd), ==, LOCK_FAILED);
    g_test_assert_expected_messages ();
  }
  else if (g_str_equal (case_name, "fifo-lock"))
  {
    g_test_expect_message ("nimfx", G_LOG_LEVEL_CRITICAL, "*not a regular file*");
    g_assert_cmpint (lock_server (FALSE, &lock_fd), ==, LOCK_FAILED);
    g_test_assert_expected_messages ();
  }
  else if (g_str_equal (case_name, "contention"))
  {
    gint ready[2];
    gint stop[2];
    open_pipe (ready);
    open_pipe (stop);
    pid_t pid = fork ();
    g_assert_cmpint (pid, >=, 0);
    if (pid == 0)
    {
      int child_lock = -1;
      gchar b = '1';
      close (ready[0]);
      close (stop[1]);
      if (lock_server (FALSE, &child_lock) != LOCKED)
        _exit (2);
      if (write (ready[1], &b, 1) != 1 || read (stop[0], &b, 1) != 1)
        _exit (3);
      close (child_lock);
      _exit (0);
    }
    gchar b = 0;
    close (ready[1]);
    close (stop[0]);
    g_assert_cmpint (read (ready[0], &b, 1), ==, 1);
    g_assert_cmpint (lock_server (FALSE, &lock_fd), ==, ANOTHER_SERVER_RUNS);
    g_assert_cmpint (write (stop[1], &b, 1), ==, 1);
    int wstatus = 0;
    g_assert_cmpint (waitpid (pid, &wstatus, 0), ==, pid);
    g_assert_true (WIFEXITED (wstatus) && WEXITSTATUS (wstatus) == 0);
    close (ready[0]);
    close (stop[1]);
  }
  else
  {
    (void) base;
    g_assert_not_reached ();
  }
}

static void
run_lock_case (const gchar *case_name)
{
  /* Prepare the runtime dir before spawning so GLib reads the intended
   * XDG_RUNTIME_DIR before g_get_user_runtime_dir() caches it. */
  g_autofree gchar *base    = g_dir_make_tmp ("nimfx-lock-XXXXXX", NULL);
  g_autofree gchar *rt      = g_build_filename (base, "rt", NULL);
  g_autofree gchar *foreign = NULL;
  const gchar      *env_rt  = rt;

  if (g_str_equal (case_name, "symlink-rt"))
  {
    g_autofree gchar *real_dir = g_build_filename (base, "real", NULL);
    g_assert_cmpint (g_mkdir (real_dir, 0700), ==, 0);
    g_assert_cmpint (symlink (real_dir, rt), ==, 0);
  }
  else if (g_str_equal (case_name, "file-rt"))
  {
    g_assert_true (g_file_set_contents (rt, "x", 1, NULL));
  }
  else if (g_str_equal (case_name, "foreign-rt"))
  {
    foreign = make_foreign_dir ();
    env_rt  = foreign;
  }
  else if (g_str_equal (case_name, "symlink-subdir"))
  {
    g_autofree gchar *target = g_build_filename (base, "target", NULL);
    g_autofree gchar *subdir = g_build_filename (rt, "nimfx", NULL);
    g_assert_cmpint (g_mkdir (rt, 0700), ==, 0);
    g_assert_cmpint (g_mkdir (target, 0700), ==, 0);
    g_assert_cmpint (symlink (target, subdir), ==, 0);
  }
  else if (g_str_equal (case_name, "chmod-and-cloexec"))
  {
    g_autofree gchar *subdir = g_build_filename (rt, "nimfx", NULL);
    g_assert_cmpint (g_mkdir (rt, 0700), ==, 0);
    g_assert_cmpint (g_mkdir (subdir, 0755), ==, 0);
    g_assert_cmpint (chmod (subdir, 0755), ==, 0);
  }
  else if (g_str_equal (case_name, "symlink-lock"))
  {
    g_autofree gchar *subdir = g_build_filename (rt, "nimfx", NULL);
    g_autofree gchar *target = g_build_filename (base, "target-lock", NULL);
    g_autofree gchar *lpath  = g_build_filename (subdir, "lock.pid", NULL);
    g_assert_cmpint (g_mkdir (rt, 0700), ==, 0);
    g_assert_cmpint (g_mkdir (subdir, 0700), ==, 0);
    g_assert_true (g_file_set_contents (target, "", 0, NULL));
    g_assert_cmpint (symlink (target, lpath), ==, 0);
  }
  else if (g_str_equal (case_name, "fifo-lock"))
  {
    g_autofree gchar *subdir = g_build_filename (rt, "nimfx", NULL);
    g_autofree gchar *lpath  = g_build_filename (subdir, "lock.pid", NULL);
    g_assert_cmpint (g_mkdir (rt, 0700), ==, 0);
    g_assert_cmpint (g_mkdir (subdir, 0700), ==, 0);
    g_assert_cmpint (mkfifo (lpath, 0600), ==, 0);
  }
  else if (g_str_equal (case_name, "contention"))
  {
    g_assert_cmpint (g_mkdir (rt, 0700), ==, 0);
  }
  else
  {
    g_assert_not_reached ();
  }

  g_auto(GStrv) envp = g_get_environ ();
  envp = g_environ_setenv (envp, "XDG_RUNTIME_DIR", env_rt, TRUE);
  gchar *argv[] = { (gchar *) self_exe, (gchar *) "--run-lock-case",
                    (gchar *) case_name, (gchar *) base, (gchar *) rt,
                    (gchar *) (foreign ? foreign : ""), NULL };
  g_autofree gchar *out = NULL;
  g_autofree gchar *err = NULL;
  gint              status = 0;
  g_autoptr(GError) error = NULL;

  g_assert_true (g_spawn_sync (NULL, argv, envp, 0, NULL, NULL,
                               &out, &err, &status, &error));
  g_assert_no_error (error);
  g_assert_true (g_spawn_check_wait_status (status, &error));
  g_assert_no_error (error);

  if (foreign && geteuid () == 0)
    g_rmdir (foreign);
  remove_tree (base);
}

static void test_lock_symlink_rt (void) { run_lock_case ("symlink-rt"); }
static void test_lock_file_rt (void) { run_lock_case ("file-rt"); }
static void test_lock_foreign_rt (void) { run_lock_case ("foreign-rt"); }
static void test_lock_symlink_subdir (void) { run_lock_case ("symlink-subdir"); }
static void test_lock_chmod_cloexec (void) { run_lock_case ("chmod-and-cloexec"); }
static void test_lock_symlink_lock (void) { run_lock_case ("symlink-lock"); }
static void test_lock_fifo_lock (void) { run_lock_case ("fifo-lock"); }
static void test_lock_contention (void) { run_lock_case ("contention"); }

static gboolean
close_write_end (gpointer data)
{
  close (GPOINTER_TO_INT (data));
  return G_SOURCE_REMOVE;
}

static void
test_server_state_early_quit_and_compositor_hup (void)
{
  if (g_test_subprocess ())
  {
    g_autoptr(GMainLoop) loop  = g_main_loop_new (NULL, FALSE);
    ServerState          state = { .loop = loop, .quit_requested = FALSE, .compositor_source = 0 };
    int                  p[2];

    /* Early signal before loop runs records quit_requested safely. */
    g_assert_cmpint (on_quit_signal (&state), ==, G_SOURCE_CONTINUE);
    g_assert_true (state.quit_requested);

    /* Compositor HUP before loop runs removes source and sets quit_requested. */
    state.quit_requested = FALSE;
    open_pipe (p);
    state.compositor_source = g_unix_fd_add (p[0], G_IO_HUP | G_IO_ERR, on_compositor_gone, &state);
    close (p[1]);
    while (g_main_context_iteration (NULL, FALSE))
      ;
    g_assert_true (state.quit_requested);
    g_assert_cmpuint (state.compositor_source, ==, 0);
    close (p[0]);

    /* Compositor HUP while loop runs exits g_main_loop_run promptly. */
    state.quit_requested = FALSE;
    open_pipe (p);
    state.compositor_source = g_unix_fd_add (p[0], G_IO_HUP | G_IO_ERR, on_compositor_gone, &state);
    g_idle_add (close_write_end, GINT_TO_POINTER (p[1]));
    g_main_loop_run (loop);
    g_assert_true (state.quit_requested);
    g_assert_cmpuint (state.compositor_source, ==, 0);
    close (p[0]);

    return;
  }

  g_test_trap_subprocess (NULL, 10 * G_TIME_SPAN_SECOND, 0);
  g_test_trap_assert_passed ();
}

static void
test_server_socket_cleanup (gconstpointer data)
{
  if (g_test_subprocess ())
  {
    gint p[2];
    g_autofree gchar *subdir  = g_build_filename (g_get_user_runtime_dir (), "nimfx", NULL);
    g_autofree gchar *socket  = nimfx_get_socket_path ();
    gchar            *schemas = nimfx_test_use_schemas (SCHEMA_SRCDIR);
    g_assert_cmpint (g_mkdir_with_parents (subdir, 0700), ==, 0);
    g_assert_true (g_file_set_contents (socket, "", 0, NULL));

    start_succeeds = GPOINTER_TO_INT (data);
    open_pipe (p);
    close (p[1]);
    g_assert_cmpint (run_server (p[0]), ==, start_succeeds ? EXIT_SUCCESS : EXIT_FAILURE);
    close (p[0]);
    g_assert_false (g_file_test (socket, G_FILE_TEST_EXISTS));
    nimfx_test_remove_schemas (schemas);
    g_rmdir (subdir);
    return;
  }

  g_test_trap_subprocess (NULL, 10 * G_TIME_SPAN_SECOND, 0);
  g_test_trap_assert_passed ();
}

static void
test_log_default_handler (void)
{
  debug_logging = FALSE;
  nimfx_log_default_handler (NULL, G_LOG_LEVEL_MESSAGE, "msg", NULL);
  nimfx_log_default_handler ("nimfx", G_LOG_LEVEL_WARNING, NULL, NULL);
  nimfx_log_default_handler ("nimfx", G_LOG_LEVEL_DEBUG, "hidden", NULL);
  debug_logging = TRUE;
  nimfx_log_default_handler ("nimfx", G_LOG_LEVEL_DEBUG, "shown", NULL);
  debug_logging = FALSE;

  gchar *argv[] = { (gchar *) "nimfx", (gchar *) "--version", NULL };
  g_assert_cmpint (nimfx_daemon_main (2, argv), ==, EXIT_SUCCESS);
}

int
main (int argc, char **argv)
{
  self_exe = argv[0];
  if (argc == 6 && g_str_equal (argv[1], "--run-lock-case"))
  {
    int fake_argc = 1;
    g_test_init (&fake_argc, &argv, NULL);
    execute_lock_case (argv[2], argv[3], argv[4], argv[5][0] ? argv[5] : NULL);
    return 0;
  }

  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

  g_test_add_func ("/daemon/watch-compositor/invalid-and-high", test_watch_compositor_invalid_and_high_fd);
  g_test_add_func ("/daemon/watch-compositor/relocates-stdio", test_watch_compositor_relocates_stdio);
  g_test_add_func ("/daemon/lock/symlink-rt", test_lock_symlink_rt);
  g_test_add_func ("/daemon/lock/file-rt", test_lock_file_rt);
  g_test_add_func ("/daemon/lock/foreign-rt", test_lock_foreign_rt);
  g_test_add_func ("/daemon/lock/symlink-subdir", test_lock_symlink_subdir);
  g_test_add_func ("/daemon/lock/chmod-cloexec", test_lock_chmod_cloexec);
  g_test_add_func ("/daemon/lock/symlink-lock", test_lock_symlink_lock);
  g_test_add_func ("/daemon/lock/fifo-lock", test_lock_fifo_lock);
  g_test_add_func ("/daemon/lock/contention", test_lock_contention);
  g_test_add_func ("/daemon/server-state/early-quit-and-hup", test_server_state_early_quit_and_compositor_hup);
  g_test_add_data_func ("/daemon/server-state/cleanup-on-hup", GINT_TO_POINTER (TRUE),
                        test_server_socket_cleanup);
  g_test_add_data_func ("/daemon/server-state/cleanup-on-start-failure", GINT_TO_POINTER (FALSE),
                        test_server_socket_cleanup);
  g_test_add_func ("/daemon/log-default-handler", test_log_default_handler);

  return g_test_run ();
}

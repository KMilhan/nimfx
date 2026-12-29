/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*-  */
/*
 * nimfx.c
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

#include "config.h"
#include <errno.h>
#include <fcntl.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <glib-unix.h>
#include <locale.h>
#include <nimfx-modules.h>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
#include <syslog.h>
#include <unistd.h>

/* A server that ends commits the text that is being composed. */
#define HANDOVER_TIMEOUT (5 * G_TIME_SPAN_SECOND)

typedef enum
{
  LOCKED,
  ANOTHER_SERVER_RUNS,
  LOCK_FAILED
} LockResult;

/* The desktop session starts a server, and so do programs that find none. KWin
 * talks about its input method only with a server that it starts itself. It passes
 * the connection to that server in WAYLAND_SOCKET. Move it to an internal variable
 * before any threads exist so GTK initialization in popup services does not steal
 * the socket or require mutating the environment after threads start.
 *
 * Returns a file descriptor that shows when this compositor ends, or -1. */
static int
watch_compositor (void)
{
  const gchar *socket = g_getenv ("WAYLAND_SOCKET");
  guint64      fd;

  if (socket == NULL || !g_ascii_string_to_unsigned (socket, 10, 0, G_MAXINT, &fd, NULL))
    return -1;

  int dup_fd = fcntl ((int) fd, F_DUPFD_CLOEXEC, 3);

  if (dup_fd < 0)
    return -1;

  /* Relocate fds 0-2 above stdio so daemon(0, 0) cannot redirect the socket to /dev/null,
   * and mark the socket close-on-exec so helper subprocesses never inherit it. */
  int wl_fd = (int) fd;

  if (wl_fd <= 2)
  {
    int orig_fd = wl_fd;

    wl_fd = fcntl (orig_fd, F_DUPFD_CLOEXEC, 3);
    if (wl_fd < 0)
    {
      close (dup_fd);
      return -1;
    }

    /* Keep stdio fd occupied by /dev/null so later open() calls (such as
     * lock.pid under --no-daemon) never land on fd 0-2. */
    int devnull = open ("/dev/null", O_RDWR | O_CLOEXEC);

    if (devnull >= 0)
    {
      if (devnull != orig_fd)
      {
        dup2 (devnull, orig_fd);
        close (devnull);
      }
    }
    else
    {
      close (orig_fd);
    }
  }
  else
  {
    int flags = fcntl (wl_fd, F_GETFD);
    if (flags >= 0)
      fcntl (wl_fd, F_SETFD, flags | FD_CLOEXEC);
  }

  g_autofree gchar *wl_socket = g_strdup_printf ("%d", wl_fd);

  g_setenv ("NIMFX_WAYLAND_SOCKET", wl_socket, TRUE);
  g_unsetenv ("WAYLAND_SOCKET");

  return dup_fd;
}

/* Returns the process that has the lock, or 0 if it must stay. A server that belongs
 * to a compositor ends together with this compositor. */
static pid_t
find_server_to_replace (int fd)
{
  struct flock holder   = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
  gchar        text[64] = "";

  if (fcntl (fd, F_GETLK, &holder) != 0 || holder.l_type == F_UNLCK ||
      pread (fd, text, sizeof text - 1, 0) < 0)
    return 0;

  /* A server writes the file after it gets the lock. Until then, the text is about
   * the server before it. */
  if (g_ascii_strtoll (text, NULL, 10) != holder.l_pid || strstr (text, "compositor"))
    return 0;

  return holder.l_pid;
}

/* The file stays when the server ends. Another process can have opened it to wait
 * for the lock, and after an unlink it would hold the lock of a file that nobody
 * else can find. */
static LockResult
lock_server (gboolean  by_compositor,
             int      *lock_fd)
{
  const gchar      *runtime_dir = g_get_user_runtime_dir ();
  struct stat       dir_info;
  g_autofree gchar *directory = g_build_filename (runtime_dir, "nimfx", NULL);
  g_autofree gchar *path      = g_build_filename (directory, "lock.pid", NULL);
  g_autofree gchar *text      = g_strdup_printf ("%ld\n%s", (glong) getpid (),
                                                 by_compositor ? "compositor\n" : "");
  struct flock      lock      = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
  gint64            deadline  = g_get_monotonic_time () + (by_compositor ? HANDOVER_TIMEOUT : 0);
  pid_t             replaced  = 0;

  if (lstat (runtime_dir, &dir_info) == 0 &&
      (!S_ISDIR (dir_info.st_mode) || dir_info.st_uid != geteuid ()))
  {
    g_critical ("Refusing to start in %s owned by another user or not a directory", runtime_dir);
    return LOCK_FAILED;
  }

  if (g_mkdir_with_parents (directory, 0700) != 0)
  {
    g_critical ("Cannot create %s: %s", directory, g_strerror (errno));
    return LOCK_FAILED;
  }

  int dir_fd = open (directory, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);

  if (dir_fd == -1)
  {
    g_critical ("Cannot open directory %s: %s", directory, g_strerror (errno));
    return LOCK_FAILED;
  }

  if (fstat (dir_fd, &dir_info) != 0 ||
      !S_ISDIR (dir_info.st_mode) || dir_info.st_uid != geteuid ())
  {
    g_critical ("Refusing to use %s owned by another user", directory);
    close (dir_fd);
    return LOCK_FAILED;
  }

  if (fchmod (dir_fd, 0700) != 0)
    g_warning ("Cannot chmod %s: %s", directory, g_strerror (errno));

  int fd = openat (dir_fd, "lock.pid", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
  close (dir_fd);

  if (fd == -1)
  {
    g_critical ("Cannot open %s: %s", path, g_strerror (errno));
    return LOCK_FAILED;
  }

  if (fstat (fd, &dir_info) != 0 ||
      !S_ISREG (dir_info.st_mode) || dir_info.st_uid != geteuid ())
  {
    g_critical ("Refusing to use %s owned by another user or not a regular file", path);
    close (fd);
    return LOCK_FAILED;
  }

  while (fcntl (fd, F_SETLK, &lock) != 0)
  {
    if (errno != EACCES && errno != EAGAIN)
    {
      g_critical ("Cannot lock %s: %s", path, g_strerror (errno));
      close (fd);
      return LOCK_FAILED;
    }

    if (g_get_monotonic_time () >= deadline)
    {
      g_message ("Another server is running");
      close (fd);
      return ANOTHER_SERVER_RUNS;
    }

    /* A program can start yet another server while the first one ends. */
    pid_t pid = find_server_to_replace (fd);

    if (pid != 0 && pid != replaced)
    {
      g_message ("This server replaces the one with the process ID %ld", (glong) pid);
      kill (pid, SIGTERM);
      replaced = pid;
    }

    g_usleep (20 * G_TIME_SPAN_MILLISECOND);
  }

  if (ftruncate (fd, 0) != 0 || write (fd, text, strlen (text)) != (ssize_t) strlen (text))
    g_warning ("Cannot write %s: %s", path, g_strerror (errno));

  *lock_fd = fd;

  return LOCKED;
}

static void
unlink_socket_file (void)
{
  g_autofree gchar *path = nimfx_get_socket_path ();

  g_unlink (path);
}

typedef struct
{
  GMainLoop *loop;
  gboolean   quit_requested;
  guint      compositor_source;
} ServerState;

/* g_unix_signal_add wants a GSourceFunc, and g_main_loop_quit returns void. */
static gboolean
on_quit_signal (gpointer user_data)
{
  ServerState *state = user_data;

  state->quit_requested = TRUE;
  if (g_main_loop_is_running (state->loop))
    g_main_loop_quit (state->loop);
  return G_SOURCE_CONTINUE;
}

static gboolean
on_compositor_gone (G_GNUC_UNUSED gint         fd,
                    G_GNUC_UNUSED GIOCondition condition,
                    gpointer                   user_data)
{
  ServerState *state = user_data;

  g_message ("The compositor that started this server has ended");
  state->compositor_source = 0;
  state->quit_requested = TRUE;
  if (g_main_loop_is_running (state->loop))
    g_main_loop_quit (state->loop);

  return G_SOURCE_REMOVE;
}

static gboolean debug_logging = FALSE;

static void
nimfx_log_default_handler (const gchar    *log_domain,
                           GLogLevelFlags  log_level,
                           const gchar    *message,
                           G_GNUC_UNUSED gpointer user_data)
{
  int priority;
  const gchar *prefix;

  switch (log_level & G_LOG_LEVEL_MASK)
  {
    case G_LOG_LEVEL_ERROR:
      priority = LOG_ERR;
      prefix = "ERROR **";
      break;
    case G_LOG_LEVEL_CRITICAL:
      priority = LOG_CRIT;
      prefix = "CRITICAL **";
      break;
    case G_LOG_LEVEL_WARNING:
      priority = LOG_WARNING;
      prefix = "WARNING **";
      break;
    case G_LOG_LEVEL_MESSAGE:
      priority = LOG_NOTICE;
      prefix = "Message";
      break;
    case G_LOG_LEVEL_INFO:
      priority = LOG_INFO;
      prefix = "INFO";
      break;
    case G_LOG_LEVEL_DEBUG:
      priority = LOG_DEBUG;
      prefix = "DEBUG";
      break;
    default:
      priority = LOG_NOTICE;
      prefix = "LOG";
      break;
  }

  if (priority == LOG_DEBUG && !debug_logging)
    return;

  syslog (priority, "%s-%s: %s",
          log_domain ? log_domain : "nimfx",
          prefix,
          message ? message : "(NULL) message");
}

static int
run_server (int compositor_fd)
{
  g_autoptr(GMainLoop) loop   = g_main_loop_new (NULL, FALSE);
  ServerState          state  = { .loop = loop, .quit_requested = FALSE, .compositor_source = 0 };
  guint                sigint = g_unix_signal_add (SIGINT,  on_quit_signal, &state);
  guint                sigterm = g_unix_signal_add (SIGTERM, on_quit_signal, &state);
  NimfxServer         *server;
  int                  status = EXIT_FAILURE;

  signal (SIGTSTP, SIG_IGN);

  /* The compositor starts another server when it runs again. */
  if (compositor_fd != -1)
    state.compositor_source = g_unix_fd_add (compositor_fd, G_IO_HUP | G_IO_ERR,
                                             on_compositor_gone, &state);

  server = g_object_new (NIMFX_TYPE_SERVER, NULL);

  if (nimfx_server_start (server))
  {
    if (!state.quit_requested)
      g_main_loop_run (loop);
    status = EXIT_SUCCESS;
  }

  /* Remove the socket before closing client connections so clients in GREETING
   * do not mistake a shutting-down server for an incompatible live server. */
  unlink_socket_file ();
  g_object_unref (server);
  g_clear_handle_id (&sigint, g_source_remove);
  g_clear_handle_id (&sigterm, g_source_remove);
  g_clear_handle_id (&state.compositor_source, g_source_remove);

  return status;
}

/**
 * SECTION:nimfx
 * @title: nimfx
 * @section_id: nimfx
 */

/**
 * PROGRAM:nimfx
 * @short_description: Nimfx input method daemon
 * @synopsis: nimfx [*OPTIONS*...]
 * @see_also: nimfx-settings(1)
 * @-h, --help: Show help messages
 * @--debug: Log debugging messages
 * @--no-daemon: Stay in the foreground
 * @--version: Show version
 *
 * nimfx is an input method daemon. Each user needs only one. If one runs already,
 * this program ends at once. A daemon that the compositor starts as its input method,
 * as KWin does, replaces the one that runs.
 *
 * Returns: 0 on success, non-zero on failure
 */
int
main (int argc, char **argv)
{
  g_autoptr(GError) error      = NULL;
  gboolean          is_debug   = FALSE;
  gboolean          is_version = FALSE;
  gboolean          no_daemon  = FALSE;

  GOptionEntry entries[] = {
    {"debug",     0, 0, G_OPTION_ARG_NONE, &is_debug,   N_("Log debugging message"), NULL},
    {"version",   0, 0, G_OPTION_ARG_NONE, &is_version, N_("Version"), NULL},
    {"no-daemon", 0, 0, G_OPTION_ARG_NONE, &no_daemon,  N_("Do not daemonize"), NULL},
    {NULL}
  };

  setlocale (LC_ALL, "");
#if ENABLE_NLS
  bindtextdomain (GETTEXT_PACKAGE, NIMFX_LOCALE_DIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);
#endif

  g_autoptr(GOptionContext) context = g_option_context_new ("- Nimfx Input Method Server");

  g_option_context_add_main_entries (context, entries, GETTEXT_PACKAGE);

  if (!g_option_context_parse (context, &argc, &argv, &error))
  {
    g_printerr ("%s\n", error->message);
    return EXIT_FAILURE;
  }

  if (is_version)
  {
    g_print ("%s %s\n", argv[0], PACKAGE_VERSION);
    return EXIT_SUCCESS;
  }

  debug_logging = is_debug;

  if (is_debug)
    g_setenv ("G_MESSAGES_DEBUG", "nimfx", TRUE);

  openlog (g_get_prgname (), LOG_PID | LOG_PERROR, LOG_DAEMON);
  g_log_set_default_handler (nimfx_log_default_handler, NULL);

  int compositor_fd = watch_compositor ();

  if (!no_daemon && daemon (0, 0) != 0)
  {
    g_critical ("Cannot run in the background: %s", g_strerror (errno));
    if (compositor_fd != -1)
      close (compositor_fd);
    g_log_set_default_handler (g_log_default_handler, NULL);
    closelog ();
    return EXIT_FAILURE;
  }

  int lock          = -1;

  switch (lock_server (compositor_fd != -1, &lock))
  {
    case LOCKED:
      break;
    case ANOTHER_SERVER_RUNS:
      if (compositor_fd != -1)
        close (compositor_fd);
      g_log_set_default_handler (g_log_default_handler, NULL);
      closelog ();
      return EXIT_SUCCESS;
    default:
      if (compositor_fd != -1)
        close (compositor_fd);
      g_log_set_default_handler (g_log_default_handler, NULL);
      closelog ();
      return EXIT_FAILURE;
  }

  /* A server that crashed leaves its socket behind. */
  unlink_socket_file ();

  int status = run_server (compositor_fd);

  /* The next server creates its socket as soon as it has the lock. */
  unlink_socket_file ();
  if (compositor_fd != -1)
    close (compositor_fd);
  close (lock);
  g_log_set_default_handler (g_log_default_handler, NULL);
  closelog ();

  return status;
}

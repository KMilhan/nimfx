/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nimfx-doctor.c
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

#include "config.h"
#include "nimfx-doctor-checks.h"
#include "nimfx-doctor-helpers.h"
#include "nimfx-login.h"
#include "nimfx-protocol-private.h"
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <gio/gunixsocketaddress.h>
#include <signal.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

#define ENTRY "[Desktop Entry]\nType=Application\nName=Test\n"

#define ENGINE(id, name) \
  "<schema id='org.nimfx.engines." id "' path='/org/nimfx/engines/" id "/'>" \
  "<key name='hidden-schema-name' type='s'><default>'" name "'</default></key>" \
  "<key name='active-engine' type='b'><default>true</default></key>" \
  "<key name='shortcuts-to-lang' type='as'><default>[]</default></key>" \
  "<key name='hanja-keys' type='as'><default>[]</default></key>" \
  "<key name='shortcuts-to-sys' type='as'><default>[]</default></key></schema>"

/* The checks run in this process, with a home directory, system files and programs
 * that the tests make. */
static struct
{
  gchar             *root;
  gchar             *system_root;
  gchar             *old_path;
  NimfxDoctorReport *report;
  gchar             *text;
} test;

typedef enum
{
  ANSWER,
  STAY_SILENT,
  HANG_UP
} ServerMode;

static struct
{
  GSocketListener *listener;
  GThread         *thread;
  GCancellable    *cancellable;
  ServerMode       mode;
  const gchar     *version;
} server;

static gchar *
get_path (const gchar *name)
{
  return g_build_filename (test.root, name, NULL);
}

static void
write_file (const gchar *name,
            const gchar *contents)
{
  g_autofree gchar  *path  = get_path (name);
  g_autofree gchar  *dir   = g_path_get_dirname (path);
  g_autoptr(GError)  error = NULL;

  g_assert_cmpint (g_mkdir_with_parents (dir, 0700), ==, 0);
  g_file_set_contents (path, contents, -1, &error);
  g_assert_no_error (error);
}

static void
write_ibus_component (const gchar *program)
{
  g_autofree gchar *xml =
    g_strdup_printf ("<component><name>org.freedesktop.IBus.Nimfx</name>"
                     "<exec>%s</exec>"
                     "<engines><engine><name>nimfx</name></engine></engines></component>", program);

  write_file ("system" NIMFX_IBUS_COMPONENT, xml);
}

static void
write_program (const gchar *name,
               const gchar *commands)
{
  g_autofree gchar *file = g_strconcat ("bin/", name, NULL);
  g_autofree gchar *text = g_strconcat ("#!/bin/sh\n", commands, "\n", NULL);
  g_autofree gchar *path = get_path (file);

  write_file (file, text);
  g_assert_cmpint (g_chmod (path, 0755), ==, 0);
}

static void
assert_file (const gchar *name,
             const gchar *expected)
{
  g_autofree gchar *path     = get_path (name);
  g_autofree gchar *contents = NULL;

  g_file_get_contents (path, &contents, NULL, NULL);
  g_assert_cmpstr (contents, ==, expected);
}

static void
remove_all (const gchar *path)
{
  g_autoptr(GDir) dir = g_dir_open (path, 0, NULL);
  const gchar    *name;

  while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
  {
    g_autofree gchar *child = g_build_filename (path, name, NULL);

    if (g_file_test (child, G_FILE_TEST_IS_DIR) && !g_file_test (child, G_FILE_TEST_IS_SYMLINK))
      remove_all (child);
    else
      g_unlink (child);
  }

  g_rmdir (path);
}

/* A server that only greets */

static gpointer
serve (G_GNUC_UNUSED gpointer data)
{
  g_autoptr(GPtrArray) waiting = g_ptr_array_new_with_free_func (g_object_unref);
  GSocketConnection   *connection;

  while ((connection = g_socket_listener_accept (server.listener, NULL, server.cancellable, NULL)))
  {
    g_ptr_array_add (waiting, connection);

    if (server.mode == STAY_SILENT)
      continue;

    if (server.mode == ANSWER)
    {
      gint          fd      = dup (g_socket_get_fd (g_socket_connection_get_socket (connection)));
      NimfxChannel *channel = nimfx_channel_new (fd);
      GByteArray   *reply   = nimfx_message_new (NIMFX_MESSAGE_HELLO_REPLY, 0, NIMFX_PROTOCOL_MAGIC);

      nimfx_put_uint16 (reply, NIMFX_PROTOCOL_MAX_VERSION);
      nimfx_put_text (reply, server.version);
      nimfx_channel_send (channel, reply);
      nimfx_channel_free (channel);
    }

    g_io_stream_close (G_IO_STREAM (connection), NULL, NULL);
  }

  return NULL;
}

static void
start_server (ServerMode   mode,
              const gchar *version)
{
  g_autofree gchar          *path    = get_path ("runtime/nimfx/socket");
  g_autofree gchar          *dir     = g_path_get_dirname (path);
  g_autoptr(GSocketAddress)  address = g_unix_socket_address_new (path);
  g_autoptr(GError)          error   = NULL;

  g_assert_cmpint (g_mkdir_with_parents (dir, 0700), ==, 0);
  server.mode        = mode;
  server.version     = version;
  server.listener    = g_socket_listener_new ();
  server.cancellable = g_cancellable_new ();
  g_socket_listener_add_address (server.listener, address, G_SOCKET_TYPE_STREAM,
                                 G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL, &error);
  g_assert_no_error (error);
  server.thread = g_thread_new ("server", serve, NULL);
}

static void
stop_server (void)
{
  g_autofree gchar *path = get_path ("runtime/nimfx/socket");

  if (server.thread == NULL)
    return;

  g_cancellable_cancel (server.cancellable);
  g_clear_pointer (&server.thread, g_thread_join);
  g_socket_listener_close (server.listener);
  g_clear_object (&server.listener);
  g_clear_object (&server.cancellable);
  g_unlink (path);
}

static void
reset_settings (const gchar *schema,
                const gchar *key)
{
  g_autoptr(GSettings) settings = g_settings_new (schema);

  g_settings_reset (settings, key);
}

/* Makes an account in which everything works. Each test then breaks something. */
static void
set_up (const gchar *desktop,
        const gchar *session_type)
{
  static const gchar *const dirs[] = {
    "home", "runtime", "config", "data", "bin", "system"
  };
  static const gchar *const compositor_variables[] = {
    "SWAYSOCK", "LABWC_PID", "HYPRLAND_INSTANCE_SIGNATURE", "WAYFIRE_SOCKET"
  };
  gboolean is_wayland = strcmp (session_type, "wayland") == 0;

  stop_server ();

  for (guint i = 0; i < G_N_ELEMENTS (dirs); i++)
  {
    g_autofree gchar *path = get_path (dirs[i]);

    remove_all (path);
    g_assert_cmpint (g_mkdir_with_parents (path, 0700), ==, 0);
  }

  for (guint i = 0; i < G_N_ELEMENTS (compositor_variables); i++)
    g_unsetenv (compositor_variables[i]);

  g_setenv ("XDG_CURRENT_DESKTOP", desktop, TRUE);
  g_setenv ("XDG_SESSION_TYPE", session_type, TRUE);
  g_setenv ("DISPLAY", ":0", TRUE);
  if (is_wayland)
    g_setenv ("WAYLAND_DISPLAY", "wayland-0", TRUE);
  else
    g_unsetenv ("WAYLAND_DISPLAY");

  g_setenv ("GTK_IM_MODULE", "nimfx", TRUE);
  g_setenv ("QT_IM_MODULE", "nimfx", TRUE);
  g_setenv ("XMODIFIERS", "@im=nimfx", TRUE);

  write_file ("system/etc/input.d/nimfx.conf", "GTK_IM_MODULE=nimfx\n");
  write_file ("system/usr/share/rime-data/default.yaml", "");
  write_file ("system/usr/share/rime-data/luna_pinyin.schema.yaml", "");
  write_file ("system/proc/1/comm", "systemd\n");
  write_file ("config/autostart/nimfx-autostart.desktop", ENTRY "Exec=nimfx --no-daemon\n");
  write_file ("data/applications/nimfx-kwin.desktop", "[Desktop Entry]\nExec=nimfx --no-daemon\n");
  write_program ("nimfx", ":");
  write_program ("ibus-daemon", ":");
  if (is_wayland)
  {
    g_autofree gchar *bridge = get_path ("system" NIMFX_IBUS_EXEC);

    write_ibus_component (NIMFX_IBUS_EXEC);
    write_file ("system" NIMFX_IBUS_EXEC, "#!/bin/sh\nexit 0\n");
    g_assert_cmpint (g_chmod (bridge, 0755), ==, 0);
  }
  write_program ("mozc_emacs_helper", ":");
  reset_settings ("org.gnome.desktop.input-sources", "sources");
  reset_settings ("org.cinnamon.desktop.input-sources", "sources");

  g_assert_true (nimfx_login_select (test.system_root));
  start_server (ANSWER, PACKAGE_VERSION);
}

static void
run_doctor (NimfxDoctorChanges changes)
{
  g_clear_pointer (&test.report, nimfx_doctor_report_free);
  g_free (test.text);
  test.report = nimfx_doctor_run (test.system_root, changes);
  test.text   = nimfx_doctor_report_to_text (test.report);
}

/* Compares one result and the lines below it. */
static void
assert_result (const gchar *expected)
{
  g_autofree gchar *text  = g_strconcat ("\n", expected, "\n", NULL);
  const gchar      *found = strstr (test.text, text);

  if (found == NULL || g_str_has_prefix (found + strlen (text), "    "))
    g_error ("There is no \"%s\" in this output:\n%s", expected, test.text);
}

static void
assert_no_result (const gchar *text)
{
  if (strstr (test.text, text) != NULL)
    g_error ("There is \"%s\" in this output:\n%s", text, test.text);
}

static void
assert_problems (guint n_problems,
                 guint n_fixable)
{
  if (test.report->n_problems != n_problems || test.report->n_fixable != n_fixable)
    g_error ("%u problems and %u that can be fixed, not %u and %u:\n%s", test.report->n_problems,
             test.report->n_fixable, n_problems, n_fixable, test.text);
}

/* Compares what a window can offer for the result with this title: a change with the
 * text of its button, or a file in the home directory. */
static void
assert_offer (const gchar       *title,
              NimfxDoctorChanges change,
              const gchar       *action,
              const gchar       *file)
{
  g_autofree gchar *path = file != NULL ? get_path (file) : NULL;

  for (guint i = 0; i < test.report->results->len; i++)
  {
    const NimfxDoctorResult *result = test.report->results->pdata[i];

    if (strcmp (result->title, title) == 0)
    {
      g_assert_cmpint (result->change, ==, change);
      g_assert_cmpstr (result->action, ==, action);
      g_assert_cmpstr (result->file, ==, path);
      return;
    }
  }

  g_error ("There is no \"%s\" in this output:\n%s", title, test.text);
}

static void
test_ready (void)
{
  set_up ("XFCE", "x11");
  run_doctor (0);
  g_assert_cmpstr (test.text, ==,
                   "Nimfx " PACKAGE_VERSION ", XFCE on X11\n\n"
                   "[ok] Nimfx is running.\n"
                   "[ok] This session selects Nimfx.\n"
                   "[ok] Nimfx starts when you log in.\n"
                   "\n"
                   "Nimfx is ready.\n");
  assert_problems (0, 0);
}

static void
test_server_not_running (void)
{
  set_up ("XFCE", "x11");
  stop_server ();
  run_doctor (0);
  assert_result ("[problem] Nimfx is not running.");
  assert_offer ("Nimfx is not running.", NIMFX_DOCTOR_START_SERVER, "Start Nimfx", NULL);
  assert_problems (1, 1);
  g_assert_true (g_str_has_suffix (test.text,
                                   "\n1 problem\nThis command solves it:\n    nimfx-doctor --fix\n"));

  write_program ("nimfx", "exit 1");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[problem] Nimfx does not start.\n"
                 "    This command shows the reason:\n"
                 "    nimfx --no-daemon");
  assert_offer ("Nimfx does not start.", 0, NULL, NULL);
  assert_problems (1, 0);
}

static gpointer
start_server_later (G_GNUC_UNUSED gpointer data)
{
  g_autofree gchar *path = get_path ("home/started");

  while (!g_file_test (path, G_FILE_TEST_EXISTS))
    g_usleep (10000);

  g_usleep (100000);
  start_server (ANSWER, PACKAGE_VERSION);

  return NULL;
}

static void
test_server_is_started (void)
{
  GThread *thread;

  set_up ("XFCE", "x11");
  stop_server ();
  write_program ("nimfx", ": > \"$HOME/started\"");
  thread = g_thread_new ("start", start_server_later, NULL);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  g_thread_join (thread);
  assert_result ("[fixed] Nimfx is running now.");
  assert_problems (0, 0);
}

static void
test_server_silent (void)
{
  set_up ("XFCE", "x11");
  stop_server ();
  start_server (STAY_SILENT, NULL);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[login] Nimfx is running, but it does not answer.\n"
                 "    Log out and log in again.");
  assert_problems (0, 0);
  g_assert_true (test.report->needs_login);
}

/* A server that hangs for a long time takes no more connections. */
static void
test_server_full (void)
{
  g_autofree gchar         *path    = get_path ("runtime/nimfx/socket");
  g_autoptr(GSocketAddress) address = g_unix_socket_address_new (path);
  g_autoptr(GPtrArray)      sockets = g_ptr_array_new_with_free_func (g_object_unref);
  GSocket                  *socket;

  set_up ("XFCE", "x11");
  stop_server ();
  socket = g_socket_new (G_SOCKET_FAMILY_UNIX, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, NULL);
  g_ptr_array_add (sockets, socket);
  g_socket_set_listen_backlog (socket, 1);
  g_assert_true (g_socket_bind (socket, address, FALSE, NULL));
  g_assert_true (g_socket_listen (socket, NULL));

  do
  {
    socket = g_socket_new (G_SOCKET_FAMILY_UNIX, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, NULL);
    g_socket_set_blocking (socket, FALSE);
    g_ptr_array_add (sockets, socket);
  }
  while (sockets->len < 100 && g_socket_connect (socket, address, NULL, NULL));

  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[login] Nimfx is running, but it does not answer.\n"
                 "    Log out and log in again.");
  g_unlink (path);
}

static void
test_server_outdated (void)
{
  static const gchar *const expected =
    "[login] Nimfx was updated to version " PACKAGE_VERSION ", but the old version is still running.\n"
    "    Log out and log in again.";

  set_up ("XFCE", "x11");
  stop_server ();
  start_server (ANSWER, "1.0");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result (expected);
  assert_problems (0, 0);
  g_assert_true (test.report->needs_login);

  /* Before the versions had a greeting */
  stop_server ();
  start_server (HANG_UP, NULL);
  run_doctor (0);
  assert_result (expected);
}

static void
test_not_selected (void)
{
  set_up ("XFCE", "x11");
  nimfx_login_deselect (test.system_root);
  g_unsetenv ("GTK_IM_MODULE");
  g_setenv ("XMODIFIERS", "@im=ibus", TRUE);
  run_doctor (0);
  assert_result ("[problem] Nimfx is not selected.\n"
                 "    GTK_IM_MODULE is not set\n"
                 "    XMODIFIERS=@im=ibus");
  assert_offer ("Nimfx is not selected.", NIMFX_DOCTOR_SELECT_FOR_LOGIN, "Select Nimfx", NULL);
  assert_problems (1, 1);

  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[fixed] New sessions select Nimfx.");
  assert_problems (0, 0);
  g_assert_true (g_str_has_suffix (test.text,
                                   "\n\nLog out and log in again. Then run nimfx-doctor to check.\n"));
  g_assert_true (nimfx_login_is_selected (test.system_root));

  run_doctor (0);
  assert_result ("[login] This session does not select Nimfx, but new sessions do.\n"
                 "    GTK_IM_MODULE is not set\n"
                 "    XMODIFIERS=@im=ibus\n"
                 "    Log out and log in again. If that does not help, another file sets these variables.");
  assert_problems (0, 0);
  g_assert_true (g_str_has_suffix (test.text,
                                   "\n\nLog out and log in again. Then run nimfx-doctor to check.\n"));
}

/* With this value, the program gets its input from the desktop. */
static void
test_wayland_module (void)
{
  set_up ("KDE", "wayland");
  g_setenv ("GTK_IM_MODULE", "wayland", TRUE);
  run_doctor (0);
  assert_result ("[ok] This session selects Nimfx.");

  /* The X server has no such input method. */
  g_setenv ("XMODIFIERS", "wayland", TRUE);
  run_doctor (0);
  assert_no_result ("[ok] This session selects Nimfx.");

  set_up ("KDE", "x11");
  g_setenv ("GTK_IM_MODULE", "wayland", TRUE);
  run_doctor (0);
  assert_no_result ("[ok] This session selects Nimfx.");
}

static void
test_cannot_select (void)
{
  g_autofree gchar *profile = get_path ("home/.xprofile");
  g_autofree gchar *config  = get_path ("system/etc/input.d/nimfx.conf");

  set_up ("XFCE", "x11");
  g_unsetenv ("GTK_IM_MODULE");
  g_unlink (profile);
  g_assert_cmpint (g_mkdir (profile, 0700), ==, 0);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[problem] The files that select Nimfx cannot be written.\n"
                 "    Check the owner and the permissions of ~/.xprofile, ~/.xinputrc and ~/.config.");
  assert_problems (1, 0);

  /* Without this file, the variables would have no values. */
  g_rmdir (profile);
  g_unlink (config);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[problem] Nimfx is not selected.\n"
                 "    The file /etc/input.d/nimfx.conf is missing. Install Nimfx again.");
  assert_offer ("Nimfx is not selected.", 0, NULL, NULL);
  assert_problems (1, 0);
  assert_file ("home/.xprofile", NULL);
}

/* On Debian and Ubuntu, the choice of im-config counts too. */
static void
test_im_config (void)
{
  set_up ("XFCE", "x11");
  g_unsetenv ("GTK_IM_MODULE");
  write_file ("system/usr/share/im-config/data/23_nimfx.conf", "");
  write_file ("home/.xinputrc", "run_im ibus\n");
  write_program ("im-config", "echo \"run_im $2\" > \"$HOME/.xinputrc\"");
  run_doctor (0);
  assert_result ("[problem] Nimfx is not selected.\n"
                 "    GTK_IM_MODULE is not set");
  /* The same change solves both. */
  assert_no_result ("xinputrc");

  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[fixed] New sessions select Nimfx.");
  assert_file ("home/.xinputrc", "run_im nimfx\n");

  /* If im-config fails, the user keeps the old choice. */
  write_file ("home/.xinputrc", "run_im ibus\n");
  write_program ("im-config", "exit 1");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[problem] The files that select Nimfx cannot be written.\n"
                 "    Check the owner and the permissions of ~/.xprofile, ~/.xinputrc and ~/.config.");
  assert_file ("home/.xinputrc", "run_im ibus\n");
  assert_file ("home/.xinputrc.bak", NULL);
}

static void
test_im_config_next_login (void)
{
  set_up ("XFCE", "x11");
  write_file ("system/usr/share/im-config/data/23_nimfx.conf", "");
  write_program ("im-config", "echo \"run_im $2\" > \"$HOME/.xinputrc\"");

  write_file ("home/.xinputrc", "# run_im fcitx5\nexport FOO=1\n");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_file ("home/.xinputrc", "# run_im fcitx5\nexport FOO=1\n");
  assert_problems (0, 0);

  write_file ("home/.xinputrc", "run_im fcitx5\n");
  run_doctor (0);
  assert_problems (1, 1);
  assert_result ("[problem] Nimfx is not selected.\n"
                 "    ~/.xinputrc still selects another input method.");
  assert_offer ("Nimfx is not selected.", NIMFX_DOCTOR_SELECT_FOR_LOGIN, "Select Nimfx", NULL);
  assert_file ("home/.xinputrc", "run_im fcitx5\n");

  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[fixed] New sessions select Nimfx.");
  assert_file ("home/.xinputrc", "run_im nimfx\n");
  run_doctor (0);
  assert_problems (0, 0);
}

static void
test_autostart (void)
{
  static const gchar *const title  = "Nimfx does not start when you log in.";
  static const gchar *const hidden = ENTRY "Exec=nimfx\nHidden=true\n";

  set_up ("XFCE", "x11");
  write_file ("home/.config/autostart/nimfx-autostart.desktop", hidden);
  run_doctor (0);
  assert_result ("[problem] Nimfx does not start when you log in.\n"
                 "    ~/.config/autostart/nimfx-autostart.desktop turns it off.");
  assert_offer (title, NIMFX_DOCTOR_START_AT_LOGIN, "Turn On", NULL);
  assert_problems (1, 1);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[fixed] Nimfx starts when you log in.\n"
                 "    ~/.config/autostart/nimfx-autostart.desktop turned it off. "
                 "This file is now nimfx-autostart.desktop.bak.");
  assert_file ("home/.config/autostart/nimfx-autostart.desktop", NULL);
  assert_file ("home/.config/autostart/nimfx-autostart.desktop.bak", hidden);
  run_doctor (0);
  assert_result ("[ok] Nimfx starts when you log in.");

  /* This is how GNOME turns it off. */
  write_file ("home/.config/autostart/nimfx-autostart.desktop",
              ENTRY "Exec=nimfx --no-daemon\nX-GNOME-Autostart-enabled=false\n");
  run_doctor (0);
  assert_result ("[problem] Nimfx does not start when you log in.\n"
                 "    ~/.config/autostart/nimfx-autostart.desktop turns it off.");

  /* What the user copied from the source tree before the package had the file */
  write_file ("home/.config/autostart/nimfx-autostart.desktop",
              ENTRY "Exec=nimfx\nX-GNOME-Autostart-Phase=Applications\n");
  run_doctor (0);
  assert_result ("[problem] Nimfx does not start when you log in.\n"
                 "    ~/.config/autostart/nimfx-autostart.desktop is from an old version of Nimfx, and GNOME ignores it.");
  assert_problems (1, 1);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_file ("home/.config/autostart/nimfx-autostart.desktop", NULL);
  assert_problems (0, 0);

  g_autofree gchar *path = get_path ("config/autostart/nimfx-autostart.desktop");

  g_unlink (path);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[problem] Nimfx does not start when you log in.\n"
                 "    The file /etc/xdg/autostart/nimfx-autostart.desktop is missing. Install Nimfx again.");
  assert_offer (title, 0, NULL, NULL);
  assert_problems (1, 0);

  /* Nothing would replace the file of the user. */
  write_file ("home/.config/autostart/nimfx-autostart.desktop",
              ENTRY "Exec=nimfx\nX-GNOME-Autostart-Phase=Applications\n");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[problem] Nimfx does not start when you log in.\n"
                 "    The file /etc/xdg/autostart/nimfx-autostart.desktop is missing. Install Nimfx again.");
  assert_file ("home/.config/autostart/nimfx-autostart.desktop",
               ENTRY "Exec=nimfx\nX-GNOME-Autostart-Phase=Applications\n");

  g_autofree gchar *wants = get_path ("home/.config/systemd/user/graphical-session.target.wants");
  g_autofree gchar *link  = g_build_filename (wants, "nimfx.service", NULL);
  g_autofree gchar *unit  = get_path ("system/nimfx.service");

  g_assert_cmpint (g_mkdir_with_parents (wants, 0700), ==, 0);
  g_assert_cmpint (symlink (unit, link), ==, 0);
  run_doctor (0);
  assert_no_result ("[ok] Nimfx starts when you log in.");
  write_file ("system/nimfx.service", "");
  run_doctor (0);
  assert_result ("[ok] Nimfx starts when you log in.");
}

/* A backup never replaces something that is already there. */
static void
test_backup_names (void)
{
  static const gchar *const hidden = ENTRY "Exec=nimfx\nHidden=true\n";
  g_autofree gchar *link   = get_path ("home/.config/autostart/nimfx-autostart.desktop.bak");
  g_autofree gchar *target = NULL;

  set_up ("XFCE", "x11");
  write_file ("home/.config/autostart/nimfx-autostart.desktop", hidden);
  write_file ("home/.config/autostart/nimfx-autostart.desktop.bak.1", "older");
  g_assert_cmpint (symlink ("/no/such/file", link), ==, 0);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  target = g_file_read_link (link, NULL);
  g_assert_cmpstr (target, ==, "/no/such/file");
  assert_file ("home/.config/autostart/nimfx-autostart.desktop.bak.1", "older");
  assert_file ("home/.config/autostart/nimfx-autostart.desktop.bak.2", hidden);
}

static void
check_lines (const gchar       *file,
             const gchar *const lines[],
             gboolean           starts)
{
  for (guint i = 0; lines[i] != NULL; i++)
  {
    write_file (file, lines[i]);
    run_doctor (0);

    if (starts)
      assert_result ("[ok] Nimfx starts when you log in.");
    else
      assert_no_result ("[ok] Nimfx starts when you log in.");
  }
}

static void
test_compositor (void)
{
  static const gchar *const other_lines[] = {
    "# exec nimfx\n", "exec fcitx5 # replaced nimfx\n", "exec sh -c \"echo \\\"\";# nimfx\n",
    "exec nimfx-settings\n",
    "env = GTK_IM_MODULE,nimfx\n", "env = SDL_IM_MODULE, nimfx\n",
    "env = QT_IM_MODULES,wayland;nimfx\n", "export XMODIFIERS=@im=nimfx\n", NULL
  };
  static const gchar *const start_lines[] = {
    "exec nimfx\n", "  exec_always --no-startup-id /usr/bin/nimfx --no-daemon\n",
    "exec nimfx\r\n", "nimfx & # don't remove\n",
    "exec env GTK_IM_MODULE=nimfx XMODIFIERS=@im=nimfx nimfx\n",
    "exec dbus-update-activation-environment GTK_IM_MODULE && nimfx\n", "exec-once = nimfx\n",
    "exec-once=uwsm app -- nimfx\n", "[autostart]\nnimfx = nimfx\n", NULL
  };
  static const gchar *const other_lua_lines[] = {
    "-- hl.exec_cmd(\"nimfx\")\n", "hl.exec_cmd(\"fcitx5\")-- replaced nimfx\n",
    "hl.env(\"GTK_IM_MODULE\", \"nimfx\")\n", "hl.env(\"QT_IM_MODULES\", \"wayland;nimfx\")\n", NULL
  };
  static const gchar *const start_lua_lines[] = {
    "hl.on(\"hyprland.start\", function () hl.exec_cmd(\"nimfx\") end)\n",
    "hl.exec_cmd(\"uwsm app -- nimfx\")\n", NULL
  };
  GThread *thread;

  set_up ("sway:wlroots", "wayland");
  run_doctor (0);
  assert_result ("[note] ~/.config/sway/config does not start Nimfx.\n"
                 "    Add this to the file:\n"
                 "    exec nimfx");
  /* sway uses its own configuration as long as this file does not exist. */
  assert_offer ("~/.config/sway/config does not start Nimfx.", 0, NULL, NULL);
  assert_problems (0, 0);

  stop_server ();
  write_file ("home/.config/sway/config", "exec waybar\n");
  run_doctor (0);
  assert_result ("[problem] ~/.config/sway/config does not start Nimfx.\n"
                 "    Add this to the file:\n"
                 "    exec nimfx");
  assert_offer ("~/.config/sway/config does not start Nimfx.", 0, NULL, "home/.config/sway/config");

  /* The server that this run has started says nothing about the next login. */
  write_program ("nimfx", ": > \"$HOME/started\"");
  thread = g_thread_new ("start", start_server_later, NULL);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  g_thread_join (thread);
  assert_result ("[fixed] Nimfx is running now.");
  assert_result ("[problem] ~/.config/sway/config does not start Nimfx.\n"
                 "    Add this to the file:\n"
                 "    exec nimfx");

  check_lines ("home/.config/sway/config", other_lines, FALSE);
  check_lines ("home/.config/sway/config", start_lines, TRUE);

  /* Wayland programs work without the variables. */
  g_unsetenv ("GTK_IM_MODULE");
  g_unsetenv ("QT_IM_MODULE");
  g_unsetenv ("XMODIFIERS");
  run_doctor (0);
  assert_result ("[note] X11 programs and Qt 5 programs do not use Nimfx.\n"
                 "    Add this line to ~/.profile, and log in again:\n"
                 "    " NIMFX_EXPORT_ENVIRONMENT);
  assert_offer ("X11 programs and Qt 5 programs do not use Nimfx.", 0, NULL, NULL);
  write_file ("home/.profile", "umask 022\n");
  run_doctor (0);
  assert_offer ("X11 programs and Qt 5 programs do not use Nimfx.", 0, NULL, "home/.profile");

  /* This one does not say its name. */
  set_up ("", "wayland");
  g_setenv ("HYPRLAND_INSTANCE_SIGNATURE", "x", TRUE);
  write_file ("home/.config/hypr/hyprland.conf", "");
  run_doctor (0);
  assert_result ("[note] ~/.config/hypr/hyprland.conf does not start Nimfx.\n"
                 "    Add this to the file:\n"
                 "    exec-once = nimfx");
  g_assert_true (g_str_has_prefix (test.text, "Nimfx " PACKAGE_VERSION ", Hyprland on Wayland\n"));

  set_up ("Hyprland", "wayland");
  check_lines ("home/.config/hypr/hyprland.lua", other_lua_lines, FALSE);
  check_lines ("home/.config/hypr/hyprland.lua", start_lua_lines, TRUE);
}

static void
assert_missing_bridge (GSettings *settings)
{
  g_autoptr(GVariant) before = g_settings_get_value (settings, "sources");

  run_doctor (0);
  assert_problems (1, 0);
  g_assert_nonnull (strstr (test.text, "Install Nimfx with its IBus engine."));
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_problems (1, 0);

  g_autoptr(GVariant) after = g_settings_get_value (settings, "sources");
  g_assert_true (g_variant_equal (before, after));
}

static void
check_input_sources (const gchar *desktop,
                     const gchar *schema,
                     const gchar *name)
{
  g_autoptr(GSettings) settings = g_settings_new (schema);
  g_autofree gchar    *title    = g_strconcat (name, " does not pass input to Nimfx. "
                                               "Some programs, such as Chromium, need this.", NULL);
  g_autofree gchar    *problem  = g_strconcat ("[problem] ", title, "\n", NULL);
  g_autofree gchar    *sources  = g_strconcat (problem, "    Input sources: [('xkb', 'us')]", NULL);
  g_autofree gchar    *no_ibus  = g_strconcat (problem, "    Install the package ibus.", NULL);
  g_autofree gchar    *fixed    =
    g_strconcat ("[fixed] ", name, " passes input to Nimfx.\n"
                 "    The input source is Nimfx now. Before: [('xkb', 'us')]", NULL);
  g_autofree gchar    *ok       = g_strconcat ("[ok] ", name, " passes input to Nimfx.", NULL);
  g_autofree gchar    *note     =
    g_strconcat ("[note] ", name, " passes input to Nimfx.\n"
                 "    Input sources: [('xkb', 'us'), ('ibus', 'nimfx')]. "
                 "While another one is active, keys do not reach Nimfx.", NULL);
  g_autofree gchar    *ibus     = get_path ("bin/ibus-daemon");
  g_autofree gchar    *bridge   = get_path ("system" NIMFX_IBUS_EXEC);
  g_autofree gchar    *xml      = get_path ("system" NIMFX_IBUS_COMPONENT);

  set_up (desktop, "wayland");
#ifndef HAVE_IBUS
  g_settings_set_value (settings, "sources", g_variant_new_parsed ("[('xkb', 'us'), ('xkb', 'de')]"));
  assert_missing_bridge (settings);
  return;
#endif
  run_doctor (0);
  assert_problems (1, 1);
  g_assert_nonnull (strstr (test.text, "    Input sources: None\n"));

  g_settings_set_value (settings, "sources", g_variant_new_parsed ("[('xkb', 'us')]"));
  run_doctor (0);
  assert_result (sources);
  assert_offer (title, NIMFX_DOCTOR_SELECT_IN_DESKTOP, "Select Nimfx", NULL);
  assert_problems (1, 1);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result (fixed);
  assert_problems (0, 0);
  run_doctor (0);
  assert_result (ok);
  g_assert_cmpint (g_chmod (bridge, 0644), ==, 0);
  assert_missing_bridge (settings);
  g_assert_cmpint (g_chmod (bridge, 0755), ==, 0);

  g_settings_set_value (settings, "sources", g_variant_new_parsed ("[('xkb', 'us'), ('ibus', 'nimfx')]"));
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result (note);
  assert_problems (0, 0);

  g_settings_set_value (settings, "sources", g_variant_new_parsed ("[('xkb', 'us'), ('xkb', 'de')]"));
  g_assert_cmpint (g_unlink (xml), ==, 0);
  assert_missing_bridge (settings);
  write_file ("system" NIMFX_IBUS_COMPONENT,
              "<component><exec>" NIMFX_IBUS_EXEC "</exec>"
              "<engines><engine><!--<name>nimfx</name>--><name>other</name></engine></engines></component>");
  assert_missing_bridge (settings);
  write_ibus_component (NIMFX_IBUS_EXEC ".old");
  assert_missing_bridge (settings);

  write_ibus_component (NIMFX_IBUS_EXEC);
  g_assert_cmpint (g_unlink (bridge), ==, 0);
  assert_missing_bridge (settings);
  g_assert_cmpint (g_mkdir (bridge, 0755), ==, 0);
  assert_missing_bridge (settings);

  g_unlink (ibus);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result (no_ibus);
  assert_problems (1, 0);
}

static void
test_input_sources (void)
{
  check_input_sources ("ubuntu:GNOME", "org.gnome.desktop.input-sources", "GNOME");
  check_input_sources ("X-Cinnamon", "org.cinnamon.desktop.input-sources", "Cinnamon");

  /* X11 sessions do not need it. */
  set_up ("GNOME", "x11");
  run_doctor (0);
  assert_no_result ("input to Nimfx");
  set_up ("Budgie:GNOME", "wayland");
  run_doctor (0);
  assert_no_result ("input to Nimfx");
}

static void
test_kwin (void)
{
  g_autofree gchar *entry    = get_path ("data/applications/nimfx-kwin.desktop");
  g_autofree gchar *commands = g_strconcat ("--notify --file kwinrc --group Wayland --key InputMethod ",
                                            entry, "\n", NULL);
  g_autofree gchar *without  = g_strconcat ("--file kwinrc --group Wayland --key InputMethod ",
                                            entry, "\n", NULL);
  g_autofree gchar *program  = get_path ("bin/kwriteconfig6");

  set_up ("KDE", "wayland");
  write_program ("kreadconfig6", "[ \"$*\" = \"--file kwinrc --group Wayland --key InputMethod\" ] || exit 1\n"
                 "if [ -e \"$HOME/kwinrc\" ]; then read -r v < \"$HOME/kwinrc\"; echo \"${v##* }\"; else echo; fi");
  write_program ("kwriteconfig6", "echo \"$*\" > \"$HOME/kwinrc\"");
  run_doctor (0);
  assert_result ("[problem] KWin does not pass input to Nimfx. Some programs, such as Chromium, need this.\n"
                 "    The virtual keyboard is: None");
  assert_offer ("KWin does not pass input to Nimfx. Some programs, such as Chromium, need this.",
                NIMFX_DOCTOR_SELECT_IN_DESKTOP, "Select Nimfx", NULL);
  assert_problems (1, 1);

  write_file ("home/kwinrc", "/usr/share/applications/org.fcitx.Fcitx5.desktop\n");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[fixed] KWin passes input to Nimfx.\n"
                 "    The virtual keyboard is Nimfx now. Before: /usr/share/applications/org.fcitx.Fcitx5.desktop");
  assert_file ("home/kwinrc", commands);
  assert_problems (0, 0);
  g_assert_false (test.report->needs_login);

  /* The desktop session started this one, so KWin does not know it. */
  write_file ("runtime/nimfx/lock.pid", "123\n");
  run_doctor (0);
  assert_result ("[login] KWin does not pass input to Nimfx. Some programs, such as Chromium, need this.\n"
                 "    KWin did not start the Nimfx that is running. Log out and log in again.");
  assert_problems (0, 0);
  write_file ("runtime/nimfx/lock.pid", "123\ncompositor\n");
  run_doctor (0);
  assert_result ("[ok] KWin passes input to Nimfx.");

  /* Plasma 5 */
  write_file ("home/kwinrc", "\n");
  g_unlink (program);
  write_program ("kwriteconfig5", "echo \"$*\" > \"$HOME/kwinrc\"");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_file ("home/kwinrc", without);
  g_assert_true (test.report->needs_login);

  write_file ("home/kwinrc", "\n");
  write_program ("kwriteconfig5", "exit 1");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[problem] KWin does not pass input to Nimfx. Some programs, such as Chromium, need this.\n"
                 "    In the System Settings, open the page \"Virtual Keyboard\" and select Nimfx.");
  assert_problems (1, 0);

  set_up ("KDE", "x11");
  run_doctor (0);
  assert_no_result ("KWin");
}

static void
test_files (void)
{
  static const gchar *const profile =
    "# export GTK_IM_MODULE=fcitx\n"
    "export GTK_IM_MODULE=fcitx QT_IM_MODULE=fcitx\n"
    "export XMODIFIERS=@im=nimfx\n"
    "export QT_IM_MODULES='wayland;ibus'\n"
    "alias old='cd ~/.config/ibus'\n"
    "  /usr/bin/fcitx5 -d &\n"
    "(sleep 1; ibus start)\n"
    "exec fcitx5 -d\n"
    "LANG=ko_KR.UTF-8 fcitx5 -d &\n"
    "if [ -x /usr/bin/fcitx5 ]; then fcitx5 -d; fi\n"
    "nohup setsid -f fcitx5 -d &\n"
    "ibus version\n"
    "notify-send \"Remember to configure fcitx5\"\n"
    "echo ibus-daemon\n"
    "export QT_IM_MODULE=nimfx # replaced fcitx\n"
    "nimfx & # and not fcitx5\n";

  set_up ("XFCE", "x11");
  write_file ("home/.profile", profile);
  write_file ("home/.pam_environment", "XMODIFIERS DEFAULT=@im=ibus\n");
  /* Without the data of Nimfx, im-config cannot change its file. */
  write_program ("im-config", "exit 1");
  write_file ("home/.xinputrc", "run_im nimf\n");
  write_file ("home/.config/environment.d/90-old.conf", "QT_IM_MODULE=kime\n");
  write_file ("home/.config/environment.d/10-old.conf", "INPUT_METHOD=nimf\n");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[problem] ~/.profile still selects another input method.\n"
                 "    Line 2: export GTK_IM_MODULE=fcitx QT_IM_MODULE=fcitx\n"
                 "    Line 6: /usr/bin/fcitx5 -d &\n"
                 "    Line 7: (sleep 1; ibus start)\n"
                 "    Line 8: exec fcitx5 -d\n"
                 "    Line 9: LANG=ko_KR.UTF-8 fcitx5 -d &\n"
                 "    Line 10: if [ -x /usr/bin/fcitx5 ]; then fcitx5 -d; fi\n"
                 "    Line 11: nohup setsid -f fcitx5 -d &\n"
                 "    Delete these lines.");
  assert_result ("[problem] ~/.xinputrc still selects another input method.\n"
                 "    Line 1: run_im nimf\n"
                 "    Delete these lines.\n"
                 "[problem] ~/.pam_environment still selects another input method.\n"
                 "    Line 1: XMODIFIERS DEFAULT=@im=ibus\n"
                 "    Delete these lines.\n"
                 "[problem] ~/.config/environment.d/10-old.conf still selects another input method.\n"
                 "    Line 1: INPUT_METHOD=nimf\n"
                 "    Delete these lines.\n"
                 "[problem] ~/.config/environment.d/90-old.conf still selects another input method.\n"
                 "    Line 1: QT_IM_MODULE=kime\n"
                 "    Delete these lines.");
  assert_offer ("~/.profile still selects another input method.", 0, NULL, "home/.profile");
  assert_problems (5, 0);
  /* The user wrote it. */
  assert_file ("home/.profile", profile);

  /* Nothing reads these files. The first one is a backup from nimfx_login_select (). */
  set_up ("XFCE", "x11");
  nimfx_login_deselect (test.system_root);
  g_unsetenv ("GTK_IM_MODULE");
  write_file ("home/.config/environment.d/50-input.conf", "GTK_IM_MODULE=fcitx\n");
  write_file ("system/etc/profile.d/fcitx5.sh.rpmsave", "export XMODIFIERS=@im=fcitx\n");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_file ("home/.config/environment.d/50-input.conf.bak", "GTK_IM_MODULE=fcitx\n");
  assert_no_result ("still selects another input method");
  assert_problems (0, 0);

  set_up ("XFCE", "x11");
  write_file ("system/etc/environment", "GTK_IM_MODULE=ibus\n");
  write_file ("system/etc/profile.d/fcitx5.sh", "export XMODIFIERS=@im=fcitx\n");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_problems (2, 0);
  for (guint i = 0; i < 2; i++)
  {
    g_autofree gchar *file   = g_strconcat (test.system_root, i ? "/etc/profile.d/fcitx5.sh"
                                                                : "/etc/environment", NULL);
    g_autofree gchar *title  = g_strconcat (file, " still selects another input method.", NULL);
    g_autofree gchar *result =
      g_strconcat ("[problem] ", title, "\n    Line 1: ", i ? "export XMODIFIERS=@im=fcitx" : "GTK_IM_MODULE=ibus",
                   "\n    Remove the package of the other input method. "
                   "If you wrote these lines yourself, delete them with sudo.", NULL);

    assert_result (result);
    assert_offer (title, 0, NULL, NULL);
  }
}

static void
test_environment_priority (void)
{
  const gchar *old = "GTK_IM_MODULE=fcitx\n";

  set_up ("XFCE", "x11");
  /* Nimfx already selected the user's 50-input.conf. */
  write_file ("system/etc/environment.d/50-input.conf", old);
  write_file ("system/usr/lib/environment.d/60-vendor.conf", old);
  write_file ("system/usr/local/lib/environment.d/60-vendor.conf", "GTK_IM_MODULE=nimfx\n");
  write_file ("system/usr/local/lib/environment.d/70-seat.conf", old);
  write_file ("system/run/environment.d/70-seat.conf", "GTK_IM_MODULE=nimfx\n");
  write_file ("system/run/environment.d/80-site.conf", old);
  write_file ("system/etc/environment.d/80-site.conf", "");
  run_doctor (0);
  assert_problems (0, 0);

  write_file ("system/usr/local/lib/environment.d/90-local.conf", old);
  write_file ("system/run/environment.d/95-runtime.conf", old);
  run_doctor (0);
  assert_problems (2, 0);
  g_assert_nonnull (strstr (test.text, "/usr/local/lib/environment.d/90-local.conf"));
  g_assert_nonnull (strstr (test.text, "/run/environment.d/95-runtime.conf"));
}

static void
test_autostart_of_others (void)
{
  static const gchar reminder[] = ENTRY "Exec=notify-send \"Remember to configure fcitx5\"\n";
  static const gchar editor[]   = ENTRY "Exec=nimfx-settings ibus-daemon\n";
  g_autofree gchar *own = g_strconcat (ENTRY "Exec=", test.root, "/bin/ibus-daemon -drx\n", NULL);

  set_up ("XFCE", "x11");
  write_program ("fcitx5", ":");
  write_program ("notify-send", ":");
  write_program ("nimfx-settings", ":");
  write_file ("home/.config/autostart/my-ibus.desktop", own);
  write_file ("home/.config/autostart/editor.desktop", editor);
  write_file ("config/autostart/reminder.desktop", reminder);
  write_file ("home/.config/autostart/kime.desktop", ENTRY "Exec=kime\n"); /* is not installed */
  write_file ("home/.config/autostart/off.desktop", ENTRY "Exec=fcitx5\nX-GNOME-Autostart-enabled=false\n");
  write_file ("home/.config/autostart/old.desktop.bak", ENTRY "Exec=fcitx5\n");
  write_file ("home/.config/autostart/service.desktop", ENTRY "DBusActivatable=true\n");
  write_file ("config/autostart/off.desktop", ENTRY "Exec=fcitx5\n");
  write_file ("config/autostart/org.fcitx.Fcitx5.desktop", ENTRY "Exec=fcitx5\n");
  write_file ("system/proc/1234/comm", "fcitx5\n");
  run_doctor (0);

  g_autofree gchar *expected =
    g_strconcat ("[problem] Another input method starts when you log in.\n"
                 "    ~/.config/autostart/my-ibus.desktop\n"
                 "    ", test.root, "/config/autostart/org.fcitx.Fcitx5.desktop", NULL);
  assert_result (expected);
  assert_offer ("Another input method starts when you log in.", NIMFX_DOCTOR_TURN_OFF_OTHERS,
                "Turn Off", NULL);
  assert_result ("[problem] Another input method is running.\n"
                 "    fcitx5 (process 1234)\n"
                 "    Two input methods can disturb each other. Remove the package of the other one.");
  assert_problems (2, 1);

  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[fixed] Another input method no longer starts when you log in.\n"
                 "    To undo this, rename ~/.config/autostart/my-ibus.desktop.bak to my-ibus.desktop.\n"
                 "    To undo this, delete ~/.config/autostart/org.fcitx.Fcitx5.desktop.");
  assert_file ("home/.config/autostart/my-ibus.desktop", NULL);
  assert_file ("home/.config/autostart/my-ibus.desktop.bak", own);
  assert_file ("home/.config/autostart/editor.desktop", editor);
  assert_file ("home/.config/autostart/reminder.desktop", NULL);
  assert_file ("home/.config/autostart/org.fcitx.Fcitx5.desktop", "[Desktop Entry]\nHidden=true\n");
  assert_file ("config/autostart/org.fcitx.Fcitx5.desktop", ENTRY "Exec=fcitx5\n");
  /* It cannot be known yet whether that was enough. */
  assert_result ("[login] Another input method is running.\n"
                 "    fcitx5 (process 1234)\n"
                 "    Log out and log in again.");
  assert_problems (0, 0);
  g_assert_true (test.report->needs_login);

  run_doctor (0);
  assert_no_result ("when you log in.\n    ");
  assert_problems (1, 0);

  /* Without the file of the user, that of the system would start the program. */
  set_up ("XFCE", "x11");
  write_program ("fcitx5", ":");
  write_file ("home/.config/autostart/org.fcitx.Fcitx5.desktop", ENTRY "Exec=fcitx5 -d\n");
  write_file ("config/autostart/org.fcitx.Fcitx5.desktop", ENTRY "Exec=fcitx5\n");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[fixed] Another input method no longer starts when you log in.\n"
                 "    To undo this, rename ~/.config/autostart/org.fcitx.Fcitx5.desktop.bak "
                 "to org.fcitx.Fcitx5.desktop.");
  assert_file ("home/.config/autostart/org.fcitx.Fcitx5.desktop.bak", ENTRY "Exec=fcitx5 -d\n");
  run_doctor (0);
  assert_problems (0, 0);

  /* A second try would not help. */
  set_up ("XFCE", "x11");
  write_program ("fcitx5", ":");
  write_file ("home/.config/autostart", "This is not a directory.");
  write_file ("config/autostart/org.fcitx.Fcitx5.desktop", ENTRY "Exec=fcitx5\n");
  run_doctor (0);
  assert_problems (1, 1);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_offer ("Another input method starts when you log in.", 0, NULL, NULL);
  assert_problems (1, 0);
}

static void
test_autostart_priority (void)
{
  const gchar *entry = ENTRY "Exec=fcitx5\n";

  set_up ("XFCE", "x11");
  write_program ("fcitx5", ":");
  write_file ("config/autostart/disabled.desktop", "[Desktop Entry]\nHidden=true\n");
  write_file ("config/autostart/editor.desktop", ENTRY "Exec=editor\n");
  write_program ("editor", ":");
  write_file ("system/etc/xdg/autostart/disabled.desktop", entry);
  write_file ("system/etc/xdg/autostart/editor.desktop", entry);
  run_doctor (0);
  assert_problems (0, 0);

  write_file ("config/autostart/active.desktop", entry);
  write_file ("system/etc/xdg/autostart/active.desktop", entry);
  run_doctor (0);
  g_autofree gchar *expected =
    g_strconcat ("[problem] Another input method starts when you log in.\n"
                 "    ", test.root, "/config/autostart/active.desktop", NULL);
  assert_result (expected);

  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[fixed] Another input method no longer starts when you log in.\n"
                 "    To undo this, delete ~/.config/autostart/active.desktop.");
  assert_file ("home/.config/autostart/active.desktop", "[Desktop Entry]\nHidden=true\n");
  assert_file ("home/.config/autostart/disabled.desktop", NULL);
  assert_file ("home/.config/autostart/editor.desktop", NULL);
  run_doctor (0);
  assert_problems (0, 0);
}

static void
test_autostart_without_directory_listing (void)
{
  g_autofree gchar *dir = get_path ("home/.config/autostart");
  const gchar *custom = ENTRY "Exec=editor\n";

  set_up ("XFCE", "x11");
  write_program ("editor", ":");
  write_program ("fcitx5", ":");
  write_file ("home/.config/autostart/editor.desktop", custom);
  write_file ("config/autostart/editor.desktop", ENTRY "Exec=fcitx5\n");

  /* Files can be opened by name even when the directory cannot be listed. */
  g_assert_cmpint (g_chmod (dir, 0300), ==, 0);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  g_assert_cmpint (g_chmod (dir, 0700), ==, 0);
  assert_file ("home/.config/autostart/editor.desktop", custom);
  assert_no_result ("Another input method");
}

static void
test_autostart_commands (void)
{
  static const struct {
    const gchar *command;
    gboolean     starts;
  } cases[] = {
    { "env LANG=C ibus start", TRUE },
    { "env -i fcitx5", TRUE },
    { "env -u WAYLAND_DISPLAY fcitx5 -d", TRUE },
    { "env -iu WAYLAND_DISPLAY fcitx5 -d", TRUE },
    { "env -C / -- fcitx5 -d", TRUE },
    { "env -iC / fcitx5 -d", TRUE },
    { "env -ia name fcitx5 -d", TRUE },
    { "env -S \"LANG=C ibus\" start", TRUE },
    { "env -iS \"LANG=C ibus\" start", TRUE },
    { "sh -c \"sleep 3; fcitx5 -d\"", TRUE },
    { "sh -c -- \"fcitx5 -d\"", TRUE },
    { "sh -l -c \"fcitx5 -d\"", TRUE },
    { "sh -c \"sleep 3 # wait\\nfcitx5 -d\"", TRUE },
    { "sh -c \"# start input method\\nfcitx5 -d\"", TRUE },
    { "sh -c \"echo 'example; fcitx5; example'\"", FALSE },
    { "sh -c \"echo ok # foo; fcitx5 -d\"", FALSE },
    { "sh -c \"echo ok\" fcitx5", FALSE },
    { "env -u fcitx5 ibus version", FALSE },
    { "env -iu fcitx5 ibus version", FALSE },
    { "ibus version", FALSE }
  };

  set_up ("XFCE", "x11");
  write_program ("env", ":");
  write_program ("ibus", ":");
  write_program ("sh", ":");
  write_program ("fcitx5", ":");

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    g_autofree gchar *path  = g_strdup_printf ("home/.config/autostart/%u.desktop", i);
    g_autofree gchar *entry = g_strconcat (ENTRY "Exec=", cases[i].command, "\n", NULL);
    write_file (path, entry);
  }

  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    g_autofree gchar *path  = g_strdup_printf ("home/.config/autostart/%u.desktop", i);
    g_autofree gchar *entry = g_strconcat (ENTRY "Exec=", cases[i].command, "\n", NULL);
    assert_file (path, cases[i].starts ? NULL : entry);
  }
  assert_problems (0, 0);
}

/* A full disk must not leave the file of the user under another name. */
static void
test_autostart_of_others_fails (void)
{
  static const gchar *const own = ENTRY "Exec=fcitx5 -d\n";
  struct rlimit             old_limit;
  struct rlimit             limit;

  set_up ("XFCE", "x11");
  write_program ("fcitx5", ":");
  write_file ("home/.config/autostart/org.fcitx.Fcitx5.desktop", own);
  write_file ("config/autostart/org.fcitx.Fcitx5.desktop", ENTRY "Exec=fcitx5\n");

  g_assert_cmpint (getrlimit (RLIMIT_FSIZE, &old_limit), ==, 0);
  limit = (struct rlimit) { .rlim_cur = 0, .rlim_max = old_limit.rlim_max };
  signal (SIGXFSZ, SIG_IGN);
  g_assert_cmpint (setrlimit (RLIMIT_FSIZE, &limit), ==, 0);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  g_assert_cmpint (setrlimit (RLIMIT_FSIZE, &old_limit), ==, 0);

  assert_offer ("Another input method starts when you log in.", 0, NULL, NULL);
  assert_file ("home/.config/autostart/org.fcitx.Fcitx5.desktop", own);
  assert_file ("home/.config/autostart/org.fcitx.Fcitx5.desktop.bak", NULL);
}

/* GLib reads XDG_CURRENT_DESKTOP only once, so this needs its own process. */
static void
test_autostart_of_other_desktop (void)
{
  if (!g_test_subprocess ())
  {
    g_autofree gchar *programs = g_strdup (g_getenv ("PATH"));

    g_setenv ("PATH", test.old_path, TRUE);
    g_test_trap_subprocess (NULL, 0, 0);
    g_setenv ("PATH", programs, TRUE);
    g_test_trap_assert_passed ();
    return;
  }

  set_up ("XFCE", "x11");
  write_program ("fcitx5", ":");
  write_file ("home/.config/autostart/fcitx5.desktop", ENTRY "Exec=fcitx5\nOnlyShowIn=KDE;\n");
  run_doctor (0);
  assert_problems (0, 0);
  write_file ("home/.config/autostart/fcitx5.desktop", ENTRY "Exec=fcitx5\nOnlyShowIn=XFCE;\n");
  run_doctor (0);
  assert_problems (1, 1);
}

static void
test_other_programs (void)
{
  set_up ("XFCE", "x11");
  write_file ("system/proc/1234/comm", "ibus-daemon\n");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[problem] Another input method is running.\n"
                 "    ibus-daemon (process 1234)\n"
                 "    Two input methods can disturb each other. Remove the package of the other one.");
  assert_problems (1, 0);

  /* The old session can have started it. */
  nimfx_login_deselect (test.system_root);
  g_unsetenv ("GTK_IM_MODULE");
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_result ("[fixed] New sessions select Nimfx.");
  assert_result ("[login] Another input method is running.\n"
                 "    ibus-daemon (process 1234)\n"
                 "    Log out and log in again.");

  /* GNOME needs it. */
  set_up ("GNOME", "x11");
  write_file ("system/proc/1234/comm", "ibus-daemon\n");
  run_doctor (0);
  assert_problems (0, 0);
  write_file ("system/proc/1235/comm", "fcitx5\n");
  run_doctor (0);
  assert_problems (1, 0);
}

/* A click on one button must not change anything else. */
static void
test_one_change (void)
{
#ifdef HAVE_IBUS
  g_autoptr(GSettings) settings = g_settings_new ("org.gnome.desktop.input-sources");
  g_autoptr(GVariant)  wanted   = g_variant_ref_sink (g_variant_new_parsed ("[('ibus', 'nimfx')]"));

  set_up ("GNOME", "wayland");
#else
  set_up ("XFCE", "x11");
#endif
  stop_server ();
  write_program ("nimfx", ": > \"$HOME/started\"");
  write_program ("fcitx5", ":");
  nimfx_login_deselect (test.system_root);
  g_unsetenv ("GTK_IM_MODULE");
  write_file ("home/.config/autostart/nimfx-autostart.desktop", ENTRY "Exec=nimfx\nHidden=true\n");
  write_file ("home/.config/autostart/fcitx5.desktop", ENTRY "Exec=fcitx5\n");
  run_doctor (0);
#ifdef HAVE_IBUS
  assert_problems (5, 5);

  run_doctor (NIMFX_DOCTOR_SELECT_IN_DESKTOP);
  g_autoptr(GVariant) sources = g_settings_get_value (settings, "sources");
  g_assert_true (g_variant_equal (sources, wanted));
#endif
  assert_problems (4, 4);

  run_doctor (NIMFX_DOCTOR_TURN_OFF_OTHERS);
  assert_problems (3, 3);
  assert_file ("home/.config/autostart/fcitx5.desktop", NULL);

  run_doctor (NIMFX_DOCTOR_START_AT_LOGIN);
  assert_problems (2, 2);
  assert_file ("home/.config/autostart/nimfx-autostart.desktop", NULL);

  g_assert_false (nimfx_login_is_selected (test.system_root));
  run_doctor (NIMFX_DOCTOR_SELECT_FOR_LOGIN);
  assert_problems (1, 1);
  g_assert_true (nimfx_login_is_selected (test.system_root));

  assert_file ("home/started", NULL);
  run_doctor (NIMFX_DOCTOR_START_SERVER);
  assert_file ("home/started", "");
  assert_result ("[problem] Nimfx does not start.\n"
                 "    This command shows the reason:\n"
                 "    nimfx --no-daemon");
}

static void
test_languages (void)
{
  g_autofree gchar *helper = get_path ("bin/mozc_emacs_helper");
  g_autofree gchar *schema = get_path ("system/usr/share/rime-data/luna_pinyin.schema.yaml");

  set_up ("XFCE", "x11");
  g_unlink (helper);
  g_unlink (schema);
  run_doctor (0);
  assert_result ("[note] Japanese input needs the program mozc_emacs_helper.\n"
                 "    On Arch Linux, install emacs-mozc from the AUR.");
  assert_result ("[note] Chinese input needs a Rime schema.\n"
                 "    On Debian, install librime-data and rime-data-luna-pinyin. "
                 "On Fedora, install brise. On openSUSE, install rime-schema-default.");
  assert_problems (0, 0);

  write_file ("home/.config/nimfx/rime/my.schema.yaml", "");
  run_doctor (0);
  assert_no_result ("Chinese");
}

static void
assert_shortcut_note (void)
{
  const gchar *title  = "Some shortcuts have more than one action.";
  const gchar *keys[] = { "Shift+Space", "Hangul", "F8", "F9", "F10", "Super+J" };
  const gchar *advice = NULL;

  assert_problems (0, 0);
  assert_offer (title, 0, NULL, NULL);
  for (guint i = 0; i < test.report->results->len; i++)
  {
    const NimfxDoctorResult *result = test.report->results->pdata[i];

    if (result->state == NIMFX_DOCTOR_NOTE)
    {
      g_assert_null (advice);
      g_assert_cmpstr (result->title, ==, title);
      g_assert_nonnull (result->advice);
      advice = result->advice;
    }
  }

  g_assert_nonnull (advice);
  g_assert_nonnull (strstr (advice, "Shift+Space · Last two languages (priority) · "
                                    "Japanese → System · Korean ↔ System"));
  g_assert_nonnull (strstr (advice, "Hangul · Last two languages · Korean ↔ System "
                                    "(Language shortcut takes priority)"));
  g_assert_nonnull (strstr (advice, "F8 · Last two languages (priority) · Next language"));
  g_assert_nonnull (strstr (advice, "F9 · Japanese · Korean"));
  g_assert_nonnull (strstr (advice, "F10 · Next language · Japanese (Language shortcut takes priority)"));
  g_assert_nonnull (strstr (advice, "Super+J · Korean → System (Language shortcut takes priority) "
                                    "· Hanja conversion"));
  g_assert_null (strstr (advice, "F6"));
  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
  {
    const gchar *found = strstr (advice, keys[i]);

    g_assert_nonnull (found);
    g_assert_null (strstr (found + strlen (keys[i]), keys[i]));
  }
}

static void
test_shortcut_conflicts (void)
{
  g_autoptr(GSettings) general  = g_settings_new ("org.nimfx");
  g_autoptr(GSettings) korean   = g_settings_new ("org.nimfx.engines.nimfx-libhangul");
  g_autoptr(GSettings) japanese = g_settings_new ("org.nimfx.engines.nimfx-mozc");
  const struct {
    GSettings   *settings;
    const gchar *key;
    const gchar *values[4];
  } bindings[] = {
    { general,  "hotkeys",           { "<Shift> space", "F8", "Hangul", NULL } },
    { general,  "hotkeys-next",      { "<Mod2> F8", "F10", NULL } },
    { korean,   "shortcuts-to-lang", { "<Shift> space", "F9", "Hangul", NULL } },
    { korean,   "shortcuts-to-sys",  { "<Shift> space", "<Mod4> j", "Hangul", NULL } },
    { korean,   "hanja-keys",        { "<Super> j", "F6", NULL } },
    { japanese, "shortcuts-to-lang", { "F9", "F10", NULL } },
    { japanese, "shortcuts-to-sys",  { "F6", "<Shift> <Lock> space", NULL } },
  };

  set_up ("XFCE", "x11");
  for (guint i = 0; i < G_N_ELEMENTS (bindings); i++)
    g_assert_true (g_settings_set_strv (bindings[i].settings, bindings[i].key, bindings[i].values));

  run_doctor (0);
  assert_shortcut_note ();
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  assert_shortcut_note ();

  for (guint i = 0; i < G_N_ELEMENTS (bindings); i++)
  {
    g_auto(GStrv) saved = g_settings_get_strv (bindings[i].settings, bindings[i].key);

    g_assert_cmpstrv (saved, bindings[i].values);
    g_settings_reset (bindings[i].settings, bindings[i].key);
  }
}

static void
test_hanja_shortcuts (void)
{
  g_autoptr(GSettings) general = g_settings_new ("org.nimfx");
  g_autoptr(GSettings) korean = g_settings_new ("org.nimfx.engines.nimfx-libhangul");
  g_autoptr(GSettings) japanese = g_settings_new ("org.nimfx.engines.nimfx-mozc");
  const gchar *key[] = { "F9", NULL };

  set_up ("XFCE", "x11");
  g_settings_set_strv (korean, "hanja-keys", key);
  g_settings_set_strv (korean, "shortcuts-to-lang", key);
  g_settings_set_strv (japanese, "shortcuts-to-sys", key);
  run_doctor (0);
  g_assert_nonnull (strstr (test.text, "F9 · Japanese → System · Korean"));
  assert_no_result ("Hanja conversion");
  assert_no_result ("takes priority");

  g_settings_reset (japanese, "shortcuts-to-sys");
  g_settings_set_strv (general, "hotkeys-next", key);
  run_doctor (0);
  g_assert_nonnull (strstr (test.text, "Next language · Korean (Language shortcut takes priority)"));
  g_assert_nonnull (strstr (test.text, "Hanja conversion (Next language takes priority in Korean)"));
  g_settings_reset (general, "hotkeys-next");
  g_settings_reset (korean, "shortcuts-to-lang");
  g_settings_reset (korean, "hanja-keys");
}

static void
test_compatible_shortcuts (void)
{
  g_autoptr(GSettings) system   = g_settings_new ("org.nimfx.engines.nimfx-system-keyboard");
  g_autoptr(GSettings) korean   = g_settings_new ("org.nimfx.engines.nimfx-libhangul");
  g_autoptr(GSettings) japanese = g_settings_new ("org.nimfx.engines.nimfx-mozc");
  g_autoptr(GSettings) chinese  = g_settings_new ("org.nimfx.engines.nimfx-rime");
  const gchar *to_korean[] = { "Hangul", "Hangul", NULL };
  const gchar *to_system[] = { "Hangul", "F7", NULL };
  const gchar *shared[]    = { "F7", NULL };
  const gchar *inactive[]  = { "<Shift> space", "Hangul", NULL };

  set_up ("XFCE", "x11");
  g_assert_true (g_settings_set_strv (korean, "shortcuts-to-lang", to_korean));
  g_assert_true (g_settings_set_strv (korean, "shortcuts-to-sys", to_system));
  g_assert_true (g_settings_set_strv (japanese, "shortcuts-to-sys", shared));
  g_assert_true (g_settings_set_strv (system, "shortcuts-to-lang", shared));
  g_assert_true (g_settings_set_boolean (chinese, "active-engine", FALSE));
  g_assert_true (g_settings_set_strv (chinese, "shortcuts-to-lang", inactive));
  run_doctor (0);
  assert_no_result ("[note]");
  assert_problems (0, 0);

  /* With no other language enabled, a key that selects the system keyboard cannot fire. */
  g_assert_true (g_settings_set_boolean (korean, "active-engine", FALSE));
  g_assert_true (g_settings_set_boolean (japanese, "active-engine", FALSE));
  g_assert_true (g_settings_set_strv (system, "shortcuts-to-lang", inactive));
  run_doctor (0);
  assert_no_result ("[note]");
  g_settings_reset (system, "shortcuts-to-lang");
  g_settings_reset (korean, "active-engine");
  g_settings_reset (japanese, "active-engine");
  g_settings_reset (korean, "shortcuts-to-lang");
  g_settings_reset (korean, "shortcuts-to-sys");
  g_settings_reset (japanese, "shortcuts-to-sys");
  g_settings_reset (chinese, "shortcuts-to-lang");
  g_settings_reset (chinese, "active-engine");
}

static void
test_rime_defaults (void)
{
  g_autofree gchar *defaults = get_path ("system/usr/share/rime-data/default.yaml");

  set_up ("XFCE", "x11");
  g_assert_cmpint (g_unlink (defaults), ==, 0);
  g_assert_cmpint (g_mkdir (defaults, 0700), ==, 0);
  write_file ("home/.config/nimfx/rime/default.custom.yaml", "patch: {}\n");
  run_doctor (0);
  assert_result ("[note] Chinese input needs the Rime configuration file default.yaml.\n"
                 "    On Debian, install librime-data and rime-data-luna-pinyin. "
                 "On Fedora, install brise. On openSUSE, install rime-schema-default.");
  assert_problems (0, 0);

  g_autoptr(GSettings) settings = g_settings_new ("org.nimfx.engines.nimfx-rime");
  g_assert_true (g_settings_set_boolean (settings, "active-engine", FALSE));
  run_doctor (0);
  assert_no_result ("Chinese");
  g_settings_reset (settings, "active-engine");

  write_file ("home/.config/nimfx/rime/default.yaml", "schema_list:\n  - schema: luna_pinyin\n");
  run_doctor (0);
  assert_no_result ("Chinese");

  set_up ("XFCE", "x11");
  g_assert_cmpint (g_unlink (defaults), ==, 0);
  write_file ("home/.config/nimfx/rime/build/default.yaml", "schema_list:\n  - schema: luna_pinyin\n");
  run_doctor (0);
  assert_no_result ("Chinese");
}

static void
test_summary (void)
{
  set_up ("KDE", "wayland");
  stop_server ();
  run_doctor (0);
  g_assert_true (g_str_has_suffix (test.text,
                                   "\n2 problems\nThis command solves them:\n    nimfx-doctor --fix\n"));

  write_file ("home/.profile", "fcitx5 &\n");
  run_doctor (0);
  g_assert_true (g_str_has_suffix (test.text,
                                   "\n3 problems\nThis command solves 2 of them:\n    nimfx-doctor --fix\n"));
}

static void
test_server_long_socket_path (void)
{
  if (g_test_subprocess ())
  {
    g_autofree gchar *long_dir = g_strdup_printf ("/tmp/nimfx-long-%0105d", 0);
    g_autofree gchar *version  = NULL;
    gint              fd_before;
    gint              fd_after;

    g_setenv ("XDG_RUNTIME_DIR", long_dir, TRUE);
    fd_before = open ("/dev/null", O_RDONLY | O_CLOEXEC);
    g_assert_cmpint (fd_before, >=, 0);
    close (fd_before);

    errno = EAGAIN;
    g_assert_cmpint (nimfx_doctor_ask_server (&version), ==, NIMFX_DOCTOR_SERVER_IS_GONE);
    g_assert_null (version);

    fd_after = open ("/dev/null", O_RDONLY | O_CLOEXEC);
    g_assert_cmpint (fd_after, ==, fd_before);
    close (fd_after);
    return;
  }

  g_autofree gchar *programs = g_strdup (g_getenv ("PATH"));
  g_setenv ("PATH", test.old_path, TRUE);
  g_test_trap_subprocess (NULL, 0, 0);
  g_setenv ("PATH", programs, TRUE);
  g_test_trap_assert_passed ();
}

static gpointer
start_server_when_failed (G_GNUC_UNUSED gpointer data)
{
  g_autofree gchar *failed = get_path ("home/failed");
  g_autofree gchar *ready  = get_path ("home/ready");

  while (!g_file_test (failed, G_FILE_TEST_EXISTS))
    g_usleep (1000);
  start_server (ANSWER, PACKAGE_VERSION);
  g_file_set_contents (ready, "", 0, NULL);
  return NULL;
}

static void
test_server_nonzero_exit_skips_wait (void)
{
  g_autofree gchar *failed  = get_path ("home/failed");
  g_autofree gchar *ready   = get_path ("home/ready");
  g_autofree gchar *command = NULL;
  GThread          *starter;
  gint64            start;

  set_up ("XFCE", "x11");
  stop_server ();
  command = g_strdup_printf (
    ": > '%s'\n"
    "while [ ! -e '%s' ]; do :; done\n"
    "exit 1", failed, ready);
  write_program ("nimfx", command);
  starter = g_thread_new ("starter", start_server_when_failed, NULL);
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  g_thread_join (starter);
  assert_result ("[problem] Nimfx does not start.\n"
                 "    This command shows the reason:\n"
                 "    nimfx --no-daemon");
  assert_problems (1, 0);

  /* Plain exit 1 without a socket must not wait for START_TIMEOUT (5s). */
  stop_server ();
  write_program ("nimfx", "exit 1");
  start = g_get_monotonic_time ();
  run_doctor (NIMFX_DOCTOR_ALL_CHANGES);
  g_assert_cmpint (g_get_monotonic_time () - start, <, 2 * G_TIME_SPAN_SECOND);
  assert_result ("[problem] Nimfx does not start.\n"
                 "    This command shows the reason:\n"
                 "    nimfx --no-daemon");
}

static void
test_text_console (void)
{
  set_up ("", "tty");
  g_unsetenv ("DISPLAY");
  g_unsetenv ("GTK_IM_MODULE");
  stop_server ();
  run_doctor (0);
  g_assert_cmpstr (test.text, ==,
                   "Nimfx " PACKAGE_VERSION "\n\n"
                   "[note] This terminal does not belong to a desktop session.\n"
                   "    To check the session too, run nimfx-doctor in a terminal window.\n"
                   "[ok] New sessions select Nimfx.\n"
                   "[ok] Nimfx starts when you log in.\n"
                   "\n"
                   "Nimfx is ready.\n");
}

static void
compile_schemas (const gchar *dir)
{
  const gchar      *argv[] = { "glib-compile-schemas", dir, NULL };
  gint              status = 0;
  g_autoptr(GError) error  = NULL;

  g_spawn_sync (NULL, (gchar **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                &status, &error);
  g_assert_no_error (error);
  g_spawn_check_wait_status (status, &error);
  g_assert_no_error (error);
}

int
main (int argc, char **argv)
{
  static const gchar *const dirs[][2] = {
    { "HOME", "home" }, { "XDG_CONFIG_HOME", "home/.config" }, { "XDG_RUNTIME_DIR", "runtime" },
    { "XDG_DATA_DIRS", "data" }, { "GSETTINGS_SCHEMA_DIR", "schemas" }
  };
  gint status;

  g_test_init (&argc, &argv, NULL);

  test.root        = g_dir_make_tmp ("nimfx-doctor-test-XXXXXX", NULL);
  test.system_root = get_path ("system");

  write_file ("schemas/test.gschema.xml",
              "<schemalist>"
              "<schema id='org.gnome.desktop.input-sources' path='/gnome/'>"
              "<key name='sources' type='a(ss)'><default>[]</default></key></schema>"
              "<schema id='org.cinnamon.desktop.input-sources' path='/cinnamon/'>"
              "<key name='sources' type='a(ss)'><default>[]</default></key></schema>"
              "<schema id='org.nimfx' path='/org/nimfx/'>"
              "<key name='hotkeys' type='as'><default>['&lt;Shift&gt; space']</default></key>"
              "<key name='hotkeys-next' type='as'><default>['F8']</default></key></schema>"
              "<schema id='org.nimfx.engines.nimfx-system-keyboard' path='/system/'>"
              "<key name='shortcuts-to-lang' type='as'><default>[]</default></key></schema>"
              ENGINE ("nimfx-libhangul", "Korean")
              ENGINE ("nimfx-mozc", "Japanese")
              ENGINE ("nimfx-rime", "Chinese")
              "</schemalist>");

  for (guint i = 0; i < G_N_ELEMENTS (dirs); i++)
  {
    g_autofree gchar *path = get_path (dirs[i][1]);

    g_setenv (dirs[i][0], path, TRUE);
  }

  g_autofree gchar *schemas  = get_path ("schemas");
  g_autofree gchar *programs = get_path ("bin");

  g_autofree gchar *config_dirs =
    g_strconcat (test.root, "/config", G_SEARCHPATH_SEPARATOR_S, test.root, "/system/etc/xdg", NULL);

  g_setenv ("XDG_CONFIG_DIRS", config_dirs, TRUE);
  compile_schemas (schemas);
  g_setenv ("GSETTINGS_BACKEND", "memory", TRUE);
  test.old_path = g_strdup (g_getenv ("PATH"));
  g_setenv ("PATH", programs, TRUE);

  g_test_add_func ("/doctor/ready", test_ready);
  g_test_add_func ("/doctor/server/not_running", test_server_not_running);
  g_test_add_func ("/doctor/server/long_socket_path", test_server_long_socket_path);
  g_test_add_func ("/doctor/server/nonzero_exit_skips_wait", test_server_nonzero_exit_skips_wait);
  g_test_add_func ("/doctor/server/is_started", test_server_is_started);
  g_test_add_func ("/doctor/server/silent", test_server_silent);
  g_test_add_func ("/doctor/server/full", test_server_full);
  g_test_add_func ("/doctor/server/outdated", test_server_outdated);
  g_test_add_func ("/doctor/selection/none", test_not_selected);
  g_test_add_func ("/doctor/selection/wayland_module", test_wayland_module);
  g_test_add_func ("/doctor/selection/fails", test_cannot_select);
  g_test_add_func ("/doctor/selection/im_config", test_im_config);
  g_test_add_func ("/doctor/selection/im_config_next_login", test_im_config_next_login);
  g_test_add_func ("/doctor/start/autostart", test_autostart);
  g_test_add_func ("/doctor/start/backup_names", test_backup_names);
  g_test_add_func ("/doctor/start/compositor", test_compositor);
  g_test_add_func ("/doctor/desktop/input_sources", test_input_sources);
  g_test_add_func ("/doctor/desktop/kwin", test_kwin);
  g_test_add_func ("/doctor/others/files", test_files);
  g_test_add_func ("/doctor/others/environment_priority", test_environment_priority);
  g_test_add_func ("/doctor/others/autostart", test_autostart_of_others);
  g_test_add_func ("/doctor/others/autostart_priority", test_autostart_priority);
  g_test_add_func ("/doctor/others/autostart_without_listing", test_autostart_without_directory_listing);
  g_test_add_func ("/doctor/others/commands", test_autostart_commands);
  g_test_add_func ("/doctor/others/full_disk", test_autostart_of_others_fails);
  g_test_add_func ("/doctor/others/autostart_of_other_desktop", test_autostart_of_other_desktop);
  g_test_add_func ("/doctor/others/programs", test_other_programs);
  g_test_add_func ("/doctor/languages", test_languages);
  g_test_add_func ("/doctor/shortcuts/conflicts", test_shortcut_conflicts);
  g_test_add_func ("/doctor/shortcuts/hanja", test_hanja_shortcuts);
  g_test_add_func ("/doctor/shortcuts/compatible", test_compatible_shortcuts);
  g_test_add_func ("/doctor/rime_defaults", test_rime_defaults);
  g_test_add_func ("/doctor/one_change", test_one_change);
  g_test_add_func ("/doctor/summary", test_summary);
  g_test_add_func ("/doctor/text_console", test_text_console);

  status = g_test_run ();

  stop_server ();
  remove_all (test.root);
  g_clear_pointer (&test.report, nimfx_doctor_report_free);
  g_free (test.text);
  g_free (test.old_path);
  g_free (test.system_root);
  g_free (test.root);

  return status;
}

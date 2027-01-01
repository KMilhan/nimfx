/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-doctor-checks.c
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
#include "nimfx-utils.h"
#include <errno.h>
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#ifdef HAVE_IBUS
#include <ibus.h>
#endif

#define AUTOSTART_FILE   "nimfx-autostart.desktop"
#define KWIN_FILE        "nimfx-kwin.desktop"
#define LOAD_ENVIRONMENT NIMFX_EXPORT_ENVIRONMENT

#define ANSWER_TIMEOUT   (2 * G_TIME_SPAN_SECOND)
#define START_TIMEOUT    (5 * G_TIME_SPAN_SECOND)
/* A program that needs input can have started the server a moment ago. Nimfx Settings
 * itself can be this program. */
#define APPEAR_TIMEOUT   G_TIME_SPAN_SECOND

/* Not all programs load the input modules of Nimfx. The others get their input from
 * the desktop. */
typedef enum
{
  DESKTOP_IBUS,      /* The desktop passes the input to IBus. */
  DESKTOP_KWIN,      /* KWin passes the input to a server that it starts itself. */
  DESKTOP_COMPOSITOR /* The server connects to it. It ignores the autostart directory. */
} DesktopKind;

typedef struct
{
  const gchar *id;       /* In XDG_CURRENT_DESKTOP */
  const gchar *variable; /* Shows a compositor that does not set XDG_CURRENT_DESKTOP */
  const gchar *name;
  DesktopKind  kind;
  const gchar *where;    /* DESKTOP_IBUS: the schema that has the input sources,
                          * DESKTOP_COMPOSITOR: the configuration file */
  const gchar *lines;    /* What starts the server in the configuration file */
} Desktop;

/* If a compositor is here twice, the entry counts whose file exists. */
static const Desktop desktops[] = {
  { "GNOME",      NULL, "GNOME",      DESKTOP_IBUS, "org.gnome.desktop.input-sources",    NULL },
  { "X-Cinnamon", NULL, "Cinnamon",   DESKTOP_IBUS, "org.cinnamon.desktop.input-sources", NULL },
  { "KDE",        NULL, "KDE Plasma", DESKTOP_KWIN, NULL, NULL },
  { "sway", "SWAYSOCK", "sway", DESKTOP_COMPOSITOR, "sway/config", "exec nimfx" },
  { "labwc", "LABWC_PID", "labwc", DESKTOP_COMPOSITOR, "labwc/autostart", "nimfx &" },
  { "Hyprland", "HYPRLAND_INSTANCE_SIGNATURE", "Hyprland", DESKTOP_COMPOSITOR,
    "hypr/hyprland.lua", "hl.on(\"hyprland.start\", function () hl.exec_cmd(\"nimfx\") end)" },
  { "Hyprland", "HYPRLAND_INSTANCE_SIGNATURE", "Hyprland", DESKTOP_COMPOSITOR,
    "hypr/hyprland.conf", "exec-once = nimfx" },
  { "Wayfire", "WAYFIRE_SOCKET", "Wayfire", DESKTOP_COMPOSITOR,
    "wayfire.ini", "[autostart]\nnimfx = nimfx" }
};

/* Budgie on X11 says that it is GNOME too, but it does not need IBus. */
#define BUDGIE "Budgie"

static const gchar *const other_input_methods[] = {
  "fcitx", "ibus", "nimf", "kime", "uim", "scim", NULL
};
static const gchar *const other_programs[] = {
  "fcitx", "fcitx5", "fcitx-autostart", "ibus-daemon", "nimf", "kime", "uim-xim", "scim", NULL
};
/* GNOME sets QT_IM_MODULES, which is a different variable. */
static const gchar *const selecting_variables[] = {
  "GTK_IM_MODULE", "QT_IM_MODULE", "XMODIFIERS", "INPUT_METHOD", NULL
};

typedef struct
{
  NimfxDoctorReport *report;
  NimfxDoctorChanges changes;      /* What this run may do */
  const gchar       *system_root;
  const Desktop     *desktop;      /* NULL if it needs no extra step */
  gboolean           is_wayland;
  gboolean           is_graphical; /* FALSE in a text console and over ssh */
  gboolean           has_server;
  gboolean           has_started_server; /* This run has. */
} Session;

static void
result_free (NimfxDoctorResult *result)
{
  g_free (result->title);
  g_free (result->advice);
  g_free (result->file);
  g_free (result);
}

static NimfxDoctorResult *
add_result (Session         *session,
            NimfxDoctorState state,
            const gchar     *title,
            const gchar     *advice)
{
  NimfxDoctorResult *result = g_new0 (NimfxDoctorResult, 1);

  result->state  = state;
  result->title  = g_strdup (title);
  result->advice = g_strdup (advice);
  g_ptr_array_add (session->report->results, result);

  if (state == NIMFX_DOCTOR_PROBLEM)
    session->report->n_problems++;
  if (state == NIMFX_DOCTOR_LOGIN)
    session->report->needs_login = TRUE;

  return result;
}

static gboolean
may_change (const Session     *session,
            NimfxDoctorChanges change)
{
  return (session->changes & change) != 0;
}

/* A problem that nimfx_doctor_run () can solve */
static void
add_fixable (Session           *session,
             NimfxDoctorChanges change,
             const gchar       *action,
             const gchar       *title,
             const gchar       *advice)
{
  NimfxDoctorResult *result = add_result (session, NIMFX_DOCTOR_PROBLEM, title, advice);

  /* If this run has already tried, another try does not help. */
  if (may_change (session, change))
    return;

  result->change = change;
  result->action = action;
  session->report->n_fixable++;
}

static gchar *
shorten_path (const gchar *path)
{
  const gchar *home = g_get_home_dir ();

  if (g_str_has_prefix (path, home) && path[strlen (home)] == G_DIR_SEPARATOR)
    return g_strconcat ("~", path + strlen (home), NULL);

  return g_strdup (path);
}

static gboolean
file_contains (const gchar *path,
               const gchar *text)
{
  g_autofree gchar *contents = NULL;

  return g_file_get_contents (path, &contents, NULL, NULL) && strstr (contents, text) != NULL;
}

/* Returns NULL if the schema is not installed. */
static GSettings *
open_settings (const gchar *schema_id)
{
  GSettingsSchemaSource     *source = g_settings_schema_source_get_default ();
  g_autoptr(GSettingsSchema) schema =
    source != NULL ? g_settings_schema_source_lookup (source, schema_id, TRUE) : NULL;

  return schema != NULL ? g_settings_new_full (schema, NULL, NULL) : NULL;
}

/* The desktop session */

static const Desktop *
find_desktop (void)
{
  const gchar   *current = g_getenv ("XDG_CURRENT_DESKTOP");
  g_auto(GStrv)  ids     = g_strsplit (current ? current : "", ":", -1);
  const Desktop *found   = NULL;

  if (g_strv_contains ((const gchar *const *) ids, BUDGIE))
    return NULL;

  for (guint i = 0; i < G_N_ELEMENTS (desktops); i++)
  {
    const Desktop    *desktop = &desktops[i];
    g_autofree gchar *config  = NULL;
    gboolean          is_this = desktop->variable != NULL && g_getenv (desktop->variable) != NULL;

    for (guint j = 0; ids[j] != NULL && !is_this; j++)
      is_this = g_ascii_strcasecmp (ids[j], desktop->id) == 0;

    if (!is_this)
      continue;

    if (desktop->kind != DESKTOP_COMPOSITOR)
      return desktop;

    config = g_build_filename (g_get_user_config_dir (), desktop->where, NULL);
    if (g_file_test (config, G_FILE_TEST_EXISTS))
      return desktop;
    if (found == NULL)
      found = desktop;
  }

  return found;
}

static gchar *
describe_session (const Session *session)
{
  const gchar *name = g_getenv ("XDG_CURRENT_DESKTOP");

  if (!session->is_graphical)
    return g_strdup ("Nimfx " PACKAGE_VERSION);

  if (session->desktop != NULL)
    name = session->desktop->name;
  if (name == NULL || *name == '\0')
    name = _("unknown desktop");

  /* Translators: for example "Nimfx 1.4.19, GNOME on Wayland" */
  return g_strdup_printf (_("Nimfx %s, %s on %s"), PACKAGE_VERSION, name,
                          session->is_wayland ? "Wayland" : "X11");
}

/* The server */

typedef NimfxDoctorServerState ServerState;
#define SERVER_IS_GONE   NIMFX_DOCTOR_SERVER_IS_GONE
#define SERVER_IS_SILENT NIMFX_DOCTOR_SERVER_IS_SILENT
#define SERVER_ANSWERS   NIMFX_DOCTOR_SERVER_ANSWERS

/* A server from before the greeting closes the connection. Its version stays NULL. */
NimfxDoctorServerState
nimfx_doctor_ask_server (gchar **version)
{
  g_autofree gchar  *path    = nimfx_get_socket_path ();
  struct sockaddr_un address = { .sun_family = AF_UNIX };
  gint64             end     = g_get_monotonic_time () + ANSWER_TIMEOUT;
  gint               fd      = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

  if (fd < 0)
    return SERVER_IS_GONE;

  if (g_strlcpy (address.sun_path, path, sizeof address.sun_path) >= sizeof address.sun_path)
  {
    close (fd);
    return SERVER_IS_GONE;
  }

  if (connect (fd, (struct sockaddr *) &address, sizeof address) != 0)
  {
    /* EAGAIN means that a server is there, but takes no more connections. */
    ServerState state = errno == EAGAIN ? SERVER_IS_SILENT : SERVER_IS_GONE;

    close (fd);
    return state;
  }

  g_autoptr(NimfxChannel) channel = nimfx_channel_new (fd);
  GByteArray             *hello   = nimfx_message_new (NIMFX_MESSAGE_HELLO, 0,
                                                       NIMFX_PROTOCOL_MAGIC);

  nimfx_put_uint16 (hello, NIMFX_PROTOCOL_MIN_VERSION);
  nimfx_put_uint16 (hello, NIMFX_PROTOCOL_MAX_VERSION);
  nimfx_channel_send (channel, hello);

  for (;;)
  {
    struct pollfd           poll_fd = { .fd = fd, .events = POLLIN };
    gint64                  left    = end - g_get_monotonic_time ();
    g_autoptr(NimfxMessage) message = NULL;

    if (left <= 0)
      return SERVER_IS_SILENT;

    if (poll (&poll_fd, 1, left / G_TIME_SPAN_MILLISECOND + 1) <= 0)
      continue;

    nimfx_channel_receive (channel);
    message = nimfx_channel_take (channel);

    if (message != NULL)
    {
      nimfx_get_uint16 (&message->body);
      *version = nimfx_get_text (&message->body);
    }

    if (message != NULL || channel->broken)
      return SERVER_ANSWERS;
  }
}

static ServerState
ask_server (gchar **version)
{
  return nimfx_doctor_ask_server (version);
}

static ServerState
wait_for_server (gint64   timeout,
                 gchar  **version)
{
  gint64      end = g_get_monotonic_time () + timeout;
  ServerState state;

  while ((state = ask_server (version)) == SERVER_IS_GONE && g_get_monotonic_time () < end)
    g_usleep (50 * G_TIME_SPAN_MILLISECOND);

  return state;
}

static void
check_server (Session *session)
{
  g_autofree gchar *version = NULL;
  g_autofree gchar *title   = NULL;
  ServerState       state   = wait_for_server (APPEAR_TIMEOUT, &version);
  gboolean          started = FALSE;

  if (state == SERVER_IS_GONE && may_change (session, NIMFX_DOCTOR_START_SERVER))
  {
    gint wait_status = 0;

    if (g_spawn_command_line_sync ("nimfx", NULL, NULL, &wait_status, NULL) &&
        g_spawn_check_wait_status (wait_status, NULL))
      state = wait_for_server (START_TIMEOUT, &version);
    started = TRUE;
  }

  session->has_server         = state == SERVER_ANSWERS;
  session->has_started_server = started;

  if (state == SERVER_IS_GONE && started)
    add_result (session, NIMFX_DOCTOR_PROBLEM, _("Nimfx does not start."),
                _("This command shows the reason:\nnimfx --no-daemon"));
  else if (state == SERVER_IS_GONE)
    add_fixable (session, NIMFX_DOCTOR_START_SERVER, _("Start Nimfx"),
                 _("Nimfx is not running."), NULL);
  else if (state == SERVER_IS_SILENT)
    add_result (session, NIMFX_DOCTOR_LOGIN, _("Nimfx is running, but it does not answer."),
                _("Log out and log in again."));
  else if (started)
    add_result (session, NIMFX_DOCTOR_FIXED, _("Nimfx is running now."), NULL);
  else if (g_strcmp0 (version, PACKAGE_VERSION) == 0)
    add_result (session, NIMFX_DOCTOR_OK, _("Nimfx is running."), NULL);
  else
  {
    title = g_strdup_printf (_("Nimfx was updated to version %s, but the old version is still running."),
                             PACKAGE_VERSION);
    add_result (session, NIMFX_DOCTOR_LOGIN, title, _("Log out and log in again."));
  }
}

/* The variables that tell programs which input method they use */

/* Lists the variables of this session that do not select Nimfx. Returns NULL if all do. */
static gchar *
find_wrong_variables (Session  *session,
                      gboolean *none_is_set)
{
  static const gchar *const expected[][2] = {
    { "GTK_IM_MODULE", "nimfx" }, { "QT_IM_MODULE", "nimfx" }, { "XMODIFIERS", "@im=nimfx" }
  };
  g_autoptr(GPtrArray) wrong = g_ptr_array_new_with_free_func (g_free);

  *none_is_set = TRUE;

  for (guint i = 0; i < G_N_ELEMENTS (expected); i++)
  {
    const gchar *name   = expected[i][0];
    const gchar *value  = g_getenv (name);
    gboolean     is_set = value != NULL && *value != '\0';

    if (is_set)
      *none_is_set = FALSE;

    /* With "wayland", a GTK or Qt program gets its input from the desktop. */
    if (g_strcmp0 (value, expected[i][1]) == 0 ||
        (session->is_wayland && g_strcmp0 (value, "wayland") == 0 && strcmp (name, "XMODIFIERS") != 0))
      continue;

    /* Translators: %s is the name of a variable */
    g_ptr_array_add (wrong, is_set ? g_strdup_printf ("%s=%s", name, value) :
                                     g_strdup_printf (_("%s is not set"), name));
  }

  if (wrong->len == 0)
    return NULL;

  g_ptr_array_add (wrong, NULL);

  return g_strjoinv ("\n", (gchar **) wrong->pdata);
}

static void
select_for_login (Session *session)
{
  if (!nimfx_login_select (session->system_root))
  {
    add_result (session, NIMFX_DOCTOR_PROBLEM, _("The files that select Nimfx cannot be written."),
                _("Check the owner and the permissions of ~/.xprofile, ~/.xinputrc and ~/.config."));
    return;
  }

  add_result (session, NIMFX_DOCTOR_FIXED, _("New sessions select Nimfx."), NULL);
  session->report->needs_login = TRUE;
}

static gchar *find_im_config_conflict (const gchar *system_root);

static void
check_selection (Session *session)
{
  gboolean          none_is_set;
  g_autofree gchar *wrong   = find_wrong_variables (session, &none_is_set);
  g_autofree gchar *profile = g_build_filename (g_get_home_dir (), ".profile", NULL);
  g_autofree gchar *values  = g_strconcat (session->system_root, NIMFX_ENVIRONMENT_FILE, NULL);
  g_autofree gchar *advice  = NULL;

  if (session->is_graphical && wrong == NULL)
    wrong = find_im_config_conflict (session->system_root);

  if (session->is_graphical && wrong == NULL)
  {
    add_result (session, NIMFX_DOCTOR_OK, _("This session selects Nimfx."), NULL);
  }
  else if (!g_file_test (values, G_FILE_TEST_EXISTS))
  {
    advice = g_strdup_printf (_("The file %s is missing. Install Nimfx again."), NIMFX_ENVIRONMENT_FILE);
    add_result (session, NIMFX_DOCTOR_PROBLEM, _("Nimfx is not selected."), advice);
  }
  else if (!nimfx_login_is_selected (session->system_root))
  {
    if (may_change (session, NIMFX_DOCTOR_SELECT_FOR_LOGIN))
      select_for_login (session);
    else
      add_fixable (session, NIMFX_DOCTOR_SELECT_FOR_LOGIN, _("Select Nimfx"),
                   _("Nimfx is not selected."), session->is_graphical ? wrong : NULL);
  }
  else if (!session->is_graphical)
  {
    add_result (session, NIMFX_DOCTOR_OK, _("New sessions select Nimfx."), NULL);
  }
  else if (none_is_set && session->desktop != NULL && session->desktop->kind == DESKTOP_COMPOSITOR)
  {
    /* It gets Wayland programs their input without the variables. */
    NimfxDoctorResult *result;

    advice = g_strconcat (_("Add this line to ~/.profile, and log in again:"), "\n",
                          LOAD_ENVIRONMENT, NULL);
    result = add_result (session, NIMFX_DOCTOR_NOTE,
                         _("X11 programs and Qt 5 programs do not use Nimfx."), advice);

    if (g_file_test (profile, G_FILE_TEST_EXISTS))
      result->file = g_steal_pointer (&profile);
  }
  else
  {
    advice = g_strconcat (wrong, "\n",
                          _("Log out and log in again. If that does not help, another file sets these variables."),
                          NULL);
    add_result (session, NIMFX_DOCTOR_LOGIN,
                _("This session does not select Nimfx, but new sessions do."), advice);
  }
}

/* Quoted punctuation belongs to the argument. */
static const gchar *
find_separator (const gchar *line,
                gboolean     is_lua,
                gboolean     split_commands)
{
  gchar        quote = '\0';
  const gchar *c;

  for (c = line; *c != '\0'; c++)
  {
    if (*c == '\\' && quote != '\'' && c[1] != '\0')
      c++;
    else if (*c == quote)
      quote = '\0';
    else if (quote == '\0' && (*c == '"' || *c == '\''))
      quote = *c;
    else if (quote == '\0' && split_commands && strchr (";&|()\n", *c))
      break;
    else if (quote == '\0' &&
             (is_lua ? g_str_has_prefix (c, "--")
                     : *c == '#' && (c == line || strchr (" \t;", c[-1]) != NULL)))
      break;
  }

  return c;
}

static gchar *
copy_without_comment (const gchar *line,
                      gboolean     is_lua)
{
  return g_strndup (line, find_separator (line, is_lua, FALSE) - line);
}

/* The start of the server at login */

static gchar *
get_own_autostart_path (const gchar *name)
{
  return g_build_filename (g_get_user_config_dir (), "autostart", name, NULL);
}

/* Returns NULL if the desktop does not run the file, for example because the user
 * turned it off. */
static GDesktopAppInfo *
open_autostart_file (const gchar *path)
{
  g_autoptr(GDesktopAppInfo) entry = g_desktop_app_info_new_from_filename (path);

  if (entry == NULL || g_desktop_app_info_get_is_hidden (entry) ||
      !g_desktop_app_info_get_show_in (entry, NULL) ||
      (g_desktop_app_info_has_key (entry, "X-GNOME-Autostart-enabled") &&
       !g_desktop_app_info_get_boolean (entry, "X-GNOME-Autostart-enabled")))
    return NULL;

  return g_steal_pointer (&entry);
}

static gboolean
system_has_autostart_file (const gchar *name)
{
  const gchar *const *dirs = g_get_system_config_dirs ();

  for (guint i = 0; dirs[i] != NULL; i++)
  {
    g_autofree gchar *path = g_build_filename (dirs[i], "autostart", name, NULL);

    if (g_file_test (path, G_FILE_TEST_EXISTS))
      return TRUE;
  }

  return FALSE;
}

/* A file of the user hides the file of the system that has the same name. */
static void
check_autostart (Session *session)
{
  g_autofree gchar          *own    = get_own_autostart_path (AUTOSTART_FILE);
  g_autofree gchar          *shown  = shorten_path (own);
  g_autoptr(GDesktopAppInfo) entry  = open_autostart_file (own);
  /* Before the package had this file, users copied an older one, and GNOME 49 and
   * later ignore that one. */
  gboolean                   is_old = entry != NULL &&
                                      g_desktop_app_info_has_key (entry, "X-GNOME-Autostart-Phase");
  gboolean                   starts = entry != NULL && !is_old;
  g_autofree gchar          *backup = NULL;
  g_autofree gchar          *advice = NULL;

  if (!starts && !system_has_autostart_file (AUTOSTART_FILE))
  {
    advice = g_strdup_printf (_("The file %s is missing. Install Nimfx again."),
                              "/etc/xdg/autostart/" AUTOSTART_FILE);
    add_result (session, NIMFX_DOCTOR_PROBLEM, _("Nimfx does not start when you log in."), advice);
  }
  else if (starts || !g_file_test (own, G_FILE_TEST_EXISTS))
  {
    add_result (session, NIMFX_DOCTOR_OK, _("Nimfx starts when you log in."), NULL);
  }
  else if (may_change (session, NIMFX_DOCTOR_START_AT_LOGIN) && (backup = back_up_file (own)) != NULL)
  {
    g_autofree gchar *new_name = g_path_get_basename (backup);

    /* Translators: a path and a new file name */
    advice = g_strdup_printf (_("%s turned it off. This file is now %s."), shown, new_name);
    add_result (session, NIMFX_DOCTOR_FIXED, _("Nimfx starts when you log in."), advice);
  }
  else
  {
    advice = g_strdup_printf (is_old ? _("%s is from an old version of Nimfx, and GNOME ignores it.")
                                     : _("%s turns it off."), shown);
    add_fixable (session, NIMFX_DOCTOR_START_AT_LOGIN, _("Turn On"),
                 _("Nimfx does not start when you log in."), advice);
  }
}

static gboolean
runs_nimfx (const gchar *word)
{
  g_auto(GStrv) parts = g_strsplit_set (word, ",;=&|()'\"", -1);

  for (guint i = 0; parts[i] != NULL; i++)
  {
    g_autofree gchar *name = g_path_get_basename (parts[i]);

    if (strcmp (name, "nimfx") == 0)
      return TRUE;
  }

  return FALSE;
}

/* Looks for the command in a line of any compositor's configuration. The line can also
 * set variables that select Nimfx, such as GTK_IM_MODULE, QT_IM_MODULES and
 * SDL_IM_MODULE. */
static gboolean
starts_nimfx (const gchar *line)
{
  g_auto(GStrv) words    = g_strsplit_set (line, " \t", -1);
  gboolean      is_value = FALSE;

  for (guint i = 0; words[i] != NULL; i++)
  {
    if (*words[i] == '\0')
      continue;

    if (strstr (words[i], "IM_MODULE") || strstr (words[i], "XMODIFIERS") ||
        strstr (words[i], "INPUT_METHOD"))
      is_value = g_str_has_suffix (words[i], ","); /* In "GTK_IM_MODULE, nimfx" */
    else if (is_value)
      is_value = FALSE;
    else if (runs_nimfx (words[i]))
      return TRUE;
  }

  return FALSE;
}

static gboolean
file_starts_nimfx (const gchar *path)
{
  gboolean          is_lua   = g_str_has_suffix (path, ".lua");
  g_autofree gchar *contents = NULL;
  g_auto(GStrv)     lines    = NULL;

  if (!g_file_get_contents (path, &contents, NULL, NULL))
    return FALSE;

  lines = g_strsplit (contents, "\n", -1);

  for (guint i = 0; lines[i] != NULL; i++)
  {
    g_autofree gchar *line = copy_without_comment (g_strstrip (lines[i]), is_lua);

    if (starts_nimfx (line))
      return TRUE;
  }

  return FALSE;
}

/* The configuration can have more than one file. If the server was already running,
 * one of the others can have started it. */
static void
check_compositor_config (Session *session)
{
  g_autofree gchar  *path   = g_build_filename (g_get_user_config_dir (), session->desktop->where, NULL);
  g_autofree gchar  *shown  = shorten_path (path);
  g_autofree gchar  *title  = NULL;
  g_autofree gchar  *advice = NULL;
  gboolean           may_be = session->has_server && !session->has_started_server;
  NimfxDoctorResult *result;

  if (file_starts_nimfx (path))
  {
    add_result (session, NIMFX_DOCTOR_OK, _("Nimfx starts when you log in."), NULL);
    return;
  }

  title  = g_strdup_printf (_("%s does not start Nimfx."), shown);
  advice = g_strconcat (_("Add this to the file:"), "\n", session->desktop->lines, NULL);
  result = add_result (session, may_be ? NIMFX_DOCTOR_NOTE : NIMFX_DOCTOR_PROBLEM, title, advice);

  if (g_file_test (path, G_FILE_TEST_EXISTS))
    result->file = g_steal_pointer (&path);
}

static void
check_start (Session *session)
{
  g_autofree gchar *unit = g_build_filename (g_get_user_config_dir (), "systemd", "user",
                                             "graphical-session.target.wants", "nimfx.service", NULL);

  if (g_file_test (unit, G_FILE_TEST_EXISTS))
    add_result (session, NIMFX_DOCTOR_OK, _("Nimfx starts when you log in."), NULL);
  else if (session->desktop != NULL && session->desktop->kind == DESKTOP_COMPOSITOR)
    check_compositor_config (session);
  else
    check_autostart (session);
}

/* The input that comes from the desktop */

/* The optional bridge may be missing even when ibus-daemon is installed. */
static gboolean
has_ibus_engine (const gchar *system_root)
{
#ifdef HAVE_IBUS
  g_autofree gchar *path    = g_strconcat (system_root, NIMFX_IBUS_COMPONENT, NULL);
  g_autofree gchar *program = g_strconcat (system_root, NIMFX_IBUS_EXEC, NULL);

  if (!g_file_test (program, G_FILE_TEST_IS_REGULAR) ||
      !g_file_test (program, G_FILE_TEST_IS_EXECUTABLE) ||
      !g_file_test (path, G_FILE_TEST_IS_REGULAR))
    return FALSE;

  IBusComponent *component = ibus_component_new_from_file (path);
  if (component == NULL)
    return FALSE;

  g_autoptr(GList) engines = ibus_component_get_engines (component);
  gboolean         found   = FALSE;

  if (g_strcmp0 (ibus_component_get_exec (component), NIMFX_IBUS_EXEC) == 0)
    for (GList *item = engines; item; item = item->next)
      if (g_strcmp0 (ibus_engine_desc_get_name (item->data), "nimfx") == 0)
        found = TRUE;

  g_object_unref (component);
  return found;
#else
  (void) system_root;
  return FALSE;
#endif
}

static void
check_input_sources (Session *session)
{
  const gchar          *name     = session->desktop->name;
  g_autoptr(GSettings)  settings = open_settings (session->desktop->where);
  g_autofree gchar     *passes   = g_strdup_printf (_("%s passes input to Nimfx."), name);
  g_autofree gchar     *problem  =
    g_strdup_printf (_("%s does not pass input to Nimfx. Some programs, such as Chromium, need this."), name);
  g_autofree gchar     *old      = NULL;
  g_autofree gchar     *advice   = NULL;

  if (!has_program ("ibus-daemon"))
  {
    add_result (session, NIMFX_DOCTOR_PROBLEM, problem, _("Install the package ibus."));
    return;
  }

  if (!has_ibus_engine (session->system_root))
  {
    add_result (session, NIMFX_DOCTOR_PROBLEM, problem, _("Install Nimfx with its IBus engine."));
    return;
  }

  if (settings == NULL)
    return;

  g_autoptr(GVariant) current = g_settings_get_value (settings, "sources");
  g_autoptr(GVariant) wanted  = g_variant_ref_sink (g_variant_new_parsed ("[('ibus', 'nimfx')]"));

  old = g_variant_n_children (current) > 0 ? g_variant_print (current, FALSE) : g_strdup (_("None"));

  if (g_variant_equal (current, wanted))
  {
    add_result (session, NIMFX_DOCTOR_OK, passes, NULL);
  }
  else if (strstr (old, "('ibus', 'nimfx')") != NULL)
  {
    advice = g_strdup_printf (_("Input sources: %s. While another one is active, keys do not reach Nimfx."), old);
    add_result (session, NIMFX_DOCTOR_NOTE, passes, advice);
  }
  else if (may_change (session, NIMFX_DOCTOR_SELECT_IN_DESKTOP) &&
           g_settings_set_value (settings, "sources", wanted))
  {
    g_settings_sync ();
    advice = g_strdup_printf (_("The input source is Nimfx now. Before: %s"), old);
    add_result (session, NIMFX_DOCTOR_FIXED, passes, advice);
  }
  else
  {
    advice = g_strdup_printf (_("Input sources: %s"), old);
    add_fixable (session, NIMFX_DOCTOR_SELECT_IN_DESKTOP, _("Select Nimfx"), problem, advice);
  }
}

static gchar *
find_kwin_file (void)
{
  const gchar *const *dirs = g_get_system_data_dirs ();

  for (guint i = 0; dirs[i] != NULL; i++)
  {
    g_autofree gchar *path = g_build_filename (dirs[i], "applications", KWIN_FILE, NULL);

    if (g_file_test (path, G_FILE_TEST_EXISTS))
      return g_steal_pointer (&path);
  }

  return NULL;
}

/* With --notify, KWin starts the server at once. kwriteconfig5 does not know it. */
static gboolean
select_in_kwin (Session *session)
{
  g_autofree gchar  *path        = find_kwin_file ();
  const gchar *const plasma_6[] = {
    "kwriteconfig6", "--notify", "--file", "kwinrc", "--group", "Wayland", "--key", "InputMethod", path, NULL
  };
  const gchar *const plasma_5[] = {
    "kwriteconfig5", "--file", "kwinrc", "--group", "Wayland", "--key", "InputMethod", path, NULL
  };
  gboolean          is_plasma_6 = has_program (plasma_6[0]);
  g_autofree gchar *output      = path != NULL ? run_program (is_plasma_6 ? plasma_6 : plasma_5) : NULL;

  if (output != NULL && !is_plasma_6)
    session->report->needs_login = TRUE;

  return output != NULL;
}

static void
check_kwin (Session *session)
{
  const gchar *const argv[] = {
    has_program ("kreadconfig6") ? "kreadconfig6" : "kreadconfig5",
    "--file", "kwinrc", "--group", "Wayland", "--key", "InputMethod", NULL
  };
  g_autofree gchar *output  = run_program (argv);
  const gchar      *current = output != NULL && *g_strchomp (output) != '\0' ? output : _("None");
  g_autofree gchar *name    = g_path_get_basename (current);
  g_autofree gchar *lock    = g_build_filename (g_get_user_runtime_dir (), "nimfx", "lock.pid", NULL);
  g_autofree gchar *advice  = NULL;
  const gchar      *passes  = _("KWin passes input to Nimfx.");
  const gchar      *problem = _("KWin does not pass input to Nimfx. Some programs, such as Chromium, need this.");

  if (strcmp (name, KWIN_FILE) != 0 || !g_file_test (current, G_FILE_TEST_EXISTS))
  {
    if (!may_change (session, NIMFX_DOCTOR_SELECT_IN_DESKTOP))
    {
      advice = g_strdup_printf (_("The virtual keyboard is: %s"), current);
      add_fixable (session, NIMFX_DOCTOR_SELECT_IN_DESKTOP, _("Select Nimfx"), problem, advice);
    }
    else if (select_in_kwin (session))
    {
      advice = g_strdup_printf (_("The virtual keyboard is Nimfx now. Before: %s"), current);
      add_result (session, NIMFX_DOCTOR_FIXED, passes, advice);
    }
    else
    {
      add_result (session, NIMFX_DOCTOR_PROBLEM, problem,
                  _("In the System Settings, open the page \"Virtual Keyboard\" and select Nimfx."));
    }
  }
  /* The server notes there who started it. */
  else if (session->has_server && !file_contains (lock, "compositor"))
  {
    add_result (session, NIMFX_DOCTOR_LOGIN, problem,
                _("KWin did not start the Nimfx that is running. Log out and log in again."));
  }
  else
  {
    add_result (session, NIMFX_DOCTOR_OK, passes, NULL);
  }
}

/* What another input method leaves behind */

static gboolean
names_other_input_method (const gchar *text)
{
  for (guint i = 0; other_input_methods[i] != NULL; i++)
  {
    const gchar *name  = other_input_methods[i];
    const gchar *found = text;

    for (; (found = strstr (found, name)) != NULL; found++)
    {
      gboolean is_word  = found == text || !g_ascii_isalnum (found[-1]);
      gboolean is_nimfx = g_str_has_prefix (found, "nimfx");

      if (is_word && !is_nimfx)
        return TRUE;
    }
  }

  return FALSE;
}

/* The current session can still use Nimfx after im-config changes the next login. */
static gchar *
find_im_config_conflict (const gchar *system_root)
{
  g_autofree gchar *path = g_build_filename (g_get_home_dir (), ".xinputrc", NULL);
  g_autofree gchar *contents = NULL;
  g_auto(GStrv)     lines = NULL;

  if (!nimfx_login_uses_im_config (system_root) || !g_file_get_contents (path, &contents, NULL, NULL))
    return NULL;

  lines = g_strsplit (contents, "\n", -1);
  for (guint i = 0; lines[i] != NULL; i++)
  {
    g_auto(GStrv) args = NULL;

    if (g_shell_parse_argv (lines[i], NULL, &args, NULL) &&
        g_str_equal (args[0], "run_im") && args[1] && names_other_input_method (args[1]))
      return g_strdup_printf (_("%s still selects another input method."), "~/.xinputrc");
  }

  return NULL;
}

/* For "NAME=value", "export NAME=value" and the "NAME DEFAULT=value" of pam_env */
static gboolean
selects_other_input_method (const gchar *line)
{
  g_auto(GStrv) words = g_strsplit_set (line, " \t=;", -1);

  for (guint i = 0; words[i] != NULL; i++)
    if (g_strv_contains (selecting_variables, words[i]))
      return names_other_input_method (line);

  return FALSE;
}

static gboolean script_starts_other_input_method (const gchar *script, guint depth);

/* env consumes its options and assignments before it runs the command. */
static gchar **
env_command (gchar  **args,
             gchar ***split)
{
  while (*args && **args == '-')
  {
    const gchar *option = *args++;
    const gchar *flag   = option[1] == '-' ? "" : option + 1 + strspn (option + 1, "iv");

    if (g_str_equal (option, "--"))
      break;
    if (g_str_equal (option, "--help") || g_str_equal (option, "--version"))
      return NULL;
    if (g_str_equal (flag, "u") || g_str_equal (option, "--unset") ||
        g_str_equal (flag, "C") || g_str_equal (option, "--chdir") ||
        g_str_equal (flag, "a") || g_str_equal (option, "--argv0") ||
        g_str_equal (option, "--env0-from"))
    {
      if (*args)
        args++;
    }
    else if (*flag == 'S' || g_str_equal (option, "--split-string") ||
             g_str_has_prefix (option, "--split-string="))
    {
      const gchar  *value = *flag == 'S' ? flag + 1 : option + strlen ("--split-string");
      g_auto(GStrv) words = NULL;

      if (*value == '\0')
        value = *args++;
      else if (option[1] == '-')
        value++;
      if (!value || *split || !g_shell_parse_argv (value, NULL, &words, NULL))
        return NULL;

      g_autoptr(GStrvBuilder) builder = g_strv_builder_new ();
      g_strv_builder_addv (builder, (const gchar **) words);
      g_strv_builder_addv (builder, (const gchar **) args);
      *split = g_strv_builder_end (builder);
      args = *split;
    }
  }

  while (*args && strchr (*args, '='))
    args++;

  return args;
}

static gboolean
is_shell_assignment (const gchar *word)
{
  if (!g_ascii_isalpha (*word) && *word != '_')
    return FALSE;

  while (g_ascii_isalnum (*word) || *word == '_')
    word++;

  return *word == '=';
}

static const gchar *
shell_command (gchar **args)
{
  gboolean has_command = FALSE;

  while (*args && **args == '-')
  {
    const gchar *option = *args++;

    if (g_str_equal (option, "--"))
      break;
    if (g_str_equal (option, "--login"))
      continue;
    if (!option[1] || strspn (option + 1, "cefilux") != strlen (option + 1))
      return NULL;
    if (strchr (option, 'c'))
      has_command = TRUE;
  }

  return has_command ? *args : NULL;
}

/* An Exec argument can name an input method without starting it. */
static gboolean
starts_other_input_method (const gchar *command,
                           guint        depth)
{
  static const gchar *const prefixes[] = { "then", "else", "do", "exec", "command", NULL };
  static const gchar *const shells[]   = { "sh", "bash", "dash", "zsh", "ksh", NULL };
  g_auto(GStrv) argv  = NULL;
  g_auto(GStrv) split = NULL;

  if (!g_shell_parse_argv (command, NULL, &argv, NULL))
    return FALSE;

  gchar **args = argv;

  if (depth > 0)
    while (*args && (g_strv_contains (prefixes, *args) || is_shell_assignment (*args)))
      args++;

  while (args && *args)
  {
    g_autofree gchar *name = g_path_get_basename (*args++);

    if (g_str_equal (name, "env"))
      args = env_command (args, &split);
    else if (g_str_equal (name, "nohup") || g_str_equal (name, "setsid"))
    {
      if (g_str_equal (name, "setsid") && (g_strcmp0 (*args, "-f") == 0 || g_strcmp0 (*args, "--fork") == 0))
        args++;
      if (g_strcmp0 (*args, "--") == 0)
        args++;
    }
    else if (g_strv_contains (shells, name))
    {
      const gchar *script = shell_command (args);

      return depth < 2 && script && script_starts_other_input_method (script, depth + 1);
    }
    else
      return g_strv_contains (other_programs, name) ||
             (g_str_equal (name, "ibus") && g_strcmp0 (*args, "start") == 0);
  }

  return FALSE;
}

static gboolean
script_starts_other_input_method (const gchar *script,
                                  guint        depth)
{
  while (*script)
  {
    const gchar      *end     = find_separator (script, FALSE, TRUE);
    g_autofree gchar *command = g_strndup (script, end - script);

    if (starts_other_input_method (command, depth))
      return TRUE;
    if (*end == '#')
      end += strcspn (end, "\n");
    if (*end == '\0')
      break;

    script = end + 1;
  }

  return FALSE;
}

static gboolean
is_leftover (const gchar *line)
{
  return selects_other_input_method (line) ||
         (g_str_has_prefix (line, "run_im ") && names_other_input_method (line)) ||
         script_starts_other_input_method (line, 1);
}

static gint
compare_names (gconstpointer a,
               gconstpointer b)
{
  return strcmp (*(const gchar *const *) a, *(const gchar *const *) b);
}

/* In both environment.d and XDG autostart the first file of a given name wins.
 * Even an empty file or a disabled desktop entry masks later files. */
static GPtrArray *
list_config_files (const gchar *dir,
                   const gchar *suffix,
                   GHashTable  *seen)
{
  GPtrArray      *files  = g_ptr_array_new_with_free_func (g_free);
  g_autoptr(GDir) stream = g_dir_open (dir, 0, NULL);
  const gchar    *name;

  while (stream != NULL && (name = g_dir_read_name (stream)) != NULL)
  {
    if (g_str_has_suffix (name, suffix) && (!seen || g_hash_table_add (seen, g_strdup (name))))
      g_ptr_array_add (files, g_build_filename (dir, name, NULL));
  }

  g_ptr_array_sort (files, compare_names);
  return files;
}

static void
check_file (Session     *session,
            const gchar *path,
            gboolean   (*matches) (const gchar *line),
            gboolean     is_own)
{
  g_autofree gchar  *contents = NULL;
  g_autofree gchar  *shown    = shorten_path (path);
  g_autofree gchar  *title    = NULL;
  g_autoptr(GString) advice   = g_string_new (NULL);
  NimfxDoctorResult *result;

  if (!g_file_get_contents (path, &contents, NULL, NULL))
    return;

  g_auto(GStrv) lines = g_strsplit (contents, "\n", -1);

  for (guint i = 0; lines[i] != NULL; i++)
  {
    const gchar      *line = g_strstrip (lines[i]);
    g_autofree gchar *code = copy_without_comment (line, FALSE);

    if (matches (code))
    {
      g_string_append_printf (advice, _("Line %u: %s"), i + 1, line);
      g_string_append_c (advice, '\n');
    }
  }

  if (advice->len == 0)
    return;

  g_string_append (advice, is_own ? _("Delete these lines.")
                                  : _("Remove the package of the other input method. If you wrote these lines yourself, delete them with sudo."));
  title  = g_strdup_printf (_("%s still selects another input method."), shown);
  result = add_result (session, NIMFX_DOCTOR_PROBLEM, title, advice->str);
  if (is_own)
    result->file = g_strdup (path);
}

static void
check_files_in (Session     *session,
                const gchar *dir,
                const gchar *suffix,
                GHashTable  *seen,
                gboolean     is_own)
{
  g_autoptr(GPtrArray) files = list_config_files (dir, suffix, seen);

  for (guint i = 0; i < files->len; i++)
    check_file (session, files->pdata[i], selects_other_input_method, is_own);
}

static void
check_files (Session *session)
{
  static const gchar *const own_files[] = {
    ".profile", ".bash_profile", ".bash_login", ".bashrc", ".zshenv", ".zprofile", ".zshrc",
    ".xprofile", ".xim", ".xinitrc", ".xsession", ".xsessionrc", ".xinputrc", ".pam_environment"
  };
  static const gchar *const system_dirs[] = {
    "/etc/environment.d", "/run/environment.d", "/usr/local/lib/environment.d", "/usr/lib/environment.d"
  };
  g_autoptr(GHashTable) seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_autofree gchar *profile_d      = g_strconcat (session->system_root, "/etc/profile.d", NULL);
  g_autofree gchar *environment_d  = g_build_filename (g_get_user_config_dir (), "environment.d", NULL);
  g_autofree gchar *environment    = g_strconcat (session->system_root, "/etc/environment", NULL);
  gboolean          uses_im_config = nimfx_login_uses_im_config (session->system_root);

  for (guint i = 0; i < G_N_ELEMENTS (own_files); i++)
  {
    g_autofree gchar *path = g_build_filename (g_get_home_dir (), own_files[i], NULL);

    /* nimfx_login_select () changes the choice of im-config. */
    if (!uses_im_config || strcmp (own_files[i], ".xinputrc") != 0)
      check_file (session, path, is_leftover, TRUE);
  }

  check_files_in (session, environment_d, ".conf", seen, TRUE);
  check_file (session, environment, selects_other_input_method, FALSE);
  check_files_in (session, profile_d, ".sh", NULL, FALSE);

  for (guint i = 0; i < G_N_ELEMENTS (system_dirs); i++)
  {
    g_autofree gchar *path = g_strconcat (session->system_root, system_dirs[i], NULL);

    check_files_in (session, path, ".conf", seen, FALSE);
  }
}

/* Lists the files that start another input method at login. */
static void
find_autostart_of_others (const gchar *dir,
                          GHashTable  *seen,
                          GPtrArray   *found)
{
  g_autoptr(GPtrArray) files = list_config_files (dir, ".desktop", seen);

  for (guint i = 0; i < files->len; i++)
  {
    const gchar               *path    = files->pdata[i];
    g_autoptr(GDesktopAppInfo) entry   = open_autostart_file (path);
    const gchar               *command = entry != NULL ? g_app_info_get_commandline (G_APP_INFO (entry)) : NULL;

    /* An entry for D-Bus activation can lack the command. */
    if (command == NULL || !starts_other_input_method (command, 0))
      continue;

    /* A directory can allow lookup by name without allowing a listing. */
    g_autofree gchar *name = g_path_get_basename (path);
    g_autofree gchar *own = get_own_autostart_path (name);

    if (g_str_equal (path, own) || !g_file_test (own, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK))
      g_ptr_array_add (found, g_strdup (path));
  }
}

/* Returns how the user can undo the change, or NULL. */
static gchar *
turn_off_autostart (const gchar *path)
{
  g_autofree gchar *name   = g_path_get_basename (path);
  g_autofree gchar *own    = get_own_autostart_path (name);
  g_autofree gchar *dir    = g_path_get_dirname (own);
  g_autofree gchar *backup = NULL;
  g_autofree gchar *shown  = NULL;

  if (strcmp (path, own) == 0 && (backup = back_up_file (own)) == NULL)
    return NULL;

  /* This hides the file of the system. */
  if (system_has_autostart_file (name) &&
      (g_mkdir_with_parents (dir, 0700) != 0 ||
       !g_file_set_contents (own, "[Desktop Entry]\nHidden=true\n", -1, NULL)))
  {
    if (backup != NULL)
      g_rename (backup, own);
    return NULL;
  }

  shown = shorten_path (backup != NULL ? backup : own);

  /* Translators: a path and a file name */
  return backup != NULL ? g_strdup_printf (_("To undo this, rename %s to %s."), shown, name)
                        : g_strdup_printf (_("To undo this, delete %s."), shown);
}

/* Returns TRUE if this run has changed something. */
static gboolean
check_autostart_of_others (Session *session)
{
  const gchar *const  *dirs   = g_get_system_config_dirs ();
  g_autofree gchar    *own    = get_own_autostart_path (NULL);
  g_autoptr(GHashTable) seen  = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_autoptr(GPtrArray) files  = g_ptr_array_new_with_free_func (g_free);
  g_autoptr(GString)   left   = g_string_new (NULL);
  g_autoptr(GString)   undo   = g_string_new (NULL);
  const gchar         *title  = _("Another input method starts when you log in.");

  find_autostart_of_others (own, seen, files);
  for (guint i = 0; dirs[i] != NULL; i++)
  {
    g_autofree gchar *dir = g_build_filename (dirs[i], "autostart", NULL);

    find_autostart_of_others (dir, seen, files);
  }

  for (guint i = 0; i < files->len; i++)
  {
    g_autofree gchar *advice = may_change (session, NIMFX_DOCTOR_TURN_OFF_OTHERS)
                                 ? turn_off_autostart (files->pdata[i]) : NULL;
    g_autofree gchar *shown  = shorten_path (files->pdata[i]);
    GString          *text   = advice != NULL ? undo : left;

    g_string_append_printf (text, "%s%s", text->len > 0 ? "\n" : "", advice != NULL ? advice : shown);
  }

  if (undo->len > 0)
    add_result (session, NIMFX_DOCTOR_FIXED,
                _("Another input method no longer starts when you log in."), undo->str);
  if (left->len > 0)
    add_fixable (session, NIMFX_DOCTOR_TURN_OFF_OTHERS, _("Turn Off"), title, left->str);

  return undo->len > 0;
}

static void
check_other_programs (Session *session,
                      gboolean has_turned_off)
{
  g_autofree gchar  *processes  = g_strconcat (session->system_root, "/proc", NULL);
  g_autoptr(GDir)    dir        = g_dir_open (processes, 0, NULL);
  g_autoptr(GString) found      = g_string_new (NULL);
  gboolean           needs_ibus = session->desktop != NULL && session->desktop->kind == DESKTOP_IBUS;
  const gchar       *title      = _("Another input method is running.");
  const gchar       *pid;

  while (dir != NULL && (pid = g_dir_read_name (dir)) != NULL)
  {
    g_autofree gchar *process = g_build_filename (processes, pid, NULL);
    g_autofree gchar *path    = g_build_filename (process, "comm", NULL);
    g_autofree gchar *name    = NULL;
    GStatBuf          info;

    if (g_ascii_isdigit (*pid) && g_stat (process, &info) == 0 && info.st_uid == getuid () &&
        g_file_get_contents (path, &name, NULL, NULL) &&
        g_strv_contains (other_programs, g_strchomp (name)) &&
        !(needs_ibus && strcmp (name, "ibus-daemon") == 0))
    {
      /* Translators: a program and its process ID, for example "fcitx5 (process 1234)" */
      g_string_append_printf (found, _("%s (process %s)"), name, pid);
      g_string_append_c (found, '\n');
    }
  }

  if (found->len == 0)
    return;

  /* The changes of this run can be enough, but only a new login shows it. */
  if (has_turned_off || session->report->needs_login)
  {
    g_string_append (found, _("Log out and log in again."));
    add_result (session, NIMFX_DOCTOR_LOGIN, title, found->str);
  }
  else
  {
    g_string_append (found, _("Two input methods can disturb each other. Remove the package of the other one."));
    add_result (session, NIMFX_DOCTOR_PROBLEM, title, found->str);
  }
}

/* What the languages need */

static gboolean
engine_is_active (const gchar *schema_id)
{
  g_autoptr(GSettings) settings = open_settings (schema_id);

  return settings != NULL && g_settings_get_boolean (settings, "active-engine");
}

static void
check_rime_data (Session *session)
{
  g_autofree gchar *shared = g_strconcat (session->system_root, "/usr/share/rime-data", NULL);
  g_autofree gchar *own = g_build_filename (g_get_user_config_dir (), "nimfx", "rime", NULL);
  g_autofree gchar *shared_build = g_build_filename (shared, "build", NULL);
  g_autofree gchar *own_build = g_build_filename (own, "build", NULL);
  const gchar      *dirs[] = { shared, own, shared_build, own_build };
  gboolean          has_defaults = FALSE;
  gboolean          has_schema = FALSE;

  for (guint i = 0; i < G_N_ELEMENTS (dirs); i++)
  {
    g_autoptr(GDir) dir = g_dir_open (dirs[i], 0, NULL);
    const gchar    *name;

    while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
    {
      gboolean is_defaults = g_str_equal (name, "default.yaml");
      gboolean is_schema = g_str_has_suffix (name, ".schema.yaml");

      if (!is_defaults && !is_schema)
        continue;

      g_autofree gchar *path = g_build_filename (dirs[i], name, NULL);
      if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
        continue;

      has_defaults |= is_defaults;
      has_schema |= is_schema;
      if (has_defaults && has_schema)
        return;
    }
  }

  add_result (session, NIMFX_DOCTOR_NOTE,
              has_schema ? _("Chinese input needs the Rime configuration file default.yaml.")
                         : _("Chinese input needs a Rime schema."),
              _("On Debian, install librime-data and rime-data-luna-pinyin. "
                "On Fedora, install brise. On openSUSE, install rime-schema-default."));
}

static void
check_languages (Session *session)
{
  g_autoptr(GSettings) general = open_settings ("org.nimfx");
  g_autofree gchar *conflicts = general ? nimfx_doctor_shortcut_conflicts (general) : NULL;

  if (conflicts)
    add_result (session, NIMFX_DOCTOR_NOTE, _("Some shortcuts have more than one action."), conflicts);

  if (engine_is_active ("org.nimfx.engines.nimfx-mozc") && !has_program ("mozc_emacs_helper"))
    add_result (session, NIMFX_DOCTOR_NOTE,
                _("Japanese input needs the program mozc_emacs_helper."),
                _("On Arch Linux, install emacs-mozc from the AUR."));

  if (engine_is_active ("org.nimfx.engines.nimfx-rime"))
    check_rime_data (session);
}

NimfxDoctorReport *
nimfx_doctor_run (const gchar       *system_root,
                  NimfxDoctorChanges changes)
{
  Session session = {
    .report      = g_new0 (NimfxDoctorReport, 1),
    .changes     = changes,
    .system_root = system_root,
    .desktop     = find_desktop (),
    .is_wayland  = g_strcmp0 (g_getenv ("XDG_SESSION_TYPE"), "wayland") == 0 ||
                   g_getenv ("WAYLAND_DISPLAY") != NULL,
  };
  gboolean uses_desktop_input;
  gboolean has_turned_off;

  session.is_graphical    = session.is_wayland || g_getenv ("DISPLAY") != NULL;
  session.report->session = describe_session (&session);
  session.report->results = g_ptr_array_new_with_free_func ((GDestroyNotify) result_free);
  uses_desktop_input      = session.is_wayland && session.desktop != NULL;

  if (session.is_graphical)
    check_server (&session);
  else
    add_result (&session, NIMFX_DOCTOR_NOTE,
                _("This terminal does not belong to a desktop session."),
                _("To check the session too, run nimfx-doctor in a terminal window."));

  check_selection (&session);
  check_start (&session);

  if (uses_desktop_input && session.desktop->kind == DESKTOP_IBUS)
    check_input_sources (&session);
  else if (uses_desktop_input && session.desktop->kind == DESKTOP_KWIN)
    check_kwin (&session);

  check_files (&session);
  has_turned_off = check_autostart_of_others (&session);
  check_other_programs (&session, has_turned_off);
  check_languages (&session);

  return session.report;
}

void
nimfx_doctor_report_free (NimfxDoctorReport *report)
{
  g_free (report->session);
  g_ptr_array_unref (report->results);
  g_free (report);
}

static void
append_summary (const NimfxDoctorReport *report,
                GString                 *text)
{
  if (report->n_problems > 0)
  {
    g_string_append_printf (text, ngettext ("%u problem", "%u problems", report->n_problems),
                            report->n_problems);
    g_string_append_c (text, '\n');
  }

  if (report->n_fixable > 0 && report->n_fixable == report->n_problems)
    g_string_append_printf (text, "%s\n    nimfx-doctor --fix\n",
                            ngettext ("This command solves it:", "This command solves them:",
                                      report->n_problems));
  else if (report->n_fixable > 0)
    g_string_append_printf (text, _("This command solves %u of them:\n    nimfx-doctor --fix\n"),
                            report->n_fixable);
  else if (report->needs_login)
    g_string_append_printf (text, "%s\n",
                            _("Log out and log in again. Then run nimfx-doctor to check."));
  else if (report->n_problems == 0)
    g_string_append_printf (text, "%s\n", _("Nimfx is ready."));
}

const gchar *
nimfx_doctor_state_get_name (NimfxDoctorState state)
{
  switch (state)
  {
    case NIMFX_DOCTOR_OK:
      return C_("result", "ok");
    case NIMFX_DOCTOR_NOTE:
      return C_("result", "note");
    case NIMFX_DOCTOR_FIXED:
      return C_("result", "fixed");
    case NIMFX_DOCTOR_LOGIN:
      return C_("result", "login");
    default:
      return C_("result", "problem");
  }
}

/* This is what the command nimfx-doctor prints. */
gchar *
nimfx_doctor_report_to_text (const NimfxDoctorReport *report)
{
  GString *text = g_string_new (report->session);

  g_string_append (text, "\n\n");

  for (guint i = 0; i < report->results->len; i++)
  {
    const NimfxDoctorResult *result = report->results->pdata[i];
    g_auto(GStrv)            lines  = g_strsplit (result->advice ? result->advice : "", "\n", -1);

    g_string_append_printf (text, "[%s] %s\n", nimfx_doctor_state_get_name (result->state),
                            result->title);
    for (guint j = 0; lines[j] != NULL; j++)
      g_string_append_printf (text, "    %s\n", lines[j]);
  }

  g_string_append_c (text, '\n');
  append_summary (report, text);

  return g_string_free (text, FALSE);
}

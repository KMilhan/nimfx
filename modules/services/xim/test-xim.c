/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-xim.c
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


#include "nimfx-xim.h"
#include <locale.h>
#include <string.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include "nimfx-test-ic.h"

void  module_register_type (GTypeModule *type_module);
GType module_get_type      (void);

/* An engine that answers some keys later. "c" enters a text. */
typedef struct
{
  NimfxEngine parent_instance;
} TestEngine;

typedef struct
{
  NimfxEngineClass parent_class;
} TestEngineClass;

static GType xim_type;
static gint  n_pending;

static GType test_engine_get_type (void);
G_DEFINE_TYPE (TestEngine, test_engine, NIMFX_TYPE_ENGINE)

static NimfxEventResult
test_engine_filter_event (NimfxEngine      *engine,
                          const NimfxEvent *event)
{
  if (event->key.type == NIMFX_EVENT_KEY_RELEASE ||
      g_str_equal (nimfx_engine_get_id (engine), NIMFX_SYSTEM_KEYBOARD_ID))
    return NIMFX_EVENT_NOT_HANDLED;

  switch (event->key.keyval)
  {
    case NIMFX_KEY_c:
      nimfx_engine_commit (engine, "한");
      return NIMFX_EVENT_HANDLED;
    case NIMFX_KEY_p:
      nimfx_engine_set_preedit (engine, "가나", NULL, 1);
      return NIMFX_EVENT_HANDLED;
    case NIMFX_KEY_q:
      nimfx_engine_set_preedit (engine, "", NULL, 0);
      return NIMFX_EVENT_HANDLED;
    case NIMFX_KEY_w:
      n_pending++;
      return NIMFX_EVENT_PENDING;
    default:
      return NIMFX_EVENT_NOT_HANDLED;
  }
}

static void
test_engine_reset (NimfxEngine *engine)
{
  nimfx_engine_commit (engine, nimfx_engine_get_preedit (engine));
  nimfx_engine_set_preedit (engine, "", NULL, 0);
}

static void
test_engine_class_init (TestEngineClass *class)
{
  NIMFX_ENGINE_CLASS (class)->filter_event = test_engine_filter_event;
  NIMFX_ENGINE_CLASS (class)->reset        = test_engine_reset;
}

static void
test_engine_init (G_GNUC_UNUSED TestEngine *engine)
{
}

/* The program, which is another process because XOpenIM () blocks */

static Display *display;
static Window   child;

static int
on_preedit_start (G_GNUC_UNUSED XIC      ic,
                  G_GNUC_UNUSED XPointer client_data,
                  G_GNUC_UNUSED XPointer call_data)
{
  g_print ("start\n");
  return -1;
}

static void
on_preedit_draw (G_GNUC_UNUSED XIC             ic,
                 G_GNUC_UNUSED XPointer        client_data,
                 XIMPreeditDrawCallbackStruct *draw)
{
  g_print ("draw %d %d %s\n", draw->chg_length, draw->caret,
           draw->text ? draw->text->string.multi_byte : "");
}

static void
on_preedit_done (G_GNUC_UNUSED XIC      ic,
                 G_GNUC_UNUSED XPointer client_data,
                 G_GNUC_UNUSED XPointer call_data)
{
  g_print ("done\n");
}

static void
send_key (Window  window,
          KeyCode keycode,
          gint    type,
          guint   state,
          Time    timestamp)
{
  static gint n_keys = 0;

  n_keys++;

  /* Xlib recognizes the keys that come back by their number and time. */
  XEvent event = {
    .xkey = {
      .type        = type,
      .state       = state,
      .serial      = 100 + n_keys,
      .time        = timestamp,
      .display     = display,
      .window      = window,
      .root        = DefaultRootWindow (display),
      .same_screen = True,
      .keycode     = keycode
    }
  };

  /* A program that uses XIM does this with every key. */
  if (!XFilterEvent (&event, None))
    g_print ("key %d was not filtered\n", keycode);
}

static void
process_event (XIC     ic,
               XEvent *event)
{
  gchar  text[32] = "";
  KeySym keysym   = NoSymbol;
  Status status;

  if (XFilterEvent (event, None) || event->type != KeyPress)
    return;

  Xutf8LookupString (ic, &event->xkey, text, sizeof text - 1, &keysym, &status);
  if (status == XLookupChars || status == XLookupBoth)
    g_print ("text %s\n", text);
  /* Xlib may also pass on an event without a key, for text that is gone by then. */
  else if (keysym != NoSymbol)
    g_print ("key %s\n", XKeysymToString (keysym));
}

/* Commands: "key NAME", "keycode NUMBER", "shift-space", "release-space", "repeat-space",
 * "focus", "unfocus", "replace", "reset", "destroy", "window X Y", "move X Y",
 * "resize W H", "close-child", "spot X Y" and "quit" */
static XIC
run_command (XIC          ic,
             Window       window,
             const gchar *command)
{
  gint x, y, keycode;
  static Time timestamp;
  timestamp += 1000;

  if (g_str_has_prefix (command, "key "))
  {
    KeySym keysym = XStringToKeysym (command + strlen ("key "));

    send_key (window, XKeysymToKeycode (display, keysym), KeyPress, 0, timestamp);
  }
  else if (sscanf (command, "keycode %d", &keycode) == 1)
  {
    send_key (window, keycode, KeyPress, 0, timestamp);
  }
  else if (strcmp (command, "shift-space") == 0)
  {
    send_key (window, XKeysymToKeycode (display, XK_space), KeyPress, ShiftMask, timestamp);
  }
  else if (strcmp (command, "release-space") == 0)
  {
    send_key (window, XKeysymToKeycode (display, XK_space), KeyRelease, 0, timestamp);
  }
  else if (strcmp (command, "repeat-space") == 0)
  {
    KeyCode code = XKeysymToKeycode (display, XK_space);
    send_key (window, code, KeyRelease, 0, timestamp);
    send_key (window, code, KeyPress, 0, timestamp);
  }
  else if (strcmp (command, "focus") == 0)
  {
    XSetICFocus (ic);
  }
  else if (strcmp (command, "unfocus") == 0)
  {
    XUnsetICFocus (ic);
  }
  else if (strcmp (command, "replace") == 0)
  {
    XIC other = XCreateIC (XIMOfIC (ic), XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                           XNClientWindow, window, NULL);

    g_assert_nonnull (other);
    XSetICFocus (other);
    XUnsetICFocus (ic);
    XDestroyIC (ic);
    g_print ("replaced\n");
    return other;
  }
  else if (strcmp (command, "reset") == 0)
  {
    gchar *text = Xutf8ResetIC (ic);

    g_print ("reset %s\n", text);
    XFree (text);
  }
  else if (strcmp (command, "destroy") == 0)
  {
    XDestroyIC (ic);
  }
  else if (sscanf (command, "window %d %d", &x, &y) == 2)
  {
    /* The text goes on in another part of the program. */
    child = XCreateSimpleWindow (display, window, x, y, 50, 30, 0, 0, 0);
    XMapWindow (display, child);
    XSetICValues (ic, XNFocusWindow, child, NULL);
  }
  else if (strcmp (command, "close-child") == 0)
  {
    XDestroyWindow (display, child);
    child = None;
  }
  else if (sscanf (command, "move %d %d", &x, &y) == 2)
  {
    XMoveWindow (display, window, x, y);
  }
  else if (sscanf (command, "resize %d %d", &x, &y) == 2)
  {
    XResizeWindow (display, window, x, y);
  }
  else if (sscanf (command, "spot %d %d", &x, &y) == 2)
  {
    XPoint        spot = { x, y };
    XVaNestedList list = XVaCreateNestedList (0, XNSpotLocation, &spot, NULL);

    XSetICValues (ic, XNPreeditAttributes, list, NULL);
    XFree (list);
  }

  return ic;
}

static int
run_program (const gchar *style_name)
{
  XIMStyle      style = strcmp (style_name, "callbacks") == 0 ? XIMPreeditCallbacks :
                        strcmp (style_name, "position") == 0 ? XIMPreeditPosition :
                                                               XIMPreeditNothing;
  XPoint        spot  = { 0, 0 };
  XIMCallback   start = { NULL, (XIMProc) (void *) on_preedit_start };
  XIMCallback   draw  = { NULL, (XIMProc) (void *) on_preedit_draw };
  XIMCallback   done  = { NULL, (XIMProc) (void *) on_preedit_done };
  XVaNestedList list;

  setlocale (LC_ALL, "C.UTF-8");
  XSetLocaleModifiers ("@im=nimfx");
  display = XOpenDisplay (NULL);

  XSetWindowAttributes attributes = { .override_redirect = True };
  Window               window     = XCreateWindow (display, DefaultRootWindow (display), 100, 200,
                                                   300, 150, 0, 0, InputOutput, CopyFromParent,
                                                   CWOverrideRedirect, &attributes);
  XIM                  im         = XOpenIM (display, NULL, NULL, NULL);

  if (im == NULL)
  {
    g_print ("no input method\n");
    return 1;
  }

  XMapWindow (display, window);

  if (style == XIMPreeditPosition)
  {
    /* Every X server has this font. */
    gchar   **missing = NULL;
    gchar    *replacement;
    gint      n_missing;
    XFontSet  fonts = XCreateFontSet (display, "fixed", &missing, &n_missing, &replacement);

    if (missing)
      XFreeStringList (missing);
    list = XVaCreateNestedList (0, XNSpotLocation, &spot, XNFontSet, fonts, NULL);
  }
  else
    list = XVaCreateNestedList (0, XNPreeditStartCallback, &start, XNPreeditDrawCallback, &draw,
                                XNPreeditDoneCallback, &done, XNPreeditCaretCallback, &done, NULL);

  XIC ic = style == XIMPreeditNothing ?
    XCreateIC (im, XNInputStyle, style | XIMStatusNothing, XNClientWindow, window, NULL) :
    XCreateIC (im, XNInputStyle, style | XIMStatusNothing, XNClientWindow, window,
               XNFocusWindow, window, XNPreeditAttributes, list, NULL);

  g_print (ic ? "ready\n" : "no input context\n");

  GIOChannel *commands = g_io_channel_unix_new (0);
  GPollFD     fds[2]   = {
    { .fd = 0, .events = G_IO_IN | G_IO_HUP },
    { .fd = ConnectionNumber (display), .events = G_IO_IN }
  };

  while (ic)
  {
    while (XPending (display) > 0)
    {
      XEvent event;

      XNextEvent (display, &event);
      process_event (ic, &event);
    }

    /* The channel may have read several commands at once. */
    if (!(g_io_channel_get_buffer_condition (commands) & G_IO_IN))
      g_poll (fds, 2, -1);
    else
      fds[0].revents = G_IO_IN;

    if (fds[0].revents)
    {
      g_autofree gchar *command = NULL;
      gsize             end     = 0;

      g_io_channel_read_line (commands, &command, NULL, &end, NULL);
      if (command == NULL || g_str_has_prefix (command, "quit"))
        break;
      command[end] = '\0';
      ic = run_command (ic, window, command);
    }
  }

  g_io_channel_unref (commands);
  XFree (list);
  /* Without closing anything, like a program that crashes */

  return 0;
}

/* The server */

typedef struct
{
  NimfxXim         *xim;
  GSubprocess      *program;
  GDataInputStream *output;
} Fixture;

static gboolean
on_timeout (gpointer user_data)
{
  *(gboolean *) user_data = TRUE;

  return G_SOURCE_CONTINUE;
}

/* Runs the main loop until something is true, or fails. */
static void
wait_until (gboolean (* is_true) (gpointer data),
            gpointer    data)
{
  gboolean is_late = FALSE;
  guint    timeout = g_timeout_add_seconds (10, on_timeout, &is_late);

  while (!is_true (data) && !is_late)
    g_main_context_iteration (NULL, TRUE);

  g_assert_false (is_late);
  g_source_remove (timeout);
}

static gboolean
has_result (gpointer data)
{
  return *(GAsyncResult **) data != NULL;
}

static void
on_line_read (G_GNUC_UNUSED GObject *source,
              GAsyncResult          *result,
              gpointer               user_data)
{
  g_set_object ((GAsyncResult **) user_data, result);
}

static void
expect_line (Fixture     *fixture,
             const gchar *expected)
{
  g_autoptr(GAsyncResult) result = NULL;

  g_data_input_stream_read_line_async (fixture->output, G_PRIORITY_DEFAULT, NULL,
                                       on_line_read, &result);
  wait_until (has_result, &result);

  g_autofree gchar *line =
    g_data_input_stream_read_line_finish_utf8 (fixture->output, result, NULL, NULL);

  g_assert_cmpstr (line, ==, expected);
}

static void
send_command (Fixture     *fixture,
              const gchar *command)
{
  g_autofree gchar *line = g_strconcat (command, "\n", NULL);

  g_assert_true (g_output_stream_write_all (g_subprocess_get_stdin_pipe (fixture->program),
                                            line, strlen (line), NULL, NULL, NULL));
}

static NimfxServiceIC *
get_context (Fixture *fixture)
{
  GHashTableIter iter;
  gpointer       ic;

  g_hash_table_iter_init (&iter, fixture->xim->ics);
  g_assert_true (g_hash_table_iter_next (&iter, NULL, &ic));

  return ic;
}

static NimfxEngine *
get_engine (Fixture *fixture)
{
  return nimfx_service_ic_get_engine (get_context (fixture));
}

/* Returns FALSE without an X server. */
static gboolean
fixture_set_up (Fixture     *fixture,
                const gchar *style)
{
  Display *x_server = XOpenDisplay (NULL);

  if (x_server == NULL)
  {
    g_test_skip ("no X11 display");
    return FALSE;
  }

  XCloseDisplay (x_server);

  g_autoptr(GSubprocessLauncher) launcher =
    g_subprocess_launcher_new (G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE);

  fixture->xim = g_object_new (xim_type, NULL);
  g_assert_true (nimfx_service_start (NIMFX_SERVICE (fixture->xim)));

  fixture->program = g_subprocess_launcher_spawn (launcher, NULL, "/proc/self/exe",
                                                  "--program", style, NULL);
  fixture->output  = g_data_input_stream_new (g_subprocess_get_stdout_pipe (fixture->program));
  expect_line (fixture, "ready");

  nimfx_service_ic_add_engine (get_context (fixture),
                               g_object_new (test_engine_get_type (), "id", "test",
                                             "context", get_context (fixture), NULL));

  return TRUE;
}

static gboolean
has_no_context (gpointer fixture)
{
  return g_hash_table_size (((Fixture *) fixture)->xim->ics) == 0;
}

static void
fixture_tear_down (Fixture *fixture)
{
  send_command (fixture, "quit");
  g_assert_true (g_subprocess_wait_check (fixture->program, NULL, NULL));
  wait_until (has_no_context, fixture);

  g_object_unref (fixture->output);
  g_object_unref (fixture->program);
  g_object_unref (fixture->xim);
}

static gboolean
has_pending_key (G_GNUC_UNUSED gpointer data)
{
  return n_pending > 0;
}

static void
finish_key (Fixture  *fixture,
            gboolean  handled)
{
  wait_until (has_pending_key, NULL);
  n_pending--;
  nimfx_engine_finish_event (get_engine (fixture), handled);
}

static void
test_keys (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "nothing"))
    return;

  send_command (&fixture, "key a");
  expect_line (&fixture, "text a");
  send_command (&fixture, "key c");
  expect_line (&fixture, "text 한");
  send_command (&fixture, "key Left");
  expect_line (&fixture, "key Left");

  fixture_tear_down (&fixture);
}

/* The program gets the keys in the order in which the user pressed them. */
static void
test_pending_keys (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "nothing"))
    return;

  send_command (&fixture, "key w");
  send_command (&fixture, "key a");
  finish_key (&fixture, FALSE);
  expect_line (&fixture, "text w");
  expect_line (&fixture, "text a");

  send_command (&fixture, "key w");
  send_command (&fixture, "key b");
  finish_key (&fixture, TRUE);
  expect_line (&fixture, "text b");

  /* The program goes away before the answer. */
  send_command (&fixture, "key w");
  wait_until (has_pending_key, NULL);
  n_pending = 0;

  fixture_tear_down (&fixture);
}

static void
test_held_shortcut (void)
{
  Fixture      fixture;
  NimfxServer *server = g_object_new (NIMFX_TYPE_SERVER, NULL);

  nimfx_test_add_language (server, NIMFX_SYSTEM_KEYBOARD_ID, test_engine_get_type ());
  nimfx_test_add_language (server, "test", test_engine_get_type ());

  if (fixture_set_up (&fixture, "callbacks"))
  {
    NimfxServiceIC *ic = get_context (&fixture);

    send_command (&fixture, "focus");
    send_command (&fixture, "key p");
    expect_line (&fixture, "start");
    expect_line (&fixture, "draw 0 1 가나");
    send_command (&fixture, "shift-space");
    expect_line (&fixture, "text 가나");
    expect_line (&fixture, "draw 2 0 ");
    expect_line (&fixture, "done");
    g_assert_cmpstr (nimfx_service_ic_get_engine_id (ic), ==, NIMFX_SYSTEM_KEYBOARD_ID);

    /* XKB can repeat the press without sending an intervening release.
     * Here the user also releases Shift before Space. */
    send_command (&fixture, "shift-space");
    send_command (&fixture, "key space");
    /* Core X11 instead sends a release and a press with the same time. */
    send_command (&fixture, "repeat-space");
    send_command (&fixture, "repeat-space");
    send_command (&fixture, "release-space");
    send_command (&fixture, "key c");
    expect_line (&fixture, "text c");
    g_assert_cmpstr (nimfx_service_ic_get_engine_id (ic), ==, NIMFX_SYSTEM_KEYBOARD_ID);

    send_command (&fixture, "shift-space");
    send_command (&fixture, "release-space");
    send_command (&fixture, "key c");
    send_command (&fixture, "key c");
    expect_line (&fixture, "text 한");
    expect_line (&fixture, "text 한");

    /* The other window receives the release. */
    send_command (&fixture, "shift-space");
    send_command (&fixture, "unfocus");
    send_command (&fixture, "focus");
    send_command (&fixture, "shift-space");
    send_command (&fixture, "release-space");
    send_command (&fixture, "key c");
    expect_line (&fixture, "text 한");

    fixture_tear_down (&fixture);
  }
  g_assert_finalize_object (server);
}

static void
test_preedit (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "callbacks"))
    return;

  g_assert_true (nimfx_service_ic_get_use_preedit (get_context (&fixture)));
  send_command (&fixture, "key p");
  expect_line (&fixture, "start");
  expect_line (&fixture, "draw 0 1 가나");
  send_command (&fixture, "key q");
  expect_line (&fixture, "draw 2 0 ");
  expect_line (&fixture, "done");

  fixture_tear_down (&fixture);
}

/* The program gets the text once, as the result of the reset. */
static void
test_reset (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "callbacks"))
    return;

  send_command (&fixture, "key p");
  expect_line (&fixture, "start");
  expect_line (&fixture, "draw 0 1 가나");
  send_command (&fixture, "reset");
  expect_line (&fixture, "reset 가나");
  /* Xlib calls the callbacks before the next event. */
  send_command (&fixture, "key a");
  expect_line (&fixture, "draw 2 0 ");
  expect_line (&fixture, "done");
  expect_line (&fixture, "text a");

  fixture_tear_down (&fixture);
}

/* A click on another window ends the composition. */
static void
test_focus_out (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "callbacks"))
    return;

  send_command (&fixture, "focus");
  send_command (&fixture, "key p");
  expect_line (&fixture, "start");
  expect_line (&fixture, "draw 0 1 가나");
  send_command (&fixture, "unfocus");
  expect_line (&fixture, "text 가나");
  expect_line (&fixture, "draw 2 0 ");
  expect_line (&fixture, "done");

  /* The program closes the window but goes on. */
  send_command (&fixture, "destroy");
  wait_until (has_no_context, &fixture);

  fixture_tear_down (&fixture);
}

/* The program keeps the text that is being composed when the server ends. */
static void
test_server_ends (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "callbacks"))
    return;

  send_command (&fixture, "key p");
  expect_line (&fixture, "start");
  expect_line (&fixture, "draw 0 1 가나");
  nimfx_service_ic_reset (get_context (&fixture));
  nimfx_service_stop (NIMFX_SERVICE (fixture.xim));
  expect_line (&fixture, "text 가나");
  expect_line (&fixture, "draw 2 0 ");
  expect_line (&fixture, "done");

  fixture_tear_down (&fixture);
}

static gboolean
has_cursor_location (gpointer fixture)
{
  return nimfx_service_ic_get_cursor_location (get_context (fixture))->height > 0;
}

static gboolean
has_new_spot (gpointer fixture)
{
  return nimfx_service_ic_get_cursor_location (get_context (fixture))->y == 200 + 20;
}

static gboolean
is_below_new_window (gpointer fixture)
{
  return nimfx_service_ic_get_cursor_location (get_context (fixture))->y == 200 + 40 + 30;
}

static gboolean
is_below_moved_child (gpointer fixture)
{
  const NimfxRectangle *area = nimfx_service_ic_get_cursor_location (get_context (fixture));

  return area->x == 260 + 30 && area->y == 340 + 40 + 30;
}

/* The locations are in device pixels. The text size of the desktop does not
 * matter, although it is a resolution. */
static void
test_cursor_location (void)
{
  const gchar *resources = "Xft.dpi:\t120\n";
  Display     *x_server  = XOpenDisplay (NULL);
  Fixture      fixture;

  if (x_server == NULL)
  {
    g_test_skip ("no X11 display");
    return;
  }

  XChangeProperty (x_server, DefaultRootWindow (x_server), XA_RESOURCE_MANAGER, XA_STRING, 8,
                   PropModeReplace, (const unsigned char *) resources, strlen (resources));
  XSync (x_server, False);

  /* Without a spot the popup is below the window. */
  g_assert_true (fixture_set_up (&fixture, "nothing"));
  send_command (&fixture, "focus");
  wait_until (has_cursor_location, &fixture);

  const NimfxRectangle *location =
    nimfx_service_ic_get_cursor_location (get_context (&fixture));

  g_assert_cmpint (location->x, ==, 100);
  g_assert_cmpint (location->y, ==, 200 + 150);

  send_command (&fixture, "window 30 40");
  wait_until (is_below_new_window, &fixture);
  location = nimfx_service_ic_get_cursor_location (get_context (&fixture));
  g_assert_cmpint (location->x, ==, 100 + 30);
  send_command (&fixture, "move 260 340");
  wait_until (is_below_moved_child, &fixture);
  fixture_tear_down (&fixture);

  g_assert_true (fixture_set_up (&fixture, "position"));
  send_command (&fixture, "spot 10 20");
  wait_until (has_new_spot, &fixture);
  g_assert_cmpint (nimfx_service_ic_get_cursor_location (get_context (&fixture))->x, ==, 100 + 10);
  fixture_tear_down (&fixture);

  XCloseDisplay (x_server);
}

static gboolean
has_preedit (gpointer fixture)
{
  return g_str_equal (nimfx_engine_get_preedit (get_engine (fixture)), "가나");
}

/* The focus and the spot stay the same when the user drags the window. */
static void
test_window_geometry (gconstpointer data)
{
  Fixture      fixture;
  const gchar *style    = data;
  gboolean     has_spot = g_str_equal (style, "position");

  if (!fixture_set_up (&fixture, style))
    return;

  send_command (&fixture, "focus");
  if (has_spot)
    send_command (&fixture, "spot 10 20");
  send_command (&fixture, "key p");
  wait_until (has_preedit, &fixture);
  send_command (&fixture, has_spot ? "move 270 350" : "resize 380 240");

  /* Xlib delivers the geometry change before this key. */
  send_command (&fixture, "key w");
  finish_key (&fixture, TRUE);
  const NimfxRectangle *area = nimfx_service_ic_get_cursor_location (get_context (&fixture));

  g_assert_cmpint (area->x, ==, has_spot ? 270 + 10 : 100);
  g_assert_cmpint (area->y, ==, has_spot ? 350 + 20 : 200 + 240);
  g_assert_true (has_preedit (&fixture));
  fixture_tear_down (&fixture);
}

static long
event_mask (Fixture *fixture,
            Window   window)
{
  XWindowAttributes attrs;

  g_assert_true (XGetWindowAttributes (fixture->xim->display, window, &attrs));
  return attrs.your_event_mask;
}

static gboolean
child_closed (gpointer fixture)
{
  return NIMFX_XIM_IC (get_context (fixture))->focus_window == None;
}

static gboolean
is_below_moved_window (gpointer fixture)
{
  return nimfx_service_ic_get_cursor_location (get_context (fixture))->y == 340 + 150;
}

static void
test_closed_child (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "nothing"))
    return;

  send_command (&fixture, "focus");
  send_command (&fixture, "window 30 40");
  wait_until (is_below_new_window, &fixture);
  NimfxXimIC *xic = NIMFX_XIM_IC (get_context (&fixture));

  g_assert_cmpint (nimfx_key_event_type (&xic->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_PRESS);
  send_command (&fixture, "close-child");
  wait_until (child_closed, &fixture);
  const NimfxRectangle *area = nimfx_service_ic_get_cursor_location (get_context (&fixture));

  g_assert_cmpint (area->x, ==, 100);
  g_assert_cmpint (area->y, ==, 200 + 150);
  g_assert_cmpint (nimfx_key_event_type (&xic->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_PRESS);
  send_command (&fixture, "move 260 340");
  wait_until (is_below_moved_window, &fixture);
  fixture_tear_down (&fixture);
}

static gboolean
is_unwatched (gpointer fixture)
{
  Window window = NIMFX_XIM_IC (get_context (fixture))->client_window;

  return !(event_mask (fixture, window) & StructureNotifyMask);
}

static void
test_nested_window (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "nothing"))
    return;

  send_command (&fixture, "focus");
  send_command (&fixture, "window 30 40");
  wait_until (is_below_new_window, &fixture);
  Display    *dpy = fixture.xim->display;
  NimfxXimIC *xic = NIMFX_XIM_IC (get_context (&fixture));
  Window      box = XCreateSimpleWindow (dpy, xic->client_window, 0, 0, 150, 100, 0, 0, 0);

  /* A pane is inserted around the existing text field and then moves. */
  XMapWindow (dpy, box);
  XReparentWindow (dpy, xic->focus_window, box, 30, 40);
  XSync (dpy, False);
  while (g_main_context_iteration (NULL, FALSE))
    ;
  XMoveWindow (dpy, box, 10, 12);
  XSync (dpy, False);
  while (g_main_context_iteration (NULL, FALSE))
    ;

  const NimfxRectangle *area = nimfx_service_ic_get_cursor_location (get_context (&fixture));

  g_assert_cmpint (area->x, ==, 100 + 10 + 30);
  g_assert_cmpint (area->y, ==, 200 + 12 + 40 + 30);
  g_assert_cmphex (event_mask (&fixture, box), ==, StructureNotifyMask);

  XReparentWindow (dpy, xic->focus_window, xic->client_window, 30, 40);
  XFlush (dpy);
  wait_until (is_below_new_window, &fixture);
  g_assert_cmphex (event_mask (&fixture, box), ==, NoEventMask);
  XDestroyWindow (dpy, box);
  XSync (dpy, False);
  fixture_tear_down (&fixture);
}

static void
test_shared_window (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "nothing"))
    return;

  NimfxXimIC *xic    = NIMFX_XIM_IC (get_context (&fixture));
  Window      client = xic->client_window;

  XSelectInput (fixture.xim->display, client, PropertyChangeMask);
  send_command (&fixture, "focus");
  send_command (&fixture, "window 30 40");
  wait_until (is_below_new_window, &fixture);
  Window prior_child = xic->focus_window;

  g_assert_cmphex (event_mask (&fixture, client), ==, PropertyChangeMask | StructureNotifyMask);
  g_assert_cmphex (event_mask (&fixture, prior_child), ==, StructureNotifyMask);

  /* The new context gets focus before the old one loses it. */
  send_command (&fixture, "replace");
  expect_line (&fixture, "replaced");
  g_assert_cmphex (event_mask (&fixture, prior_child), ==, NoEventMask);
  g_assert_cmphex (event_mask (&fixture, client), ==, PropertyChangeMask | StructureNotifyMask);
  send_command (&fixture, "move 260 340");
  wait_until (is_below_moved_window, &fixture);
  send_command (&fixture, "unfocus");
  wait_until (is_unwatched, &fixture);
  g_assert_cmphex (event_mask (&fixture, client), ==, PropertyChangeMask);

  XSelectInput (fixture.xim->display, client, StructureNotifyMask);
  send_command (&fixture, "focus");
  send_command (&fixture, "destroy");
  wait_until (has_no_context, &fixture);
  g_assert_cmphex (event_mask (&fixture, client), ==, StructureNotifyMask);
  fixture_tear_down (&fixture);
}

/* The user changes the keyboard layout while the server runs. */
static void
test_new_keyboard_layout (void)
{
  Fixture fixture;

  if (!fixture_set_up (&fixture, "nothing"))
    return;

  Display          *x_server       = XOpenDisplay (NULL);
  KeyCode           keycode        = XKeysymToKeycode (x_server, XK_a);
  KeySym            old_symbols[2] = { XK_a, XK_A };
  KeySym            new_symbols[2] = { XK_c, XK_C };
  g_autofree gchar *command        = g_strdup_printf ("keycode %d", keycode);

  send_command (&fixture, command);
  expect_line (&fixture, "text a");

  XChangeKeyboardMapping (x_server, keycode, 2, new_symbols, 1);
  XSync (x_server, False);
  send_command (&fixture, command);
  expect_line (&fixture, "text 한");

  XChangeKeyboardMapping (x_server, keycode, 2, old_symbols, 1);
  XCloseDisplay (x_server);
  fixture_tear_down (&fixture);
}

int
main (int argc, char **argv)
{
  if (argc == 3 && strcmp (argv[1], "--program") == 0)
    return run_program (argv[2]);

  g_test_init (&argc, &argv, NULL);
  gchar *schemas = nimfx_test_use_schemas (SCHEMA_SRCDIR);
  xim_type = nimfx_test_register_engine (module_register_type, module_get_type);
  g_test_add_func ("/xim/keys", test_keys);
  g_test_add_func ("/xim/pending-keys", test_pending_keys);
  g_test_add_func ("/xim/held-shortcut", test_held_shortcut);
  g_test_add_func ("/xim/preedit", test_preedit);
  g_test_add_func ("/xim/reset", test_reset);
  g_test_add_func ("/xim/focus-out", test_focus_out);
  g_test_add_func ("/xim/server-ends", test_server_ends);
  g_test_add_func ("/xim/cursor-location", test_cursor_location);
  g_test_add_data_func ("/xim/move-while-composing", "position", test_window_geometry);
  g_test_add_data_func ("/xim/resize-while-composing", "nothing", test_window_geometry);
  g_test_add_func ("/xim/closed-child", test_closed_child);
  g_test_add_func ("/xim/nested-window", test_nested_window);
  g_test_add_func ("/xim/shared-window", test_shared_window);
  g_test_add_func ("/xim/new-keyboard-layout", test_new_keyboard_layout);

  gint status = g_test_run ();
  nimfx_test_remove_schemas (schemas);
  return status;
}

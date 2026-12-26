/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

/* What the modules for GTK 3 and for GTK 4 have in common. This file is built for both. */

#include <gtk/gtk.h>

#if GTK_MAJOR_VERSION >= 4
#include "im-nimfx-gtk4.c"
#else
#include "im-nimfx.c"
#endif
#include "nimfx-test-schemas.h"
#include "nimfx-test-server.h"
#include "test-type-module.h"

#if GTK_MAJOR_VERSION < 4 || defined(HAVE_GTK4_X11)
static void
pump (guint milliseconds)
{
  gint64 end = g_get_monotonic_time () + milliseconds * G_TIME_SPAN_MILLISECOND;

  do
  {
    while (g_main_context_iteration (NULL, FALSE));
    g_usleep (1000);
  } while (g_get_monotonic_time () < end);
}

/* Window managers leave these windows alone, and place other windows as they like. */
#if GTK_MAJOR_VERSION >= 4
static GtkWidget *
open_window (GtkIMContext *context)
{
  GtkWidget           *window     = gtk_window_new ();
  XSetWindowAttributes attributes = { .override_redirect = True };

  G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  gtk_widget_realize (window);
  XChangeWindowAttributes (gdk_x11_display_get_xdisplay (gdk_display_get_default ()),
                           gdk_x11_surface_get_xid (gtk_native_get_surface (GTK_NATIVE (window))),
                           CWOverrideRedirect, &attributes);
  G_GNUC_END_IGNORE_DEPRECATIONS
  gtk_window_present (GTK_WINDOW (window));
  gtk_im_context_set_client_widget (context, window);

  return window;
}

static void
move_window (GtkWidget *window, gint x, gint y)
{
  G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  XMoveWindow (gdk_x11_display_get_xdisplay (gdk_display_get_default ()),
               gdk_x11_surface_get_xid (gtk_native_get_surface (GTK_NATIVE (window))), x, y);
  G_GNUC_END_IGNORE_DEPRECATIONS
  /* GTK 4 does not tell the module about it. */
  pump (NIMFX_GTK4_CURSOR_BASE_TTL_US / 1000 + 50);
}

static void
close_window (GtkWidget *window)
{
  gtk_window_destroy (GTK_WINDOW (window));
}
#else
static GtkWidget *
open_window (GtkIMContext *context)
{
  GtkWidget *window = gtk_window_new (GTK_WINDOW_POPUP);

  gtk_widget_show (window);
  gtk_im_context_set_client_window (context, gtk_widget_get_window (window));

  return window;
}

static void
move_window (GtkWidget *window, gint x, gint y)
{
  gint current_x, current_y;

  gtk_window_move (GTK_WINDOW (window), x, y);
  for (guint i = 0; i < 500; i++)
  {
    pump (1);
    gdk_window_get_position (gtk_widget_get_window (window), &current_x, &current_y);
    if (current_x == x && current_y == y)
      break;
  }
}

static void
close_window (GtkWidget *window)
{
  gtk_widget_destroy (window);
}
#endif

/* The candidates appear next to the cursor, also after the window has moved. The
 * module keeps the place of the window to save a round trip to the X server for each
 * key, so it must notice a move. */
static void
test_window_moves (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  GdkRectangle  area    = { 10, 20, 0, 20 };

  gtk_im_context_focus_in (context);
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);

  /* The server gets the same place only once. */
  move_window (window, 100, 50);
  gtk_im_context_set_cursor_location (context, &area);
  gtk_im_context_set_cursor_location (context, &area);
  test_server_assert_requests (server, "A.cursor(110)", TRUE);

  move_window (window, 200, 80);
  gtk_im_context_set_cursor_location (context, &area);
  gtk_im_context_set_cursor_location (context, &area);
  test_server_assert_requests (server, "A.cursor(210)", TRUE);

  gtk_im_context_focus_out (context);
  test_server_assert_requests (server, "A.focus-out", TRUE);

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

static gboolean
send_key (GtkIMContext    *context,
          GtkWidget       *window,
          guint            keyval,
          GdkModifierType  state,
          gboolean         press)
{
  GdkDisplay *display = gtk_widget_get_display (window);
  GdkDevice  *device  = gdk_seat_get_keyboard (gdk_display_get_default_seat (display));
#if GTK_MAJOR_VERSION >= 4
  g_autofree GdkKeymapKey *keys = NULL;
  gint n_keys;

  g_assert_true (gdk_display_map_keyval (display, keyval, &keys, &n_keys));
  if (keys[0].level == 1)
    state |= GDK_SHIFT_MASK;
  return gtk_im_context_filter_key (context, press,
                                    gtk_native_get_surface (GTK_NATIVE (window)),
                                    device, GDK_CURRENT_TIME, keys[0].keycode,
                                    state, keys[0].group);
#else
  GdkEvent *event = gdk_event_new (press ? GDK_KEY_PRESS : GDK_KEY_RELEASE);

  event->key.window = g_object_ref (gtk_widget_get_window (window));
  event->key.state  = state;
  event->key.keyval = keyval;
  gdk_event_set_device (event, device);
  gboolean handled = gtk_im_context_filter_keypress (context, &event->key);
  gdk_event_free (event);
  return handled;
#endif
}

static void
enter_unicode (GtkIMContext *context, GtkWidget *window, const gchar *digits)
{
  GdkModifierType modifiers = GDK_CONTROL_MASK | GDK_SHIFT_MASK;

  g_assert_true (send_key (context, window, GDK_KEY_U, modifiers, TRUE));
  send_key (context, window, GDK_KEY_Control_L, modifiers, FALSE);
  send_key (context, window, GDK_KEY_Shift_L, GDK_SHIFT_MASK, FALSE);
  for (const gchar *p = digits; *p; p++)
    g_assert_true (send_key (context, window, *p, 0, TRUE));
}

static void
read_preedit (GtkIMContext *context, gchar **text)
{
  g_free (*text);
  gtk_im_context_get_preedit_string (context, text, NULL, NULL);
}

static void
record_commit (G_GNUC_UNUSED GtkIMContext *context, const gchar *text, GString *commits)
{
  g_string_append (commits, text);
}

static void
test_unicode (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  g_autofree gchar *preedit = NULL;
  g_autoptr(GString) commits = g_string_new (NULL);
  PangoAttrList *attrs;
  PangoAttrIterator *iter;
  gint cursor;

  g_signal_connect (context, "preedit-changed", G_CALLBACK (read_preedit), &preedit);
  g_signal_connect (context, "commit", G_CALLBACK (record_commit), commits);
  gtk_im_context_focus_in (context);

  enter_unicode (context, window, "4671");
  g_assert_cmpstr (preedit, ==, "u4671");
  gtk_im_context_get_preedit_string (context, NULL, &attrs, &cursor);
  g_assert_cmpint (cursor, ==, 5);
  iter = pango_attr_list_get_iterator (attrs);
  g_assert_nonnull (pango_attr_iterator_get (iter, PANGO_ATTR_UNDERLINE));
  pango_attr_iterator_destroy (iter);
  pango_attr_list_unref (attrs);
  g_assert_true (send_key (context, window, GDK_KEY_Return, 0, TRUE));
  g_assert_cmpstr (commits->str, ==, "\u4671");
  g_assert_cmpstr (preedit, ==, "");

  /* The server handles letters, but GTK needs the e in 00e9. */
  g_assert_true (send_key (context, window, GDK_KEY_a, 0, TRUE));
  g_assert_cmpstr (preedit, ==, "a");
  gulong reset = g_signal_connect_swapped (context, "commit",
                                            G_CALLBACK (gtk_im_context_reset), context);
  enter_unicode (context, window, "00e9");
  g_signal_handler_disconnect (context, reset);
  g_assert_cmpstr (commits->str, ==, "\u4671a");
  g_assert_cmpstr (preedit, ==, "u00e9");
  g_assert_true (send_key (context, window, GDK_KEY_Return, 0, TRUE));
  g_assert_cmpstr (commits->str, ==, "\u4671aé");

  enter_unicode (context, window, "12");
  gtk_im_context_reset (context);
  g_assert_cmpstr (preedit, ==, "");
  enter_unicode (context, window, "34");
  g_assert_cmpstr (preedit, ==, "u34");
  gtk_im_context_focus_out (context);
  g_assert_cmpstr (preedit, ==, "");
  gtk_im_context_focus_in (context);
  g_assert_true (send_key (context, window, GDK_KEY_b, 0, TRUE));
  g_assert_cmpstr (preedit, ==, "b");
  g_signal_connect_swapped (context, "commit", G_CALLBACK (gtk_im_context_focus_out), context);
  enter_unicode (context, window, "");
  g_assert_cmpstr (preedit, ==, "");
  g_assert_cmpstr (commits->str, ==, "\u4671aéb");

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

#if GTK_MAJOR_VERSION >= 4
static void
test_dispose_during_compose (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);

  gtk_im_context_focus_in (context);
  g_assert_true (send_key (context, window, GDK_KEY_a, 0, TRUE));
  g_signal_connect_swapped (context, "commit", G_CALLBACK (g_object_run_dispose), context);
  send_key (context, window, GDK_KEY_U, GDK_CONTROL_MASK | GDK_SHIFT_MASK, TRUE);
  g_assert_true (NIMFX_GTK4_IM_CONTEXT (context)->is_destroying);
  g_assert_cmpint (NIMFX_GTK4_IM_CONTEXT (context)->compose, ==, NIMFX_GTK_COMPOSE_IDLE);
  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}
#endif

static void
test_buffered_compose (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  g_autoptr(GString) commits = g_string_new (NULL);
#if GTK_MAJOR_VERSION >= 4
  GtkIMContext *simple = NIMFX_GTK4_IM_CONTEXT (context)->simple;
#else
  GtkIMContext *simple = NIMFX_GTK_IM_CONTEXT (context)->simple;
#endif

  g_signal_connect (context, "commit", G_CALLBACK (record_commit), commits);
  gtk_im_context_focus_in (context);
  for (guint i = 0; i < 2; i++)
  {
    /* Simulate a compose prefix that GTK buffers before it shows any text. */
    g_signal_handlers_block_by_func (simple, on_preedit_start, context);
    enter_unicode (context, window, "");
    g_signal_handlers_unblock_by_func (simple, on_preedit_start, context);
    if (i == 0)
      gtk_im_context_reset (context);
    else
    {
      gtk_im_context_focus_out (context);
      gtk_im_context_focus_in (context);
    }
    g_assert_true (send_key (context, window, GDK_KEY_4, 0, TRUE));
    g_assert_cmpstr (commits->str, ==, "4");
    g_string_truncate (commits, 0);
  }
  gtk_im_context_focus_out (context);
  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

static NimfxStatus
commit_before_compose (guint32 key, GByteArray *reply)
{
  if (key == GDK_KEY_U)
    test_server_put_text (reply, NIMFX_ACTION_COMMIT, "a");
  return NIMFX_STATUS_NOT_HANDLED;
}

static void
test_focus_lost_before_compose (gconstpointer im_context_type)
{
  test_server_answer_key = commit_before_compose;
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  g_autoptr(GString) commits = g_string_new (NULL);
  g_autofree gchar *preedit = NULL;

  g_signal_connect (context, "commit", G_CALLBACK (record_commit), commits);
  g_signal_connect_swapped (context, "commit", G_CALLBACK (gtk_im_context_focus_out), context);
  g_signal_connect (context, "preedit-changed", G_CALLBACK (read_preedit), &preedit);
  gtk_im_context_focus_in (context);
  gboolean handled = send_key (context, window, GDK_KEY_U,
                               GDK_CONTROL_MASK | GDK_SHIFT_MASK, TRUE);
  g_assert_cmpstr (commits->str, ==, "a");
  g_assert_null (preedit);
  g_assert_false (handled);

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
  test_server_answer_key = NULL;
}

static void
leave_password_field (GtkIMContext *context)
{
  g_object_set (context, "input-purpose", GTK_INPUT_PURPOSE_PASSWORD, NULL);
}

static void
hide_preedit (GtkIMContext *context)
{
  gtk_im_context_set_use_preedit (context, FALSE);
}

static void
drop_context (G_GNUC_UNUSED GtkIMContext *context,
              GtkIMContext              **owned)
{
  g_clear_object (owned);
}

/* A program can close its text field as soon as the text of the user is complete. */
static void
test_program_drops_context (gconstpointer im_context_type)
{
  static void (*const calls[]) (GtkIMContext *) = {
    gtk_im_context_reset, gtk_im_context_focus_out, hide_preedit, leave_password_field
  };
  NimfxEvent  key    = { .key = { NIMFX_EVENT_KEY_PRESS, 0, 'a', 0 } };
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);

  for (guint i = 0; i < G_N_ELEMENTS (calls); i++)
  {
    GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);

    gtk_im_context_focus_in (context);
#if GTK_MAJOR_VERSION >= 4
    g_assert_true (nimfx_im_filter_event (NIMFX_GTK4_IM_CONTEXT (context)->im, &key));
#else
    g_assert_true (nimfx_im_filter_event (NIMFX_GTK_IM_CONTEXT (context)->im, &key));
#endif
    g_signal_connect (context, "preedit-end", G_CALLBACK (drop_context), &context);
    calls[i] (context);
    g_assert_null (context);
  }

  test_server_stop (server);
}

int
main (int argc, char **argv)
{
  gchar       *schemas = nimfx_test_use_schemas (SCHEMA_SRCDIR);
  GTypeModule *module;
  GType        type;
  gint         status;

  test_server_init ();
  test_hide_installed_modules (test_server_directory);
  g_setenv ("GDK_BACKEND", "x11", TRUE);
  g_setenv ("GDK_SCALE", "1", TRUE);
  g_setenv ("GSK_RENDERER", "cairo", TRUE);
  g_setenv ("NO_AT_BRIDGE", "1", TRUE);
  g_setenv ("GTK_A11Y", "none", TRUE);

  g_test_init (&argc, &argv, NULL);

#if GTK_MAJOR_VERSION >= 4
  if (gtk_init_check ())
#else
  if (gtk_init_check (&argc, &argv))
#endif
  {
    module = test_type_module_new ();
#if GTK_MAJOR_VERSION >= 4
    nimfx_gtk4_im_context_register_type (module);
    type = NIMFX_GTK4_TYPE_IM_CONTEXT;
#else
    nimfx_gtk_im_context_register_type (module);
    type = NIMFX_GTK_TYPE_IM_CONTEXT;
#endif
    g_test_add_data_func ("/gtk/context/window-moves", GSIZE_TO_POINTER (type),
                          test_window_moves);
    g_test_add_data_func ("/gtk/context/program-drops-context", GSIZE_TO_POINTER (type),
                          test_program_drops_context);
    g_test_add_data_func ("/gtk/context/unicode", GSIZE_TO_POINTER (type),
                          test_unicode);
#if GTK_MAJOR_VERSION >= 4
    g_test_add_data_func ("/gtk/context/dispose-during-compose", GSIZE_TO_POINTER (type),
                          test_dispose_during_compose);
#endif
    g_test_add_data_func ("/gtk/context/buffered-compose", GSIZE_TO_POINTER (type),
                          test_buffered_compose);
    g_test_add_data_func ("/gtk/context/focus-lost-before-compose", GSIZE_TO_POINTER (type),
                          test_focus_lost_before_compose);
    status = g_test_run ();
  }
  else
  {
    g_print ("There is no X server.\n");
    status = 77;
  }

  test_server_exit ();
  nimfx_test_remove_schemas (schemas);
  return status;
}
#else
int
main (void)
{
  return 77;
}
#endif

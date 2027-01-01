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

#if (GTK_MAJOR_VERSION == 3 && defined(HAVE_GTK3_X11)) || \
    (GTK_MAJOR_VERSION == 4 && defined(HAVE_GTK4_X11))
#define TEST_X11 1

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
#endif

#if GTK_MAJOR_VERSION >= 4
static GtkWidget *
open_window (GtkIMContext *context)
{
  GtkWidget *window = gtk_window_new ();
#ifdef TEST_X11
  /* Keep the window manager from moving the window during the geometry tests. */
  XSetWindowAttributes attributes = { .override_redirect = True };

  G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  gtk_widget_realize (window);
  XChangeWindowAttributes (gdk_x11_display_get_xdisplay (gdk_display_get_default ()),
                           gdk_x11_surface_get_xid (gtk_native_get_surface (GTK_NATIVE (window))),
                           CWOverrideRedirect, &attributes);
  G_GNUC_END_IGNORE_DEPRECATIONS
#endif
  gtk_window_present (GTK_WINDOW (window));
  gtk_im_context_set_client_widget (context, window);

  return window;
}

#ifdef TEST_X11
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
#endif

static void
close_window (GtkWidget *window)
{
  gtk_window_destroy (GTK_WINDOW (window));
}
#else
static GtkWidget *
open_window (GtkIMContext *context)
{
#ifdef TEST_X11
  GtkWidget *window = gtk_window_new (GTK_WINDOW_POPUP);
#else
  GtkWidget *window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  gtk_window_set_decorated (GTK_WINDOW (window), FALSE);
#endif

  gtk_widget_show (window);
  gtk_im_context_set_client_window (context, gtk_widget_get_window (window));

  return window;
}

#ifdef TEST_X11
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
#endif

static void
close_window (GtkWidget *window)
{
  gtk_widget_destroy (window);
}
#endif

#ifdef TEST_X11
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
#endif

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
  GdkKeymap *keymap = gdk_keymap_get_for_display (display);
  g_autofree GdkKeymapKey *keys = NULL;
  gint n_keys;
  GdkEvent *event = gdk_event_new (press ? GDK_KEY_PRESS : GDK_KEY_RELEASE);

  g_assert_true (gdk_keymap_get_entries_for_keyval (keymap, keyval, &keys, &n_keys));
  event->key.hardware_keycode = keys[0].keycode;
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

static gboolean
provide_surrounding (GtkIMContext *context, G_GNUC_UNUSED gpointer data)
{
#if GTK_MAJOR_VERSION >= 4
  gtk_im_context_set_surrounding_with_selection (context, "가😀나", -1, 7, 3);
#else
  gtk_im_context_set_surrounding (context, "가😀나", -1, 7);
#endif
  return TRUE;
}

static void
test_surrounding (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  g_autoptr(GString) commits = g_string_new (NULL);
  g_autofree gchar *text = NULL;
  gint cursor = 0;

  g_signal_connect (context, "retrieve-surrounding", G_CALLBACK (provide_surrounding), NULL);
  g_signal_connect (context, "commit", G_CALLBACK (record_commit), commits);
  gtk_im_context_focus_in (context);

  /* GTK uses byte offsets. The server counts characters. */
#if GTK_MAJOR_VERSION >= 4
  gint anchor = 0;
  g_assert_true (gtk_im_context_get_surrounding_with_selection (context, &text,
                                                               &cursor, &anchor));
  g_assert_cmpint (anchor, ==, 3);
#else
  g_assert_true (gtk_im_context_get_surrounding (context, &text, &cursor));
#endif
  g_assert_cmpstr (text, ==, "가😀나");
  g_assert_cmpint (cursor, ==, 7);
  g_assert_true (send_key (context, window, GDK_KEY_question, 0, TRUE));
  g_assert_cmpstr (commits->str, ==, "3,2");

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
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

static void
count_signal (G_GNUC_UNUSED GtkIMContext *context, guint *count)
{
  (*count)++;
}

static void
test_dispose_during_compose (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  guint         preedit_starts = 0;

  gtk_im_context_focus_in (context);
  g_assert_true (send_key (context, window, GDK_KEY_a, 0, TRUE));
  g_signal_connect (context, "preedit-start", G_CALLBACK (count_signal), &preedit_starts);
  g_signal_connect_swapped (context, "commit", G_CALLBACK (g_object_run_dispose), context);
  send_key (context, window, GDK_KEY_U, GDK_CONTROL_MASK | GDK_SHIFT_MASK, TRUE);
#if GTK_MAJOR_VERSION >= 4
  g_assert_true (NIMFX_GTK4_IM_CONTEXT (context)->is_destroying);
  g_assert_cmpint (NIMFX_GTK4_IM_CONTEXT (context)->compose, ==, NIMFX_GTK_COMPOSE_IDLE);
#else
  g_assert_true (NIMFX_GTK_IM_CONTEXT (context)->is_destroying);
  g_assert_cmpint (NIMFX_GTK_IM_CONTEXT (context)->compose, ==, NIMFX_GTK_COMPOSE_IDLE);
#endif
  g_assert_cmpuint (preedit_starts, ==, 0);
  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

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

static void
test_beep_with_window_and_destroyed (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);

#if GTK_MAJOR_VERSION >= 4
  on_beep (NIMFX_GTK4_IM_CONTEXT (context)->im, NIMFX_GTK4_IM_CONTEXT (context));
  close_window (window);
  on_beep (NIMFX_GTK4_IM_CONTEXT (context)->im, NIMFX_GTK4_IM_CONTEXT (context));
#else
  on_beep (NIMFX_GTK_IM_CONTEXT (context)->im, NIMFX_GTK_IM_CONTEXT (context));
  close_window (window);
  on_beep (NIMFX_GTK_IM_CONTEXT (context)->im, NIMFX_GTK_IM_CONTEXT (context));
#endif
  g_object_unref (context);
  test_server_stop (server);
}

static void
test_post_dispose_notify_input_purpose (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);

  gtk_im_context_focus_in (context);
  g_object_run_dispose (G_OBJECT (context));
  g_object_set (context, "input-purpose", GTK_INPUT_PURPOSE_PASSWORD, NULL);
  g_object_unref (context);
  test_server_stop (server);
}

static void
test_key_repeat (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);

  gtk_im_context_focus_in (context);
  send_key (context, window, GDK_KEY_space, GDK_SHIFT_MASK, TRUE);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);
  send_key (context, window, GDK_KEY_Shift_L, GDK_SHIFT_MASK, FALSE);
  send_key (context, window, GDK_KEY_space, 0, TRUE);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_REPEAT);
  send_key (context, window, GDK_KEY_space, 0, FALSE);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_RELEASE);
  send_key (context, window, GDK_KEY_space, 0, TRUE);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);

  /* Another widget may get the release. */
  gtk_im_context_focus_out (context);
  gtk_im_context_focus_in (context);
  send_key (context, window, GDK_KEY_space, GDK_SHIFT_MASK, TRUE);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

static void
test_password_mode_only_on_key_press (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);

  gtk_im_context_focus_in (context);
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);
  /* Key release must not re-send A.password(0); key press does. */
  send_key (context, window, GDK_KEY_a, 0, FALSE);
  test_server_assert_requests (server, "A.key(a)", TRUE);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_RELEASE);
  send_key (context, window, GDK_KEY_a, 0, TRUE);
  test_server_assert_requests (server, "A.key(a)", FALSE);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

static void
test_disposed_get_preedit (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  gchar        *str     = NULL;
  PangoAttrList *attrs  = NULL;
  gint          cursor  = -1;

  g_object_run_dispose (G_OBJECT (context));
  gtk_im_context_get_preedit_string (context, &str, &attrs, &cursor);
  g_assert_cmpstr (str, ==, "");
  g_assert_cmpint (cursor, ==, 0);
  g_free (str);
  if (attrs)
    pango_attr_list_unref (attrs);
  g_object_unref (context);
  test_server_stop (server);
}

static void
test_drop_context_during_simple_reset_and_focus_out (gconstpointer im_context_type)
{
  TestServer *server = test_server_start (TEST_SERVER_NORMAL);
  for (guint mode = 0; mode < 2; mode++)
  {
    GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
    GtkWidget    *window  = open_window (context);

    gtk_im_context_focus_in (context);
    enter_unicode (context, window, "12");
    g_signal_connect (context, "preedit-end", G_CALLBACK (drop_context), &context);
    if (mode == 0)
      gtk_im_context_reset (context);
    else
      gtk_im_context_focus_out (context);
    g_assert_null (context);
    close_window (window);
  }
  test_server_stop (server);
}

#ifdef TEST_X11
static gchar *original_path;

static void
test_window_moves_hidpi (gconstpointer im_context_type)
{
  if (g_test_subprocess ())
  {
    TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
    GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
    GtkWidget    *window  = open_window (context);
    GdkRectangle  area    = { 10, 20, 4, 20 };

    gtk_im_context_focus_in (context);
    move_window (window, 100, 50);
    gtk_im_context_set_cursor_location (context, &area);
    pump (20);
    NimfxRectangle got = test_server_get_last_cursor (server);
#if GTK_MAJOR_VERSION >= 4
    /* On GTK 4, XMoveWindow places the surface in X11 device pixels (100, 50). */
    g_assert_cmpint (got.x, ==, 120);
    g_assert_cmpint (got.y, ==, 90);
#else
    g_assert_cmpint (got.x, ==, 220);
    g_assert_cmpint (got.y, ==, 140);
#endif
    g_assert_cmpint (got.width, ==, 8);
    g_assert_cmpint (got.height, ==, 40);

    g_object_unref (context);
    close_window (window);
    test_server_stop (server);
    return;
  }

  g_autofree gchar *saved_path = g_strdup (g_getenv ("PATH"));
  g_setenv ("PATH", original_path, TRUE);
  g_setenv ("GDK_SCALE", "2", TRUE);
  g_test_trap_subprocess (NULL, 0, 0);
  g_setenv ("PATH", saved_path, TRUE);
  g_setenv ("GDK_SCALE", "1", TRUE);
  g_test_trap_assert_passed ();
}
#endif

#if GTK_MAJOR_VERSION >= 4
static void
test_gtk4_key_release_capture_dedup (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  GdkDisplay   *display = gtk_widget_get_display (window);
  GdkDevice    *device  = gdk_seat_get_keyboard (gdk_display_get_default_seat (display));

  gtk_im_context_focus_in (context);
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);

  /* Drive key-release capture dispatch twice with the same event: server sees it once. */
  g_autofree GdkKeymapKey *keys = NULL;
  gint n_keys = 0;
  g_assert_true (gdk_display_map_keyval (display, GDK_KEY_z, &keys, &n_keys));
  (void) device;
  (void) send_key (context, window, GDK_KEY_z, 0, FALSE);
  test_server_assert_requests (server, "A.key(z)", TRUE);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_RELEASE);

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

static void
test_gtk4_key_controller_disconnect (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  GtkEventController *ctrl = NIMFX_GTK4_IM_CONTEXT (context)->key_controller;
  g_assert_nonnull (ctrl);
  g_object_ref (ctrl);
  g_object_run_dispose (G_OBJECT (context));
  g_assert_null (NIMFX_GTK4_IM_CONTEXT (context)->key_controller);
  g_assert_null (gtk_event_controller_get_widget (ctrl));
  g_object_unref (ctrl);
  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}
#elif defined(TEST_X11)
static void
test_gtk3_xevent_and_xi2_filter (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  NimfxGtkIMContext *ctx = NIMFX_GTK_IM_CONTEXT (context);
  GtkWidget    *window  = open_window (context);
  GdkWindow    *gdk_win = gtk_widget_get_window (window);
  Display      *xdisp   = gdk_x11_display_get_xdisplay (gdk_window_get_display (gdk_win));

  gtk_im_context_focus_in (context);
  ctx->is_hook_gdk_event_key = TRUE;
  ctx->is_reset_on_gdk_button_press_event = TRUE;
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);

  XEvent xev;
  memset (&xev, 0, sizeof (xev));
  xev.type = KeyPress;
  xev.xkey.display = xdisp;
  xev.xkey.time = 100;
  xev.xkey.keycode = XKeysymToKeycode (xdisp, XK_a);
  g_assert_cmpint (on_gdk_x_event (&xev, NULL, ctx), ==, GDK_FILTER_REMOVE);
  test_server_assert_requests (server, "A.key(a)", TRUE);
  g_assert_cmpint (on_gdk_x_event (&xev, NULL, ctx), ==, GDK_FILTER_REMOVE);
  test_server_assert_requests (server, "A.repeat(a)", TRUE);
  xev.type = KeyRelease;
  xev.xkey.time = 600;
  g_assert_cmpint (on_gdk_x_event (&xev, NULL, ctx), ==, GDK_FILTER_REMOVE);
  test_server_assert_requests (server, "A.key(a)", TRUE);
  xev.type = KeyPress;
  g_assert_cmpint (on_gdk_x_event (&xev, NULL, ctx), ==, GDK_FILTER_REMOVE);
  test_server_assert_requests (server, "A.repeat(a)", TRUE);
  xev.type = KeyRelease;
  xev.xkey.time = 700;
  g_assert_cmpint (on_gdk_x_event (&xev, NULL, ctx), ==, GDK_FILTER_REMOVE);
  xev.type = KeyPress;
  xev.xkey.time = 701;
  g_assert_cmpint (on_gdk_x_event (&xev, NULL, ctx), ==, GDK_FILTER_REMOVE);
  test_server_assert_requests (server, "A.key(a) A.key(a)", TRUE);

#ifdef HAVE_XINPUT2
  int xi_op = get_xi2_opcode (gdk_window_get_display (gdk_win));
  if (xi_op >= 0)
  {
    XIDeviceEvent xi;
    memset (&xi, 0, sizeof (xi));
    xi.type = GenericEvent;
    xi.extension = xi_op;
    xi.evtype = XI_KeyPress;
    xi.time = 200;
    xi.detail = XKeysymToKeycode (xdisp, XK_b);
    xev.type = GenericEvent;
    xev.xcookie.extension = xi_op;
    xev.xcookie.evtype = XI_KeyPress;
    xev.xcookie.data = &xi;
    g_assert_cmpint (on_gdk_x_event (&xev, NULL, ctx), ==, GDK_FILTER_REMOVE);
    test_server_assert_requests (server, "A.key(b)", TRUE);

    xi.flags = XIKeyRepeat;
    g_assert_cmpint (on_gdk_x_event (&xev, NULL, ctx), ==, GDK_FILTER_REMOVE);
    test_server_assert_requests (server, "A.repeat(b)", TRUE);

    xi.flags = 0;
    xi.evtype = XI_ButtonPress;
    xev.xcookie.evtype = XI_ButtonPress;
    g_assert_cmpint (on_gdk_x_event (&xev, NULL, ctx), ==, GDK_FILTER_CONTINUE);
    test_server_assert_requests (server, "A.reset", TRUE);
  }
#endif

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

static void
test_gtk3_release_pairs (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  GdkEventKey key = { .type = GDK_KEY_PRESS, .window = gtk_widget_get_window (window),
                      .time = 100, .keyval = GDK_KEY_a, .hardware_keycode = 38 };

  gtk_im_context_focus_in (context);
  gtk_im_context_filter_keypress (context, &key);
  key.type = GDK_KEY_RELEASE;
  key.time = 600;
  gtk_im_context_filter_keypress (context, &key);
  key.type = GDK_KEY_PRESS;
  gtk_im_context_filter_keypress (context, &key);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_REPEAT);

  /* A synthetic tap may take less than a millisecond. */
  key.type = GDK_KEY_RELEASE;
  gtk_im_context_filter_keypress (context, &key);
  key.type = GDK_KEY_PRESS;
  gtk_im_context_filter_keypress (context, &key);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);

  key.type = GDK_KEY_RELEASE;
  key.time = 700;
  gtk_im_context_filter_keypress (context, &key);
  gtk_im_context_focus_out (context);
  gtk_im_context_focus_in (context);
  key.type = GDK_KEY_PRESS;
  gtk_im_context_filter_keypress (context, &key);
  g_assert_cmpint (test_server_get_last_key (server).type, ==, NIMFX_EVENT_KEY_PRESS);

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

static void
test_gtk3_hooked_entry_click (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  GtkWidget    *entry   = gtk_entry_new ();
  GdkWindow    *parent  = gtk_widget_get_window (window);
  GdkWindowAttr attr = { .window_type = GDK_WINDOW_CHILD, .wclass = GDK_INPUT_ONLY,
                         .width = 100, .height = 20 };
  GdkWindow *area = gdk_window_new (parent, &attr, 0);
  GdkEventButton press = { .type = GDK_BUTTON_PRESS, .window = parent,
                           .button = GDK_BUTTON_PRIMARY };
  gboolean handled;

  gtk_container_add (GTK_CONTAINER (window), entry);
  gtk_widget_show (entry);
  gtk_widget_register_window (entry, area);
  NimfxGtkIMContext *ctx = NIMFX_GTK_IM_CONTEXT (context);
  ctx->is_hook_gdk_event_key = TRUE;
  ctx->is_reset_on_gdk_button_press_event = FALSE;
  gtk_im_context_set_client_window (context, area);
  /* Stop the synthetic event before the entry runs its own pointer gestures. */
  g_signal_connect (entry, "button-press-event", G_CALLBACK (gtk_true), NULL);
  gtk_im_context_focus_in (context);
  send_key (context, window, GDK_KEY_a, 0, TRUE);
  test_server_assert_requests (server, "hello A.create A.focus-in A.key(a)", TRUE);

  g_signal_emit_by_name (entry, "button-press-event", &press, &handled);
  press.window = area;
  press.button = 4;
  g_signal_emit_by_name (entry, "button-press-event", &press, &handled);
  test_server_assert_requests (server, "", TRUE);
  press.button = GDK_BUTTON_PRIMARY;
  g_signal_emit_by_name (entry, "button-press-event", &press, &handled);
  test_server_assert_requests (server, "A.reset", TRUE);
  g_signal_emit_by_name (entry, "button-press-event", &press, &handled);
  test_server_assert_requests (server, "", TRUE);

  gtk_im_context_set_client_window (context, NULL);
  gtk_widget_unregister_window (entry, area);
  gdk_window_destroy (area);
  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

static void
test_gtk3_hooked_unhandled_dedup (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  NimfxGtkIMContext *ctx = NIMFX_GTK_IM_CONTEXT (context);
  GtkWidget    *window  = open_window (context);

  gtk_im_context_focus_in (context);
  test_server_assert_requests (server, "hello A.create A.focus-in", TRUE);

  push_hooked_unhandled (ctx, GDK_KEY_PRESS, 555, 38);
  GdkEvent *ev = gdk_event_new (GDK_KEY_PRESS);
  ev->key.window = g_object_ref (gtk_widget_get_window (window));
  ev->key.time = 555;
  ev->key.hardware_keycode = 38;
  ev->key.keyval = GDK_KEY_a;
  gtk_im_context_filter_keypress (context, &ev->key);
  test_server_assert_requests (server, "", TRUE);
  gdk_event_free (ev);

  g_object_unref (context);
  close_window (window);
  test_server_stop (server);
}

static void
test_gtk3_disposed_and_destroyed_window_guards (gconstpointer im_context_type)
{
  TestServer   *server  = test_server_start (TEST_SERVER_NORMAL);
  GtkIMContext *context = g_object_new (GPOINTER_TO_SIZE (im_context_type), NULL);
  GtkWidget    *window  = open_window (context);
  GdkRectangle  area    = { 10, 20, 4, 20 };
  NimfxGtkIMContext *ctx = NIMFX_GTK_IM_CONTEXT (context);
  XEvent xevent = { .xkey = { .type = KeyPress, .keycode = 38 } };
  GdkEventKey event = { .type = GDK_KEY_PRESS, .hardware_keycode = 38 };

  ctx->is_hook_gdk_event_key = TRUE;
  g_assert_cmpint (on_gdk_x_event (&xevent, NULL, ctx), ==, GDK_FILTER_CONTINUE);
  g_assert_null (ctx->keys.down);

  close_window (window);
  gtk_im_context_set_cursor_location (context, &area);
  g_object_run_dispose (G_OBJECT (context));
  g_assert_false (nimfx_gtk_im_context_filter_keypress (context, &event));
  g_assert_null (ctx->keys.down);
  gtk_im_context_set_cursor_location (context, &area);
  g_object_unref (context);
  test_server_stop (server);
}

static void
test_gtk3_missing_schema (void)
{
  g_autofree gchar *empty_dir = g_dir_make_tmp ("nimfx-no-schema-XXXXXX", NULL);
  gchar **envp = g_get_environ ();
  envp = g_environ_setenv (envp, "PATH", original_path, TRUE);
  envp = g_environ_setenv (envp, "GSETTINGS_SCHEMA_DIR", empty_dir, TRUE);
  envp = g_environ_setenv (envp, "XDG_DATA_DIRS", empty_dir, TRUE);
  envp = g_environ_setenv (envp, "XDG_DATA_HOME", empty_dir, TRUE);
  gchar *argv[] = { (gchar *) "/proc/self/exe", (gchar *) "--missing-schema", NULL };
  gint status = 0;
  g_autoptr(GError) error = NULL;
  g_assert_true (g_spawn_sync (NULL, argv, envp, G_SPAWN_SEARCH_PATH, NULL, NULL,
                               NULL, NULL, &status, &error));
  g_assert_no_error (error);
  g_assert_cmpint (status, ==, 0);
  g_strfreev (envp);
  g_rmdir (empty_dir);
}
#endif

int
main (int argc, char **argv)
{
#if GTK_MAJOR_VERSION == 3 && defined(TEST_X11)
  if (argc == 2 && g_str_equal (argv[1], "--missing-schema"))
  {
    g_setenv ("GDK_BACKEND", "x11", TRUE);
    g_setenv ("GSK_RENDERER", "cairo", TRUE);
    g_setenv ("NO_AT_BRIDGE", "1", TRUE);
    g_setenv ("GTK_A11Y", "none", TRUE);
    if (!gtk_init_check (&argc, &argv))
      return 77;
    GTypeModule *m = test_type_module_new ();
    nimfx_gtk_im_context_register_type (m);
    GtkIMContext *c = g_object_new (NIMFX_GTK_TYPE_IM_CONTEXT, NULL);
    g_assert_null (NIMFX_GTK_IM_CONTEXT (c)->settings);
    g_object_unref (c);
    return 0;
  }
#endif

#ifdef TEST_X11
  original_path = g_strdup (g_getenv ("PATH"));
  g_setenv ("GDK_BACKEND", "x11", TRUE);
#else
  /* test_server_init replaces XDG_RUNTIME_DIR with a private directory. */
  const gchar *runtime = g_getenv ("XDG_RUNTIME_DIR");
  const gchar *display = g_getenv ("WAYLAND_DISPLAY");
  if (runtime && (!display || !g_path_is_absolute (display)))
  {
    g_autofree gchar *socket_path = g_build_filename (runtime, display ? display : "wayland-0", NULL);
    g_setenv ("WAYLAND_DISPLAY", socket_path, TRUE);
  }
  g_setenv ("GDK_BACKEND", "wayland", TRUE);
#endif
  gchar       *schemas = nimfx_test_use_schemas (SCHEMA_SRCDIR);
  GTypeModule *module;
  GType        type;
  gint         status;

  test_server_init ();
  test_hide_installed_modules (test_server_directory);
  g_setenv ("GDK_SCALE", "1", FALSE);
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
#ifdef TEST_X11
    g_test_add_data_func ("/gtk/context/window-moves", GSIZE_TO_POINTER (type),
                          test_window_moves);
    g_test_add_data_func ("/gtk/context/window-moves-hidpi", GSIZE_TO_POINTER (type),
                          test_window_moves_hidpi);
#endif
    g_test_add_data_func ("/gtk/context/program-drops-context", GSIZE_TO_POINTER (type),
                          test_program_drops_context);
    g_test_add_data_func ("/gtk/context/surrounding", GSIZE_TO_POINTER (type),
                          test_surrounding);
    g_test_add_data_func ("/gtk/context/unicode", GSIZE_TO_POINTER (type),
                          test_unicode);
    g_test_add_data_func ("/gtk/context/dispose-during-compose", GSIZE_TO_POINTER (type),
                          test_dispose_during_compose);
    g_test_add_data_func ("/gtk/context/buffered-compose", GSIZE_TO_POINTER (type),
                          test_buffered_compose);
    g_test_add_data_func ("/gtk/context/focus-lost-before-compose", GSIZE_TO_POINTER (type),
                          test_focus_lost_before_compose);
    g_test_add_data_func ("/gtk/context/beep-with-window-and-destroyed", GSIZE_TO_POINTER (type),
                          test_beep_with_window_and_destroyed);
    g_test_add_data_func ("/gtk/context/post-dispose-notify-input-purpose", GSIZE_TO_POINTER (type),
                          test_post_dispose_notify_input_purpose);
    g_test_add_data_func ("/gtk/context/key-repeat", GSIZE_TO_POINTER (type), test_key_repeat);
    g_test_add_data_func ("/gtk/context/password-mode-only-on-key-press", GSIZE_TO_POINTER (type),
                          test_password_mode_only_on_key_press);
    g_test_add_data_func ("/gtk/context/disposed-get-preedit", GSIZE_TO_POINTER (type),
                          test_disposed_get_preedit);
    g_test_add_data_func ("/gtk/context/drop-during-simple-reset-and-focus-out",
                          GSIZE_TO_POINTER (type),
                          test_drop_context_during_simple_reset_and_focus_out);
#if GTK_MAJOR_VERSION >= 4
    g_test_add_data_func ("/gtk/context/gtk4-key-release-capture-dedup", GSIZE_TO_POINTER (type),
                          test_gtk4_key_release_capture_dedup);
    g_test_add_data_func ("/gtk/context/gtk4-key-controller-disconnect", GSIZE_TO_POINTER (type),
                          test_gtk4_key_controller_disconnect);
#elif defined(TEST_X11)
    g_test_add_data_func ("/gtk/context/gtk3-xevent-and-xi2-filter", GSIZE_TO_POINTER (type),
                          test_gtk3_xevent_and_xi2_filter);
    g_test_add_data_func ("/gtk/context/gtk3-release-pairs", GSIZE_TO_POINTER (type),
                          test_gtk3_release_pairs);
    g_test_add_data_func ("/gtk/context/gtk3-hooked-entry-click", GSIZE_TO_POINTER (type),
                          test_gtk3_hooked_entry_click);
    g_test_add_data_func ("/gtk/context/gtk3-hooked-unhandled-dedup", GSIZE_TO_POINTER (type),
                          test_gtk3_hooked_unhandled_dedup);
    g_test_add_data_func ("/gtk/context/gtk3-disposed-and-destroyed-window-guards",
                          GSIZE_TO_POINTER (type),
                          test_gtk3_disposed_and_destroyed_window_guards);
    g_test_add_func ("/gtk/context/gtk3-missing-schema", test_gtk3_missing_schema);
#endif
    status = g_test_run ();
  }
  else
  {
    g_print ("No display for the %s backend.\n", g_getenv ("GDK_BACKEND"));
    status = 77;
  }

  test_server_exit ();
  nimfx_test_remove_schemas (schemas);
#ifdef TEST_X11
  g_free (original_path);
#endif
  return status;
}

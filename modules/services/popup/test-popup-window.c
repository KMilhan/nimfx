/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-popup-window.c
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


#include "nimfx-popup-window.c"
#include <glib/gstdio.h>
#include "nimfx-test-ic.h"

#ifdef USE_X11
/* An engine with a list that the test fills */
typedef struct
{
  NimfxEngine parent_instance;
} TestEngine;

typedef struct
{
  NimfxEngineClass parent_class;
} TestEngineClass;

static GType test_engine_get_type (void);
G_DEFINE_TYPE (TestEngine, test_engine, NIMFX_TYPE_ENGINE)

static GString *calls;

static NimfxEventResult
test_engine_filter_event (G_GNUC_UNUSED NimfxEngine      *engine,
                          G_GNUC_UNUSED const NimfxEvent *event)
{
  return NIMFX_EVENT_NOT_HANDLED;
}

static void
test_engine_select_candidate (G_GNUC_UNUSED NimfxEngine *engine,
                              guint                      index)
{
  g_string_append_printf (calls, "select(%u) ", index);
}

static void
test_engine_go_to_page (G_GNUC_UNUSED NimfxEngine *engine,
                        guint                      page)
{
  g_string_append_printf (calls, "page(%u) ", page);
}

static void
test_engine_class_init (TestEngineClass *class)
{
  NimfxEngineClass *engine_class = NIMFX_ENGINE_CLASS (class);

  engine_class->filter_event     = test_engine_filter_event;
  engine_class->select_candidate = test_engine_select_candidate;
  engine_class->go_to_page       = test_engine_go_to_page;
}

static void
test_engine_init (G_GNUC_UNUSED TestEngine *engine)
{
}
#endif

static NimfxPopupWindow *
popup_new (void)
{
  return g_object_new (nimfx_test_register_engine (module_register_type, module_get_type), NULL);
}

/* From the second call on, GTK reports success even without a display. The
 * service used to create its widgets then and crash the server. */
static void
test_no_display_subprocess (void)
{
  g_autofree gchar *runtime_dir = g_dir_make_tmp ("nimfx-test-XXXXXX", NULL);

  g_unsetenv ("DISPLAY");
  g_unsetenv ("WAYLAND_DISPLAY");
  g_unsetenv ("WAYLAND_SOCKET");
  g_unsetenv ("GDK_BACKEND");
  /* GDK would find a default Wayland socket there. */
  g_setenv ("XDG_RUNTIME_DIR", runtime_dir, TRUE);

  NimfxPopupWindow *window = popup_new ();

  g_assert_false (nimfx_service_start (NIMFX_SERVICE (window)));
  g_assert_false (nimfx_service_start (NIMFX_SERVICE (window)));
  g_assert_false (nimfx_service_is_active (NIMFX_SERVICE (window)));

  g_object_unref (window);
  g_rmdir (runtime_dir);
}

static void
test_no_display (void)
{
  g_test_trap_subprocess ("/popup-window/no-display/subprocess", 0, 0);
  g_test_trap_assert_passed ();
}

#ifdef USE_X11
static void
run_main_loop (guint milliseconds)
{
  gint64 end = g_get_monotonic_time () + milliseconds * 1000;

  while (g_get_monotonic_time () < end)
  {
    while (g_main_context_iteration (NULL, FALSE))
      ;
    g_usleep (5000);
  }
}

/* Asks the X server, because GTK does not know where its windows are. */
static gboolean
find_popup (Display           *display,
            XWindowAttributes *popup)
{
  Atom          wm_pid   = XInternAtom (display, "_NET_WM_PID", False);
  Window       *children = NULL;
  Window        root, parent;
  unsigned int  n_children;
  guint         n_found = 0;

  run_main_loop (500);
  XQueryTree (display, DefaultRootWindow (display), &root, &parent, &children, &n_children);

  for (unsigned int i = 0; i < n_children; i++)
  {
    XWindowAttributes  attributes;
    Atom               type;
    int                format;
    unsigned long      n_items, remaining;
    unsigned char     *pid = NULL;

    if (!XGetWindowAttributes (display, children[i], &attributes) ||
        attributes.map_state != IsViewable || !attributes.override_redirect)
      continue;

    XGetWindowProperty (display, children[i], wm_pid, 0, 1, False, XA_CARDINAL, &type,
                        &format, &n_items, &remaining, &pid);
    if (pid && *(unsigned long *) pid == (unsigned long) getpid ())
    {
      *popup = attributes;
      n_found++;
    }
    XFree (pid);
  }

  XFree (children);
  g_assert_cmpuint (n_found, <=, 1);

  return n_found == 1;
}

/* The user must not see the popup at its last place first. */
static void
assert_opened_in_place (Display                 *display,
                        const XWindowAttributes *popup)
{
  XConfigureEvent placed = { 0 };
  XEvent          event  = { 0 };

  while (event.type != MapNotify)
  {
    g_assert_true (XCheckMaskEvent (display, SubstructureNotifyMask, &event));
    if (event.type == ConfigureNotify)
      placed = event.xconfigure;
  }

  g_assert_cmpint (placed.x, ==, popup->x);
  g_assert_cmpint (placed.y, ==, popup->y);
  g_assert_cmpint (placed.width, ==, popup->width);
  g_assert_cmpint (placed.height, ==, popup->height);
}

static void
assert_row (NimfxPopupWindow *window,
            guint             index,
            const gchar      *expected)
{
  GString   *text = g_string_new (NULL);
  GtkWidget *row  = GTK_WIDGET (gtk_list_box_get_row_at_index (window->list, index));

  for (GtkWidget *label = gtk_widget_get_first_child (
         gtk_list_box_row_get_child (GTK_LIST_BOX_ROW (row)));
       label; label = gtk_widget_get_next_sibling (label))
    g_string_append_printf (text, "%s|", gtk_label_get_text (GTK_LABEL (label)));

  g_assert_true (gtk_widget_get_visible (row));
  g_assert_cmpstr (text->str, ==, expected);
  g_string_free (text, TRUE);
}

/* Programs count in logical pixels, and the X server in device pixels. */
static void
check_scale (gint scale)
{
  const NimfxRectangle  cursor = { 200, 150, 2, 20 };
  g_autofree gchar     *value  = g_strdup_printf ("%d", scale);
  XWindowAttributes     popup;

  g_setenv ("GDK_BACKEND", "x11", TRUE);
  g_setenv ("GDK_SCALE", value, TRUE);
  g_setenv ("GSK_RENDERER", "cairo", TRUE);
  g_setenv ("GTK_A11Y", "none", TRUE);
  g_setenv ("GTK_IM_MODULE", "gtk-im-context-simple", TRUE);

  Display          *display    = XOpenDisplay (NULL);
  NimfxPopupWindow *window     = popup_new ();
  NimfxTestIC      *program    = nimfx_test_ic_new (test_engine_get_type (), "test");
  NimfxServiceIC   *ic         = NIMFX_SERVICE_IC (program);
  NimfxEngine      *engine     = nimfx_service_ic_get_engine (ic);
  NimfxCandidates  *candidates = nimfx_engine_get_candidates (engine);

  calls = g_string_new (NULL);
  g_assert_true (nimfx_service_start (NIMFX_SERVICE (window)));
  g_assert_false (find_popup (display, &popup));

  /* A list */
  for (gint i = 0; i < 5; i++)
    nimfx_candidates_append (candidates, i % 2 ? "漢" : "漢字", i ? "comment" : NULL);
  nimfx_candidates_select (candidates, 1);
  nimfx_candidates_set_page (candidates, 1, 3, 5);
  nimfx_service_ic_set_cursor_location (ic, &cursor);
  nimfx_popup_show (NIMFX_POPUP (window), ic);

  g_assert_true (find_popup (display, &popup));
  g_assert_cmpint (popup.x, ==, cursor.x * scale);
  g_assert_cmpint (popup.y, ==, (cursor.y + cursor.height) * scale);
  g_assert_cmpint (popup.height, >=, 5 * ROW_HEIGHT * scale);
  g_assert_cmpint (popup.width, >=, LIST_WIDTH * scale);
  assert_row (window, 0, "1|漢字||");
  assert_row (window, 4, "5|漢字|comment|");
  g_assert_true (gtk_list_box_get_selected_row (window->list) ==
                 gtk_list_box_get_row_at_index (window->list, 1));
  g_assert_false (gtk_widget_get_visible (window->entry));

  /* The window handles clicks on candidates but leaves the scrollbar alone. */
  GtkListBoxRow   *first_row = gtk_list_box_get_row_at_index (window->list, 0);
  graphene_rect_t  bounds;

  g_assert_true (gtk_widget_compute_bounds (window->scrollbar, window->window, &bounds));
  g_assert_null (row_at_point (window, bounds.origin.x + bounds.size.width / 2,
                               bounds.origin.y + bounds.size.height / 2));
  g_assert_true (gtk_widget_compute_bounds (GTK_WIDGET (first_row), window->window, &bounds));
  gdouble x = bounds.origin.x + bounds.size.width / 2;
  gdouble y = bounds.origin.y + bounds.size.height / 2;

  g_assert_true (row_at_point (window, x, y) == first_row);
  window->pressed_row = first_row;
  on_row_released (NULL, 1, x, y + bounds.size.height, window);
  g_assert_null (window->pressed_row);
  g_assert_cmpstr (calls->str, ==, "");

  /* Moving the highlight leaves the rows available for a click. */
  nimfx_candidates_select (candidates, 0);
  gtk_widget_activate (GTK_WIDGET (gtk_list_box_get_row_at_index (window->list, 2)));
  gtk_adjustment_set_value (window->pages, 3);
  run_main_loop (300);
  g_assert_cmpstr (calls->str, ==, "select(2) page(3) ");

  /* The user can still click the old rows until the next idle callback. */
  GtkWidget *first = GTK_WIDGET (first_row);

  nimfx_candidates_set_page (candidates, 2, 3, 5);
  gtk_widget_activate (first);
  nimfx_candidates_clear (candidates);
  nimfx_candidates_append (candidates, "漢字", "new reading");
  gtk_widget_activate (first);
  nimfx_candidates_clear (candidates);
  nimfx_candidates_append (candidates, "字", NULL);
  gtk_widget_activate (first);
  g_assert_cmpstr (calls->str, ==, "select(2) page(3) ");

  /* A new reading cancels a press even when the page and text stay the same. */
  window->pressed_row = first_row;
  nimfx_candidates_clear (candidates);
  nimfx_candidates_append (candidates, "漢字", "new reading");
  nimfx_popup_show (NIMFX_POPUP (window), ic);
  g_assert_null (window->pressed_row);
  on_row_released (NULL, 1, x, y, window);
  g_assert_cmpstr (calls->str, ==, "select(2) page(3) ");

  /* The last page has fewer rows, but the popup does not shrink. */
  gint height = popup.height;

  nimfx_candidates_clear (candidates);
  nimfx_candidates_append (candidates, "字", NULL);
  nimfx_candidates_set_page (candidates, 3, 3, 5);
  nimfx_popup_show (NIMFX_POPUP (window), ic);
  g_assert_true (find_popup (display, &popup));
  g_assert_cmpint (popup.height, ==, height);
  assert_row (window, 0, "1|字||");
  g_assert_false (gtk_widget_get_visible (GTK_WIDGET (
                    gtk_list_box_get_row_at_index (window->list, 1))));
  g_assert_null (gtk_list_box_get_selected_row (window->list));
  g_assert_cmpstr (calls->str, ==, "select(2) page(3) ");

  g_string_truncate (calls, 0);
  gtk_widget_activate (GTK_WIDGET (gtk_list_box_get_row_at_index (window->list, 0)));
  g_assert_cmpstr (calls->str, ==, "select(0) ");

  /* Another program must not hide it. */
  NimfxTestIC *other = nimfx_test_ic_new (test_engine_get_type (), "test");

  nimfx_popup_hide (NIMFX_POPUP (window), NIMFX_SERVICE_IC (other));
  g_assert_true (find_popup (display, &popup));
  nimfx_popup_hide (NIMFX_POPUP (window), ic);
  g_assert_false (find_popup (display, &popup));
  nimfx_test_ic_free (other);

  /* Only a text, and the cursor is unknown */
  nimfx_candidates_clear (candidates);
  nimfx_engine_set_preedit (engine, "한글", NULL, 2);
  nimfx_service_ic_set_use_preedit (ic, FALSE);
  nimfx_service_ic_set_cursor_location (ic, &(NimfxRectangle) { 0, 0, 0, 0 });
  XSelectInput (display, DefaultRootWindow (display), SubstructureNotifyMask);
  XSync (display, False);
  nimfx_popup_show (NIMFX_POPUP (window), ic);
  g_assert_true (find_popup (display, &popup));
  assert_opened_in_place (display, &popup);
  g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (window->entry)), ==, "한글");
  g_assert_cmpint (popup.height, >=, 16 * scale);
  g_assert_cmpint (popup.height, <, 5 * ROW_HEIGHT * scale);

  /* The monitor of Xvfb 26 does not have the size of the screen. */
  g_autoptr(GdkMonitor) monitor =
    g_list_model_get_item (gdk_display_get_monitors (gdk_display_get_default ()), 0);
  GdkRectangle          area;

  gdk_monitor_get_geometry (monitor, &area);
  g_assert_cmpint (ABS (popup.x + popup.width / 2 - (area.x + area.width / 2) * scale), <,
                   2 * scale);
  g_assert_cmpint (popup.y + popup.height, ==, (area.y + area.height - POPUP_MARGIN) * scale);

  /* The scrollbar must remain on the monitor even with a long annotation. */
  g_autofree gchar *long_text    = g_strnfill (512, 'W');
  gint              entry_height = popup.height;

  g_string_truncate (calls, 0);
  nimfx_engine_set_preedit (engine, long_text, NULL, 500);
  nimfx_candidates_append (candidates, "漢", long_text);
  nimfx_candidates_append (candidates, long_text, NULL);
  nimfx_candidates_append (candidates, "a\nb\nc\nd", "1\n2\n3");
  nimfx_candidates_set_page (candidates, 1, 3, 5);
  nimfx_popup_show (NIMFX_POPUP (window), ic);
  g_assert_true (find_popup (display, &popup));
  g_assert_cmpint (popup.x + popup.width, <=, (area.x + area.width) * scale);
  g_assert_cmpint (popup.height, <=, height + entry_height);
  g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (window->entry)), ==, long_text);
  g_assert_cmpint (gtk_editable_get_position (GTK_EDITABLE (window->entry)), ==, 500);
  g_assert_null (gtk_list_box_get_selected_row (window->list));
  gtk_widget_activate (GTK_WIDGET (gtk_list_box_get_row_at_index (window->list, 1)));
  g_assert_cmpstr (calls->str, ==, "select(1) ");

  nimfx_test_ic_free (program);
  nimfx_service_stop (NIMFX_SERVICE (window));
  g_assert_false (find_popup (display, &popup));

  g_object_unref (window);
  g_string_free (calls, TRUE);
  XCloseDisplay (display);
}

static void test_scale_1 (void) { check_scale (1); }
static void test_scale_2 (void) { check_scale (2); }

typedef struct
{
  NimfxServiceIC parent_instance;
  NimfxEngine   *engine;
} DevicePixelTestIC;

typedef struct
{
  NimfxServiceICClass parent_class;
} DevicePixelTestICClass;

G_DEFINE_TYPE (DevicePixelTestIC, device_pixel_test_ic, NIMFX_TYPE_SERVICE_IC)

static void device_pixel_test_ic_init (G_GNUC_UNUSED DevicePixelTestIC *self) {}
static void
device_pixel_test_ic_class_init (DevicePixelTestICClass *klass)
{
  klass->parent_class.has_device_pixels = TRUE;
}

static int xerror_count;
static int
spy_xerror_handler (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED XErrorEvent *e)
{
  xerror_count++;
  return 0;
}

static void
check_device_pixels_and_guards (gint scale)
{
  g_autofree gchar *value = g_strdup_printf ("%d", scale);
  XWindowAttributes popup;

  g_setenv ("GDK_BACKEND", "x11", TRUE);
  g_setenv ("GDK_SCALE", value, TRUE);
  g_setenv ("GSK_RENDERER", "cairo", TRUE);
  g_setenv ("GTK_A11Y", "none", TRUE);
  g_setenv ("GTK_IM_MODULE", "gtk-im-context-simple", TRUE);

  Display *display = XOpenDisplay (NULL);
  XErrorHandler old_handler = XSetErrorHandler (spy_xerror_handler);
  xerror_count = 0;

  NimfxPopupWindow *window = popup_new ();
  DevicePixelTestIC *dpic = g_object_new (device_pixel_test_ic_get_type (), NULL);
  NimfxServiceIC *ic = NIMFX_SERVICE_IC (dpic);
  NimfxEngine *engine = g_object_new (test_engine_get_type (), "id", "test", "context", ic, NULL);
  nimfx_service_ic_add_engine (ic, engine);
  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);

  calls = g_string_new (NULL);
  g_assert_true (nimfx_service_start (NIMFX_SERVICE (window)));

  /* Device-pixel coordinates with height 40 at scale 1 and 2. */
  nimfx_candidates_append (candidates, "漢", NULL);
  nimfx_candidates_set_page (candidates, 1, 1, 1);
  nimfx_service_ic_set_cursor_location (ic, &(NimfxRectangle) { 400, 300, 4, 40 });
  nimfx_popup_show (NIMFX_POPUP (window), ic);
  g_assert_true (find_popup (display, &popup));
  g_assert_cmpint (popup.x, ==, 400);
  g_assert_cmpint (popup.y, ==, 340);

  /* height == 1 at scale 2 clamps cursor.height to MAX(1, 1/scale) -> 300 + 2. */
  nimfx_service_ic_set_cursor_location (ic, &(NimfxRectangle) { 400, 300, 1, 1 });
  nimfx_popup_show (NIMFX_POPUP (window), ic);
  g_assert_true (find_popup (display, &popup));
  g_assert_cmpint (popup.x, ==, 400);
  g_assert_cmpint (popup.y, ==, 300 + MAX (1, scale));

  /* (0, 0) and (-5, -5) clamp width/height to MAX(1, ...) without X errors. */
  place_x11_popup (window->window, ic, 0, 0);
  place_x11_popup (window->window, ic, -5, -5);
  XSync (display, False);
  g_assert_cmpint (xerror_count, ==, 0);

  /* candidates == NULL hides list_box cleanly. */
  NimfxServiceIC *bare_ic = g_object_new (device_pixel_test_ic_get_type (), NULL);
  window->ic = bare_ic;
  update_candidates (window);
  g_assert_false (gtk_widget_get_visible (window->list_box));
  window->ic = NULL;
  g_object_unref (bare_ic);

  /* Tall row height (> ROW_HEIGHT) expands measured list height on every GTK 4 version. */
  nimfx_popup_show (NIMFX_POPUP (window), ic);
  GtkWidget *row0 = GTK_WIDGET (gtk_list_box_get_row_at_index (window->list, 0));
  g_assert_nonnull (row0);
  gtk_widget_set_size_request (row0, -1, 52);
  nimfx_popup_show (NIMFX_POPUP (window), ic);
  gint min_req = 0, nat_req = 0;
  gtk_widget_get_size_request (GTK_WIDGET (window->list), &min_req, &nat_req);
  g_assert_cmpint (nat_req, >=, 52);
  gtk_widget_set_size_request (row0, -1, -1);

  /* on_page_changed rounding, clamping, and ic == NULL guard. */
  g_string_truncate (calls, 0);
  window->ic = ic;
  nimfx_candidates_set_page (candidates, 1, 3, 1);
  update_candidates (window);
  gtk_adjustment_set_value (window->pages, 2.6);
  g_assert_cmpstr (calls->str, ==, "page(3) ");
  g_string_truncate (calls, 0);
  nimfx_candidates_set_page (candidates, 2, 3, 1);
  update_candidates (window);
  g_autoptr(GtkAdjustment) low = g_object_ref_sink (gtk_adjustment_new (0.2, 0, 4, 1, 1, 1));
  on_page_changed (low, window);
  g_assert_cmpstr (calls->str, ==, "page(1) ");
  g_string_truncate (calls, 0);
  window->ic = NULL;
  on_page_changed (window->pages, window);
  g_assert_cmpstr (calls->str, ==, "");

  g_object_unref (dpic);
  nimfx_service_stop (NIMFX_SERVICE (window));
  g_object_unref (window);
  g_string_free (calls, TRUE);
  XSetErrorHandler (old_handler);
  XCloseDisplay (display);
}

static void test_device_pixels_scale_1 (void) { check_device_pixels_and_guards (1); }
static void test_device_pixels_scale_2 (void) { check_device_pixels_and_guards (2); }

static gboolean
allow_closed_display_critical (const gchar           *log_domain,
                               GLogLevelFlags         log_level,
                               const gchar           *message,
                               G_GNUC_UNUSED gpointer user_data)
{
  if (g_strcmp0 (log_domain, "Gtk") == 0 &&
      (log_level & G_LOG_LEVEL_CRITICAL) != 0 &&
      message != NULL &&
      (strstr (message, "gtk_settings_get_for_display") != NULL ||
       strstr (message, "_gtk_settings_get_style_cascade") != NULL))
    return FALSE;
  if (g_strcmp0 (log_domain, "GLib-GObject") == 0 &&
      (log_level & G_LOG_LEVEL_CRITICAL) != 0 &&
      message != NULL &&
      (strstr (message, "invalid (NULL) pointer instance") != NULL ||
       strstr (message, "g_signal_handlers_disconnect_matched") != NULL))
    return FALSE;
  if (g_strcmp0 (log_domain, "Gdk") == 0 &&
      (log_level & G_LOG_LEVEL_CRITICAL) != 0 &&
      message != NULL &&
      (strstr (message, "gdk_x11_device_get_id") != NULL ||
       strstr (message, "gdk_display_get_default_seat") != NULL))
    return FALSE;
  return TRUE;
}

static void
test_stop_after_display_closed_subprocess (void)
{
  g_setenv ("GDK_BACKEND", "x11", TRUE);
  g_setenv ("GSK_RENDERER", "cairo", TRUE);
  g_setenv ("GTK_A11Y", "none", TRUE);
  g_setenv ("GTK_IM_MODULE", "gtk-im-context-simple", TRUE);

  NimfxPopupWindow *window = popup_new ();
  g_assert_true (nimfx_service_start (NIMFX_SERVICE (window)));
  GdkDisplay *disp = gdk_display_get_default ();
  g_assert_nonnull (disp);
  gdk_display_close (disp);
  g_test_log_set_fatal_handler (allow_closed_display_critical, NULL);
  nimfx_service_stop (NIMFX_SERVICE (window));
  g_test_log_set_fatal_handler (NULL, NULL);
  g_object_unref (window);
}

static void
test_scale (gconstpointer path)
{
  Display *display = XOpenDisplay (NULL);

  if (display == NULL)
  {
    g_test_skip ("no X11 display");
    return;
  }

  XCloseDisplay (display);
  g_test_trap_subprocess (path, 0, 0);
  g_test_trap_assert_passed ();
}
#endif

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/popup-window/no-display", test_no_display);
  g_test_add_func ("/popup-window/no-display/subprocess", test_no_display_subprocess);
#ifdef USE_X11
  g_test_add_data_func ("/popup-window/scale-1", "/popup-window/scale-1/subprocess", test_scale);
  g_test_add_func ("/popup-window/scale-1/subprocess", test_scale_1);
  g_test_add_data_func ("/popup-window/scale-2", "/popup-window/scale-2/subprocess", test_scale);
  g_test_add_func ("/popup-window/scale-2/subprocess", test_scale_2);
  g_test_add_data_func ("/popup-window/device-pixels-1",
                        "/popup-window/device-pixels-1/subprocess", test_scale);
  g_test_add_func ("/popup-window/device-pixels-1/subprocess", test_device_pixels_scale_1);
  g_test_add_data_func ("/popup-window/device-pixels-2",
                        "/popup-window/device-pixels-2/subprocess", test_scale);
  g_test_add_func ("/popup-window/device-pixels-2/subprocess", test_device_pixels_scale_2);
  g_test_add_data_func ("/popup-window/stop-after-display-closed",
                        "/popup-window/stop-after-display-closed/subprocess", test_scale);
  g_test_add_func ("/popup-window/stop-after-display-closed/subprocess",
                   test_stop_after_display_closed_subprocess);
#endif

  return g_test_run ();
}

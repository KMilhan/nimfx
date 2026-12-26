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

  /* The mouse */
  gtk_widget_activate (GTK_WIDGET (gtk_list_box_get_row_at_index (window->list, 2)));
  gtk_adjustment_set_value (window->pages, 3);
  run_main_loop (300);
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

  nimfx_test_ic_free (program);
  nimfx_service_stop (NIMFX_SERVICE (window));
  g_assert_false (find_popup (display, &popup));

  g_object_unref (window);
  g_string_free (calls, TRUE);
  XCloseDisplay (display);
}

static void test_scale_1 (void) { check_scale (1); }
static void test_scale_2 (void) { check_scale (2); }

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
#endif

  return g_test_run ();
}

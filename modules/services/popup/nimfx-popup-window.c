/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-popup-window.c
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
#include <gtk/gtk.h>
#include <nimfx-modules.h>
#include "nimfx-popup-position.h"
#if defined (GDK_WINDOWING_X11) && defined (HAVE_GTK4_X11)
#define USE_X11 1
#include <gdk/x11/gdkx.h>
#include <unistd.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#endif

#define NIMFX_TYPE_POPUP_WINDOW             (nimfx_popup_window_get_type ())
#define NIMFX_POPUP_WINDOW(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_POPUP_WINDOW, NimfxPopupWindow))
#define NIMFX_POPUP_WINDOW_CLASS(klass)     (G_TYPE_CHECK_CLASS_CAST ((klass), NIMFX_TYPE_POPUP_WINDOW, NimfxPopupWindowClass))
#define NIMFX_IS_POPUP_WINDOW(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_POPUP_WINDOW))
#define NIMFX_IS_POPUP_WINDOW_CLASS(klass)  (G_TYPE_CHECK_CLASS_TYPE ((klass), NIMFX_TYPE_POPUP_WINDOW))
#define NIMFX_POPUP_WINDOW_GET_CLASS(obj)   (G_TYPE_INSTANCE_GET_CLASS ((obj), NIMFX_TYPE_POPUP_WINDOW, NimfxPopupWindowClass))

#define ROW_HEIGHT     32
#define LIST_WIDTH     200
#define MAX_TEXT_WIDTH 80 /* In characters */

typedef struct _NimfxPopupWindow      NimfxPopupWindow;
typedef struct _NimfxPopupWindowClass NimfxPopupWindowClass;

/* A line with the text that is being composed, and a list with the candidates */
struct _NimfxPopupWindow
{
  NimfxService    parent_instance;

  NimfxServiceIC *ic; /* Weak */
  GtkWidget      *window; /* NULL while the service is stopped */
  GtkWidget      *entry;
  GtkWidget      *list_box; /* With its scrollbar */
  GtkListBox     *list;
  GtkGesture     *press;
  GtkListBoxRow  *pressed_row;
  guint           page;
  GtkWidget      *scrollbar;
  GtkAdjustment  *pages;
  GtkCssProvider *css_provider;
};

struct _NimfxPopupWindowClass
{
  /*< private >*/
  NimfxServiceClass parent_class;
};

static void nimfx_popup_window_iface_init (NimfxPopupInterface *iface);

G_DEFINE_DYNAMIC_TYPE_EXTENDED (NimfxPopupWindow,
                                nimfx_popup_window,
                                NIMFX_TYPE_SERVICE,
                                0,
                                G_IMPLEMENT_INTERFACE_DYNAMIC (NIMFX_TYPE_POPUP,
                                                               nimfx_popup_window_iface_init));

#ifdef USE_X11
/* GTK 4 cannot place a window. It has also deprecated these functions, but there
 * is no other way on X11. */
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
static gboolean
get_x11_window (GtkWidget  *window,
                Display   **display,
                Window     *xid,
                gint       *scale)
{
  GdkSurface *surface = gtk_native_get_surface (GTK_NATIVE (window));

  if (surface == NULL || !GDK_IS_X11_SURFACE (surface))
    return FALSE;

  *display = gdk_x11_display_get_xdisplay (gdk_surface_get_display (surface));
  *xid     = gdk_x11_surface_get_xid (surface);
  *scale   = MAX (gdk_surface_get_scale_factor (surface), 1);

  return TRUE;
}
G_GNUC_END_IGNORE_DEPRECATIONS

/* The window manager must neither decorate the popup nor give it the focus. */
static void
make_x11_popup (GtkWidget *window)
{
  XSetWindowAttributes attributes = { .override_redirect = True };
  unsigned long        pid        = getpid ();
  Display             *display;
  Window               xid;
  gint                 scale;

  if (!get_x11_window (window, &display, &xid, &scale))
    return;

  Atom type = XInternAtom (display, "_NET_WM_WINDOW_TYPE_POPUP_MENU", False);

  XChangeWindowAttributes (display, xid, CWOverrideRedirect, &attributes);
  XChangeProperty (display, xid, XInternAtom (display, "_NET_WM_WINDOW_TYPE", False), XA_ATOM,
                   32, PropModeReplace, (const unsigned char *) &type, 1);
  XChangeProperty (display, xid, XInternAtom (display, "_NET_WM_PID", False), XA_CARDINAL,
                   32, PropModeReplace, (const unsigned char *) &pid, 1);
}

/* Finds the monitor of a point. Otherwise it is the first one. */
static gboolean
get_monitor_geometry (GtkWidget      *window,
                      gint            x,
                      gint            y,
                      NimfxRectangle *geometry)
{
  GListModel *monitors = gdk_display_get_monitors (gtk_widget_get_display (window));
  gboolean    found    = FALSE;

  for (guint i = 0; i < g_list_model_get_n_items (monitors); i++)
  {
    g_autoptr(GdkMonitor) monitor  = g_list_model_get_item (monitors, i);
    GdkRectangle          area;
    gboolean              has_point;

    gdk_monitor_get_geometry (monitor, &area);
    has_point = gdk_rectangle_contains_point (&area, x, y);

    if (has_point || !found)
      *geometry = (NimfxRectangle) { area.x, area.y, area.width, area.height };
    found = TRUE;

    if (has_point)
      break;
  }

  return found;
}

static gint
place_x11_popup (GtkWidget      *window,
                 NimfxServiceIC *ic,
                 gint            width,
                 gint            height)
{
  NimfxRectangle  cursor = *nimfx_service_ic_get_cursor_location (ic);
  NimfxRectangle  monitor;
  Display        *display;
  Window          xid;
  gint            scale, x, y;

  if (!get_x11_window (window, &display, &xid, &scale))
    return width;

  if (NIMFX_SERVICE_IC_GET_CLASS (ic)->has_device_pixels)
  {
    cursor.x      /= scale;
    cursor.y      /= scale;
    cursor.width  /= scale;
    if (cursor.height > 0)
      cursor.height = MAX (1, cursor.height / scale);
  }

  if (!get_monitor_geometry (window, cursor.x, cursor.y, &monitor))
    return width;

  width = MIN (width, monitor.width);
  nimfx_popup_compute_position (&cursor, &monitor, width, height, &x, &y);

  /* Xlib counts in device pixels. */
  XMoveResizeWindow (display, xid, x * scale, y * scale,
                     MAX (1, width * scale), MAX (1, height * scale));
  XRaiseWindow (display, xid);
  XFlush (display);

  return width;
}
#endif

static GtkWidget *
append_label (GtkWidget *box,
              GtkAlign   align)
{
  GtkWidget *label = gtk_label_new (NULL);

  gtk_label_set_single_line_mode (GTK_LABEL (label), TRUE);
  gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
  gtk_widget_set_halign (label, align);
  gtk_box_append (GTK_BOX (box), label);

  return label;
}

/* The rows stay for the next list, because the list changes with every key. */
static GtkWidget *
get_row (GtkListBox *list,
         guint       index)
{
  GtkListBoxRow *row = gtk_list_box_get_row_at_index (list, index);

  if (row)
    return GTK_WIDGET (row);

  g_autofree gchar *number = g_strdup_printf ("%u", (index + 1) % 10);
  GtkWidget        *box    = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);

  gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
  gtk_label_set_text (GTK_LABEL (append_label (box, GTK_ALIGN_START)), number);
  gtk_widget_set_hexpand (append_label (box, GTK_ALIGN_START), TRUE);
  append_label (box, GTK_ALIGN_END);
  gtk_list_box_append (list, box);

  return GTK_WIDGET (gtk_list_box_get_row_at_index (list, index));
}

static void
set_row (GtkWidget   *row,
         const gchar *text,
         const gchar *comment)
{
  GtkWidget *box           = gtk_list_box_row_get_child (GTK_LIST_BOX_ROW (row));
  GtkWidget *comment_label = gtk_widget_get_last_child (box);

  gtk_label_set_text (GTK_LABEL (gtk_widget_get_prev_sibling (comment_label)), text);
  gtk_label_set_text (GTK_LABEL (comment_label), comment ? comment : "");
  gtk_widget_set_visible (row, TRUE);
}

static void
update_text (NimfxPopupWindow *window)
{
  gint         cursor_pos;
  const gchar *text = nimfx_service_ic_get_popup_text (window->ic, &cursor_pos);

  gtk_widget_set_visible (window->entry, text != NULL);

  if (text == NULL)
    return;

  gtk_editable_set_text (GTK_EDITABLE (window->entry), text);
  gtk_editable_set_position (GTK_EDITABLE (window->entry), cursor_pos);
  /* Most characters here are as wide as two letters. */
  gtk_editable_set_max_width_chars (GTK_EDITABLE (window->entry),
                                    CLAMP (g_utf8_strlen (text, -1) * 2, 1, MAX_TEXT_WIDTH));
}

static void on_page_changed (GtkAdjustment    *pages,
                             NimfxPopupWindow *window);

static void
update_candidates (NimfxPopupWindow *window)
{
  NimfxCandidates *candidates = nimfx_service_ic_get_candidates (window->ic);

  if (candidates == NULL)
  {
    window->page = 0;
    gtk_widget_set_visible (window->list_box, FALSE);
    return;
  }

  guint          length   = nimfx_candidates_get_length (candidates);
  guint          n_pages  = MAX (nimfx_candidates_get_n_pages (candidates), 1);
  gint           selected = nimfx_candidates_get_selected (candidates);
  GtkListBoxRow *row;

  gtk_widget_set_visible (window->list_box, length > 0);

  for (guint i = 0; i < length; i++)
    set_row (get_row (window->list, i), nimfx_candidates_get_text (candidates, i),
             nimfx_candidates_get_comment (candidates, i));

  for (guint i = length; (row = gtk_list_box_get_row_at_index (window->list, i)); i++)
    gtk_widget_set_visible (GTK_WIDGET (row), FALSE);

  gtk_list_box_select_row (window->list, selected < 0 ? NULL :
                           gtk_list_box_get_row_at_index (window->list, selected));

  /* Keep the popup height stable on shorter last pages, using the measured row
   * height when font scaling makes rows taller than ROW_HEIGHT. */
  gint row_height = ROW_HEIGHT;

  for (guint i = 0; i < length; i++)
  {
    GtkListBoxRow *visible_row = gtk_list_box_get_row_at_index (window->list, i);
    gint           nat_height  = 0;

    if (visible_row != NULL)
    {
      gtk_widget_measure (GTK_WIDGET (visible_row), GTK_ORIENTATION_VERTICAL, -1,
                          NULL, &nat_height, NULL, NULL);
      if (nat_height > row_height)
        row_height = nat_height;
    }
  }

  gtk_widget_set_size_request (GTK_WIDGET (window->list), LIST_WIDTH, row_height *
                               (gint) MAX (nimfx_candidates_get_page_size (candidates), length));

  g_signal_handlers_block_by_func (window->pages, on_page_changed, window);
  window->page = nimfx_candidates_get_page (candidates);
  gtk_adjustment_configure (window->pages, window->page, 1, n_pages + 1, 1, 1, 1);
  g_signal_handlers_unblock_by_func (window->pages, on_page_changed, window);
}

/* On GTK 4.14 the first click after the popup reopens under a stationary
 * pointer can reach the window without reaching the list. */
static GtkListBoxRow *
row_at_point (NimfxPopupWindow *window,
              gdouble           x,
              gdouble           y)
{
  GtkWidget *widget = gtk_widget_pick (window->window, x, y, GTK_PICK_DEFAULT);
  GtkWidget *row = widget ? gtk_widget_get_ancestor (widget, GTK_TYPE_LIST_BOX_ROW) : NULL;

  return row ? GTK_LIST_BOX_ROW (row) : NULL;
}

static void
clear_press (NimfxPopupWindow *window)
{
  if (window->pressed_row)
  {
    gtk_widget_unset_state_flags (GTK_WIDGET (window->pressed_row), GTK_STATE_FLAG_ACTIVE);
    window->pressed_row = NULL;
  }
}

static void
on_row_pressed (GtkGestureClick       *gesture,
                G_GNUC_UNUSED gint     n_press,
                gdouble                x,
                gdouble                y,
                NimfxPopupWindow      *window)
{
  GtkListBoxRow *row = row_at_point (window, x, y);

  clear_press (window);
  if (row && gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED))
  {
    window->pressed_row = row;
    gtk_widget_set_state_flags (GTK_WIDGET (row), GTK_STATE_FLAG_ACTIVE, FALSE);
    g_debug (G_STRLOC ": %s: row %d", G_STRFUNC, gtk_list_box_row_get_index (row));
  }
}

static void
on_row_released (G_GNUC_UNUSED GtkGestureClick *gesture,
                 G_GNUC_UNUSED gint             n_press,
                 gdouble                        x,
                 gdouble                        y,
                 NimfxPopupWindow              *window)
{
  GtkListBoxRow *row = window->pressed_row;

  clear_press (window);
  if (row && row == row_at_point (window, x, y))
    gtk_widget_activate (GTK_WIDGET (row));
}

/* Rows are reused even when the candidate at a given index changes. */
static gboolean
pressed_candidate_changed (NimfxPopupWindow *window,
                           NimfxServiceIC   *ic)
{
  if (!window->pressed_row)
    return FALSE;

  NimfxCandidates *candidates = nimfx_service_ic_get_candidates (ic);
  guint            index      = gtk_list_box_row_get_index (window->pressed_row);

  if (window->ic != ic || !candidates || window->page != nimfx_candidates_get_page (candidates) ||
      index >= nimfx_candidates_get_length (candidates))
    return TRUE;

  GtkWidget *box     = gtk_list_box_row_get_child (window->pressed_row);
  GtkWidget *comment = gtk_widget_get_last_child (box);
  GtkWidget *text    = gtk_widget_get_prev_sibling (comment);

  return g_strcmp0 (gtk_label_get_text (GTK_LABEL (text)),
                     nimfx_candidates_get_text (candidates, index)) != 0 ||
         g_strcmp0 (gtk_label_get_text (GTK_LABEL (comment)),
                     nimfx_candidates_get_comment (candidates, index)) != 0;
}

static void
nimfx_popup_window_show (NimfxPopup     *popup,
                         NimfxServiceIC *ic)
{
  NimfxPopupWindow *window = NIMFX_POPUP_WINDOW (popup);
  gint              width, height;

  if (window->window == NULL)
    return;

  if (pressed_candidate_changed (window, ic))
    clear_press (window);

  g_set_weak_pointer (&window->ic, ic);
  update_text (window);
  update_candidates (window);

  gtk_widget_measure (window->window, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &width, NULL, NULL);
  gtk_widget_measure (window->window, GTK_ORIENTATION_VERTICAL, width, NULL, &height, NULL, NULL);
#ifdef USE_X11
  /* Before the popup is visible, because the user would see it at its last place. */
  width = place_x11_popup (window->window, ic, width, height);
#endif
  gtk_window_set_default_size (GTK_WINDOW (window->window), width, height);
  gtk_widget_set_visible (window->window, TRUE);
  g_debug (G_STRLOC ": %s: page %u", G_STRFUNC, window->page);
}

static void
nimfx_popup_window_hide (NimfxPopup     *popup,
                         NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxPopupWindow *window = NIMFX_POPUP_WINDOW (popup);

  if (window->ic != ic)
    return;

  g_clear_weak_pointer (&window->ic);

  if (window->window)
  {
    gtk_event_controller_reset (GTK_EVENT_CONTROLLER (window->press));
    clear_press (window);
    gtk_widget_set_visible (window->window, FALSE);
  }
}

static void
nimfx_popup_window_iface_init (NimfxPopupInterface *iface)
{
  iface->show = nimfx_popup_window_show;
  iface->hide = nimfx_popup_window_hide;
}

static void
on_row_activated (G_GNUC_UNUSED GtkListBox *list,
                  GtkListBoxRow            *row,
                  NimfxPopupWindow         *window)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (window->ic)
    nimfx_service_ic_select_candidate (window->ic, gtk_list_box_row_get_index (row));
}

static void
on_page_changed (GtkAdjustment    *pages,
                 NimfxPopupWindow *window)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (window->ic == NULL)
    return;

  NimfxCandidates *candidates = nimfx_service_ic_get_candidates (window->ic);
  gdouble          value      = gtk_adjustment_get_value (pages);
  guint            page       = value > 0.5 ? (guint) (value + 0.5) : 1;

  if (candidates == NULL || page != nimfx_candidates_get_page (candidates))
    nimfx_service_ic_go_to_page (window->ic, page);
}

static const gchar *
nimfx_popup_window_get_id (G_GNUC_UNUSED NimfxService *service)
{
  return "nimfx-popup";
}

static gboolean
nimfx_popup_window_is_active (NimfxService *service)
{
  return NIMFX_POPUP_WINDOW (service)->window != NULL;
}

static void
add_css (NimfxPopupWindow *window)
{
  const gchar *css = "window.nimfx-popup { border: 1px solid @borders; }"
                     "window.nimfx-popup row { min-height: 32px; padding: 0 6px;"
                     "                         font-family: Sans; font-size: 14pt; }";

  window->css_provider = gtk_css_provider_new ();
#if GTK_CHECK_VERSION (4, 12, 0)
  gtk_css_provider_load_from_string (window->css_provider, css);
#else
  gtk_css_provider_load_from_data (window->css_provider, css, -1);
#endif
  gtk_style_context_add_provider_for_display (gdk_display_get_default (),
                                              GTK_STYLE_PROVIDER (window->css_provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

static gboolean
nimfx_popup_window_start (NimfxService *service)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxPopupWindow *window = NIMFX_POPUP_WINDOW (service);

  if (window->window)
    return TRUE;

  /* A Wayland program cannot say where its window goes, and the window would take
   * the focus from the program that shows the candidates. */
  if (!gtk_is_initialized ())
    gdk_set_allowed_backends ("x11");
  /* From the second call on, GTK returns TRUE even without a display. */
  if (!gtk_init_check () || gdk_display_get_default () == NULL)
  {
    g_message ("There is no X server, so programs that use an input module of Nimfx "
               "show no candidates");
    return FALSE;
  }

  add_css (window);

  /* The server must not become a client of itself. */
  window->entry = g_object_new (GTK_TYPE_ENTRY, "im-module", "gtk-im-context-simple", NULL);
  gtk_editable_set_editable (GTK_EDITABLE (window->entry), FALSE);
  gtk_editable_set_width_chars (GTK_EDITABLE (window->entry), 1);

  window->list = GTK_LIST_BOX (gtk_list_box_new ());
  gtk_widget_set_hexpand (GTK_WIDGET (window->list), TRUE);
  g_signal_connect (window->list, "row-activated", G_CALLBACK (on_row_activated), window);

  window->pages     = gtk_adjustment_new (1, 1, 2, 1, 1, 1);
  window->scrollbar = gtk_scrollbar_new (GTK_ORIENTATION_VERTICAL, window->pages);
  g_signal_connect (window->pages, "value-changed", G_CALLBACK (on_page_changed), window);

  window->list_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_append (GTK_BOX (window->list_box), GTK_WIDGET (window->list));
  gtk_box_append (GTK_BOX (window->list_box), window->scrollbar);

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  gtk_box_append (GTK_BOX (box), window->entry);
  gtk_box_append (GTK_BOX (box), window->list_box);

  window->window = gtk_window_new ();
  gtk_widget_add_css_class (window->window, "nimfx-popup");
  gtk_window_set_decorated (GTK_WINDOW (window->window), FALSE);
  gtk_window_set_resizable (GTK_WINDOW (window->window), FALSE);
  gtk_widget_set_focusable (window->window, FALSE);
  gtk_window_set_child (GTK_WINDOW (window->window), box);
  window->press = gtk_gesture_click_new ();
  g_signal_connect (window->press, "pressed", G_CALLBACK (on_row_pressed), window);
  g_signal_connect (window->press, "released", G_CALLBACK (on_row_released), window);
  g_signal_connect_swapped (window->press, "cancel", G_CALLBACK (clear_press), window);
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (window->press), GTK_PHASE_CAPTURE);
  gtk_widget_add_controller (window->window, GTK_EVENT_CONTROLLER (window->press));
  gtk_widget_realize (window->window);
#ifdef USE_X11
  make_x11_popup (window->window);
#endif

  return TRUE;
}

static void
nimfx_popup_window_stop (NimfxService *service)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxPopupWindow *window = NIMFX_POPUP_WINDOW (service);

  if (window->window == NULL)
    return;

  g_clear_weak_pointer (&window->ic);
  clear_press (window);
  gtk_window_destroy (GTK_WINDOW (g_steal_pointer (&window->window)));
  GdkDisplay *display = gdk_display_get_default ();
  if (display)
    gtk_style_context_remove_provider_for_display (display,
                                                   GTK_STYLE_PROVIDER (window->css_provider));
  g_clear_object (&window->css_provider);
}

static void
nimfx_popup_window_init (G_GNUC_UNUSED NimfxPopupWindow *window)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

static void
nimfx_popup_window_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_popup_window_stop (NIMFX_SERVICE (object));

  G_OBJECT_CLASS (nimfx_popup_window_parent_class)->finalize (object);
}

static void
nimfx_popup_window_class_init (NimfxPopupWindowClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxServiceClass *service_class = NIMFX_SERVICE_CLASS (class);

  service_class->get_id    = nimfx_popup_window_get_id;
  service_class->start     = nimfx_popup_window_start;
  service_class->stop      = nimfx_popup_window_stop;
  service_class->is_active = nimfx_popup_window_is_active;

  G_OBJECT_CLASS (class)->finalize = nimfx_popup_window_finalize;
}

static void
nimfx_popup_window_class_finalize (G_GNUC_UNUSED NimfxPopupWindowClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

void
module_register_type (GTypeModule *type_module)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_popup_window_register_type (type_module);
}

GType
module_get_type (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return nimfx_popup_window_get_type ();
}

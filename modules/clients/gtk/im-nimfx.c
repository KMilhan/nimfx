/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * im-nimfx.c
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
#include "nimfx-profile-private.h"
#include <gtk/gtk.h>
#include <gtk/gtkimmodule.h>
#include <glib/gi18n.h>
#include <nimfx.h>
#include "../../nimfx-key-state.h"
#include "nimfx-gtk-preedit.h"
#include "nimfx-gtk-terminal.h"
#ifdef HAVE_GTK3_X11
#include <X11/XKBlib.h>
#include <gdk/gdkx.h>
#ifdef HAVE_XINPUT2
#include <X11/extensions/XInput2.h>
#endif
#endif

#define NIMFX_GTK_TYPE_IM_CONTEXT  (nimfx_gtk_im_context_get_type ())
#define NIMFX_GTK_IM_CONTEXT(obj)  (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_GTK_TYPE_IM_CONTEXT, NimfxGtkIMContext))
#define NIMFX_GTK_IS_IM_CONTEXT(obj)  (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_GTK_TYPE_IM_CONTEXT))

typedef struct _NimfxGtkIMContext      NimfxGtkIMContext;
typedef struct _NimfxGtkIMContextClass NimfxGtkIMContextClass;

#ifdef HAVE_GTK3_X11
typedef struct
{
  gint    type;
  guint32 time;
  guint16 keycode;
} HookedKeyEvent;

#define MAX_HOOKED_UNHANDLED 8
#endif

struct _NimfxGtkIMContext
{
  GtkIMContext  parent_instance;

  NimfxIM      *im;
  GtkIMContext *simple;
  NimfxGtkCompose compose;
  GdkWindow    *client_window;
  gboolean      has_focus;
  gboolean      is_destroying;
  NimfxKeyState keys;
#ifdef HAVE_GTK3_X11
  GSignalGroup *entry_clicks;
  /* Root coordinates of client_window (0, 0). Reusing them skips an X round
   * trip while the geometry below stays the way GDK already tracks it. */
  GdkWindow    *cursor_window;
  gboolean      has_cursor_origin;
  gint          cursor_origin_x;
  gint          cursor_origin_y;
  /* Geometry GDK already knows about, taken together with the origin. A move
   * or a resize changes it, so the cached origin stops being usable. GDK keeps
   * these values in its own cache, so checking them costs no round trip. */
  GdkWindow    *cursor_toplevel;
  gint          cursor_rel_x;
  gint          cursor_rel_y;
  gint          cursor_ancestor_depth;
  gint          cursor_window_width;
  gint          cursor_window_height;
  gint          cursor_toplevel_x;
  gint          cursor_toplevel_y;
  gint          cursor_toplevel_width;
  gint          cursor_toplevel_height;
  GSettings    *settings;
  gboolean      is_reset_on_gdk_button_press_event;
  gboolean      is_hook_gdk_event_key;
  gboolean      has_event_filter;
  HookedKeyEvent hooked_unhandled[MAX_HOOKED_UNHANDLED];
  guint          hooked_unhandled_len;
#endif
};

struct _NimfxGtkIMContextClass
{
  GtkIMContextClass parent_class;
};

G_DEFINE_DYNAMIC_TYPE (NimfxGtkIMContext, nimfx_gtk_im_context, GTK_TYPE_IM_CONTEXT);

#ifdef HAVE_GTK3_X11
static NimfxEvent *
translate_raw_xkey (GdkDisplay    *display,
                    NimfxEventType type,
                    guint          state,
                    guint          keycode,
                    gint           group)
{
  GdkKeymap  *keymap      = gdk_keymap_get_for_display (display ? display : gdk_display_get_default ());
  NimfxEvent *nimfx_event = nimfx_event_new (NIMFX_EVENT_NOTHING);

  nimfx_event->key.type             = type;
  nimfx_event->key.state            = (NimfxModifierType) state;
  nimfx_event->key.hardware_keycode = keycode;
  nimfx_event->key.keyval           = NIMFX_KEY_VoidSymbol;

  if (keymap)
  {
    /* Keep consumed modifiers in event->key.state: engines such as libhangul
     * read NIMFX_SHIFT_MASK from state. */
    gdk_keymap_translate_keyboard_state (keymap,
                                         nimfx_event->key.hardware_keycode,
                                         nimfx_event->key.state,
                                         group,
                                         &nimfx_event->key.keyval,
                                         NULL, NULL, NULL);
  }

  return nimfx_event;
}

static NimfxEvent *
translate_xkey_event (GdkDisplay    *display,
                      XEvent        *xevent,
                      NimfxEventType type)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GdkKeymap *keymap = gdk_keymap_get_for_display (display ? display : gdk_display_get_default ());
  gint       group  = keymap ? gdk_x11_keymap_get_group_for_state (keymap, xevent->xkey.state) : 0;

  return translate_raw_xkey (display, type, xevent->xkey.state, xevent->xkey.keycode, group);
}

#ifdef HAVE_XINPUT2
static int
get_xi2_opcode (GdkDisplay *display)
{
  static GQuark quark = 0;

  if (display == NULL || !GDK_IS_X11_DISPLAY (display))
    return -1;

  if (G_UNLIKELY (quark == 0))
    quark = g_quark_from_static_string ("nimfx-gtk-xi2-opcode");

  gpointer stored = g_object_get_qdata (G_OBJECT (display), quark);

  if (stored != NULL)
    return GPOINTER_TO_INT (stored) - 2;

  int opcode = -1, first_event = 0, first_error = 0;
  Display *xdisplay = gdk_x11_display_get_xdisplay (display);

  if (xdisplay == NULL ||
      !XQueryExtension (xdisplay, "XInputExtension", &opcode, &first_event, &first_error))
    opcode = -1;

  /* Offset by +2 so -1 (unavailable) stores as non-NULL 1. */
  g_object_set_qdata (G_OBJECT (display), quark, GINT_TO_POINTER (opcode + 2));

  return opcode;
}
#endif

static void
push_hooked_unhandled (NimfxGtkIMContext *context,
                       gint               type,
                       guint32            time,
                       guint16            keycode)
{
  if (context->hooked_unhandled_len == MAX_HOOKED_UNHANDLED)
  {
    memmove (&context->hooked_unhandled[0], &context->hooked_unhandled[1],
             sizeof (HookedKeyEvent) * (MAX_HOOKED_UNHANDLED - 1));
    context->hooked_unhandled_len--;
  }

  context->hooked_unhandled[context->hooked_unhandled_len++] =
    (HookedKeyEvent) { type, time, keycode };
}

static gboolean
take_hooked_unhandled (NimfxGtkIMContext *context,
                       const GdkEventKey *event)
{
  for (guint i = 0; i < context->hooked_unhandled_len; i++)
  {
    const HookedKeyEvent *entry = &context->hooked_unhandled[i];

    if (entry->type == (gint) event->type &&
        entry->time == event->time &&
        entry->keycode == event->hardware_keycode)
    {
      guint remaining = context->hooked_unhandled_len - i - 1;
      if (remaining > 0)
        memmove (&context->hooked_unhandled[i], &context->hooked_unhandled[i + 1],
                 sizeof (HookedKeyEvent) * remaining);
      context->hooked_unhandled_len--;
      return TRUE;
    }
  }

  return FALSE;
}
#endif

static gboolean
nimfx_gtk_im_context_is_password (NimfxGtkIMContext *context)
{
  GtkInputPurpose purpose;
  gpointer        widget = NULL;

  g_object_get (context, "input-purpose", &purpose, NULL);
  if (purpose == GTK_INPUT_PURPOSE_PASSWORD || purpose == GTK_INPUT_PURPOSE_PIN)
    return TRUE;

  /* Many programs hide the text of an entry without setting its purpose. */
  if (context->client_window)
    gdk_window_get_user_data (context->client_window, &widget);

  if (GTK_IS_ENTRY (widget))
    return !gtk_entry_get_visibility (widget);

  return nimfx_gtk_terminal_reads_password (widget);
}

/* Runs before each key too, because an entry or a terminal can start to take a
 * password while it has the focus. The caller keeps a reference to the context,
 * since the request can run signal handlers. */
static void
nimfx_gtk_im_context_update_password_mode (NimfxGtkIMContext *context)
{
  if (!context->is_destroying && context->im && context->has_focus)
    nimfx_im_set_password_mode (context->im,
                                nimfx_gtk_im_context_is_password (context));
}

static void
on_notify_input_purpose (GObject                  *object,
                         G_GNUC_UNUSED GParamSpec *pspec,
                         G_GNUC_UNUSED gpointer    user_data)
{
  g_autoptr(GObject) retained = g_object_ref (object);

  nimfx_gtk_im_context_update_password_mode (NIMFX_GTK_IM_CONTEXT (object));
}

static gboolean
nimfx_gtk_im_context_filter_keypress (GtkIMContext *context,
                                      GdkEventKey  *event)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxGtkIMContext *a_context = NIMFX_GTK_IM_CONTEXT (context);

  if (a_context->is_destroying || !a_context->im)
    return FALSE;

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (context));
  gboolean had_focus = a_context->has_focus;
  gboolean already_tried = FALSE;
  guint32 time = 0;
  NimfxEventType type = NIMFX_EVENT_NOTHING;
#ifdef HAVE_GTK3_X11
  already_tried = take_hooked_unhandled (a_context, event);
  if (event->window && GDK_IS_X11_WINDOW (event->window))
    time = event->time;
#endif

  if (!already_tried)
  {
    type = nimfx_key_event_type (&a_context->keys, event->hardware_keycode,
                                 event->type == GDK_KEY_PRESS, time);
    if (event->type == GDK_KEY_PRESS)
      nimfx_gtk_im_context_update_password_mode (a_context);
  }
  if (a_context->is_destroying || (had_focus && !a_context->has_focus))
    return FALSE;
  if (!already_tried && a_context->im && a_context->compose != NIMFX_GTK_COMPOSE_ACTIVE)
  {
    NimfxEvent key = { .key = { type, event->state, event->keyval, event->hardware_keycode } };
    gboolean handled = nimfx_im_filter_event (a_context->im, &key);

    if (handled || a_context->is_destroying || (had_focus && !a_context->has_focus))
      return handled;
  }

  if (a_context->is_destroying || !a_context->simple)
    return FALSE;

  /* A commit can dispose of the outer context during preedit-start. */
  g_autoptr(GtkIMContext) simple = g_object_ref (a_context->simple);
  return gtk_im_context_filter_keypress (simple, event);
}

static void
nimfx_gtk_im_context_reset (GtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* The program can drop the context when it gets the text. */
  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (context));
  NimfxGtkIMContext *a_context = NIMFX_GTK_IM_CONTEXT (context);

  if (a_context->is_destroying)
    return;

  if (a_context->im)
    nimfx_im_reset (a_context->im);
  if (!a_context->is_destroying && a_context->simple &&
      a_context->compose != NIMFX_GTK_COMPOSE_STARTING)
  {
    g_autoptr(GtkIMContext) simple = g_object_ref (a_context->simple);
    gtk_im_context_reset (simple);
  }
}

#ifdef HAVE_GTK3_X11
static GdkFilterReturn
on_gdk_x_event (XEvent           *xevent,
                G_GNUC_UNUSED GdkEvent         *event,
                NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s: %p, %" G_GINT64_FORMAT, G_STRFUNC, context,
           g_get_real_time ());

  gboolean retval = FALSE;

  if (context->is_destroying || context->has_focus == FALSE ||
      context->client_window == NULL || gdk_window_is_destroyed (context->client_window) ||
      !GDK_IS_X11_WINDOW (context->client_window) || context->im == NULL)
    return GDK_FILTER_CONTINUE;

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (context));

  GdkDisplay *display = gdk_window_get_display (context->client_window);

  switch (xevent->type)
  {
    case KeyPress:
    case KeyRelease:
      if (context->is_hook_gdk_event_key && context->compose != NIMFX_GTK_COMPOSE_ACTIVE)
      {
        NimfxEventType type = nimfx_key_event_type (&context->keys, xevent->xkey.keycode,
                                                    xevent->type == KeyPress, xevent->xkey.time);
        if (xevent->type == KeyPress)
          nimfx_gtk_im_context_update_password_mode (context);
        if (context->is_destroying || !context->has_focus || !context->im)
          return GDK_FILTER_CONTINUE;
        NimfxEvent *nimfx_event = translate_xkey_event (display, xevent, type);
        retval = nimfx_im_filter_event (context->im, nimfx_event);
        nimfx_event_free (nimfx_event);
        if (!retval && !context->is_destroying)
          push_hooked_unhandled (context,
                                 xevent->type == KeyPress ? GDK_KEY_PRESS : GDK_KEY_RELEASE,
                                 (guint32) xevent->xkey.time,
                                 (guint16) xevent->xkey.keycode);
      }
      break;
    case ButtonPress:
      if (context->is_reset_on_gdk_button_press_event)
        nimfx_gtk_im_context_reset (GTK_IM_CONTEXT (context));
      break;
#ifdef HAVE_XINPUT2
    case GenericEvent:
      if (xevent->xcookie.data != NULL &&
          xevent->xcookie.extension == get_xi2_opcode (display))
      {
        int evtype = xevent->xcookie.evtype;

        if ((evtype == XI_KeyPress || evtype == XI_KeyRelease) &&
            context->is_hook_gdk_event_key &&
            context->compose != NIMFX_GTK_COMPOSE_ACTIVE)
        {
          const XIDeviceEvent *xi = xevent->xcookie.data;

          if (evtype == XI_KeyPress)
            nimfx_gtk_im_context_update_password_mode (context);
          if (context->is_destroying || !context->has_focus || !context->im)
            return GDK_FILTER_CONTINUE;
          NimfxEventType type = NIMFX_EVENT_KEY_RELEASE;
          if (evtype == XI_KeyPress)
            type = (xi->flags & XIKeyRepeat) ? NIMFX_EVENT_KEY_REPEAT : NIMFX_EVENT_KEY_PRESS;
          NimfxEvent *nimfx_event = translate_raw_xkey (display, type,
                                                        (guint) xi->mods.effective,
                                                        (guint) xi->detail,
                                                        xi->group.effective);
          retval = nimfx_im_filter_event (context->im, nimfx_event);
          nimfx_event_free (nimfx_event);
          if (!retval && !context->is_destroying)
            push_hooked_unhandled (context,
                                   evtype == XI_KeyPress ? GDK_KEY_PRESS : GDK_KEY_RELEASE,
                                   (guint32) xi->time,
                                   (guint16) xi->detail);
        }
        else if (evtype == XI_ButtonPress &&
                 context->is_reset_on_gdk_button_press_event)
        {
          nimfx_gtk_im_context_reset (GTK_IM_CONTEXT (context));
        }
      }
      break;
#endif
    default:
      break;
  }

  if (retval == FALSE)
    return GDK_FILTER_CONTINUE;
  else
    return GDK_FILTER_REMOVE;
}

static void
nimfx_gtk_im_context_clear_cursor_origin (NimfxGtkIMContext *context)
{
  g_clear_object (&context->cursor_window);
  context->has_cursor_origin = FALSE;
  context->cursor_toplevel = NULL;
}

/* Walk GDK's cached parent chain up to toplevel so moves or reparenting of
 * intermediate ancestor windows invalidate the cached root origin. */
static gboolean
nimfx_gtk_im_context_get_relative_origin (GdkWindow *window,
                                          GdkWindow *toplevel,
                                          gint      *rel_x,
                                          gint      *rel_y,
                                          gint      *depth)
{
  gint sum_x = 0;
  gint sum_y = 0;
  gint steps = 0;
  GdkWindow *w = window;

  while (w != NULL && w != toplevel)
  {
    gint x = 0, y = 0;
    gdk_window_get_position (w, &x, &y);
    sum_x += x;
    sum_y += y;
    steps++;
    w = gdk_window_get_parent (w);
  }

  if (w != toplevel)
    return FALSE;

  *rel_x = sum_x;
  *rel_y = sum_y;
  *depth = steps;
  return TRUE;
}

/* The cached origin belongs to the window it was taken from. It stays usable
 * while the client window, its intermediate ancestors, and its toplevel keep
 * the geometry that GDK already tracks, so a move or resize forces a fresh
 * coordinate lookup. */
static gboolean
nimfx_gtk_im_context_cursor_origin_is_usable (NimfxGtkIMContext *context)
{
  GdkWindow *window = context->client_window;
  GdkWindow *toplevel = window ? gdk_window_get_toplevel (window) : NULL;
  gint rel_x, rel_y, depth, x, y;

  if (!context->has_cursor_origin || context->cursor_window != window ||
      context->cursor_toplevel != toplevel || !toplevel)
    return FALSE;

  if (!nimfx_gtk_im_context_get_relative_origin (window, toplevel,
                                                 &rel_x, &rel_y, &depth))
    return FALSE;

  if (context->cursor_rel_x != rel_x || context->cursor_rel_y != rel_y ||
      context->cursor_ancestor_depth != depth ||
      context->cursor_window_width  != gdk_window_get_width (window) ||
      context->cursor_window_height != gdk_window_get_height (window))
    return FALSE;

  gdk_window_get_position (toplevel, &x, &y);

  if (context->cursor_toplevel_x != x || context->cursor_toplevel_y != y ||
      context->cursor_toplevel_width  != gdk_window_get_width (toplevel) ||
      context->cursor_toplevel_height != gdk_window_get_height (toplevel))
    return FALSE;

  return TRUE;
}

static void
nimfx_gtk_im_context_set_cursor_origin (NimfxGtkIMContext *context,
                                        gint               origin_x,
                                        gint               origin_y)
{
  GdkWindow *window = context->client_window;
  GdkWindow *toplevel = window ? gdk_window_get_toplevel (window) : NULL;
  gint rel_x, rel_y, depth, x, y;

  if (!window || !toplevel ||
      !nimfx_gtk_im_context_get_relative_origin (window, toplevel,
                                                 &rel_x, &rel_y, &depth))
  {
    nimfx_gtk_im_context_clear_cursor_origin (context);
    return;
  }

  if (context->cursor_window != context->client_window)
  {
    g_clear_object (&context->cursor_window);
    context->cursor_window = g_object_ref (context->client_window);
  }

  context->has_cursor_origin = TRUE;
  context->cursor_origin_x = origin_x;
  context->cursor_origin_y = origin_y;
  context->cursor_toplevel = toplevel;
  context->cursor_rel_x = rel_x;
  context->cursor_rel_y = rel_y;
  context->cursor_ancestor_depth = depth;
  context->cursor_window_width = gdk_window_get_width (window);
  context->cursor_window_height = gdk_window_get_height (window);

  gdk_window_get_position (toplevel, &x, &y);
  context->cursor_toplevel_x = x;
  context->cursor_toplevel_y = y;
  context->cursor_toplevel_width = gdk_window_get_width (toplevel);
  context->cursor_toplevel_height = gdk_window_get_height (toplevel);
}

/* GtkEntry misses the presses consumed by the X filter and can move the
 * cursor without resetting the preedit. Finish it before the entry moves. */
static gboolean
on_entry_button_press (G_GNUC_UNUSED GtkEntry *entry,
                       GdkEventButton         *event,
                       NimfxGtkIMContext      *context)
{
  if (context->has_focus && context->im && event->window == context->client_window &&
      event->type == GDK_BUTTON_PRESS && event->button == GDK_BUTTON_PRIMARY)
  {
    g_autofree gchar *text = NULL;
    nimfx_im_get_preedit_string (context->im, &text, NULL, NULL);
    if (text && *text)
      nimfx_gtk_im_context_reset (GTK_IM_CONTEXT (context));
  }
  return GDK_EVENT_PROPAGATE;
}

static void
update_entry_clicks (NimfxGtkIMContext *context)
{
  gpointer widget = NULL;
  if (context->is_hook_gdk_event_key && !context->is_reset_on_gdk_button_press_event &&
      context->client_window && GDK_IS_X11_WINDOW (context->client_window))
    gdk_window_get_user_data (context->client_window, &widget);

  if (!GTK_IS_ENTRY (widget))
  {
    g_clear_object (&context->entry_clicks);
    return;
  }
  if (!context->entry_clicks)
  {
    context->entry_clicks = g_signal_group_new (GTK_TYPE_ENTRY);
    g_signal_group_connect_object (context->entry_clicks, "button-press-event",
                                   G_CALLBACK (on_entry_button_press), context, 0);
  }
  g_signal_group_set_target (context->entry_clicks, widget);
}
#endif

static void
nimfx_gtk_im_context_set_client_window (GtkIMContext *context,
                                        GdkWindow    *window)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxGtkIMContext *a_context = NIMFX_GTK_IM_CONTEXT (context);

  if (g_set_object (&a_context->client_window, window))
  {
    nimfx_key_state_clear (&a_context->keys);
#ifdef HAVE_GTK3_X11
    a_context->hooked_unhandled_len = 0;
    update_entry_clicks (a_context);
#endif
  }
#ifdef HAVE_GTK3_X11
  nimfx_gtk_im_context_clear_cursor_origin (a_context);
#endif
}

static void
nimfx_gtk_im_context_get_preedit_string (GtkIMContext   *context,
                                         gchar         **str,
                                         PangoAttrList **attrs,
                                         gint           *cursor_pos)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_GTK_PREEDIT, 0);
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxGtkIMContext *a_context = NIMFX_GTK_IM_CONTEXT (context);

  if (a_context->compose == NIMFX_GTK_COMPOSE_ACTIVE && a_context->simple)
  {
    g_autofree gchar *unused = NULL;
    gtk_im_context_get_preedit_string (a_context->simple,
                                       str ? str : &unused, attrs, cursor_pos);
  }
  else if (a_context->im)
    nimfx_gtk_get_preedit_string (a_context->im, str, attrs, cursor_pos);
  else
  {
    if (str)
      *str = g_strdup ("");
    if (attrs)
      *attrs = pango_attr_list_new ();
    if (cursor_pos)
      *cursor_pos = 0;
  }
}

static void
nimfx_gtk_im_context_focus_in (GtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxGtkIMContext *a_context = NIMFX_GTK_IM_CONTEXT (context);

  if (a_context->is_destroying || !a_context->im)
    return;

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (context));
  a_context->has_focus = TRUE;
  nimfx_gtk_im_context_update_password_mode (a_context);
  /* A signal handler can take the focus away during the request. */
  if (a_context->has_focus && !a_context->is_destroying && a_context->im)
    nimfx_im_focus_in (a_context->im);
}

static void
nimfx_gtk_im_context_focus_out (GtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxGtkIMContext *a_context = NIMFX_GTK_IM_CONTEXT (context);

  if (a_context->is_destroying)
    return;

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (context));
  a_context->has_focus = FALSE;
  nimfx_key_state_clear (&a_context->keys);
#ifdef HAVE_GTK3_X11
  a_context->hooked_unhandled_len = 0;
#endif
  if (a_context->im)
    nimfx_im_focus_out (a_context->im);
  if (!a_context->has_focus && !a_context->is_destroying && a_context->simple)
  {
    if (a_context->compose == NIMFX_GTK_COMPOSE_STARTING)
      a_context->compose = NIMFX_GTK_COMPOSE_IDLE;
    g_autoptr(GtkIMContext) simple = g_object_ref (a_context->simple);
    gtk_im_context_reset (simple);
  }
}

#ifdef HAVE_GTK3_X11
static void
nimfx_gtk_im_context_set_cursor_location (GtkIMContext *context,
                                          GdkRectangle *area)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxGtkIMContext *nimfx_context = NIMFX_GTK_IM_CONTEXT (context);
  NimfxRectangle     root_area     = { area->x, area->y, area->width, area->height };

  /* A Wayland program does not know where its windows are on the screen. */
  if (nimfx_context->is_destroying || !nimfx_context->im ||
      !nimfx_context->client_window ||
      gdk_window_is_destroyed (nimfx_context->client_window) ||
      !GDK_IS_X11_WINDOW (nimfx_context->client_window))
    return;

  {
    NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_GTK_CURSOR, 0);

    gint origin_x = nimfx_context->cursor_origin_x;
    gint origin_y = nimfx_context->cursor_origin_y;

    if (!nimfx_gtk_im_context_cursor_origin_is_usable (nimfx_context))
    {
      gdk_window_get_root_coords (nimfx_context->client_window, 0, 0,
                                  &origin_x, &origin_y);
      nimfx_gtk_im_context_set_cursor_origin (nimfx_context, origin_x,
                                              origin_y);
    }

    gint scale = MAX (gdk_window_get_scale_factor (nimfx_context->client_window), 1);

    root_area.x      = (root_area.x + origin_x) * scale;
    root_area.y      = (root_area.y + origin_y) * scale;
    root_area.width  *= scale;
    root_area.height *= scale;
  }

  nimfx_im_set_cursor_location (nimfx_context->im, &root_area);
}
#endif

static void
nimfx_gtk_im_context_set_use_preedit (GtkIMContext *context,
                                      gboolean      use_preedit)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxGtkIMContext *a_context = NIMFX_GTK_IM_CONTEXT (context);

  if (a_context->is_destroying || !a_context->im)
    return;

  nimfx_im_set_use_preedit (a_context->im, use_preedit);
}

static void
nimfx_gtk_im_context_set_surrounding (GtkIMContext *context,
                                      const char   *text,
                                      gint          len,
                                      gint          cursor_index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxGtkIMContext *a_context = NIMFX_GTK_IM_CONTEXT (context);

  if (a_context->is_destroying || !a_context->im)
    return;

  gint safe_len = 0;
  gint cursor_chars = 0;

  if (!nimfx_gtk_normalize_surrounding (text, len, cursor_index,
                                        &safe_len, &cursor_chars))
    return;

  /* GtkIMContext keeps the reply to gtk_im_context_get_surrounding() in bytes. */
  GtkIMContextClass *parent = GTK_IM_CONTEXT_CLASS (nimfx_gtk_im_context_parent_class);
  parent->set_surrounding (context, text, safe_len, cursor_index);
  nimfx_im_set_surrounding (a_context->im, text, safe_len, cursor_chars);
}

GtkIMContext *
nimfx_gtk_im_context_new (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return g_object_new (NIMFX_GTK_TYPE_IM_CONTEXT, NULL);
}

static void
on_commit (G_GNUC_UNUSED NimfxIM           *im,
           const gchar       *text,
           NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* Validate: Check if context is valid and not being destroyed */
  if (context == NULL || context->is_destroying)
    return;

  if (!NIMFX_GTK_IS_IM_CONTEXT (context))
    return;

  g_signal_emit_by_name (context, "commit", text);
}

static gboolean
on_delete_surrounding (G_GNUC_UNUSED NimfxIM           *im,
                       gint               offset,
                       gint               n_chars,
                       NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* Validate: Check if context is valid and not being destroyed */
  if (context == NULL || context->is_destroying)
    return FALSE;

  if (!NIMFX_GTK_IS_IM_CONTEXT (context))
    return FALSE;

  gboolean retval;
  g_signal_emit_by_name (context,
                         "delete-surrounding", offset, n_chars, &retval);
  return retval;
}

static void
on_preedit_changed (GObject           *source,
                    NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* Validate: Check if context is valid and not being destroyed */
  if (context == NULL || context->is_destroying)
    return;

  if (!NIMFX_GTK_IS_IM_CONTEXT (context))
    return;

  if (source == G_OBJECT (context->simple) &&
      context->compose != NIMFX_GTK_COMPOSE_ACTIVE)
    return;
  g_signal_emit_by_name (context, "preedit-changed");
}

static void
on_preedit_end (GObject           *source,
                NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* Validate: Check if context is valid and not being destroyed */
  if (context == NULL || context->is_destroying)
    return;

  if (!NIMFX_GTK_IS_IM_CONTEXT (context))
    return;

  if (source == G_OBJECT (context->simple))
  {
    if (context->compose != NIMFX_GTK_COMPOSE_ACTIVE)
      return;
    context->compose = NIMFX_GTK_COMPOSE_IDLE;
  }
  g_signal_emit_by_name (context, "preedit-end");
}

static void
on_preedit_start (GObject           *source,
                  NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* Validate: Check if context is valid and not being destroyed */
  if (context == NULL || context->is_destroying)
    return;

  if (!NIMFX_GTK_IS_IM_CONTEXT (context))
    return;

  if (source == G_OBJECT (context->simple) &&
      !nimfx_gtk_begin_compose (context->im, &context->compose))
    return;
  if (context->is_destroying)
    return;
  g_signal_emit_by_name (context, "preedit-start");
}

static gboolean
on_retrieve_surrounding (G_GNUC_UNUSED NimfxIM           *im,
                         NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* Validate: Check if context is valid and not being destroyed */
  if (context == NULL || context->is_destroying)
    return FALSE;

  if (!NIMFX_GTK_IS_IM_CONTEXT (context))
    return FALSE;

  gboolean retval;
  g_signal_emit_by_name (context, "retrieve-surrounding", &retval);

  return retval;
}

static void
on_beep (G_GNUC_UNUSED NimfxIM           *im,
         NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* Validate: Check if context is valid and not being destroyed */
  if (context == NULL || context->is_destroying)
    return;

  if (!NIMFX_GTK_IS_IM_CONTEXT (context))
    return;

  GdkDisplay *display = context->client_window && !gdk_window_is_destroyed (context->client_window)
                          ? gdk_window_get_display (context->client_window)
                          : gdk_display_get_default ();

  if (display)
    gdk_display_beep (display);
}

#ifdef HAVE_GTK3_X11
static void
nimfx_gtk_im_context_update_event_filter (NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  update_entry_clicks (context);
  if (context->is_reset_on_gdk_button_press_event ||
      context->is_hook_gdk_event_key)
  {
    if (context->has_event_filter == FALSE)
    {
      context->has_event_filter = TRUE;
      gdk_window_add_filter (NULL, (GdkFilterFunc) on_gdk_x_event, context);
    }
  }
  else
  {
    if (context->has_event_filter == TRUE)
    {
      context->has_event_filter = FALSE;
      gdk_window_remove_filter (NULL, (GdkFilterFunc) on_gdk_x_event, context);
    }
  }
}

static void
on_changed_reset_on_gdk_button_press_event (G_GNUC_UNUSED GSettings        *settings,
                                            gchar             *key,
                                            NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  context->is_reset_on_gdk_button_press_event =
    g_settings_get_boolean (context->settings, key);

  nimfx_gtk_im_context_update_event_filter (context);
}

static void
on_changed_hook_gdk_event_key (G_GNUC_UNUSED GSettings        *settings,
                               gchar             *key,
                               NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  context->is_hook_gdk_event_key =
    g_settings_get_boolean (context->settings, key);
  nimfx_key_state_clear (&context->keys);

  nimfx_gtk_im_context_update_event_filter (context);
}
#endif

static void
nimfx_gtk_im_context_init (NimfxGtkIMContext *context)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  context->is_destroying = FALSE;

  context->im = nimfx_im_new ();
  context->simple = gtk_im_context_simple_new ();

  g_signal_connect (context->im, "commit",
                    G_CALLBACK (on_commit), context);
  g_signal_connect (context->im, "delete-surrounding",
                    G_CALLBACK (on_delete_surrounding), context);
  g_signal_connect (context->im, "preedit-changed",
                    G_CALLBACK (on_preedit_changed), context);
  g_signal_connect (context->im, "preedit-end",
                    G_CALLBACK (on_preedit_end), context);
  g_signal_connect (context->im, "preedit-start",
                    G_CALLBACK (on_preedit_start), context);
  g_signal_connect (context->im, "retrieve-surrounding",
                    G_CALLBACK (on_retrieve_surrounding), context);
  g_signal_connect (context->im, "beep",
                    G_CALLBACK (on_beep), context);

  g_signal_connect (context->simple, "commit",
                    G_CALLBACK (on_commit), context);
  g_signal_connect (context->simple, "delete-surrounding",
                    G_CALLBACK (on_delete_surrounding), context);
  g_signal_connect (context->simple, "preedit-changed",
                    G_CALLBACK (on_preedit_changed), context);
  g_signal_connect (context->simple, "preedit-end",
                    G_CALLBACK (on_preedit_end), context);
  g_signal_connect (context->simple, "preedit-start",
                    G_CALLBACK (on_preedit_start), context);
  g_signal_connect (context->simple, "retrieve-surrounding",
                    G_CALLBACK (on_retrieve_surrounding), context);

  g_signal_connect (context, "notify::input-purpose",
                    G_CALLBACK (on_notify_input_purpose), NULL);

#ifdef HAVE_GTK3_X11
  context->is_reset_on_gdk_button_press_event = TRUE;
  context->is_hook_gdk_event_key = FALSE;

  GSettingsSchemaSource *source = g_settings_schema_source_get_default ();
  g_autoptr(GSettingsSchema) schema = source
    ? g_settings_schema_source_lookup (source, "org.nimfx.clients.gtk", TRUE)
    : NULL;

  if (schema != NULL)
  {
    context->settings = g_settings_new_full (schema, NULL, NULL);
    context->is_reset_on_gdk_button_press_event =
      g_settings_get_boolean (context->settings,
                              "reset-on-gdk-button-press-event");
    context->is_hook_gdk_event_key =
      g_settings_get_boolean (context->settings, "hook-gdk-event-key");

    g_signal_connect (context->settings,
                      "changed::reset-on-gdk-button-press-event",
                      G_CALLBACK (on_changed_reset_on_gdk_button_press_event),
                      context);
    g_signal_connect (context->settings, "changed::hook-gdk-event-key",
                      G_CALLBACK (on_changed_hook_gdk_event_key), context);
  }

  nimfx_gtk_im_context_update_event_filter (context);
#endif
}

static void
nimfx_gtk_im_context_dispose (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxGtkIMContext *context = NIMFX_GTK_IM_CONTEXT (object);

  context->is_destroying = TRUE;
  context->compose = NIMFX_GTK_COMPOSE_IDLE;
  context->has_focus = FALSE;
  nimfx_key_state_clear (&context->keys);

  if (context->im)
    g_signal_handlers_disconnect_by_data (context->im, context);

  if (context->simple)
    g_signal_handlers_disconnect_by_data (context->simple, context);

#ifdef HAVE_GTK3_X11
  context->hooked_unhandled_len = 0;
  if (context->settings)
    g_signal_handlers_disconnect_by_data (context->settings, context);

  g_clear_object (&context->entry_clicks);
  if (context->has_event_filter)
  {
    gdk_window_remove_filter (NULL, (GdkFilterFunc) on_gdk_x_event, context);
    context->has_event_filter = FALSE;
  }

  g_clear_object (&context->settings);
  g_clear_object (&context->cursor_window);
#endif
  g_clear_object (&context->im);
  g_clear_object (&context->simple);
  g_clear_object (&context->client_window);

  G_OBJECT_CLASS (nimfx_gtk_im_context_parent_class)->dispose (object);
}

static void
nimfx_gtk_im_context_class_init (NimfxGtkIMContextClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GObjectClass *object_class = G_OBJECT_CLASS (class);
  GtkIMContextClass *im_context_class = GTK_IM_CONTEXT_CLASS (class);

  im_context_class->set_client_window   = nimfx_gtk_im_context_set_client_window;
  im_context_class->get_preedit_string  = nimfx_gtk_im_context_get_preedit_string;
  im_context_class->filter_keypress     = nimfx_gtk_im_context_filter_keypress;
  im_context_class->focus_in            = nimfx_gtk_im_context_focus_in;
  im_context_class->focus_out           = nimfx_gtk_im_context_focus_out;
  im_context_class->reset               = nimfx_gtk_im_context_reset;
#ifdef HAVE_GTK3_X11
  im_context_class->set_cursor_location = nimfx_gtk_im_context_set_cursor_location;
#endif
  im_context_class->set_use_preedit     = nimfx_gtk_im_context_set_use_preedit;
  im_context_class->set_surrounding     = nimfx_gtk_im_context_set_surrounding;

  object_class->dispose = nimfx_gtk_im_context_dispose;
}

static void
nimfx_gtk_im_context_class_finalize (G_GNUC_UNUSED NimfxGtkIMContextClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

static const GtkIMContextInfo nimfx_info = {
  PACKAGE,           /* ID */
  N_("Nimfx"),       /* Human readable name */
  GETTEXT_PACKAGE,   /* Translation domain */
  NIMFX_LOCALE_DIR,  /* Directory for bindtextdomain */
  "ko:ja:zh"         /* Languages for which this module is the default */
};

static const GtkIMContextInfo *info_list[] = {
  &nimfx_info
};

G_MODULE_EXPORT void im_module_init (GTypeModule *type_module)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_gtk_im_context_register_type (type_module);
}

G_MODULE_EXPORT void im_module_exit (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

G_MODULE_EXPORT void im_module_list (const GtkIMContextInfo ***contexts,
                                     int                      *n_contexts)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  *contexts = info_list;
  *n_contexts = G_N_ELEMENTS (info_list);
}

G_MODULE_EXPORT GtkIMContext *im_module_create (const gchar *context_id)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (g_strcmp0 (context_id, PACKAGE) == 0)
    return nimfx_gtk_im_context_new ();
  else
    return NULL;
}

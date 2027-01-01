/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-xim.c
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

#include "nimfx-xim.h"
#include <string.h>
#include <unistd.h>
#include <X11/XKBlib.h>
#include <X11/Xproto.h>
#include "IMdkit/i18nMethod.h"
#include "IMdkit/i18nX.h"
#include "IMdkit/XimFunc.h"

G_DEFINE_DYNAMIC_TYPE (NimfxXim, nimfx_xim, NIMFX_TYPE_SERVICE);

static NimfxXimIC *
get_ic (NimfxXim *xim,
        guint16   connect_id,
        guint16   icid)
{
  NimfxXimIC *xic = g_hash_table_lookup (xim->ics, GUINT_TO_POINTER (icid));

  return xic && xic->connect_id == connect_id ? xic : NULL;
}

/* Moving a pane moves all its children, but only the pane gets ConfigureNotify.
 * Stop at the first ancestor shared with a window we already follow. */
static void
watch_ancestors (NimfxXim   *xim,
                 GHashTable *windows,
                 Window      window)
{
  while (window != None && !g_hash_table_contains (windows, GSIZE_TO_POINTER (window)))
  {
    gpointer key = GSIZE_TO_POINTER (window);
    gpointer added;
    Window   root, parent, *children;
    guint    count;

    if (!g_hash_table_lookup_extended (xim->watched, key, NULL, &added))
    {
      XWindowAttributes attrs;

      if (!XGetWindowAttributes (xim->display, window, &attrs) || window == attrs.root)
        break;

      added = GINT_TO_POINTER (!(attrs.your_event_mask & StructureNotifyMask));
      if (added)
        XSelectInput (xim->display, window, attrs.your_event_mask | StructureNotifyMask);
    }
    g_hash_table_insert (windows, key, added);

    if (!XQueryTree (xim->display, window, &root, &parent, &children, &count))
      break;
    XFree (children);
    window = parent == root ? None : parent;
  }
}

static void
watch_windows (NimfxXim *xim)
{
  GHashTable     *windows = g_hash_table_new (g_direct_hash, g_direct_equal);
  GHashTableIter  iter;
  gpointer        key, added;

  if (xim->focused_ic)
  {
    watch_ancestors (xim, windows, xim->focused_ic->focus_window);
    watch_ancestors (xim, windows, xim->focused_ic->client_window);
  }

  /* IMdkit also watches its connection windows. Keep those subscriptions
   * and any window the next input context shares with the previous one. */
  g_hash_table_iter_init (&iter, xim->watched);
  while (xim->xevent_source && g_hash_table_iter_next (&iter, &key, &added))
  {
    Window            old = GPOINTER_TO_SIZE (key);
    XWindowAttributes attrs;

    if (added && !g_hash_table_contains (windows, key) &&
        XGetWindowAttributes (xim->display, old, &attrs))
      XSelectInput (xim->display, old, attrs.your_event_mask & ~StructureNotifyMask);
  }
  g_hash_table_unref (xim->watched);
  xim->watched = windows;
}

static void
set_focus (NimfxXim   *xim,
           NimfxXimIC *xic)
{
  if (xim->focused_ic == xic)
    return;

  if (xim->focused_ic)
    memset (xim->focused_ic->keys_down, 0, sizeof xim->focused_ic->keys_down);
  xim->focused_ic = xic;
  watch_windows (xim);
}

static void
set_windows (NimfxXimIC *xic,
             Window      client,
             Window      focus)
{
  Window previous = nimfx_xim_ic_get_window (xic);

  if (client == xic->client_window && focus == xic->focus_window)
    return;

  xic->client_window = client;
  xic->focus_window  = focus;
  if (nimfx_xim_ic_get_window (xic) != previous)
    memset (xic->keys_down, 0, sizeof xic->keys_down);
  if (xic == xic->xim->focused_ic)
    watch_windows (xic->xim);
}

static void
release_ic (gpointer data)
{
  NimfxXimIC *xic = data;

  if (xic == xic->xim->focused_ic)
    set_focus (xic->xim, NULL);
  g_object_unref (xic);
}

/* The values come from the program and can have a wrong size. */
static gboolean
read_value (const XICAttribute *attribute,
            gpointer            value,
            gsize               size)
{
  if (attribute->value == NULL || attribute->value_length < (gint) size)
    return FALSE;

  memcpy (value, attribute->value, size);

  return TRUE;
}

static gboolean
nimfx_xim_set_ic_values (NimfxXim         *xim,
                         IMChangeICStruct *data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxXimIC *xic = get_ic (xim, data->connect_id, data->icid);

  if (xic == NULL)
    return FALSE;

  /* A rejected request must leave the current window and preedit intact. */
  Window   client      = xic->client_window;
  Window   focus       = xic->focus_window;
  XPoint   spot        = xic->spot;
  gboolean has_spot    = xic->has_spot;
  gboolean use_preedit = nimfx_service_ic_get_use_preedit (NIMFX_SERVICE_IC (xic));

  for (gint i = 0; i < data->ic_attr_num; i++)
  {
    const gchar *name = data->ic_attr[i].name;
    CARD32       value;

    if (g_strcmp0 (name, XNInputStyle) == 0)
    {
      if (!read_value (&data->ic_attr[i], &value, sizeof value))
        return FALSE;
      use_preedit = !!(value & XIMPreeditCallbacks);
    }
    else if (g_strcmp0 (name, XNClientWindow) == 0)
    {
      if (!read_value (&data->ic_attr[i], &value, sizeof value))
        return FALSE;
      client = value;
    }
    else if (g_strcmp0 (name, XNFocusWindow) == 0)
    {
      if (!read_value (&data->ic_attr[i], &value, sizeof value))
        return FALSE;
      focus = value;
    }
    else
    {
      g_debug (G_STRLOC ": %s: %s is ignored", G_STRFUNC, name);
    }
  }

  for (gint i = 0; i < data->preedit_attr_num; i++)
  {
    const gchar *name = data->preedit_attr[i].name;

    if (g_strcmp0 (name, XNPreeditState) == 0)
    {
      CARD32 state;

      if (!read_value (&data->preedit_attr[i], &state, sizeof state))
        return FALSE;

      if (state == XIMPreeditEnable || state == XIMPreeditDisable)
        use_preedit = state == XIMPreeditEnable;
    }
    else if (g_strcmp0 (name, XNSpotLocation) == 0)
    {
      if (!read_value (&data->preedit_attr[i], &spot, sizeof spot))
        return FALSE;

      has_spot = TRUE;
    }
    else
    {
      g_debug (G_STRLOC ": %s: %s is ignored", G_STRFUNC, name);
    }
  }

  set_windows (xic, client, focus);
  xic->spot     = spot;
  xic->has_spot = has_spot;
  nimfx_xim_ic_update_cursor_location (xic);
  nimfx_service_ic_set_use_preedit (NIMFX_SERVICE_IC (xic), use_preedit);

  return TRUE;
}

static gboolean
nimfx_xim_create_ic (NimfxXim         *xim,
                     IMChangeICStruct *data)
{
  g_debug (G_STRLOC ": %s: connect_id: %d", G_STRFUNC, data->connect_id);

  if (g_hash_table_size (xim->ics) >= G_MAXUINT16)
    return FALSE;

  do
    data->icid = xim->next_icid++;
  while (data->icid == 0 || g_hash_table_contains (xim->ics, GUINT_TO_POINTER (data->icid)));

  g_hash_table_insert (xim->ics, GUINT_TO_POINTER (data->icid),
                       nimfx_xim_ic_new (xim, data->connect_id, data->icid));

  if (nimfx_xim_set_ic_values (xim, data))
    return TRUE;

  g_hash_table_remove (xim->ics, GUINT_TO_POINTER (data->icid));
  data->icid = 0;

  return FALSE;
}

static gboolean
nimfx_xim_destroy_ic (NimfxXim          *xim,
                      IMDestroyICStruct *data)
{
  g_debug (G_STRLOC ": %s: icid: %d", G_STRFUNC, data->icid);

  if (get_ic (xim, data->connect_id, data->icid) == NULL)
    return FALSE;

  return g_hash_table_remove (xim->ics, GUINT_TO_POINTER (data->icid));
}

static void
return_value (XICAttribute *attribute,
              const gchar  *name,
              CARD32        value)
{
  if (g_strcmp0 (attribute->name, name) == 0)
  {
    attribute->value        = g_memdup2 (&value, sizeof value);
    attribute->value_length = sizeof value;
  }
  else
  {
    g_debug (G_STRLOC ": %s: %s is ignored", G_STRFUNC, attribute->name);
  }
}

static gboolean
nimfx_xim_get_ic_values (NimfxXim         *xim,
                         IMChangeICStruct *data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxXimIC *xic = get_ic (xim, data->connect_id, data->icid);

  if (xic == NULL)
    return FALSE;

  for (gint i = 0; i < data->ic_attr_num; i++)
    return_value (&data->ic_attr[i], XNFilterEvents, KeyPressMask | KeyReleaseMask);

  for (gint i = 0; i < data->preedit_attr_num; i++)
    return_value (&data->preedit_attr[i], XNPreeditState,
                  nimfx_service_ic_get_use_preedit (NIMFX_SERVICE_IC (xic)) ?
                  XIMPreeditEnable : XIMPreeditDisable);

  return TRUE;
}

/* The program has kept the key back. It gets it now if no engine wants it. */
static void
on_key_filtered (NimfxServiceIC *ic,
                 gboolean        handled,
                 gpointer        user_data)
{
  g_autofree IMForwardEventStruct *data = user_data;

  if (!handled)
    xi18n_forwardEvent (NIMFX_XIM_IC (ic)->xim, (XPointer) data);
}

static gboolean
nimfx_xim_forward_event (NimfxXim             *xim,
                         IMForwardEventStruct *data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxXimIC      *xic    = get_ic (xim, data->connect_id, data->icid);
  const XKeyEvent *key    = &data->event.xkey;
  KeySym           keysym = NoSymbol;

  if (xic == NULL)
    return FALSE;

  /* With detectable auto-repeat, XKB sends more presses until the key is
   * released. Its symbol and modifiers may change while it stays down. */
  KeyCode        code = key->keycode;
  NimfxEventType type = NIMFX_EVENT_KEY_RELEASE;

  if (key->type == KeyPress)
    type = xic->keys_down[code] ? NIMFX_EVENT_KEY_REPEAT : NIMFX_EVENT_KEY_PRESS;
  xic->keys_down[code] = key->type == KeyPress;

  /* The engines need all modifiers, also those that are already in the symbol. */
  XkbLookupKeySym (xim->display, code, key->state, NULL, &keysym);

  NimfxEvent event = {
    .key = {
      .type             = type,
      .state            = key->state,
      .keyval           = keysym,
      .hardware_keycode = code
    }
  };

  nimfx_service_ic_filter_event (NIMFX_SERVICE_IC (xic), &event, on_key_filtered,
                                 g_memdup2 (data, sizeof *data));

  return TRUE;
}

static gboolean
nimfx_xim_ext_move (NimfxXim     *xim,
                    IMMoveStruct *data)
{
  g_debug (G_STRLOC ": %s: icid: %d", G_STRFUNC, data->icid);

  NimfxXimIC *xic = get_ic (xim, data->connect_id, data->icid);

  if (xic == NULL)
    return FALSE;

  xic->spot.x   = data->x;
  xic->spot.y   = data->y;
  xic->has_spot = TRUE;
  nimfx_xim_ic_update_cursor_location (xic);

  return TRUE;
}

static gboolean
nimfx_xim_set_ic_focus (NimfxXim            *xim,
                        IMChangeFocusStruct *data)
{
  g_debug (G_STRLOC ": %s: icid: %d", G_STRFUNC, data->icid);

  NimfxXimIC *xic = get_ic (xim, data->connect_id, data->icid);

  if (xic == NULL)
    return FALSE;

  set_focus (xim, xic);
  nimfx_xim_ic_update_cursor_location (xic);
  nimfx_service_ic_focus_in (NIMFX_SERVICE_IC (xic));

  return TRUE;
}

static gboolean
nimfx_xim_unset_ic_focus (NimfxXim            *xim,
                          IMChangeFocusStruct *data)
{
  g_debug (G_STRLOC ": %s: icid: %d", G_STRFUNC, data->icid);

  NimfxXimIC *xic = get_ic (xim, data->connect_id, data->icid);

  if (xic == NULL)
    return FALSE;

  if (xic == xim->focused_ic)
    set_focus (xim, NULL);
  else
    memset (xic->keys_down, 0, sizeof xic->keys_down);
  nimfx_service_ic_focus_out (NIMFX_SERVICE_IC (xic));

  return TRUE;
}

static gboolean
nimfx_xim_reset_ic (NimfxXim        *xim,
                    IMResetICStruct *data)
{
  g_debug (G_STRLOC ": %s: icid: %d", G_STRFUNC, data->icid);

  NimfxXimIC *xic = get_ic (xim, data->connect_id, data->icid);

  if (xic == NULL)
    return FALSE;

  nimfx_service_ic_reset (NIMFX_SERVICE_IC (xic));

  return TRUE;
}

static gboolean
belongs_to_connection (G_GNUC_UNUSED gpointer key,
                       gpointer               value,
                       gpointer               user_data)
{
  return NIMFX_XIM_IC (value)->connect_id == GPOINTER_TO_UINT (user_data);
}

static void
nimfx_xim_remove_ics (NimfxXim *xim,
                      guint16   connect_id)
{
  g_debug (G_STRLOC ": %s: connect_id: %d", G_STRFUNC, connect_id);

  g_hash_table_foreach_remove (xim->ics, belongs_to_connection, GUINT_TO_POINTER (connect_id));
}

/* IMdkit calls this. */
int
on_incoming_message (NimfxXim   *xim,
                     IMProtocol *data)
{
  g_debug (G_STRLOC ": %s: %d", G_STRFUNC, data->major_code);

  switch (data->major_code)
  {
    case XIM_OPEN:
    case XIM_PREEDIT_START_REPLY:
      return TRUE;
    case XIM_CLOSE:
    case XIM_DISCONNECT:
      nimfx_xim_remove_ics (xim, data->any.connect_id);
      return TRUE;
    case XIM_CREATE_IC:
      return nimfx_xim_create_ic (xim, &data->changeic);
    case XIM_DESTROY_IC:
      return nimfx_xim_destroy_ic (xim, &data->destroyic);
    case XIM_SET_IC_VALUES:
      return nimfx_xim_set_ic_values (xim, &data->changeic);
    case XIM_GET_IC_VALUES:
      return nimfx_xim_get_ic_values (xim, &data->changeic);
    case XIM_FORWARD_EVENT:
      return nimfx_xim_forward_event (xim, &data->forwardevent);
    case XIM_SET_IC_FOCUS:
      return nimfx_xim_set_ic_focus (xim, &data->changefocus);
    case XIM_UNSET_IC_FOCUS:
      return nimfx_xim_unset_ic_focus (xim, &data->changefocus);
    case XIM_RESET_IC:
      return nimfx_xim_reset_ic (xim, &data->resetic);
    case XIM_EXTENSION:
      if (data->any.minor_code == XIM_EXT_MOVE)
        return nimfx_xim_ext_move (xim, &data->extmove);
      if (data->any.minor_code == XIM_EXT_FORWARD_KEYEVENT)
        return nimfx_xim_forward_event (xim, &data->forwardevent);
      g_warning ("A program sent an unknown XIM extension: %d", data->any.minor_code);
      return FALSE;
    default:
      g_warning ("A program sent an unknown XIM message: %d", data->major_code);
      return FALSE;
  }
}

static NimfxXim      *active_xim          = NULL;
static XErrorHandler  prev_xerror_handler = NULL;

/* Without this handler, Xlib exits when a window is gone. Forward errors from
 * other displays (such as GDK) to the previous handler so its error traps work. */
static int
on_xerror (Display     *display,
           XErrorEvent *error)
{
  if (active_xim == NULL || display != active_xim->display)
    return prev_xerror_handler ? prev_xerror_handler (display, error) : 0;

  /* The parent can be gone by the time we get the child's DestroyNotify
   * and try to follow the remaining windows. */
  if (error->error_code == BadWindow &&
      (error->request_code == X_GetWindowAttributes || error->request_code == X_QueryTree ||
       error->request_code == X_ChangeWindowAttributes || error->request_code == X_TranslateCoords))
    return 0;

  gchar text[64];

  XGetErrorText (display, error->error_code, text, sizeof text);
  g_warning ("X error: %s, request %d.%d, resource 0x%lx", text,
             error->request_code, error->minor_code, error->resourceid);

  return 0;
}

static void
restore_xerror_handler (NimfxXim *xim)
{
  if (active_xim != xim)
    return;

  XErrorHandler current = XSetErrorHandler (prev_xerror_handler);

  if (current != on_xerror)
    XSetErrorHandler (current);

  prev_xerror_handler = NULL;
  active_xim = NULL;
}

static void
handle_display_closed (NimfxXim *xim)
{
  Display *dead_display = xim->display;

  if (dead_display == NULL)
    return;

  g_clear_pointer (&xim->xevent_source, g_source_unref);
  g_hash_table_remove_all (xim->ics);
  xi18n_closeIM_disconnected (xim);
  g_clear_pointer (&xim->im_styles.supported_styles, g_free);
  xim->im_styles.count_styles = 0;
  g_clear_pointer (&xim->address.xim_attr, g_free);
  g_clear_pointer (&xim->address.xic_attr, g_free);
  xim->im_window = None;
  xim->display   = NULL;

  /* Do not call XCloseDisplay() on a hung-up socket: its XSync() triggers Xlib's
   * fatal I/O error handler and terminates the entire daemon. Close the dead fd
   * so it does not leak while keeping Wayland and NIM services running. */
  close (ConnectionNumber (dead_display));
  restore_xerror_handler (xim);
}

typedef struct
{
  GSource   source;
  NimfxXim *xim;
  GPollFD   poll_fd;
} NimfxXEventSource;

static gboolean
nimfx_xevent_source_prepare (GSource *source,
                             gint    *timeout)
{
  NimfxXEventSource *xevent_source = (NimfxXEventSource *) source;

  *timeout = -1;

  return xevent_source->xim->display != NULL &&
         XEventsQueued (xevent_source->xim->display, QueuedAlready) > 0;
}

static gboolean
nimfx_xevent_source_check (GSource *source)
{
  NimfxXEventSource *xevent_source = (NimfxXEventSource *) source;

  if (xevent_source->xim->display == NULL)
    return FALSE;

  if (xevent_source->poll_fd.revents & (G_IO_HUP | G_IO_ERR))
    return TRUE;

  return (xevent_source->poll_fd.revents & G_IO_IN) &&
         XEventsQueued (xevent_source->xim->display, QueuedAfterReading) > 0;
}

static void
process_client_message (NimfxXim *xim,
                        XEvent   *event)
{
  if (event->xclient.message_type == xim->_xconnect)
    ReadXConnectMessage (xim, &event->xclient);
  else if (event->xclient.message_type == xim->_protocol)
    WaitXIMProtocol (xim, event);
}

static void
update_window (NimfxXim *xim,
               Window    window,
               gboolean  reparented)
{
  if (!xim->focused_ic || !g_hash_table_contains (xim->watched, GSIZE_TO_POINTER (window)))
    return;

  if (reparented)
    watch_windows (xim);
  nimfx_xim_ic_update_cursor_location (xim->focused_ic);
}

/* A program can close a text field without closing its XIM connection. */
static void
process_destroy_notify (NimfxXim *xim,
                        Window    window)
{
  GHashTableIter iter;
  gpointer       value;
  guint16        connect_id = Xi18nXFindConnection (xim, window);

  g_hash_table_remove (xim->watched, GSIZE_TO_POINTER (window));
  if (connect_id)
  {
    nimfx_xim_remove_ics (xim, connect_id);
    Xi18nXDisconnect (xim, connect_id);
  }

  g_hash_table_iter_init (&iter, xim->ics);
  while (g_hash_table_iter_next (&iter, NULL, &value))
  {
    NimfxXimIC *xic = value;

    if (xic->client_window != window && xic->focus_window != window)
      continue;

    Window previous = nimfx_xim_ic_get_window (xic);

    set_windows (xic, xic->client_window == window ? None : xic->client_window,
                 xic->focus_window == window ? None : xic->focus_window);
    if (previous == window && xic == xim->focused_ic)
      nimfx_xim_ic_update_cursor_location (xic);
  }
}

static void
dispatch_xevent (NimfxXim *xim,
                 XEvent   *event)
{
  /* This is also how IMdkit gets its events. */
  if (XFilterEvent (event, None))
    return;

  switch (event->type)
  {
    case SelectionRequest:
      WaitXSelectionRequest (xim, event);
      break;
    case ClientMessage:
      process_client_message (xim, event);
      break;
    case ConfigureNotify:
      update_window (xim, event->xconfigure.window, FALSE);
      break;
    case ReparentNotify:
      update_window (xim, event->xreparent.window, TRUE);
      break;
    case DestroyNotify:
      process_destroy_notify (xim, event->xdestroywindow.window);
      break;
    default:
      break;
  }
}

static gboolean
nimfx_xevent_source_dispatch (GSource                   *source,
                              G_GNUC_UNUSED GSourceFunc  callback,
                              G_GNUC_UNUSED gpointer     user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxXEventSource *xevent_source = (NimfxXEventSource *) source;
  NimfxXim          *xim           = xevent_source->xim;
  XEvent             event;

  if (xim->display == NULL)
    return G_SOURCE_REMOVE;

  if (xevent_source->poll_fd.revents & (G_IO_HUP | G_IO_ERR))
  {
    /* Do not dispatch buffered events here: handlers issue Xlib requests that
     * trigger Xlib's fatal I/O error handler on a closed socket. */
    g_warning ("The X11 connection closed");
    handle_display_closed (xim);
    return G_SOURCE_REMOVE;
  }

  while (xim->display != NULL && XPending (xim->display) > 0)
  {
    XNextEvent (xim->display, &event);
    dispatch_xevent (xim, &event);
  }

  return xim->display != NULL ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static GSourceFuncs event_funcs = {
  .prepare  = nimfx_xevent_source_prepare,
  .check    = nimfx_xevent_source_check,
  .dispatch = nimfx_xevent_source_dispatch,
};

static GSource *
nimfx_xevent_source_new (NimfxXim *xim)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GSource           *source        = g_source_new (&event_funcs, sizeof (NimfxXEventSource));
  NimfxXEventSource *xevent_source = (NimfxXEventSource *) source;

  xevent_source->xim            = xim;
  xevent_source->poll_fd.fd     = ConnectionNumber (xim->display);
  xevent_source->poll_fd.events = G_IO_IN | G_IO_HUP | G_IO_ERR;
  g_source_add_poll (source, &xevent_source->poll_fd);
  g_source_set_priority (source, G_PRIORITY_DEFAULT);

  return source;
}

static const gchar *
nimfx_xim_get_id (G_GNUC_UNUSED NimfxService *service)
{
  return "nimfx-xim";
}

static gboolean
nimfx_xim_is_active (NimfxService *service)
{
  return NIMFX_XIM (service)->display != NULL;
}

static void
close_display (NimfxXim *xim)
{
  g_clear_pointer (&xim->im_styles.supported_styles, g_free);
  xim->im_styles.count_styles = 0;
  g_clear_pointer (&xim->address.xim_attr, g_free);
  g_clear_pointer (&xim->address.xic_attr, g_free);
  xim->im_window = None; /* Goes away with the display */
  g_clear_pointer (&xim->display, XCloseDisplay);
}

static gboolean
nimfx_xim_start (NimfxService *service)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxXim             *xim        = NIMFX_XIM (service);
  XSetWindowAttributes  attributes = {
    .event_mask        = KeyPressMask | KeyReleaseMask,
    .override_redirect = True
  };

  if (xim->display)
    return TRUE;

  xim->display = XOpenDisplay (NULL);

  if (xim->display == NULL)
  {
    g_message ("There is no X server, so programs that need XIM cannot use Nimfx");
    return FALSE;
  }

/*
 * https://www.x.org/releases/X11R7.7/doc/libX11/libX11/libX11.html
 * https://www.x.org/releases/X11R7.7/doc/libX11/XIM/xim.html
 *
 * The preedit category defines what type of support is provided by the input
 * method for preedit information.
 *
 * XIMPreeditArea      (as known as off-the-spot)
 *
 * The client application provides display windows for the pre-edit data to the
 * input method which displays into them directly.
 * If chosen, the input method would require the client to provide some area
 * values for it to do its preediting. Refer to XIC values XNArea and
 * XNAreaNeeded.
 *
 * XIMPreeditCallbacks (as known as on-the-spot)
 *
 * The client application is directed by the IM Server to display all pre-edit
 * data at the site of text insertion. The client registers callbacks invoked by
 * the input method during pre-editing.
 * If chosen, the input method would require the client to define the set of
 * preedit callbacks. Refer to XIC values XNPreeditStartCallback,
 * XNPreeditDoneCallback, XNPreeditDrawCallback, and XNPreeditCaretCallback.
 *
 * XIMPreeditPosition  (as known as over-the-spot)
 *
 * The input method displays pre-edit data in a window which it brings up
 * directly over the text insertion position.
 * If chosen, the input method would require the client to provide positional
 * values. Refer to XIC values XNSpotLocation and XNFocusWindow.
 *
 * XIMPreeditNothing   (as known as root-window)
 *
 * The input method displays all pre-edit data in a separate area of the screen
 * in a window specific to the input method.
 * If chosen, the input method can function without any preedit values.
 *
 * XIMPreeditNone      none
 *
 * The input method does not provide any preedit feedback. Any preedit value is
 * ignored. This style is mutually exclusive with the other preedit styles.
 *
 *
 * The status category defines what type of support is provided by the input
 * method for status information.
 *
 * XIMStatusArea
 *
 * The input method requires the client to provide some area values for it to do
 * its status feedback. See XNArea and XNAreaNeeded.
 *
 * XIMStatusCallbacks
 *
 * The input method requires the client to define the set of status callbacks,
 * XNStatusStartCallback, XNStatusDoneCallback, and XNStatusDrawCallback.
 *
 * XIMStatusNothing
 *
 * The input method can function without any status values.
 *
 * XIMStatusNone
 *
 * The input method does not provide any status feedback. If chosen, any status
 * value is ignored. This style is mutually exclusive with the other status
 * styles.
 */

  const XIMStyle styles[] = {
    /* on-the-spot */
    XIMPreeditCallbacks | XIMStatusNothing,
    XIMPreeditCallbacks | XIMStatusNone,
    /* over-the-spot */
    XIMPreeditPosition  | XIMStatusNothing,
    XIMPreeditPosition  | XIMStatusNone,
    /* root-window */
    XIMPreeditNothing   | XIMStatusNothing,
    XIMPreeditNothing   | XIMStatusNone
  };

  xim->im_styles.count_styles     = G_N_ELEMENTS (styles);
  xim->im_styles.supported_styles = g_memdup2 (styles, sizeof styles);
  xim->im_event_mask              = attributes.event_mask;
  xim->byte_order                 = G_BYTE_ORDER == G_LITTLE_ENDIAN ? 'l' : 'B';
  xim->im_window                  = XCreateWindow (xim->display, DefaultRootWindow (xim->display),
                                                   0, 0, 1, 1, 0, 0, InputOutput, CopyFromParent,
                                                   CWOverrideRedirect | CWEventMask, &attributes);
  _Xi18nInitAttrList  (xim);
  _Xi18nInitExtension (xim);

  if (!xi18n_openIM (xim, xim->im_window))
  {
    g_warning ("Another Nimfx server already serves the programs that need XIM");
    close_display (xim);
    return FALSE;
  }

  xim->xevent_source = nimfx_xevent_source_new (xim);
  g_source_attach (xim->xevent_source, NULL);
  active_xim = xim;
  prev_xerror_handler = XSetErrorHandler (on_xerror);

  return TRUE;
}

static void
nimfx_xim_stop (NimfxService *service)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxXim *xim = NIMFX_XIM (service);

  if (xim->display == NULL)
    return;

  if (xim->xevent_source)
  {
    g_source_destroy (xim->xevent_source);
    g_clear_pointer (&xim->xevent_source, g_source_unref);
  }

  /* The contexts still need the display. */
  g_hash_table_remove_all (xim->ics);
  xi18n_closeIM (xim);
  close_display (xim);
  restore_xerror_handler (xim);
}

static void
nimfx_xim_init (NimfxXim *xim)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  xim->ics = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, release_ic);
  xim->watched = g_hash_table_new (g_direct_hash, g_direct_equal);
}

static void
nimfx_xim_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_xim_stop (NIMFX_SERVICE (object));
  g_hash_table_unref (NIMFX_XIM (object)->ics);
  g_hash_table_unref (NIMFX_XIM (object)->watched);

  G_OBJECT_CLASS (nimfx_xim_parent_class)->finalize (object);
}

static void
nimfx_xim_class_init (NimfxXimClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxServiceClass *service_class = NIMFX_SERVICE_CLASS (class);

  service_class->get_id    = nimfx_xim_get_id;
  service_class->start     = nimfx_xim_start;
  service_class->stop      = nimfx_xim_stop;
  service_class->is_active = nimfx_xim_is_active;

  G_OBJECT_CLASS (class)->finalize = nimfx_xim_finalize;
}

static void
nimfx_xim_class_finalize (G_GNUC_UNUSED NimfxXimClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

void
module_register_type (GTypeModule *type_module)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_xim_register_type (type_module);
}

GType
module_get_type (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return nimfx_xim_get_type ();
}

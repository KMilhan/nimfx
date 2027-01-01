/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-xim-ic.c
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
#include <X11/Xutil.h>
#include "IMdkit/i18nMethod.h"
#include "nimfx-xim-feedback.h"

G_DEFINE_TYPE (NimfxXimIC, nimfx_xim_ic, NIMFX_TYPE_SERVICE_IC);

Window
nimfx_xim_ic_get_window (NimfxXimIC *xic)
{
  return xic->focus_window ? xic->focus_window : xic->client_window;
}

/* Many programs do not tell where their cursor is. The popup is then below their
 * window. */
void
nimfx_xim_ic_update_cursor_location (NimfxXimIC *xic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  Display           *display = xic->xim->display;
  Window             window  = nimfx_xim_ic_get_window (xic);
  Window             child;
  XWindowAttributes  attributes;
  NimfxRectangle     area = { 0, 0, 0, 0 };

  if (window && XGetWindowAttributes (display, window, &attributes) &&
      XTranslateCoordinates (display, window, attributes.root,
                             xic->has_spot ? xic->spot.x : 0,
                             xic->has_spot ? xic->spot.y : attributes.height,
                             &area.x, &area.y, &child))
    area.height = 1; /* An empty area means an unknown location. */

  nimfx_service_ic_set_cursor_location (NIMFX_SERVICE_IC (xic), &area);
}

/* Free the value of the property with XFree (). */
static gboolean
convert_text (NimfxXimIC    *xic,
              const gchar   *text,
              XTextProperty *property)
{
  gint status = Xutf8TextListToTextProperty (xic->xim->display, (gchar **) &text, 1,
                                             XCompoundTextStyle, property);

  if (status < Success)
    g_clear_pointer (&property->value, XFree);

  return property->value != NULL;
}

static void
nimfx_xim_ic_emit_commit (NimfxServiceIC *ic,
                          const gchar    *text)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxXimIC    *xic      = NIMFX_XIM_IC (ic);
  XTextProperty  property = { 0 };

  if (!convert_text (xic, text, &property))
    return;

  IMCommitStruct data = {
    .major_code    = XIM_COMMIT,
    .connect_id    = xic->connect_id,
    .icid          = xic->icid,
    .flag          = XimLookupChars,
    .commit_string = (gchar *) property.value
  };

  xi18n_commit (xic->xim, (XPointer) &data);
  XFree (property.value);
}

static void
call_preedit_callback (NimfxXimIC *xic,
                       gint        major_code)
{
  IMPreeditCBStruct data = {
    .major_code = major_code,
    .connect_id = xic->connect_id,
    .icid       = xic->icid
  };

  nimfx_xim_call_callback (xic->xim, (XPointer) &data);
}

static void
nimfx_xim_ic_emit_preedit_start (NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NIMFX_XIM_IC (ic)->preedit_length = 0;
  call_preedit_callback (NIMFX_XIM_IC (ic), XIM_PREEDIT_START);
}

static void
nimfx_xim_ic_emit_preedit_changed (NimfxServiceIC    *ic,
                                   const gchar       *preedit_string,
                                   NimfxPreeditAttr **attrs,
                                   gint               cursor_pos)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxXimIC             *xic      = NIMFX_XIM_IC (ic);
  gint                    length   = g_utf8_strlen (preedit_string, -1);
  XTextProperty           property = { 0 };
  g_autofree XIMFeedback *feedback = g_new0 (XIMFeedback, length + 1);

  if (length > 0 && !convert_text (xic, preedit_string, &property))
    return;

  nimfx_xim_fill_feedback (feedback, length, attrs);

  XIMText text = {
    .length            = property.value ? strlen ((gchar *) property.value) : 0,
    .feedback          = feedback,
    .encoding_is_wchar = False,
    .string.multi_byte = property.value ? (gchar *) property.value : ""
  };
  IMPreeditCBStruct data = {
    .major_code = XIM_PREEDIT_DRAW,
    .connect_id = xic->connect_id,
    .icid       = xic->icid,
    .todo.draw  = {
      .caret      = CLAMP (cursor_pos, 0, length),
      .chg_first  = 0,
      .chg_length = xic->preedit_length,
      .text       = &text
    }
  };

  nimfx_xim_call_callback (xic->xim, (XPointer) &data);
  xic->preedit_length = length;
  g_clear_pointer (&property.value, XFree);
}

static void
nimfx_xim_ic_emit_preedit_end (NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  call_preedit_callback (NIMFX_XIM_IC (ic), XIM_PREEDIT_DONE);
}

NimfxXimIC *
nimfx_xim_ic_new (NimfxXim *xim,
                  guint16   connect_id,
                  guint16   icid)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxXimIC *xic = g_object_new (NIMFX_TYPE_XIM_IC, NULL);

  xic->xim        = xim;
  xic->connect_id = connect_id;
  xic->icid       = icid;

  return xic;
}

static void
nimfx_xim_ic_init (G_GNUC_UNUSED NimfxXimIC *xic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

static void
nimfx_xim_ic_finalize (GObject *object)
{
  nimfx_key_state_clear (&NIMFX_XIM_IC (object)->keys);
  G_OBJECT_CLASS (nimfx_xim_ic_parent_class)->finalize (object);
}

static void
nimfx_xim_ic_class_init (NimfxXimICClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxServiceICClass *service_ic_class = NIMFX_SERVICE_IC_CLASS (class);

  G_OBJECT_CLASS (class)->finalize = nimfx_xim_ic_finalize;
  service_ic_class->emit_commit          = nimfx_xim_ic_emit_commit;
  service_ic_class->emit_preedit_start   = nimfx_xim_ic_emit_preedit_start;
  service_ic_class->emit_preedit_changed = nimfx_xim_ic_emit_preedit_changed;
  service_ic_class->emit_preedit_end     = nimfx_xim_ic_emit_preedit_end;
  service_ic_class->has_device_pixels    = TRUE;
}

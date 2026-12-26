/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-service-ic.h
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

#ifndef __NIMFX_SERVICE_IC_H__
#define __NIMFX_SERVICE_IC_H__

#if !defined (__NIMFX_MODULES_H_INSIDE__) && !defined (NIMFX_COMPILATION)
#error "Only <nimfx-modules.h> can be included directly."
#endif

#include <glib-object.h>
#include "nimfx-candidates.h"
#include "nimfx-events.h"
#include "nimfx-macros.h"
#include "nimfx-popup.h"
#include "nimfx-types.h"

NIMFX_BEGIN_DECLS

#define NIMFX_TYPE_SERVICE_IC             (nimfx_service_ic_get_type ())
#define NIMFX_SERVICE_IC(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_SERVICE_IC, NimfxServiceIC))
#define NIMFX_SERVICE_IC_CLASS(class)     (G_TYPE_CHECK_CLASS_CAST ((class), NIMFX_TYPE_SERVICE_IC, NimfxServiceICClass))
#define NIMFX_IS_SERVICE_IC(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_SERVICE_IC))
#define NIMFX_SERVICE_IC_GET_CLASS(obj)   (G_TYPE_INSTANCE_GET_CLASS ((obj), NIMFX_TYPE_SERVICE_IC, NimfxServiceICClass))

#ifndef __GTK_DOC_IGNORE__
typedef struct _NimfxServiceIC        NimfxServiceIC;
#endif
typedef struct _NimfxServiceICClass   NimfxServiceICClass;
typedef struct _NimfxServiceICPrivate NimfxServiceICPrivate;

/**
 * NimfxEventCallback:
 * @ic: a #NimfxServiceIC
 * @handled: %FALSE if the program gets the key
 * @user_data: the data that was passed to nimfx_service_ic_filter_event()
 */
typedef void (* NimfxEventCallback) (NimfxServiceIC *ic,
                                     gboolean        handled,
                                     gpointer        user_data);

/**
 * NimfxServiceICClass:
 * @emit_commit: Enters a text into the program.
 * @emit_preedit_start: The user starts to compose a text.
 * @emit_preedit_changed: Shows the text that is being composed.
 * @emit_preedit_end: No text is being composed any more.
 * @emit_delete_surrounding: Deletes text around the cursor.
 * @emit_beep: Lets the program beep.
 * @get_popup: Returns the popup for this context. Without it, or if it returns
 *   %NULL, the context uses the popup of the server.
 * @has_device_pixels: Whether the cursor location is in pixels of the monitor.
 *   Otherwise it is in logical pixels, which are larger on a HiDPI monitor.
 *
 * What a service has to do in the program that owns the context.
 */
struct _NimfxServiceICClass
{
  /*< private >*/
  GObjectClass parent_class;

  /*< public >*/
  /* Virtual functions */
  void         (* emit_commit)             (NimfxServiceIC    *ic,
                                            const gchar       *text);
  void         (* emit_preedit_start)      (NimfxServiceIC    *ic);
  void         (* emit_preedit_changed)    (NimfxServiceIC    *ic,
                                            const gchar       *preedit_string,
                                            NimfxPreeditAttr **attrs,
                                            gint               cursor_pos);
  void         (* emit_preedit_end)        (NimfxServiceIC    *ic);
  void         (* emit_delete_surrounding) (NimfxServiceIC    *ic,
                                            gint               offset,
                                            gint               n_chars);
  void         (* emit_beep)               (NimfxServiceIC    *ic);
  NimfxPopup * (* get_popup)               (NimfxServiceIC    *ic);

  gboolean has_device_pixels;
};

struct _NimfxServiceIC
{
  GObject parent_instance;
  NimfxServiceICPrivate *priv;
};

GType            nimfx_service_ic_get_type            (void) G_GNUC_CONST;
/* For the service that owns the context */
void             nimfx_service_ic_focus_in            (NimfxServiceIC       *ic);
void             nimfx_service_ic_focus_out           (NimfxServiceIC       *ic);
void             nimfx_service_ic_reset               (NimfxServiceIC       *ic);
void             nimfx_service_ic_filter_event        (NimfxServiceIC       *ic,
                                                       const NimfxEvent     *event,
                                                       NimfxEventCallback    callback,
                                                       gpointer              user_data);
gboolean         nimfx_service_ic_needs_surrounding   (NimfxServiceIC       *ic,
                                                       const NimfxEvent     *event);
void             nimfx_service_ic_set_surrounding     (NimfxServiceIC       *ic,
                                                       const char           *text,
                                                       gint                  len,
                                                       gint                  cursor_index);
void             nimfx_service_ic_set_use_preedit     (NimfxServiceIC       *ic,
                                                       gboolean              use_preedit);
gboolean         nimfx_service_ic_get_use_preedit     (NimfxServiceIC       *ic);
void             nimfx_service_ic_set_password_mode   (NimfxServiceIC       *ic,
                                                       gboolean              password_mode);
void             nimfx_service_ic_set_cursor_location (NimfxServiceIC       *ic,
                                                       const NimfxRectangle *area);
const gchar     *nimfx_service_ic_get_engine_id       (NimfxServiceIC       *ic);
void             nimfx_service_ic_update_popup        (NimfxServiceIC       *ic);
/* For popups */
const NimfxRectangle *
                 nimfx_service_ic_get_cursor_location (NimfxServiceIC       *ic);
const gchar     *nimfx_service_ic_get_popup_text      (NimfxServiceIC       *ic,
                                                       gint                 *cursor_pos);
NimfxCandidates *nimfx_service_ic_get_candidates      (NimfxServiceIC       *ic);
void             nimfx_service_ic_select_candidate    (NimfxServiceIC       *ic,
                                                       guint                 index);
void             nimfx_service_ic_go_to_page          (NimfxServiceIC       *ic,
                                                       guint                 page);

NIMFX_END_DECLS

#endif /* __NIMFX_SERVICE_IC_H__ */

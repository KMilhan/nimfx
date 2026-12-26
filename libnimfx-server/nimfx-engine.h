/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-engine.h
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

#ifndef __NIMFX_ENGINE_H__
#define __NIMFX_ENGINE_H__

#if !defined (__NIMFX_MODULES_H_INSIDE__) && !defined (NIMFX_COMPILATION)
#error "Only <nimfx-modules.h> can be included directly."
#endif

#include <gio/gio.h>
#include "nimfx-candidates.h"
#include "nimfx-events.h"
#include "nimfx-macros.h"
#include "nimfx-types.h"

NIMFX_BEGIN_DECLS

#define NIMFX_TYPE_ENGINE            (nimfx_engine_get_type ())
#define NIMFX_ENGINE(obj)            (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_ENGINE, NimfxEngine))
#define NIMFX_ENGINE_CLASS(class)    (G_TYPE_CHECK_CLASS_CAST ((class), NIMFX_TYPE_ENGINE, NimfxEngineClass))
#define NIMFX_IS_ENGINE(obj)         (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_ENGINE))
#define NIMFX_ENGINE_GET_CLASS(obj)  (G_TYPE_INSTANCE_GET_CLASS ((obj), NIMFX_TYPE_ENGINE, NimfxEngineClass))

typedef struct _NimfxEngine        NimfxEngine;
typedef struct _NimfxEngineClass   NimfxEngineClass;
typedef struct _NimfxEnginePrivate NimfxEnginePrivate;

/**
 * NimfxEventResult:
 * @NIMFX_EVENT_NOT_HANDLED: The program gets the key.
 * @NIMFX_EVENT_HANDLED: The engine used the key.
 * @NIMFX_EVENT_PENDING: The engine does not know yet, for example because it
 *   asked another process. It calls nimfx_engine_finish_event() later. The next
 *   keys of the context wait until then.
 */
typedef enum
{
  NIMFX_EVENT_NOT_HANDLED,
  NIMFX_EVENT_HANDLED,
  NIMFX_EVENT_PENDING
} NimfxEventResult;

struct _NimfxEngine
{
  GObject parent_instance;
  NimfxEnginePrivate *priv;
};

/**
 * NimfxEngineClass:
 * @load: Prepares what all engines of this class share, such as tables. The
 *   server calls it once before the first engine, with the settings of the
 *   engine class.
 * @unload: Releases what @load prepared, after the last engine is gone.
 * @filter_event: Uses a key press or release.
 * @needs_surrounding: Returns %TRUE if @filter_event needs the text around the
 *   cursor for this event.
 * @reset: Commits or drops the text that is being composed, before the user
 *   goes on somewhere else. A pending event must not be finished after it.
 * @set_method: Selects an input method of the engine class.
 * @select_candidate: The user clicked a candidate.
 * @go_to_page: The user wants to see another page of candidates. Pages count
 *   from 1.
 * @get_icon_name: Returns the icon for the tray. The default is the engine id.
 */
struct _NimfxEngineClass
{
  /*< private >*/
  GObjectClass parent_class;

  /*< public >*/
  void             (* load)              (GSettings        *settings);
  void             (* unload)            (void);
  NimfxEventResult (* filter_event)      (NimfxEngine      *engine,
                                          const NimfxEvent *event);
  gboolean         (* needs_surrounding) (NimfxEngine      *engine,
                                          const NimfxEvent *event);
  void             (* reset)             (NimfxEngine      *engine);
  void             (* set_method)        (NimfxEngine      *engine,
                                          const gchar      *method_id);
  void             (* select_candidate)  (NimfxEngine      *engine,
                                          guint             index);
  void             (* go_to_page)        (NimfxEngine      *engine,
                                          guint             page);
  const gchar *    (* get_icon_name)     (NimfxEngine      *engine);
};

GType            nimfx_engine_get_type           (void) G_GNUC_CONST;
const gchar     *nimfx_engine_get_id             (NimfxEngine       *engine);
const gchar     *nimfx_engine_get_icon_name      (NimfxEngine       *engine);
void             nimfx_engine_status_changed     (NimfxEngine       *engine);
/* What the user sees */
void             nimfx_engine_set_preedit        (NimfxEngine       *engine,
                                                  const gchar       *text,
                                                  NimfxPreeditAttr **attrs,
                                                  gint               cursor_pos);
const gchar     *nimfx_engine_get_preedit        (NimfxEngine       *engine);
void             nimfx_engine_set_auxiliary_text (NimfxEngine       *engine,
                                                  const gchar       *text,
                                                  gint               cursor_pos);
NimfxCandidates *nimfx_engine_get_candidates     (NimfxEngine       *engine);
/* What the program gets */
void             nimfx_engine_commit             (NimfxEngine       *engine,
                                                  const gchar       *text);
const gchar     *nimfx_engine_get_surrounding    (NimfxEngine       *engine,
                                                  gint              *cursor_index);
void             nimfx_engine_delete_surrounding (NimfxEngine       *engine,
                                                  gint               offset,
                                                  gint               n_chars);
void             nimfx_engine_beep               (NimfxEngine       *engine);
void             nimfx_engine_finish_event       (NimfxEngine       *engine,
                                                  gboolean           handled);

NIMFX_END_DECLS

#endif /* __NIMFX_ENGINE_H__ */

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-engine-private.h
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

#ifndef __NIMFX_ENGINE_PRIVATE_H__
#define __NIMFX_ENGINE_PRIVATE_H__

#include "nimfx-engine.h"
#include "nimfx-service-ic.h"

G_BEGIN_DECLS

struct _NimfxEnginePrivate
{
  gchar             *id;
  /* The owner of this engine. NULL after the owner has dropped the engine, which
   * an engine that waits for another process can survive for a while. */
  NimfxServiceIC    *ic;
  gchar             *preedit_string;
  NimfxPreeditAttr **preedit_attrs;
  gint               preedit_cursor_pos;
  gboolean           preedit_committed;
  gchar             *auxiliary_text;
  gint               auxiliary_cursor_pos;
  NimfxCandidates   *candidates;
};

NimfxEventResult nimfx_engine_filter_event      (NimfxEngine      *engine,
                                                 const NimfxEvent *event);
gboolean         nimfx_engine_needs_surrounding (NimfxEngine      *engine,
                                                 const NimfxEvent *event);
void             nimfx_engine_reset             (NimfxEngine      *engine);
void             nimfx_engine_set_method        (NimfxEngine      *engine,
                                                 const gchar      *method_id);
void             nimfx_engine_select_candidate  (NimfxEngine      *engine,
                                                 guint             index);
void             nimfx_engine_go_to_page        (NimfxEngine      *engine,
                                                 guint             page);
void             nimfx_engine_detach            (NimfxEngine      *engine);

G_END_DECLS

#endif /* __NIMFX_ENGINE_PRIVATE_H__ */

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-service-ic-private.h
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

#ifndef __NIMFX_SERVICE_IC_PRIVATE_H__
#define __NIMFX_SERVICE_IC_PRIVATE_H__

#include "nimfx-engine.h"
#include "nimfx-service-ic.h"

G_BEGIN_DECLS

/* For the server */
void         nimfx_service_ic_change_engine         (NimfxServiceIC *ic,
                                                     const gchar    *engine_id,
                                                     const gchar    *method_id);
void         nimfx_service_ic_remove_engine         (NimfxServiceIC *ic,
                                                     const gchar    *engine_id);
void         nimfx_service_ic_popup_shown           (NimfxServiceIC *ic);

/* For the engines of the context. Only the selected one has an effect. */
void         nimfx_service_ic_preedit_changed       (NimfxServiceIC *ic,
                                                     NimfxEngine    *engine);
void         nimfx_service_ic_popup_changed         (NimfxServiceIC *ic,
                                                     NimfxEngine    *engine);
void         nimfx_service_ic_engine_status_changed (NimfxServiceIC *ic,
                                                     NimfxEngine    *engine);
void         nimfx_service_ic_commit                (NimfxServiceIC *ic,
                                                     NimfxEngine    *engine,
                                                     const gchar    *text);
void         nimfx_service_ic_delete_surrounding    (NimfxServiceIC *ic,
                                                     NimfxEngine    *engine,
                                                     gint            offset,
                                                     gint            n_chars);
void         nimfx_service_ic_beep                  (NimfxServiceIC *ic,
                                                     NimfxEngine    *engine);
void         nimfx_service_ic_finish_event          (NimfxServiceIC *ic,
                                                     NimfxEngine    *engine,
                                                     gboolean        handled);
const gchar *nimfx_service_ic_get_surrounding       (NimfxServiceIC *ic,
                                                     gint           *cursor_index);

/* For tests */
void         nimfx_service_ic_add_engine            (NimfxServiceIC *ic,
                                                     NimfxEngine    *engine);
NimfxEngine *nimfx_service_ic_get_engine            (NimfxServiceIC *ic);

G_END_DECLS

#endif /* __NIMFX_SERVICE_IC_PRIVATE_H__ */

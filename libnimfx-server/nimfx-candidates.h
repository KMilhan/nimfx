/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-candidates.h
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

#ifndef __NIMFX_CANDIDATES_H__
#define __NIMFX_CANDIDATES_H__

#if !defined (__NIMFX_MODULES_H_INSIDE__) && !defined (NIMFX_COMPILATION)
#error "Only <nimfx-modules.h> can be included directly."
#endif

#include <glib.h>
#include "nimfx-macros.h"

NIMFX_BEGIN_DECLS

typedef struct _NimfxCandidates NimfxCandidates;

void         nimfx_candidates_clear         (NimfxCandidates *candidates);
void         nimfx_candidates_append        (NimfxCandidates *candidates,
                                             const gchar     *text,
                                             const gchar     *comment);
guint        nimfx_candidates_get_length    (NimfxCandidates *candidates);
const gchar *nimfx_candidates_get_text      (NimfxCandidates *candidates,
                                             guint            index);
const gchar *nimfx_candidates_get_comment   (NimfxCandidates *candidates,
                                             guint            index);
void         nimfx_candidates_select        (NimfxCandidates *candidates,
                                             gint             index);
gint         nimfx_candidates_get_selected  (NimfxCandidates *candidates);
void         nimfx_candidates_set_page      (NimfxCandidates *candidates,
                                             guint            page,
                                             guint            n_pages,
                                             guint            page_size);
guint        nimfx_candidates_get_page      (NimfxCandidates *candidates);
guint        nimfx_candidates_get_n_pages   (NimfxCandidates *candidates);
guint        nimfx_candidates_get_page_size (NimfxCandidates *candidates);

NIMFX_END_DECLS

#endif /* __NIMFX_CANDIDATES_H__ */

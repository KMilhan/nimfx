/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-candidates-private.h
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

#ifndef __NIMFX_CANDIDATES_PRIVATE_H__
#define __NIMFX_CANDIDATES_PRIVATE_H__

#include "nimfx-candidates.h"

G_BEGIN_DECLS

/* Called after each change of the list. */
typedef void (* NimfxCandidatesChanged) (gpointer user_data);

NimfxCandidates *nimfx_candidates_new  (NimfxCandidatesChanged changed,
                                        gpointer               user_data);
void             nimfx_candidates_free (NimfxCandidates       *candidates);

G_END_DECLS

#endif /* __NIMFX_CANDIDATES_PRIVATE_H__ */

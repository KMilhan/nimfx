/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*-  */
/*
 * nimfx-macros.h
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

#ifndef __NIMFX_MACROS_H__
#define __NIMFX_MACROS_H__

#include <glib.h>

/* The libraries hide their symbols. Only the declarations between these two
 * macros in an installed header are exported. */
#define NIMFX_BEGIN_DECLS G_BEGIN_DECLS _Pragma ("GCC visibility push(default)")
#define NIMFX_END_DECLS   _Pragma ("GCC visibility pop") G_END_DECLS

#endif /* __NIMFX_MACROS_H__ */

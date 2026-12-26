/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-wayland-popup.h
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

#ifndef __NIMFX_WAYLAND_POPUP_H__
#define __NIMFX_WAYLAND_POPUP_H__

#include <nimfx-modules.h>
#include <wayland-client.h>
#include "input-method-unstable-v1-client-protocol.h"
#include "input-method-unstable-v2-client-protocol.h"

G_BEGIN_DECLS

/* The list of candidates on Wayland. Only the compositor knows where the cursor
 * is, so it has to place the popup. It does this for surfaces of the input
 * method, and GTK cannot create those. */
#define NIMFX_TYPE_WAYLAND_POPUP (nimfx_wayland_popup_get_type ())
G_DECLARE_FINAL_TYPE (NimfxWaylandPopup, nimfx_wayland_popup, NIMFX, WAYLAND_POPUP, GObject)

NimfxWaylandPopup *nimfx_wayland_popup_new              (void);
void               nimfx_wayland_popup_add_global       (NimfxWaylandPopup          *popup,
                                                         struct wl_registry         *registry,
                                                         uint32_t                    name,
                                                         const gchar                *interface,
                                                         uint32_t                    version);
void               nimfx_wayland_popup_remove_global    (NimfxWaylandPopup          *popup,
                                                         uint32_t                    name);
void               nimfx_wayland_popup_set_input_method (NimfxWaylandPopup          *popup,
                                                         struct zwp_input_method_v2 *input_method);
gboolean           nimfx_wayland_popup_is_supported     (NimfxWaylandPopup          *popup);

G_END_DECLS

#endif /* __NIMFX_WAYLAND_POPUP_H__ */

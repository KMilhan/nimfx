/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-popup.h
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

#ifndef __NIMFX_POPUP_H__
#define __NIMFX_POPUP_H__

#if !defined (__NIMFX_MODULES_H_INSIDE__) && !defined (NIMFX_COMPILATION)
#error "Only <nimfx-modules.h> can be included directly."
#endif

#include <glib-object.h>
#include "nimfx-macros.h"

NIMFX_BEGIN_DECLS

#define NIMFX_TYPE_POPUP             (nimfx_popup_get_type ())
#define NIMFX_POPUP(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_POPUP, NimfxPopup))
#define NIMFX_IS_POPUP(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_POPUP))
#define NIMFX_POPUP_GET_IFACE(obj)   (G_TYPE_INSTANCE_GET_INTERFACE ((obj), NIMFX_TYPE_POPUP, NimfxPopupInterface))

#ifndef __GTK_DOC_IGNORE__
typedef struct _NimfxServiceIC NimfxServiceIC;
#endif
typedef struct _NimfxPopup          NimfxPopup; /* dummy typedef */
typedef struct _NimfxPopupInterface NimfxPopupInterface;

/**
 * NimfxPopupInterface:
 * @parent: The parent interface.
 * @show: Shows the text line and the candidates of a context next to its
 *   cursor, instead of what the popup showed before.
 * @hide: Hides the popup if it shows this context.
 *
 * The window that shows the candidates, and the text that is being composed if
 * the program does not show it.
 */
struct _NimfxPopupInterface
{
  GTypeInterface parent;

  void (* show) (NimfxPopup     *popup,
                 NimfxServiceIC *ic);
  void (* hide) (NimfxPopup     *popup,
                 NimfxServiceIC *ic);
};

GType nimfx_popup_get_type (void) G_GNUC_CONST;
void  nimfx_popup_show     (NimfxPopup     *popup,
                            NimfxServiceIC *ic);
void  nimfx_popup_hide     (NimfxPopup     *popup,
                            NimfxServiceIC *ic);

NIMFX_END_DECLS

#endif /* __NIMFX_POPUP_H__ */

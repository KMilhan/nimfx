/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-popup.c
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

#include "nimfx-popup.h"
#include "nimfx-service-ic-private.h"

G_DEFINE_INTERFACE (NimfxPopup, nimfx_popup, G_TYPE_OBJECT)

/**
 * SECTION:nimfx-popup
 * @title: NimfxPopup
 * @section_id: nimfx-popup
 *
 * A popup reads what it shows from the context: nimfx_service_ic_get_popup_text(),
 * nimfx_service_ic_get_candidates() and nimfx_service_ic_get_cursor_location().
 * It passes the actions of the user to nimfx_service_ic_select_candidate() and
 * nimfx_service_ic_go_to_page().
 */

static void
nimfx_popup_default_init (G_GNUC_UNUSED NimfxPopupInterface *iface)
{
}

/**
 * nimfx_popup_show:
 * @popup: a #NimfxPopup
 * @ic: the context to show
 */
void
nimfx_popup_show (NimfxPopup     *popup,
                  NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_service_ic_popup_shown (ic);
  NIMFX_POPUP_GET_IFACE (popup)->show (popup, ic);
}

/**
 * nimfx_popup_hide:
 * @popup: a #NimfxPopup
 * @ic: the context that has nothing to show
 */
void
nimfx_popup_hide (NimfxPopup     *popup,
                  NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NIMFX_POPUP_GET_IFACE (popup)->hide (popup, ic);
}

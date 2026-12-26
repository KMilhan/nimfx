/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-popup-position.h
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


#ifndef __NIMFX_POPUP_POSITION_H__
#define __NIMFX_POPUP_POSITION_H__

#include <nimfx-modules.h>

#define POPUP_MARGIN 32

/* Puts the popup below the cursor, or above it if there is no room below. The
 * cursor location is empty when the program could not tell it, which is always so
 * for programs on Wayland. The popup is then at the bottom of the monitor. */
static inline void
nimfx_popup_compute_position (const NimfxRectangle *cursor,
                              const NimfxRectangle *monitor,
                              gint                  width,
                              gint                  height,
                              gint                 *x,
                              gint                 *y)
{
  gint right  = monitor->x + monitor->width;
  gint bottom = monitor->y + monitor->height;

  if (cursor->x == 0 && cursor->y == 0 && cursor->width == 0 && cursor->height == 0)
  {
    *x = monitor->x + (monitor->width - width) / 2;
    *y = bottom - height - POPUP_MARGIN;
  }
  else
  {
    *x = cursor->x;
    *y = cursor->y + cursor->height;

    if (*y + height > bottom && cursor->y - height >= monitor->y)
      *y = cursor->y - height;
  }

  *x = MAX (MIN (*x, right  - width),  monitor->x);
  *y = MAX (MIN (*y, bottom - height), monitor->y);
}

#endif /* __NIMFX_POPUP_POSITION_H__ */

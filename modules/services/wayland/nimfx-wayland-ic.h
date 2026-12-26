/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*-  */
/*
 * nimfx-wayland-ic.h
 * This file is part of Nimfx.
 *
 * Copyright (C) 2017-2019 Hodong Kim <cogniti@gmail.com>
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

#ifndef __NIMFX_WAYLAND_IC_H__
#define __NIMFX_WAYLAND_IC_H__

#include <nimfx-modules.h>

G_BEGIN_DECLS

#define NIMFX_TYPE_WAYLAND_IC             (nimfx_wayland_ic_get_type ())
#define NIMFX_WAYLAND_IC(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_WAYLAND_IC, NimfxWaylandIC))
#define NIMFX_WAYLAND_IC_CLASS(class)     (G_TYPE_CHECK_CLASS_CAST ((class), NIMFX_TYPE_WAYLAND_IC, NimfxWaylandICClass))
#define NIMFX_IS_WAYLAND_IC(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_WAYLAND_IC))
#define NIMFX_IS_WAYLAND_IC_CLASS(class)  (G_TYPE_CHECK_CLASS_TYPE ((class), NIMFX_TYPE_WAYLAND_IC))
#define NIMFX_WAYLAND_IC_GET_CLASS(obj)   (G_TYPE_INSTANCE_GET_CLASS ((obj), NIMFX_TYPE_WAYLAND_IC, NimfxWaylandICClass))

typedef struct _NimfxWayland NimfxWayland;

typedef struct _NimfxWaylandIC      NimfxWaylandIC;
typedef struct _NimfxWaylandICClass NimfxWaylandICClass;

struct _NimfxWaylandICClass
{
  NimfxServiceICClass parent_class;
};

/* The text input that has the focus. The compositor does not tell which program
 * it belongs to, so there is one context for all of them. */
struct _NimfxWaylandIC
{
  NimfxServiceIC     parent_instance;
  NimfxWayland      *wayland;

  /* The text around the cursor, or NULL if the program does not tell it. The
   * cursor is a byte offset. */
  gchar             *surrounding_text;
  guint              surrounding_cursor;

  /* What the program does not know yet. The lengths are bytes before and after
   * the cursor. */
  gboolean           is_changed;
  guint32            delete_before;
  guint32            delete_after;
  GString           *commit_text;

  /* The text that is being composed. A program drops it when it gets a commit, so
   * it has to be sent again then. */
  gchar             *preedit_string;
  NimfxPreeditAttr **preedit_attrs;
  gint               preedit_cursor;
  gboolean           has_sent_preedit; /* With input-method-v1 */
};

GType           nimfx_wayland_ic_get_type        (void) G_GNUC_CONST;
NimfxWaylandIC *nimfx_wayland_ic_new             (NimfxWayland   *wayland);
void            nimfx_wayland_ic_set_surrounding (NimfxWaylandIC *wic,
                                                  const gchar    *text,
                                                  guint           cursor);
void            nimfx_wayland_ic_flush           (NimfxWaylandIC *wic);
void            nimfx_wayland_ic_discard         (NimfxWaylandIC *wic);
void            nimfx_wayland_ic_follow_reset    (NimfxWaylandIC *wic);

G_END_DECLS

#endif /* __NIMFX_WAYLAND_IC_H__ */

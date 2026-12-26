/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-server-private.h
 * This file is part of Nimfx.
 *
 * Copyright (C) 2015-2019 Hodong Kim <cogniti@gmail.com>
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

#ifndef __NIMFX_SERVER_PRIVATE_H__
#define __NIMFX_SERVER_PRIVATE_H__

#include <gio/gio.h>
#include "nimfx-engine.h"
#include "nimfx-popup.h"
#include "nimfx-server.h"
#include "nimfx-service-ic.h"

G_BEGIN_DECLS

/* The engine that passes all keys to the program. It is always loaded. */
#define NIMFX_SYSTEM_KEYBOARD_ID "nimfx-system-keyboard"

/* An engine class that is ready to be used, with the settings of the server for
 * it. */
typedef struct
{
  gchar            *id;
  gchar            *name;
  NimfxEngineClass *class;
  GSettings        *settings;
  NimfxKey        **to_lang;
  NimfxKey        **to_sys;
} NimfxLanguage;

struct _NimfxServerPrivate
{
  GHashTable     *modules;   /* The engine modules by id, also unused ones */
  GPtrArray      *services;
  NimfxPopup     *popup;     /* One of the services */
  GPtrArray      *languages; /* In the order of their names */
  GPtrArray      *ics;       /* All contexts, without references */
  /* Weak. It stays after the context loses the focus, because the tray menu takes
   * the focus and then changes the language. */
  NimfxServiceIC *last_focused_ic;
  GSettings      *settings;
  GSettings      *engine_settings;
  NimfxKey      **hotkeys;
  NimfxKey      **next_hotkeys;
};

NimfxEngine *nimfx_server_create_engine      (NimfxServer      *server,
                                              const gchar      *engine_id,
                                              NimfxServiceIC   *ic);
void         nimfx_server_unload_language    (NimfxServer      *server,
                                              guint             index);
const gchar *nimfx_server_get_default_engine (NimfxServer      *server);
void         nimfx_server_remember_engine    (NimfxServer      *server,
                                              const gchar      *engine_id);
const gchar *nimfx_server_match_shortcut     (NimfxServer      *server,
                                              const NimfxEvent *event,
                                              const gchar      *current_id,
                                              const gchar      *previous_id,
                                              gboolean          password_mode);
void         nimfx_server_engine_changed     (NimfxServer      *server,
                                              const gchar      *engine_id,
                                              const gchar      *icon_name);

G_END_DECLS

#endif /* __NIMFX_SERVER_PRIVATE_H__ */

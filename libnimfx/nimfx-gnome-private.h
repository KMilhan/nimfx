/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-gnome-private.h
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

#ifndef __NIMFX_GNOME_PRIVATE_H__
#define __NIMFX_GNOME_PRIVATE_H__

#include <gio/gio.h>
#include <string.h>

G_BEGIN_DECLS

static inline gboolean
gnome_xkb_is_available (void)
{
  GSettingsSchemaSource *source = g_settings_schema_source_get_default ();
  g_autoptr(GSettingsSchema) schema = source ?
    g_settings_schema_source_lookup (source, "org.gnome.desktop.input-sources", TRUE) : NULL;

  return schema && g_settings_schema_has_key (schema, "xkb-options");
}

static inline gboolean
gnome_is_running (void)
{
  const gchar *variables[] = { "XDG_SESSION_DESKTOP", "XDG_CURRENT_DESKTOP" };

  for (guint i = 0; i < G_N_ELEMENTS (variables); i++)
  {
    const gchar      *desktop = g_getenv (variables[i]);
    g_autofree gchar *name    = desktop ? g_ascii_strdown (desktop, -1) : NULL;

    if (name && strstr (name, "gnome"))
      return TRUE;
  }

  return FALSE;
}

G_END_DECLS

#endif /* __NIMFX_GNOME_PRIVATE_H__ */

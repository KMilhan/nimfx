/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-engine-settings-private.h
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

#ifndef __NIMFX_ENGINE_SETTINGS_PRIVATE_H__
#define __NIMFX_ENGINE_SETTINGS_PRIVATE_H__

#include <gio/gio.h>
#include <string.h>

#define NIMFX_SETTINGS_ENGINE_SCHEMA_PREFIX "org.nimfx.engines."

typedef struct
{
  gchar     *id;       /* For example "nimfx-libhangul" */
  gchar     *name;     /* In the language of the user */
  GSettings *settings;
} NimfxSettingsEngine;

static inline void
nimfx_settings_engine_free (NimfxSettingsEngine *engine)
{
  g_free (engine->id);
  g_free (engine->name);
  g_object_unref (engine->settings);
  g_free (engine);
}

static inline gint
nimfx_settings_compare_engines (gconstpointer a,
                                gconstpointer b)
{
  const NimfxSettingsEngine *engine_a = *(NimfxSettingsEngine *const *) a;
  const NimfxSettingsEngine *engine_b = *(NimfxSettingsEngine *const *) b;

  return g_utf8_collate (engine_a->name, engine_b->name);
}

/* Returns the installed engines, sorted by name. */
static inline GPtrArray *
nimfx_settings_list_engines (void)
{
  GSettingsSchemaSource *source  = g_settings_schema_source_get_default ();
  GPtrArray             *engines = g_ptr_array_new_with_free_func (
                                     (GDestroyNotify) nimfx_settings_engine_free);
  gchar                **ids     = NULL;

  if (source != NULL)
    g_settings_schema_source_list_schemas (source, TRUE, &ids, NULL);

  for (gint i = 0; ids != NULL && ids[i] != NULL; i++)
  {
    NimfxSettingsEngine *engine;

    if (!g_str_has_prefix (ids[i], NIMFX_SETTINGS_ENGINE_SCHEMA_PREFIX))
      continue;

    g_autoptr(GSettingsSchema) schema = g_settings_schema_source_lookup (source, ids[i], TRUE);

    engine           = g_new0 (NimfxSettingsEngine, 1);
    engine->id       = g_strdup (ids[i] + strlen (NIMFX_SETTINGS_ENGINE_SCHEMA_PREFIX));
    engine->settings = g_settings_new_full (schema, NULL, NULL);
    engine->name     = g_settings_schema_has_key (schema, "hidden-schema-name") ?
                       g_settings_get_string (engine->settings, "hidden-schema-name") :
                       g_strdup (engine->id);
    g_ptr_array_add (engines, engine);
  }

  g_strfreev (ids);
  g_ptr_array_sort (engines, nimfx_settings_compare_engines);

  return engines;
}

static inline gboolean
nimfx_settings_engine_has_key (NimfxSettingsEngine *engine,
                               const gchar         *key)
{
  g_autoptr(GSettingsSchema) schema = NULL;

  g_object_get (engine->settings, "settings-schema", &schema, NULL);
  return g_settings_schema_has_key (schema, key);
}

/* The system keyboard is always available. */
static inline gboolean
nimfx_settings_engine_has_switch (NimfxSettingsEngine *engine)
{
  return nimfx_settings_engine_has_key (engine, "active-engine");
}

static inline gboolean
nimfx_settings_engine_is_active (NimfxSettingsEngine *engine)
{
  return !nimfx_settings_engine_has_switch (engine) ||
         g_settings_get_boolean (engine->settings, "active-engine");
}

#endif /* __NIMFX_ENGINE_SETTINGS_PRIVATE_H__ */

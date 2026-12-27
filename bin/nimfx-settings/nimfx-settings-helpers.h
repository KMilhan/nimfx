/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-settings-helpers.h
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

#ifndef __NIMFX_SETTINGS_HELPERS_H__
#define __NIMFX_SETTINGS_HELPERS_H__

#include <gtk/gtk.h>
#include <glib/gi18n.h>
#include <libintl.h>
#include <string.h>
#include "nimfx-types.h"

#define NIMFX_SETTINGS_ENGINE_SCHEMA_PREFIX "org.nimfx.engines."
#define NIMFX_SETTINGS_XKB_DOMAIN           "xkeyboard-config"

/* Returns NULL if the schema is not installed. */
static inline GSettings *
nimfx_settings_open (const gchar *schema_id)
{
  GSettingsSchemaSource      *source = g_settings_schema_source_get_default ();
  g_autoptr(GSettingsSchema)  schema = NULL;

  if (source != NULL)
    schema = g_settings_schema_source_lookup (source, schema_id, TRUE);

  return schema != NULL ? g_settings_new_full (schema, NULL, NULL) : NULL;
}

static inline gboolean
nimfx_settings_dir_has_schema (const gchar *data_dir,
                               const gchar *schema_id)
{
  gchar                 *schema_dir;
  GSettingsSchemaSource *source;
  GSettingsSchema       *schema;
  gboolean               found = FALSE;

  if (data_dir == NULL || *data_dir == '\0')
    return FALSE;

  schema_dir = g_build_filename (data_dir, "glib-2.0", "schemas", NULL);
  source = g_settings_schema_source_new_from_directory (schema_dir, NULL, FALSE, NULL);
  g_free (schema_dir);

  if (source == NULL)
    return FALSE;

  schema = g_settings_schema_source_lookup (source, schema_id, FALSE);
  if (schema != NULL)
  {
    found = TRUE;
    g_settings_schema_unref (schema);
  }

  g_settings_schema_source_unref (source);
  return found;
}

/* Probe XDG dirs directly so GLib does not cache the default source before
 * main() decides whether to set GSETTINGS_SCHEMA_DIR. */
static inline gboolean
nimfx_settings_default_dirs_have_schema (const gchar *schema_id)
{
  const gchar *const *system_dirs;

  if (schema_id == NULL || *schema_id == '\0')
    return FALSE;

  if (nimfx_settings_dir_has_schema (g_get_user_data_dir (), schema_id))
    return TRUE;

  system_dirs = g_get_system_data_dirs ();
  for (gint i = 0; system_dirs != NULL && system_dirs[i] != NULL; i++)
  {
    if (nimfx_settings_dir_has_schema (system_dirs[i], schema_id))
      return TRUE;
  }

  return FALSE;
}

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

    engine           = g_new0 (NimfxSettingsEngine, 1);
    engine->id       = g_strdup (ids[i] + strlen (NIMFX_SETTINGS_ENGINE_SCHEMA_PREFIX));
    engine->settings = g_settings_new (ids[i]);
    engine->name     = g_settings_get_string (engine->settings, "hidden-schema-name");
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

/* Returns a copy of the list that has the item, or that does not have it. Empty and
 * repeated items are left out. */
static inline gchar **
nimfx_settings_strv_set (const gchar *const *strv,
                         const gchar        *item,
                         gboolean            is_present)
{
  GPtrArray *items = g_ptr_array_new ();

  for (gint i = 0; strv[i] != NULL; i++)
    if (*strv[i] != '\0' && (is_present || !g_str_equal (strv[i], item)) &&
        !g_ptr_array_find_with_equal_func (items, strv[i], g_str_equal, NULL))
      g_ptr_array_add (items, g_strdup (strv[i]));

  if (is_present && *item != '\0' &&
      !g_ptr_array_find_with_equal_func (items, item, g_str_equal, NULL))
    g_ptr_array_add (items, g_strdup (item));

  g_ptr_array_add (items, NULL);

  return (gchar **) g_ptr_array_free (items, FALSE);
}

/* Turns a language on or off. */
static inline void
nimfx_settings_set_engine_active (const gchar *engine_id,
                                  gboolean     active)
{
  g_autofree gchar     *schema_id = g_strconcat (NIMFX_SETTINGS_ENGINE_SCHEMA_PREFIX, engine_id,
                                                 NULL);
  g_autoptr(GSettings)  engine    = nimfx_settings_open (schema_id);
  g_autoptr(GSettings)  engines   = nimfx_settings_open ("org.nimfx.engines");
  g_autoptr(GSettings)  general   = nimfx_settings_open ("org.nimfx");

  if (engine == NULL || engines == NULL || general == NULL)
  {
    g_warning ("The settings of %s are not installed completely", engine_id);
    return;
  }

  if (g_settings_get_boolean (engine, "active-engine") == active)
    return;

  g_autofree gchar *default_id = g_settings_get_string (engines, "default-engine");
  g_auto(GStrv)     current    = g_settings_get_strv (general, "hidden-active-engines");
  g_auto(GStrv)     updated    = nimfx_settings_strv_set ((const gchar *const *) current,
                                                          engine_id, active);

  /* A language that is off cannot be the default. */
  if (!active && g_str_equal (default_id, engine_id))
    g_settings_reset (engines, "default-engine");

  /* The server loads and unloads languages when this list changes. */
  g_settings_set_strv (general, "hidden-active-engines", (const gchar *const *) updated);
  g_settings_set_boolean (engine, "active-engine", active);
  g_settings_sync ();
}

static inline gchar *
nimfx_settings_format_group_title_markup (const gchar *title)
{
  return g_markup_printf_escaped ("<span weight=\"bold\" size=\"large\">%s</span>",
                                  title != NULL ? title : "");
}

/* The settings store "<Control> <Mod1> space", and the user reads "Ctrl+Alt+Space". */
static inline gchar *
nimfx_settings_key_label (const NimfxKey *key,
                          const gchar    *value)
{
  guint modifiers = key->state & ~(NIMFX_LOCK_MASK | NIMFX_MOD2_MASK);

  if (modifiers == 0)
  {
    switch (key->keyval)
    {
      case GDK_KEY_Hangul:          return g_strdup (_("Hangul"));
      case GDK_KEY_Zenkaku_Hankaku: return g_strdup ("半角/全角");
      case GDK_KEY_Shift_L:         return g_strdup (_("Left Shift"));
      case GDK_KEY_Shift_R:         return g_strdup (_("Right Shift"));
    }
  }

  /* The Super key is Mod4 for X11 and for compositors. */
  if (modifiers & NIMFX_MOD4_MASK)
    modifiers |= GDK_SUPER_MASK;

  return key->keyval != 0 ? gtk_accelerator_get_label (key->keyval, modifiers) : g_strdup (value);
}

static inline gchar *
nimfx_settings_get_key_label (const gchar *value)
{
  const gchar *values[] = { value, NULL };
  NimfxKey   **keys = nimfx_key_newv (values);
  gchar       *label = nimfx_settings_key_label (keys[0], value);

  nimfx_key_freev (keys);
  return label;
}

/* libxkbregistry returns the untranslated text of xkeyboard-config. */
static inline const gchar *
nimfx_settings_xkb_label (const gchar *description,
                          const gchar *name)
{
  if (description == NULL || *description == '\0')
    return name;

  return dgettext (NIMFX_SETTINGS_XKB_DOMAIN, description);
}

#endif /* __NIMFX_SETTINGS_HELPERS_H__ */

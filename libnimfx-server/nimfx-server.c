/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-server.c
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

#include <string.h>
#include "nimfx-shortcuts-private.h"
#include "nimfx-module-private.h"
#include "nimfx-server-private.h"
#include "nimfx-service.h"
#include "nimfx-service-ic-private.h"

/**
 * SECTION:nimfx-server
 * @title: NimfxServer
 * @section_id: nimfx-server
 *
 * The server loads the services and the language engines. A service gives it the
 * input contexts of programs, and each context uses one engine at a time.
 */

#define ENGINE_SCHEMA_PREFIX "org.nimfx.engines."

enum {
  ENGINE_CHANGED,
  ENGINE_LOADED,
  ENGINE_UNLOADED,
  LAST_SIGNAL
};

static guint nimfx_server_signals[LAST_SIGNAL] = { 0 };
static NimfxServer *default_server = NULL;

G_DEFINE_TYPE_WITH_PRIVATE (NimfxServer, nimfx_server, G_TYPE_OBJECT);

/**
 * nimfx_server_get_default:
 *
 * Returns: (transfer none) (nullable): the server of this process, or %NULL if
 *   there is none
 */
NimfxServer *
nimfx_server_get_default (void)
{
  return default_server;
}

/* Returns NULL if the schema is not installed. g_settings_new() would abort. */
static GSettings *
open_settings (const gchar *schema_id)
{
  GSettingsSchemaSource     *source = g_settings_schema_source_get_default ();
  g_autoptr(GSettingsSchema) schema = source ?
    g_settings_schema_source_lookup (source, schema_id, TRUE) : NULL;

  return schema ? g_settings_new_full (schema, NULL, NULL) : NULL;
}

static gboolean
has_key (GSettings   *settings,
         const gchar *key)
{
  g_autoptr(GSettingsSchema) schema = NULL;

  g_object_get (settings, "settings-schema", &schema, NULL);

  return g_settings_schema_has_key (schema, key);
}

static void
read_keys (GSettings   *settings,
           const gchar *key,
           NimfxKey  ***keys)
{
  g_auto(GStrv) nicks = g_settings_get_strv (settings, key);

  nimfx_key_freev (*keys);
  *keys = nimfx_key_newv ((const gchar **) nicks);
}

static void
on_shortcuts_changed (GSettings     *settings,
                      const gchar   *key,
                      NimfxLanguage *language)
{
  g_debug (G_STRLOC ": %s: %s", G_STRFUNC, key);

  read_keys (settings, key,
             g_str_equal (key, "shortcuts-to-lang") ? &language->to_lang : &language->to_sys);
}

static void
language_free (NimfxLanguage *language)
{
  if (language->class->unload)
    language->class->unload ();

  g_signal_handlers_disconnect_by_data (language->settings, language);
  g_object_unref (language->settings);
  nimfx_key_freev (language->to_lang);
  nimfx_key_freev (language->to_sys);
  g_free (language->name);
  g_free (language->id);
  g_type_class_unref (language->class);
  g_free (language);
}

static NimfxLanguage *
find_language (NimfxServer *server,
               const gchar *engine_id)
{
  for (guint i = 0; i < server->priv->languages->len; i++)
  {
    NimfxLanguage *language = g_ptr_array_index (server->priv->languages, i);

    if (g_strcmp0 (language->id, engine_id) == 0)
      return language;
  }

  return NULL;
}

static gint
compare_languages (gconstpointer a,
                   gconstpointer b)
{
  const NimfxLanguage *language_a = *(NimfxLanguage *const *) a;
  const NimfxLanguage *language_b = *(NimfxLanguage *const *) b;

  return g_utf8_collate (language_a->name, language_b->name);
}

/* Returns the class of an engine with a reference, or NULL. The module stays in
 * memory while the class is in use. */
static NimfxEngineClass *
load_engine_class (NimfxServer *server,
                   const gchar *engine_id)
{
  NimfxModule *module = g_hash_table_lookup (server->priv->modules, engine_id);

  if (module == NULL)
  {
    g_autofree gchar *file_name = g_strdup_printf ("lib%s.%s", engine_id, G_MODULE_SUFFIX);
    g_autofree gchar *path      = g_build_filename (NIMFX_MODULE_DIR, file_name, NULL);

    module = nimfx_module_new (path);
    g_hash_table_insert (server->priv->modules, g_strdup (engine_id), module);
  }

  if (!g_type_module_use (G_TYPE_MODULE (module)))
  {
    g_warning ("The engine %s cannot be loaded from %s", engine_id, module->path);
    return NULL;
  }

  NimfxEngineClass *class = g_type_class_ref (module->type);

  g_type_module_unuse (G_TYPE_MODULE (module));

  return class;
}

static gboolean
load_language (NimfxServer *server,
               const gchar *engine_id)
{
  g_debug (G_STRLOC ": %s: %s", G_STRFUNC, engine_id);

  g_autofree gchar    *schema_id = g_strconcat (ENGINE_SCHEMA_PREFIX, engine_id, NULL);
  g_autoptr(GSettings) settings  = open_settings (schema_id);

  if (settings == NULL)
  {
    g_warning ("The engine %s has no settings schema", engine_id);
    return FALSE;
  }

  NimfxEngineClass *class = load_engine_class (server, engine_id);

  if (class == NULL)
    return FALSE;

  NimfxLanguage *language = g_new0 (NimfxLanguage, 1);

  language->id       = g_strdup (engine_id);
  language->name     = has_key (settings, "hidden-schema-name") ?
    g_settings_get_string (settings, "hidden-schema-name") : g_strdup (engine_id);
  language->class    = class;
  language->settings = g_steal_pointer (&settings);

  if (has_key (language->settings, "shortcuts-to-lang"))
  {
    read_keys (language->settings, "shortcuts-to-lang", &language->to_lang);
    g_signal_connect (language->settings, "changed::shortcuts-to-lang",
                      G_CALLBACK (on_shortcuts_changed), language);
  }

  if (has_key (language->settings, "shortcuts-to-sys"))
  {
    read_keys (language->settings, "shortcuts-to-sys", &language->to_sys);
    g_signal_connect (language->settings, "changed::shortcuts-to-sys",
                      G_CALLBACK (on_shortcuts_changed), language);
  }

  if (class->load)
    class->load (language->settings);

  g_ptr_array_add (server->priv->languages, language);
  g_ptr_array_sort (server->priv->languages, compare_languages);

  return TRUE;
}

/* A service can drop a context when the program receives its text. */
static GPtrArray *
ref_contexts (NimfxServer *server)
{
  GPtrArray *ics = g_ptr_array_new_with_free_func (g_object_unref);

  for (guint i = 0; i < server->priv->ics->len; i++)
    g_ptr_array_add (ics, g_object_ref (g_ptr_array_index (server->priv->ics, i)));

  return ics;
}

void
nimfx_server_unload_language (NimfxServer *server,
                              guint        index)
{
  /* Contexts must not find it any more when they look for another engine. */
  NimfxLanguage *language = g_ptr_array_steal_index (server->priv->languages, index);

  g_debug (G_STRLOC ": %s: %s", G_STRFUNC, language->id);

  g_autoptr(GPtrArray) ics = ref_contexts (server);

  for (guint i = 0; i < ics->len; i++)
    nimfx_service_ic_remove_engine (g_ptr_array_index (ics, i), language->id);

  g_signal_emit (server, nimfx_server_signals[ENGINE_UNLOADED], 0, language->id);
  language_free (language);
}

/* The user turned languages on or off. */
static void
on_active_engines_changed (GSettings   *settings,
                           const gchar *key,
                           NimfxServer *server)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_auto(GStrv) engine_ids = g_settings_get_strv (settings, key);

  for (gint i = 0; engine_ids[i]; i++)
    if (*engine_ids[i] && !find_language (server, engine_ids[i]) &&
        load_language (server, engine_ids[i]))
      g_signal_emit (server, nimfx_server_signals[ENGINE_LOADED], 0, engine_ids[i]);

  for (guint i = server->priv->languages->len; i > 0; i--)
  {
    NimfxLanguage *language = g_ptr_array_index (server->priv->languages, i - 1);

    if (g_strcmp0 (language->id, NIMFX_SYSTEM_KEYBOARD_ID) != 0 &&
        !g_strv_contains ((const gchar *const *) engine_ids, language->id))
      nimfx_server_unload_language (server, i - 1);
  }
}

static void
load_languages (NimfxServer *server)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GSettingsSchemaSource *source     = g_settings_schema_source_get_default ();
  g_auto(GStrv)          schema_ids = NULL;

  if (source)
    g_settings_schema_source_list_schemas (source, TRUE, &schema_ids, NULL);

  for (gint i = 0; schema_ids && schema_ids[i]; i++)
  {
    if (!g_str_has_prefix (schema_ids[i], ENGINE_SCHEMA_PREFIX))
      continue;

    g_autoptr(GSettings) settings = open_settings (schema_ids[i]);

    if (settings && (!has_key (settings, "active-engine") ||
                     g_settings_get_boolean (settings, "active-engine")))
      load_language (server, schema_ids[i] + strlen (ENGINE_SCHEMA_PREFIX));
  }

  g_auto(GStrv) engine_ids = nimfx_server_get_loaded_engine_ids (server);

  g_settings_set_strv (server->priv->settings, "hidden-active-engines",
                       (const gchar *const *) engine_ids);
}

/**
 * nimfx_server_get_loaded_engine_ids:
 * @server: a #NimfxServer
 *
 * Returns: (transfer full): a new %NULL-terminated array of engine ids, in the
 *   order of the names of the languages
 */
gchar **
nimfx_server_get_loaded_engine_ids (NimfxServer *server)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_val_if_fail (NIMFX_IS_SERVER (server), NULL);

  gchar **engine_ids = g_new0 (gchar *, server->priv->languages->len + 1);

  for (guint i = 0; i < server->priv->languages->len; i++)
  {
    NimfxLanguage *language = g_ptr_array_index (server->priv->languages, i);

    engine_ids[i] = g_strdup (language->id);
  }

  return engine_ids;
}

/* Returns a new engine for a context, or NULL if the language is not loaded. */
NimfxEngine *
nimfx_server_create_engine (NimfxServer    *server,
                            const gchar    *engine_id,
                            NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s: %s", G_STRFUNC, engine_id);

  NimfxLanguage *language = find_language (server, engine_id);

  return language ? g_object_new (G_TYPE_FROM_CLASS (language->class),
                                  "id", language->id, "context", ic, NULL) : NULL;
}

/* Returns the id of the engine that new contexts start with, or NULL if no
 * engine is loaded. */
const gchar *
nimfx_server_get_default_engine (NimfxServer *server)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autofree gchar *engine_id = g_settings_get_string (server->priv->engine_settings,
                                                       "default-engine");
  NimfxLanguage    *language  = find_language (server, engine_id);

  if (language == NULL)
  {
    g_settings_reset (server->priv->engine_settings, "default-engine");
    language = find_language (server, NIMFX_SYSTEM_KEYBOARD_ID);
  }

  return language ? language->id : NULL;
}

/* Hotkeys also work in a program where the user has not selected a language yet.
 * They select the one that the user used last. */
void
nimfx_server_remember_engine (NimfxServer *server,
                              const gchar *engine_id)
{
  if (g_strcmp0 (engine_id, NIMFX_SYSTEM_KEYBOARD_ID) == 0)
    return;

  g_autofree gchar *last_id = g_settings_get_string (server->priv->settings,
                                                     "hidden-last-language");

  if (g_strcmp0 (engine_id, last_id) != 0)
    g_settings_set_string (server->priv->settings, "hidden-last-language", engine_id);
}

/* Returns the engine for the language of the desktop, or NULL. */
static NimfxLanguage *
find_language_of_locale (NimfxServer *server)
{
  const gchar *const *names = g_get_language_names ();

  for (gint i = 0; names[i]; i++)
  {
    for (guint j = 0; j < server->priv->languages->len; j++)
    {
      NimfxLanguage *language = g_ptr_array_index (server->priv->languages, j);

      if (!has_key (language->settings, "hidden-languages"))
        continue;

      g_auto(GStrv) languages = g_settings_get_strv (language->settings, "hidden-languages");

      if (g_strv_contains ((const gchar *const *) languages, names[i]))
        return language;
    }
  }

  return NULL;
}

/* Hotkeys switch between the last two languages of a context. */
static const gchar *
get_last_engine (NimfxServer *server,
                 const gchar *current_id,
                 const gchar *previous_id)
{
  NimfxLanguage *language = find_language (server, previous_id);

  if (language && g_strcmp0 (language->id, current_id) != 0)
    return language->id;

  if (g_strcmp0 (current_id, NIMFX_SYSTEM_KEYBOARD_ID) != 0)
    return NIMFX_SYSTEM_KEYBOARD_ID;

  g_autofree gchar *last_id = g_settings_get_string (server->priv->settings,
                                                     "hidden-last-language");

  language = find_language (server, last_id);
  if (language == NULL)
    language = find_language_of_locale (server);

  for (guint i = 0; language == NULL && i < server->priv->languages->len; i++)
  {
    NimfxLanguage *candidate = g_ptr_array_index (server->priv->languages, i);

    if (g_strcmp0 (candidate->id, NIMFX_SYSTEM_KEYBOARD_ID) != 0)
      language = candidate;
  }

  return language ? language->id : NIMFX_SYSTEM_KEYBOARD_ID;
}

static const gchar *
get_next_engine (NimfxServer *server,
                 const gchar *current_id)
{
  GPtrArray *languages = server->priv->languages;

  for (guint i = 0; i < languages->len; i++)
  {
    NimfxLanguage *language = g_ptr_array_index (languages, i);
    NimfxLanguage *next     = g_ptr_array_index (languages, (i + 1) % languages->len);

    if (g_strcmp0 (language->id, current_id) == 0)
      return next->id;
  }

  return NIMFX_SYSTEM_KEYBOARD_ID;
}

static gboolean
matches (const NimfxEvent *event,
         NimfxKey        **keys)
{
  return keys && nimfx_event_matches (event, (const NimfxKey **) keys);
}

static const gchar *
match_language_shortcut (NimfxServer      *server,
                         const NimfxEvent *event,
                         const gchar      *current_id,
                         gboolean          password_mode)
{
  for (guint i = 0; i < server->priv->languages->len; i++)
  {
    NimfxLanguage *language   = g_ptr_array_index (server->priv->languages, i);
    gboolean       is_current = g_strcmp0 (language->id, current_id) == 0;

    if ((!is_current || password_mode) && matches (event, language->to_lang))
      return language->id;

    if (is_current && matches (event, language->to_sys))
      return NIMFX_SYSTEM_KEYBOARD_ID;
  }

  return NULL;
}

/* In password mode the system keyboard gets the keys, so even a shortcut to
 * the current language must match. */
const gchar *
nimfx_server_match_shortcut (NimfxServer      *server,
                             const NimfxEvent *event,
                             const gchar      *current_id,
                             const gchar      *previous_id,
                             gboolean          password_mode)
{
  const gchar *id = match_language_shortcut (server, event, current_id, password_mode);

  switch (nimfx_shortcut_action (event, id != NULL, server->priv->hotkeys, server->priv->next_hotkeys))
  {
    case NIMFX_SHORTCUT_LAST_TWO:
      return get_last_engine (server, current_id, previous_id);
    case NIMFX_SHORTCUT_NEXT:
      return get_next_engine (server, current_id);
    default:
      return id;
  }
}

/* The user sees another language now. engine_id is NULL if no program has the
 * focus. */
void
nimfx_server_engine_changed (NimfxServer *server,
                             const gchar *engine_id,
                             const gchar *icon_name)
{
  g_signal_emit (server, nimfx_server_signals[ENGINE_CHANGED], 0, engine_id, icon_name);
}

/**
 * nimfx_server_change_engine:
 * @server: a #NimfxServer
 * @engine_id: engine id
 * @method_id: (nullable): an input method of the engine, or %NULL to keep the
 *   current one
 *
 * Changes the language in the program that has the focus, or had it last.
 */
void
nimfx_server_change_engine (NimfxServer *server,
                            const gchar *engine_id,
                            const gchar *method_id)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVER (server));

  if (server->priv->last_focused_ic)
    nimfx_service_ic_change_engine (server->priv->last_focused_ic, engine_id, method_id);
}

static NimfxService *
load_service (const gchar *path)
{
  g_debug (G_STRLOC ": %s: %s", G_STRFUNC, path);

  NimfxModule *module = nimfx_module_new (path);

  if (!g_type_module_use (G_TYPE_MODULE (module)))
  {
    g_warning ("The service %s cannot be loaded", path);
    g_object_unref (module);
    return NULL;
  }

  NimfxService *service = g_object_new (module->type, NULL);

  g_type_module_unuse (G_TYPE_MODULE (module));

  return service;
}

static void
load_services (NimfxServer *server)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autoptr(GError) error = NULL;
  g_autoptr(GDir)   dir   = g_dir_open (NIMFX_SERVICE_MODULE_DIR, 0, &error);
  const gchar      *file_name;

  if (dir == NULL)
  {
    g_warning ("The services cannot be loaded: %s", error->message);
    return;
  }

  while ((file_name = g_dir_read_name (dir)))
  {
    if (!g_str_has_suffix (file_name, "." G_MODULE_SUFFIX))
      continue;

    g_autofree gchar *path    = g_build_filename (NIMFX_SERVICE_MODULE_DIR, file_name, NULL);
    NimfxService     *service = load_service (path);

    if (service)
      g_ptr_array_add (server->priv->services, service);
  }
}

/* Starts the services that show popups, or all others. Services that cannot work
 * in this session go away. */
static void
start_services (NimfxServer *server,
                gboolean     popups)
{
  for (guint i = server->priv->services->len; i > 0; i--)
  {
    NimfxService *service = g_ptr_array_index (server->priv->services, i - 1);

    if (NIMFX_IS_POPUP (service) != popups)
      continue;

    if (!nimfx_service_start (service))
      g_ptr_array_remove_index_fast (server->priv->services, i - 1);
    else if (popups)
      server->priv->popup = NIMFX_POPUP (service);
  }
}

/**
 * nimfx_server_start:
 * @server: a #NimfxServer
 *
 * Loads the services and engines, and starts the services.
 *
 * Returns: %FALSE if no service could be started
 */
gboolean
nimfx_server_start (NimfxServer *server)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_val_if_fail (NIMFX_IS_SERVER (server), FALSE);

  load_services (server);

  /* KWin offers input-method-v1 only on this socket. The popups initialize GTK,
   * which would take the socket before the Wayland service connects. */
  g_autofree gchar *wayland_socket = g_strdup (g_getenv ("WAYLAND_SOCKET"));

  g_unsetenv ("WAYLAND_SOCKET");
  start_services (server, TRUE);
  if (wayland_socket)
    g_setenv ("WAYLAND_SOCKET", wayland_socket, TRUE);

  load_languages (server);
  start_services (server, FALSE);

  g_signal_connect (server->priv->settings, "changed::hidden-active-engines",
                    G_CALLBACK (on_active_engines_changed), server);

  return server->priv->services->len > 0;
}

static void
on_hotkeys_changed (GSettings   *settings,
                    const gchar *key,
                    NimfxServer *server)
{
  g_debug (G_STRLOC ": %s: %s", G_STRFUNC, key);

  read_keys (settings, key,
             g_str_equal (key, "hotkeys") ? &server->priv->hotkeys : &server->priv->next_hotkeys);
}

static void
nimfx_server_init (NimfxServer *server)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  default_server = server;
  server->priv = nimfx_server_get_instance_private (server);
  server->priv->ics             = g_ptr_array_new ();
  server->priv->services        = g_ptr_array_new_with_free_func (g_object_unref);
  server->priv->languages       = g_ptr_array_new_with_free_func ((GDestroyNotify) language_free);
  server->priv->settings        = g_settings_new ("org.nimfx");
  server->priv->engine_settings = g_settings_new ("org.nimfx.engines");
  /* GLib keeps GTypeModule instances alive once dynamic types are registered
   * and emits a critical if g_object_unref() disposes them. */
  server->priv->modules = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  read_keys (server->priv->settings, "hotkeys", &server->priv->hotkeys);
  read_keys (server->priv->settings, "hotkeys-next", &server->priv->next_hotkeys);
  g_signal_connect (server->priv->settings, "changed::hotkeys",
                    G_CALLBACK (on_hotkeys_changed), server);
  g_signal_connect (server->priv->settings, "changed::hotkeys-next",
                    G_CALLBACK (on_hotkeys_changed), server);
}

/* The programs keep the texts that are being composed. */
static void
reset_contexts (NimfxServer *server)
{
  g_autoptr(GPtrArray) ics = ref_contexts (server);

  for (guint i = 0; i < ics->len; i++)
    nimfx_service_ic_reset (g_ptr_array_index (ics, i));
}

static void
nimfx_server_dispose (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxServer *server = NIMFX_SERVER (object);

  g_signal_handlers_disconnect_by_data (server->priv->settings, server);
  reset_contexts (server);

  /* The contexts go away with their services. They still use the popup and the
   * engines then. */
  for (guint i = 0; i < server->priv->services->len; i++)
    if (!NIMFX_IS_POPUP (g_ptr_array_index (server->priv->services, i)))
      nimfx_service_stop (g_ptr_array_index (server->priv->services, i));

  if (server->priv->popup)
    nimfx_service_stop (NIMFX_SERVICE (server->priv->popup));
  server->priv->popup = NULL;

  g_ptr_array_set_size (server->priv->services, 0);
  g_ptr_array_set_size (server->priv->languages, 0);
  g_clear_weak_pointer (&server->priv->last_focused_ic);

  if (default_server == server)
    default_server = NULL;

  G_OBJECT_CLASS (nimfx_server_parent_class)->dispose (object);
}

static void
nimfx_server_finalize (GObject *object)
{
  NimfxServer *server = NIMFX_SERVER (object);

  g_ptr_array_unref  (server->priv->services);
  g_ptr_array_unref  (server->priv->languages);
  g_ptr_array_unref  (server->priv->ics);
  g_hash_table_unref (server->priv->modules);
  g_object_unref     (server->priv->settings);
  g_object_unref     (server->priv->engine_settings);
  nimfx_key_freev    (server->priv->hotkeys);
  nimfx_key_freev    (server->priv->next_hotkeys);

  G_OBJECT_CLASS (nimfx_server_parent_class)->finalize (object);
}

static void
nimfx_server_class_init (NimfxServerClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  G_OBJECT_CLASS (class)->dispose  = nimfx_server_dispose;
  G_OBJECT_CLASS (class)->finalize = nimfx_server_finalize;

  /**
   * NimfxServer::engine-changed:
   * @server: a #NimfxServer
   * @engine_id: (nullable): engine id, or %NULL if no program has the focus
   * @icon_name: icon name
   *
   * The language that the user types with is another one, or it has another icon.
   */
  nimfx_server_signals[ENGINE_CHANGED] =
    g_signal_new ("engine-changed", G_TYPE_FROM_CLASS (class), G_SIGNAL_RUN_LAST,
                  0, NULL, NULL, NULL,
                  G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
  /**
   * NimfxServer::engine-loaded:
   * @server: a #NimfxServer
   * @engine_id: engine id
   *
   * The user turned a language on.
   */
  nimfx_server_signals[ENGINE_LOADED] =
    g_signal_new ("engine-loaded", G_TYPE_FROM_CLASS (class), G_SIGNAL_RUN_LAST,
                  0, NULL, NULL, NULL,
                  G_TYPE_NONE, 1, G_TYPE_STRING);
  /**
   * NimfxServer::engine-unloaded:
   * @server: a #NimfxServer
   * @engine_id: engine id
   *
   * The user turned a language off.
   */
  nimfx_server_signals[ENGINE_UNLOADED] =
    g_signal_new ("engine-unloaded", G_TYPE_FROM_CLASS (class), G_SIGNAL_RUN_LAST,
                  0, NULL, NULL, NULL,
                  G_TYPE_NONE, 1, G_TYPE_STRING);
}

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#include "config.h"
#include "nimfx-doctor-helpers.h"
#include "nimfx-engine-settings-private.h"
#include "nimfx-shortcuts-private.h"
#include "nimfx-utils.h"
#include <glib/gi18n.h>

typedef enum
{
  GLOBAL,
  TO_LANGUAGE,
  TO_SYSTEM,
  HANJA
} Binding;

typedef struct
{
  NimfxKey             key;
  GSList              *to_lang;
  GSList              *to_sys;
  NimfxSettingsEngine *hanja;
} Shortcut;

static void
shortcut_clear (Shortcut *shortcut)
{
  g_slist_free (shortcut->to_lang);
  g_slist_free (shortcut->to_sys);
}

static Shortcut *
find_shortcut (GArray         *shortcuts,
               const NimfxKey *key)
{
  guint state = nimfx_shortcut_modifiers (key->state);

  for (guint i = 0; i < shortcuts->len; i++)
  {
    Shortcut *entry = &g_array_index (shortcuts, Shortcut, i);

    if (entry->key.keyval == key->keyval && entry->key.state == state)
      return entry;
  }

  Shortcut entry = { .key = { state, key->keyval } };
  g_array_append_val (shortcuts, entry);
  return &g_array_index (shortcuts, Shortcut, shortcuts->len - 1);
}

static NimfxKey **
read_keys (GSettings   *settings,
           const gchar *name)
{
  g_autoptr(GSettingsSchema) schema = NULL;

  g_object_get (settings, "settings-schema", &schema, NULL);
  if (!g_settings_schema_has_key (schema, name))
    return NULL;

  g_auto(GStrv) values = g_settings_get_strv (settings, name);
  return nimfx_key_newv ((const gchar **) values);
}

static void
collect_keys (GArray              *shortcuts,
              NimfxKey           **keys,
              NimfxSettingsEngine *engine,
              Binding              binding)
{
  for (guint i = 0; keys && keys[i]; i++)
  {
    if (keys[i]->keyval == 0)
      continue;

    Shortcut *entry = find_shortcut (shortcuts, keys[i]);

    if (binding == HANJA)
    {
      /* libhangul ignores Shift itself before checking its Hanja keys. */
      if (keys[i]->keyval != NIMFX_KEY_Shift_L && keys[i]->keyval != NIMFX_KEY_Shift_R)
        entry->hanja = engine;
    }
    else if (binding != GLOBAL)
    {
      GSList **list = binding == TO_SYSTEM ? &entry->to_sys : &entry->to_lang;
      if (!g_slist_find (*list, engine))
        *list = g_slist_append (*list, engine);
    }
  }
}

/* A toggle has two destinations, but only one applies in each language. */
static gboolean
has_competing_languages (const Shortcut      *shortcut,
                         GPtrArray           *engines,
                         NimfxSettingsEngine *system)
{
  for (guint i = 0; i < engines->len; i++)
  {
    NimfxSettingsEngine *current = engines->pdata[i];
    NimfxSettingsEngine *target = g_slist_find (shortcut->to_sys, current) ? system : NULL;

    for (GSList *it = shortcut->to_lang; it; it = it->next)
    {
      if (it->data == current)
        continue;

      if (target && target != it->data)
        return TRUE;
      target = it->data;
    }
  }

  return FALSE;
}

/* A shortcut to Korean no longer applies once Korean is selected. */
static NimfxShortcut
action_before_hanja (const Shortcut   *shortcut,
                     const NimfxEvent *event,
                     NimfxKey        **last_two,
                     NimfxKey        **next)
{
  if (!shortcut->hanja)
    return NIMFX_SHORTCUT_NONE;

  gboolean switches = g_slist_find (shortcut->to_sys, shortcut->hanja) != NULL;
  for (GSList *it = shortcut->to_lang; it; it = it->next)
    if (it->data != shortcut->hanja)
      switches = TRUE;

  return nimfx_shortcut_action (event, switches, last_two, next);
}

/* The command also runs in a text console, without GTK. */
static gchar *
key_label (const NimfxKey *key)
{
  static const struct { guint mask; const gchar *name; } modifiers[] = {
    { NIMFX_SHIFT_MASK, "Shift+" }, { NIMFX_CONTROL_MASK, "Ctrl+" },
    { NIMFX_MOD1_MASK, "Alt+" },    { NIMFX_MOD3_MASK, "Mod3+" },
    { NIMFX_MOD4_MASK, "Super+" },  { NIMFX_MOD5_MASK, "Mod5+" }
  };
  GString *text = g_string_new (NULL);

  for (guint i = 0; i < G_N_ELEMENTS (modifiers); i++)
    if (key->state & modifiers[i].mask)
      g_string_append (text, modifiers[i].name);

  const gchar *name;
  switch (key->keyval)
  {
    case NIMFX_KEY_space:           name = _("Space"); break;
    case NIMFX_KEY_Hangul:          name = _("Hangul"); break;
    case NIMFX_KEY_Hangul_Hanja:    name = _("Hanja"); break;
    case NIMFX_KEY_Zenkaku_Hankaku: name = "半角/全角"; break;
    case NIMFX_KEY_Shift_L:         name = _("Left Shift"); break;
    case NIMFX_KEY_Shift_R:         name = _("Right Shift"); break;
    case NIMFX_KEY_Caps_Lock:       name = "Caps Lock"; break;
    default:                       name = nimfx_keyval_to_keysym_name (key->keyval); break;
  }
  if (key->state && key->keyval >= 'a' && key->keyval <= 'z')
    g_string_append_c (text, g_ascii_toupper (key->keyval));
  else
    g_string_append (text, name);
  return g_string_free (text, FALSE);
}

static void
append_conflict (GString             *text,
                 const Shortcut      *shortcut,
                 NimfxKey           **last_two,
                 NimfxKey           **next,
                 GPtrArray           *engines,
                 NimfxSettingsEngine *system)
{
  NimfxEvent event = { .key = { NIMFX_EVENT_KEY_PRESS, shortcut->key.state, shortcut->key.keyval, 0 } };
  gboolean last_matches = last_two && nimfx_event_matches (&event, (const NimfxKey **) last_two);
  gboolean next_matches = next && nimfx_event_matches (&event, (const NimfxKey **) next);
  gboolean languages = shortcut->to_lang || shortcut->to_sys;
  NimfxShortcut before_hanja = action_before_hanja (shortcut, &event, last_two, next);

  gboolean global_conflict = (last_matches && next_matches) ||
                             (languages && (last_matches || next_matches));

  if (!global_conflict && before_hanja == NIMFX_SHORTCUT_NONE &&
      !has_competing_languages (shortcut, engines, system))
    return;

  g_autofree gchar *label = key_label (&shortcut->key);
  NimfxShortcut priority = nimfx_shortcut_action (&event, languages, last_two, next);

  g_string_append (text, label);
  if (last_matches)
    g_string_append_printf (text, " · %s", priority == NIMFX_SHORTCUT_LAST_TWO ?
                            _("Last two languages (priority)") : _("Last two languages"));
  if (next_matches)
    g_string_append_printf (text, " · %s", priority == NIMFX_SHORTCUT_NEXT ?
                            _("Next language (priority)") : _("Next language"));

  for (guint i = 0; i < engines->len; i++)
  {
    NimfxSettingsEngine *engine = engines->pdata[i];
    gboolean enter = g_slist_find (shortcut->to_lang, engine) != NULL;
    gboolean leave = g_slist_find (shortcut->to_sys, engine) != NULL;

    if (enter || leave)
    {
      g_string_append_printf (text, " · %s", engine->name);
      if (leave)
        g_string_append_printf (text, " %s %s", enter ? "↔" : "→", _("System"));
    }
  }
  if (priority == NIMFX_SHORTCUT_LANGUAGE &&
      (global_conflict || before_hanja == NIMFX_SHORTCUT_LANGUAGE))
    g_string_append_printf (text, " (%s)", _("Language shortcut takes priority"));
  if (before_hanja != NIMFX_SHORTCUT_NONE)
  {
    g_string_append_printf (text, " · %s", _("Hanja conversion"));
    if (before_hanja != priority)
      g_string_append_printf (text, " (%s)", before_hanja == NIMFX_SHORTCUT_LAST_TWO ?
                              _("Last two languages take priority in Korean") :
                              _("Next language takes priority in Korean"));
  }
  g_string_append_c (text, '\n');
}

gchar *
nimfx_doctor_shortcut_conflicts (GSettings *general)
{
  g_autoptr(GPtrArray) installed = nimfx_settings_list_engines ();
  g_autoptr(GPtrArray) engines = g_ptr_array_new ();
  g_autoptr(GArray) shortcuts = g_array_new (FALSE, FALSE, sizeof (Shortcut));
  NimfxSettingsEngine fallback = { 0 };
  NimfxSettingsEngine *system = &fallback;
  NimfxKey **last_two = read_keys (general, "hotkeys");
  NimfxKey **next = read_keys (general, "hotkeys-next");
  GString *text = g_string_new (NULL);

  g_array_set_clear_func (shortcuts, (GDestroyNotify) shortcut_clear);
  collect_keys (shortcuts, last_two, NULL, GLOBAL);
  collect_keys (shortcuts, next, NULL, GLOBAL);
  for (guint i = 0; i < installed->len; i++)
  {
    NimfxSettingsEngine *engine = installed->pdata[i];

    if (!nimfx_settings_engine_is_active (engine))
      continue;

    g_ptr_array_add (engines, engine);
    if (g_str_equal (engine->id, "nimfx-system-keyboard"))
      system = engine;
  }

  /* A shortcut to the system keyboard applies only from another language. */
  for (guint i = 0; i < engines->len; i++)
  {
    NimfxSettingsEngine *engine = engines->pdata[i];

    if (engine == system && engines->len == 1)
      continue;

    NimfxKey **enter = read_keys (engine->settings, "shortcuts-to-lang");
    NimfxKey **leave = read_keys (engine->settings, "shortcuts-to-sys");
    NimfxKey **hanja = read_keys (engine->settings, "hanja-keys");
    collect_keys (shortcuts, enter, engine, TO_LANGUAGE);
    collect_keys (shortcuts, leave, engine, TO_SYSTEM);
    collect_keys (shortcuts, hanja, engine, HANJA);
    nimfx_key_freev (enter);
    nimfx_key_freev (leave);
    nimfx_key_freev (hanja);
  }

  if (system == &fallback)
    g_ptr_array_add (engines, system);

  for (guint i = 0; i < shortcuts->len; i++)
    append_conflict (text, &g_array_index (shortcuts, Shortcut, i), last_two, next, engines, system);
  nimfx_key_freev (last_two);
  nimfx_key_freev (next);

  if (text->len == 0)
    return g_string_free (text, TRUE);

  g_string_append (text, _("To change a shortcut, open Keyboard in Nimfx Settings."));
  return g_string_free (text, FALSE);
}

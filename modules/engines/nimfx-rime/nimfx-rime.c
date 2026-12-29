/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-rime.c
 * This file is part of Nimfx.
 *
 * Copyright (C) 2016-2020 Hodong Kim <cogniti@gmail.com>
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

#include <glib/gi18n.h>
#include <nimfx-modules.h>
#include <string.h>
/* rime_api.h has its own Bool. */
#undef Bool
#include <rime_api.h>

#define NIMFX_TYPE_RIME             (nimfx_rime_get_type ())
#define NIMFX_RIME(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_RIME, NimfxRime))
#define NIMFX_RIME_CLASS(klass)     (G_TYPE_CHECK_CLASS_CAST ((klass), NIMFX_TYPE_RIME, NimfxRimeClass))
#define NIMFX_IS_RIME(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_RIME))
#define NIMFX_IS_RIME_CLASS(klass)  (G_TYPE_CHECK_CLASS_TYPE ((klass), NIMFX_TYPE_RIME))
#define NIMFX_RIME_GET_CLASS(obj)   (G_TYPE_INSTANCE_GET_CLASS ((obj), NIMFX_TYPE_RIME, NimfxRimeClass))

#define SHARED_DATA_DIR   "/usr/share/rime-data"
#define SIMPLIFICATION    "simplification" /* The key and the option of Rime */
#define DEFAULT_PAGE_SIZE 5

typedef struct _NimfxRime      NimfxRime;
typedef struct _NimfxRimeClass NimfxRimeClass;

struct _NimfxRime
{
  NimfxEngine   parent_instance;
  RimeSessionId session_id; /* 0 until the first key */
  gboolean      is_composing;
};

struct _NimfxRimeClass
{
  /*< private >*/
  NimfxEngineClass parent_class;
};

/* What the engines of all contexts share */
static struct
{
  RimeApi   *api;
  GSettings *settings;
  GPtrArray *engines;
  gboolean   is_simplified;
  gboolean   is_wayland;

  /* The user can change the option also in the menu of Rime. */
  GMutex     mutex;
  GSource   *notification; /* Protected by the mutex, like the next one */
  gboolean   new_is_simplified;
} shared;

G_DEFINE_DYNAMIC_TYPE (NimfxRime, nimfx_rime, NIMFX_TYPE_ENGINE);

/* Returns FALSE while Rime prepares its dictionaries, which takes a while after
 * the installation. */
static gboolean
ensure_session (NimfxRime *rime)
{
  if (rime->session_id && shared.api->find_session (rime->session_id))
    return TRUE;

  rime->session_id = shared.api->create_session ();

  if (rime->session_id == 0)
    return FALSE;

  shared.api->set_option (rime->session_id, SIMPLIFICATION, shared.is_simplified);

  return TRUE;
}

static gint
count_characters (const gchar *text,
                  gint         n_bytes)
{
  return g_utf8_strlen (text, CLAMP (n_bytes, 0, (gint) strlen (text)));
}

static void
update_candidates (NimfxEngine    *engine,
                   const RimeMenu *menu)
{
  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);

  nimfx_candidates_clear (candidates);

  for (gint i = 0; i < menu->num_candidates; i++)
    nimfx_candidates_append (candidates, menu->candidates[i].text, menu->candidates[i].comment);

  /* Rime tells only whether there is another page. */
  if (menu->num_candidates > 0)
    nimfx_candidates_set_page (candidates, menu->page_no + 1,
                               menu->page_no + (menu->is_last_page ? 1 : 2),
                               menu->page_size > 0 ? menu->page_size : DEFAULT_PAGE_SIZE);
  nimfx_candidates_select (candidates, menu->highlighted_candidate_index);
}

/* Shows the user what Rime has done with a key. */
static void
update (NimfxRime *rime)
{
  NimfxEngine *engine = NIMFX_ENGINE (rime);
  RIME_STRUCT (RimeCommit, commit);
  RIME_STRUCT (RimeContext, context);

  if (shared.api->get_commit (rime->session_id, &commit))
  {
    if (commit.text)
      nimfx_engine_commit (engine, commit.text);
    shared.api->free_commit (&commit);
  }

  if (shared.api->get_context (rime->session_id, &context))
  {
    /* The preedit is the text that Rime would commit, and the auxiliary text is
     * what the user has typed for it. Fall back to the typed text when Rime
     * has no preview (for example reverse lookup or switcher menus). */
    gboolean     has_text   = context.composition.length > 0;
    const gchar *preview    = has_text ? context.commit_text_preview : NULL;
    const gchar *typed      = has_text ? context.composition.preedit : NULL;
    gint         typed_pos  = typed ? count_characters (typed, context.composition.cursor_pos) : 0;

    if (preview != NULL)
      nimfx_engine_set_preedit (engine, preview, NULL, g_utf8_strlen (preview, -1));
    else if (typed != NULL)
      nimfx_engine_set_preedit (engine, typed, NULL, typed_pos);
    else
      nimfx_engine_set_preedit (engine, "", NULL, 0);

    nimfx_engine_set_auxiliary_text (engine, typed, typed_pos);
    update_candidates (engine, &context.menu);
    rime->is_composing = has_text || context.menu.num_candidates > 0;
  }
  else
  {
    rime->is_composing = FALSE;
    nimfx_engine_set_preedit (engine, "", NULL, 0);
    nimfx_engine_set_auxiliary_text (engine, NULL, 0);
    nimfx_candidates_clear (nimfx_engine_get_candidates (engine));
  }

  shared.api->free_context (&context);
}

/* Drops what the user has typed, because Rime has not made a text of it yet. */
static void
nimfx_rime_reset (NimfxEngine *engine)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxRime *rime = NIMFX_RIME (engine);

  if (!rime->is_composing)
    return;

  /* Escape also closes the menu of Rime. */
  shared.api->process_key (rime->session_id, NIMFX_KEY_Escape, 0);
  shared.api->clear_composition (rime->session_id);
  update (rime);
}

static int
translate_modifiers (const NimfxEvent *event)
{
  guint32 state = event->key.state;
  guint32 mask  = state & (NIMFX_SHIFT_MASK   | NIMFX_LOCK_MASK |
                           NIMFX_CONTROL_MASK | NIMFX_MOD1_MASK |
                           NIMFX_SUPER_MASK);

  if (state & (NIMFX_MOD4_MASK | NIMFX_HYPER_MASK))
    mask |= NIMFX_SUPER_MASK;
  if (state & NIMFX_META_MASK)
    mask |= NIMFX_MOD1_MASK;
  if (event->key.type == NIMFX_EVENT_KEY_RELEASE)
    mask |= NIMFX_RELEASE_MASK;

  return (int) mask;
}

static gboolean
is_modifier_or_media_key (guint32 keyval)
{
  switch (keyval)
  {
    case NIMFX_KEY_Shift_L:
    case NIMFX_KEY_Shift_R:
    case NIMFX_KEY_Control_L:
    case NIMFX_KEY_Control_R:
    case NIMFX_KEY_Caps_Lock:
    case NIMFX_KEY_Shift_Lock:
    case NIMFX_KEY_Meta_L:
    case NIMFX_KEY_Meta_R:
    case NIMFX_KEY_Alt_L:
    case NIMFX_KEY_Alt_R:
    case NIMFX_KEY_Super_L:
    case NIMFX_KEY_Super_R:
    case NIMFX_KEY_ISO_Level3_Shift:
    case NIMFX_KEY_Scroll_Lock:
    case NIMFX_KEY_Print:
    case 0xff7f: /* Num_Lock */
    case 0xffed: /* Hyper_L */
    case 0xffee: /* Hyper_R */
      return TRUE;
    default:
      return keyval >= 0x10080000 && keyval <= 0x1008ffff;
  }
}

static NimfxEventResult
nimfx_rime_filter_event (NimfxEngine      *engine,
                         const NimfxEvent *event)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxRime *rime = NIMFX_RIME (engine);

  if (event->key.type == NIMFX_EVENT_KEY_RELEASE)
  {
    if (rime->session_id == 0 || !shared.api->find_session (rime->session_id))
      return NIMFX_EVENT_NOT_HANDLED;

    gboolean handled = shared.api->process_key (rime->session_id, event->key.keyval,
                                                translate_modifiers (event));
    if (handled || rime->is_composing)
      update (rime);
    return handled ? NIMFX_EVENT_HANDLED : NIMFX_EVENT_NOT_HANDLED;
  }

  gboolean was_composing = rime->is_composing;
  gboolean is_shortcut   = (event->key.state & (NIMFX_CONTROL_MASK | NIMFX_MOD1_MASK |
                                                NIMFX_MOD4_MASK    | NIMFX_SUPER_MASK |
                                                NIMFX_HYPER_MASK   | NIMFX_META_MASK)) != 0;

  /* librime < 1.8 does not ignore Super/Mod4 in Speller::ProcessKeyEvent. */
  if (event->key.state & (NIMFX_MOD4_MASK | NIMFX_SUPER_MASK | NIMFX_HYPER_MASK))
    return NIMFX_EVENT_NOT_HANDLED;

  if (!ensure_session (rime))
  {
    g_debug ("Rime is not ready yet");
    return NIMFX_EVENT_NOT_HANDLED;
  }

  gboolean handled = shared.api->process_key (rime->session_id, event->key.keyval,
                                              translate_modifiers (event));

  update (rime);

  /* Not every schema binds Escape. Fall back to reset only when Rime ignored
   * Escape while a composition was active (so closing F4 switcher keeps text). */
  if (!handled && was_composing && !is_shortcut && event->key.keyval == NIMFX_KEY_Escape)
  {
    nimfx_rime_reset (engine);
    handled = TRUE;
  }

  /* Programs on Wayland would let a key such as Left change their text while the
   * composition is still there. Never swallow bare modifiers or media keys. */
  if (shared.is_wayland && (was_composing || rime->is_composing) &&
      !is_modifier_or_media_key (event->key.keyval))
    handled |= !is_shortcut;

  return handled ? NIMFX_EVENT_HANDLED : NIMFX_EVENT_NOT_HANDLED;
}

static void
nimfx_rime_select_candidate (NimfxEngine *engine,
                             guint        index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxRime       *rime       = NIMFX_RIME (engine);
  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);

  if (index >= nimfx_candidates_get_length (candidates))
    return;

  if (RIME_API_AVAILABLE (shared.api, select_candidate_on_current_page))
    shared.api->select_candidate_on_current_page (rime->session_id, index);
  else if (RIME_API_AVAILABLE (shared.api, select_candidate))
    shared.api->select_candidate (rime->session_id,
                                  nimfx_candidates_get_page_size (candidates) *
                                  (nimfx_candidates_get_page (candidates) - 1) + index);

  update (rime);
}

static void
nimfx_rime_go_to_page (NimfxEngine *engine,
                       guint        page)
{
  g_debug (G_STRLOC ": %s: %u", G_STRFUNC, page);

  NimfxRime       *rime       = NIMFX_RIME (engine);
  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);
  guint            current    = nimfx_candidates_get_page (candidates);

  if (nimfx_candidates_get_length (candidates) == 0)
    return;

  page = CLAMP (page, 1, nimfx_candidates_get_n_pages (candidates));

  while (page != current)
  {
    guint previous = current;

#ifdef HAVE_RIME_CHANGE_PAGE
    if (RIME_API_AVAILABLE (shared.api, change_page))
      shared.api->change_page (rime->session_id, page < current);
    else
#endif
      shared.api->process_key (rime->session_id,
                               page > current ? NIMFX_KEY_Page_Down : NIMFX_KEY_Page_Up, 0);
    update (rime);
    current = nimfx_candidates_get_page (candidates);

    if (nimfx_candidates_get_length (candidates) == 0 ||
        current == previous || current == 0)
      break;
  }
}

static const gchar *
nimfx_rime_get_icon_name (G_GNUC_UNUSED NimfxEngine *engine)
{
  return shared.is_simplified ? "nimfx-rime-simplified" : "nimfx-rime-traditional";
}

static void
on_simplification_changed (GSettings                 *settings,
                           G_GNUC_UNUSED const gchar *key,
                           G_GNUC_UNUSED gpointer     user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  shared.is_simplified = g_settings_get_boolean (settings, SIMPLIFICATION);

  for (guint i = 0; i < shared.engines->len; i++)
  {
    NimfxRime *rime = g_ptr_array_index (shared.engines, i);

    /* Rime also notifies about an option that stays the same. */
    if (rime->session_id && !shared.api->get_option (rime->session_id, SIMPLIFICATION) !=
                            !shared.is_simplified)
      shared.api->set_option (rime->session_id, SIMPLIFICATION, shared.is_simplified);

    nimfx_engine_status_changed (NIMFX_ENGINE (rime));
  }
}

static gboolean
apply_notification (G_GNUC_UNUSED gpointer user_data)
{
  g_mutex_lock (&shared.mutex);
  gboolean is_simplified = shared.new_is_simplified;
  g_clear_pointer (&shared.notification, g_source_unref);
  g_mutex_unlock (&shared.mutex);

  if (is_simplified != shared.is_simplified)
    g_settings_set_boolean (shared.settings, SIMPLIFICATION, is_simplified);

  return G_SOURCE_REMOVE;
}

/* Rime calls this in any of its threads and holds a lock meanwhile, so this must
 * not call Rime. A new session first has the defaults of its schema. We set our
 * option right after that, and only the last value counts here. */
static void
on_notification (G_GNUC_UNUSED void         *user_data,
                 G_GNUC_UNUSED RimeSessionId session_id,
                 const char                 *type,
                 const char                 *value)
{
  g_debug (G_STRLOC ": %s: %s: %s", G_STRFUNC, type, value);

  if (g_strcmp0 (type, "option") == 0 && (g_strcmp0 (value, SIMPLIFICATION) == 0 ||
                                          g_strcmp0 (value, "!" SIMPLIFICATION) == 0))
  {
    g_mutex_lock (&shared.mutex);
    shared.new_is_simplified = value[0] != '!';

    if (shared.notification == NULL)
    {
      shared.notification = g_idle_source_new ();
      g_source_set_priority (shared.notification, G_PRIORITY_DEFAULT);
      g_source_set_callback (shared.notification, apply_notification, NULL, NULL);
      g_source_attach (shared.notification, NULL);
    }

    g_mutex_unlock (&shared.mutex);
  }
  else if (g_strcmp0 (type, "deploy") == 0)
  {
    if (g_strcmp0 (value, "start") == 0)
      g_message ("Rime prepares its dictionaries");
    else if (g_strcmp0 (value, "success") == 0)
      g_message ("Rime is ready");
    /* The others work. Debian can have fewer schemas than its default.yaml lists. */
    else if (g_strcmp0 (value, "failure") == 0)
      g_warning ("Rime could not prepare all of its dictionaries. See rime.nimfx.WARNING in %s",
                 g_get_tmp_dir ());
  }
}

static gboolean
env_nonempty (const gchar *name)
{
  const gchar *value = g_getenv (name);

  return value != NULL && *value != '\0';
}

static gboolean
is_wayland_environment (void)
{
  return g_strcmp0 (g_getenv ("XDG_SESSION_TYPE"), "wayland") == 0 ||
         env_nonempty ("WAYLAND_DISPLAY") ||
         env_nonempty ("NIMFX_WAYLAND_SOCKET") ||
         env_nonempty ("WAYLAND_SOCKET");
}

static void
init_rime_traits (RimeTraits  *traits,
                  const gchar *user_data_dir)
{
  traits->shared_data_dir        = SHARED_DATA_DIR;
  traits->user_data_dir          = user_data_dir;
  traits->distribution_name      = _("Rime");
  traits->distribution_code_name = "nimfx-rime";
  traits->distribution_version   = RIME_API_AVAILABLE (shared.api, get_version) ?
    shared.api->get_version () : "unknown";
  traits->app_name               = "rime.nimfx";
}

static void
nimfx_rime_load (GSettings *settings)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  static gboolean   has_setup     = FALSE;
  g_autofree gchar *user_data_dir = g_build_filename (g_get_user_config_dir (),
                                                      "nimfx", "rime", NULL);

  shared.api           = rime_get_api ();
  shared.settings      = g_object_ref (settings);
  shared.engines       = g_ptr_array_new ();
  shared.is_simplified = g_settings_get_boolean (settings, SIMPLIFICATION);
  shared.is_wayland    = is_wayland_environment ();
  g_signal_connect (settings, "changed::" SIMPLIFICATION,
                    G_CALLBACK (on_simplification_changed), NULL);

  g_mkdir_with_parents (user_data_dir, 0700);

  RIME_STRUCT (RimeTraits, traits);
  init_rime_traits (&traits, user_data_dir);

  /* Before 1.13, librime aborts when a process calls setup () twice. */
  if (!has_setup && RIME_API_AVAILABLE (shared.api, setup))
    shared.api->setup (&traits);
  has_setup = TRUE;

  shared.api->set_notification_handler (on_notification, NULL);
  shared.api->initialize (&traits);
  shared.api->start_maintenance (False);
}

static void
nimfx_rime_unload (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (RIME_API_AVAILABLE (shared.api, join_maintenance_thread))
    shared.api->join_maintenance_thread ();
  shared.api->set_notification_handler (NULL, NULL);
  shared.api->finalize ();

  /* No thread of Rime is left. */
  if (shared.notification)
    g_source_destroy (shared.notification);
  g_clear_pointer (&shared.notification, g_source_unref);

  g_signal_handlers_disconnect_by_func (shared.settings, on_simplification_changed, NULL);
  g_clear_object (&shared.settings);
  g_clear_pointer (&shared.engines, g_ptr_array_unref);
}

static void
nimfx_rime_init (NimfxRime *rime)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_ptr_array_add (shared.engines, rime);
}

static void
nimfx_rime_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxRime *rime = NIMFX_RIME (object);

  if (rime->session_id)
    shared.api->destroy_session (rime->session_id);

  g_ptr_array_remove (shared.engines, rime);

  G_OBJECT_CLASS (nimfx_rime_parent_class)->finalize (object);
}

static void
nimfx_rime_class_init (NimfxRimeClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GObjectClass     *object_class = G_OBJECT_CLASS (class);
  NimfxEngineClass *engine_class = NIMFX_ENGINE_CLASS (class);

  engine_class->load             = nimfx_rime_load;
  engine_class->unload           = nimfx_rime_unload;
  engine_class->filter_event     = nimfx_rime_filter_event;
  engine_class->reset            = nimfx_rime_reset;
  engine_class->select_candidate = nimfx_rime_select_candidate;
  engine_class->go_to_page       = nimfx_rime_go_to_page;
  engine_class->get_icon_name    = nimfx_rime_get_icon_name;

  object_class->finalize = nimfx_rime_finalize;
}

static void
nimfx_rime_class_finalize (G_GNUC_UNUSED NimfxRimeClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

void
module_register_type (GTypeModule *type_module)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_rime_register_type (type_module);
}

GType
module_get_type (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return nimfx_rime_get_type ();
}

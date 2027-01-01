/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#include "config.h"
#include "nimfx-profile-private.h"
#include "../nimfx-engine-keys.h"
#include <hangul.h>
#include <nimfx-modules.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define NIMFX_TYPE_LIBHANGUL             (nimfx_libhangul_get_type ())
#define NIMFX_LIBHANGUL(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_LIBHANGUL, NimfxLibhangul))
#define NIMFX_LIBHANGUL_CLASS(klass)     (G_TYPE_CHECK_CLASS_CAST ((klass), NIMFX_TYPE_LIBHANGUL, NimfxLibhangulClass))
#define NIMFX_IS_LIBHANGUL(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_LIBHANGUL))
#define NIMFX_IS_LIBHANGUL_CLASS(klass)  (G_TYPE_CHECK_CLASS_TYPE ((klass), NIMFX_TYPE_LIBHANGUL))
#define NIMFX_LIBHANGUL_GET_CLASS(obj)   (G_TYPE_INSTANCE_GET_CLASS ((obj), NIMFX_TYPE_LIBHANGUL, NimfxLibhangulClass))

#define PAGE_SIZE 10

/* A key with one of these belongs to a shortcut of the program or the desktop. */
#define SHORTCUT_MASK (NIMFX_CONTROL_MASK | NIMFX_MOD1_MASK | NIMFX_MOD4_MASK | \
                       NIMFX_SUPER_MASK | NIMFX_HYPER_MASK | NIMFX_META_MASK)

typedef struct _NimfxLibhangul      NimfxLibhangul;
typedef struct _NimfxLibhangulClass NimfxLibhangulClass;

struct _NimfxLibhangul
{
  NimfxEngine parent_instance;

  HangulInputContext *context;
  guint               settings_version;
  gchar              *last_method;
  /* Chinese characters or symbols for the text that is being composed */
  HanjaList          *hanja_list;
  gint                current_page;
  gint                n_pages;
};

struct _NimfxLibhangulClass
{
  /*< private >*/
  NimfxEngineClass parent_class;
};

/* What the engines of all contexts share */
static struct
{
  GSettings  *settings;
  /* Goes up with each change. An engine takes over the new settings when it gets
   * the next key. */
  guint       version;
  gchar      *method;
  gboolean    auto_reordering;
  gboolean    double_consonant_rule;
  NimfxKey  **hanja_keys;
  HanjaTable *hanja_table;
  HanjaTable *symbol_table;
} shared;

G_DEFINE_DYNAMIC_TYPE (NimfxLibhangul, nimfx_libhangul, NIMFX_TYPE_ENGINE);

static void nimfx_libhangul_reset (NimfxEngine *engine);

static const gchar *
resolve_method (const gchar *method)
{
  if (method != NULL && hangul_keyboard_list_get_keyboard (method) != NULL)
    return method;

  return "2";
}

static void
apply_settings (NimfxLibhangul *hangul)
{
  const gchar *method = resolve_method (shared.method);

  if (hangul->last_method != NULL && g_strcmp0 (hangul->last_method, method) != 0)
    nimfx_libhangul_reset (NIMFX_ENGINE (hangul));

  g_free (hangul->last_method);
  hangul->last_method = g_strdup (method);
  hangul_ic_select_keyboard (hangul->context, method);
  hangul_ic_set_option (hangul->context, HANGUL_IC_OPTION_AUTO_REORDER,
                        shared.auto_reordering);
#if HAVE_DECL_HANGUL_IC_OPTION_COMBI_ON_DOUBLE_STROKE
  hangul_ic_set_option (hangul->context, HANGUL_IC_OPTION_COMBI_ON_DOUBLE_STROKE,
                        shared.double_consonant_rule);
#endif
  hangul->settings_version = shared.version;
}

static void
commit_ucs4 (NimfxLibhangul *hangul,
             const ucschar  *text)
{
  g_autofree gchar *utf8 = g_ucs4_to_utf8 (text, -1, NULL, NULL, NULL);

  if (utf8 && *utf8)
    nimfx_engine_commit (NIMFX_ENGINE (hangul), utf8);
}

static void
update_preedit (NimfxLibhangul *hangul)
{
  const ucschar    *text = hangul_ic_get_preedit_string (hangul->context);
  g_autofree gchar *utf8 = g_ucs4_to_utf8 (text, -1, NULL, NULL, NULL);

  nimfx_engine_set_preedit (NIMFX_ENGINE (hangul), utf8 ? utf8 : "", NULL,
                            utf8 ? g_utf8_strlen (utf8, -1) : 0);
}

static gboolean
candidates_are_visible (NimfxLibhangul *hangul)
{
  return hangul->hanja_list != NULL;
}

static void
close_candidates (NimfxLibhangul *hangul)
{
  g_clear_pointer (&hangul->hanja_list, hanja_list_delete);
  nimfx_candidates_clear (nimfx_engine_get_candidates (NIMFX_ENGINE (hangul)));
  nimfx_engine_set_auxiliary_text (NIMFX_ENGINE (hangul), NULL, 0);
}

static void
nimfx_libhangul_reset (NimfxEngine *engine)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxLibhangul *hangul = NIMFX_LIBHANGUL (engine);

  close_candidates (hangul);
  commit_ucs4 (hangul, hangul_ic_flush (hangul->context));
  update_preedit (hangul);
}

static void
nimfx_libhangul_select_candidate (NimfxEngine *engine,
                                  guint        index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxLibhangul   *hangul = NIMFX_LIBHANGUL (engine);
  g_autofree gchar *text   =
    g_strdup (nimfx_candidates_get_text (nimfx_engine_get_candidates (engine), index));

  if (text == NULL)
    return;

  /* The candidate replaces the text that is being composed, or the character
   * before the cursor. */
  if (*nimfx_engine_get_preedit (engine) == '\0')
    nimfx_engine_delete_surrounding (engine, -1, 1);

  close_candidates (hangul);
  hangul_ic_reset (hangul->context);
  nimfx_engine_commit (engine, text);
  update_preedit (hangul);
}

static void
show_page (NimfxLibhangul *hangul,
           gint            page,
           gboolean        select_last)
{
  NimfxCandidates *candidates = nimfx_engine_get_candidates (NIMFX_ENGINE (hangul));
  gint             first      = (page - 1) * PAGE_SIZE;
  gint             end        = MIN (first + PAGE_SIZE, hanja_list_get_size (hangul->hanja_list));

  hangul->current_page = page;
  nimfx_candidates_clear (candidates);

  for (gint i = first; i < end; i++)
  {
    const Hanja *hanja = hanja_list_get_nth (hangul->hanja_list, i);

    nimfx_candidates_append (candidates, hanja_get_value (hanja), hanja_get_comment (hanja));
  }

  nimfx_candidates_set_page (candidates, page, hangul->n_pages, PAGE_SIZE);
  nimfx_candidates_select (candidates, select_last ? end - first - 1 : 0);
}

static void
nimfx_libhangul_go_to_page (NimfxEngine *engine,
                            guint        page)
{
  g_debug (G_STRLOC ": %s: %u", G_STRFUNC, page);

  NimfxLibhangul *hangul = NIMFX_LIBHANGUL (engine);

  if (candidates_are_visible (hangul))
    show_page (hangul, CLAMP (page, 1, (guint) hangul->n_pages), FALSE);
}

/* Above the first page is the first candidate, and below the last page the last
 * one. */
static void
turn_page (NimfxLibhangul *hangul,
           gint            step)
{
  gint page = CLAMP (hangul->current_page + step, 1, hangul->n_pages);

  show_page (hangul, page, page == hangul->current_page ? step > 0 : step < 0);
}

static void
move_selection (NimfxLibhangul *hangul,
                gint            step)
{
  NimfxCandidates *candidates = nimfx_engine_get_candidates (NIMFX_ENGINE (hangul));
  gint             index      = nimfx_candidates_get_selected (candidates) + step;

  if (index < 0 || index >= (gint) nimfx_candidates_get_length (candidates))
    turn_page (hangul, step);
  else
    nimfx_candidates_select (candidates, index);
}

/* Returns the character before the cursor, or NULL. */
static gchar *
get_previous_character (NimfxEngine *engine)
{
  gint         cursor;
  const gchar *text = nimfx_engine_get_surrounding (engine, &cursor);

  return text && cursor > 0 ? g_utf8_substring (text, cursor - 1, cursor) : NULL;
}

/* Offers what the text that is being composed can be replaced with. */
static gboolean
open_candidates (NimfxLibhangul *hangul)
{
  NimfxEngine      *engine = NIMFX_ENGINE (hangul);
  g_autofree gchar *key    = *nimfx_engine_get_preedit (engine) ?
    g_strdup (nimfx_engine_get_preedit (engine)) : get_previous_character (engine);

  if (key == NULL)
    return FALSE;

  hangul->hanja_list = hanja_table_match_exact (shared.hanja_table, key);
  if (hangul->hanja_list == NULL)
    hangul->hanja_list = hanja_table_match_exact (shared.symbol_table, key);
  if (hangul->hanja_list == NULL)
    return FALSE;

  hangul->n_pages = (hanja_list_get_size (hangul->hanja_list) + PAGE_SIZE - 1) / PAGE_SIZE;
  show_page (hangul, 1, FALSE);
  nimfx_engine_set_auxiliary_text (engine, key, g_utf8_strlen (key, -1));

  return TRUE;
}

static void
filter_candidate_key (NimfxLibhangul *hangul,
                      guint           keyval)
{
  NimfxEngine     *engine     = NIMFX_ENGINE (hangul);
  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);

  switch (keyval)
  {
    case NIMFX_KEY_Return:
    case NIMFX_KEY_KP_Enter:
      nimfx_libhangul_select_candidate (engine, nimfx_candidates_get_selected (candidates));
      break;
    case NIMFX_KEY_Up:
    case NIMFX_KEY_KP_Up:
      move_selection (hangul, -1);
      break;
    case NIMFX_KEY_Down:
    case NIMFX_KEY_KP_Down:
      move_selection (hangul, 1);
      break;
    case NIMFX_KEY_Page_Up:
    case NIMFX_KEY_KP_Page_Up:
      turn_page (hangul, -1);
      break;
    case NIMFX_KEY_Page_Down:
    case NIMFX_KEY_KP_Page_Down:
      turn_page (hangul, 1);
      break;
    case NIMFX_KEY_Home:
    case 0xff95: /* KP_Home */
      show_page (hangul, 1, FALSE);
      break;
    case NIMFX_KEY_End:
    case 0xff9c: /* KP_End */
      show_page (hangul, hangul->n_pages, TRUE);
      break;
    case NIMFX_KEY_Escape:
      close_candidates (hangul);
      break;
    default:
      /* 1 is the first candidate and 0 is the tenth. */
      if (keyval >= NIMFX_KEY_0 && keyval <= NIMFX_KEY_9)
        nimfx_libhangul_select_candidate (engine, (keyval - NIMFX_KEY_0 + 9) % 10);
      else if (keyval >= NIMFX_KEY_KP_0 && keyval <= NIMFX_KEY_KP_9)
        nimfx_libhangul_select_candidate (engine, (keyval - NIMFX_KEY_KP_0 + 9) % 10);
      break;
  }
}

/* Before version 0.2, libhangul always makes ㄲ of two ㄱ (and 갂/갔 in
 * jongseong). Users who type double consonants only with Shift get the first
 * syllable or consonant as text of its own. */
static gboolean
separate_consonants (NimfxLibhangul *hangul,
                     guint           keyval)
{
  const ucschar *preedit = hangul_ic_get_preedit_string (hangul->context);
  gboolean       match   = FALSE;

  if (preedit[0] == 0 || preedit[1] != 0)
    return FALSE;

  /* Standalone initial consonants: ㄱ ㄷ ㅂ ㅅ ㅈ */
  if ((keyval == 'r' && preedit[0] == 0x3131) ||
      (keyval == 'e' && preedit[0] == 0x3137) ||
      (keyval == 'q' && preedit[0] == 0x3142) ||
      (keyval == 't' && preedit[0] == 0x3145) ||
      (keyval == 'w' && preedit[0] == 0x3148))
  {
    match = TRUE;
  }
  /* Syllables ending in jongseong ㄱ (offset 1) or ㅅ (offset 19) */
  else if (preedit[0] >= 0xac00 && preedit[0] <= 0xd7a3)
  {
    guint jong = (preedit[0] - 0xac00) % 28;

    match = (keyval == 'r' && jong == 1) || (keyval == 't' && jong == 19);
  }

  if (!match)
    return FALSE;

  /* A reset during commit must flush the new consonant only. */
  const ucschar completed[] = { preedit[0], 0 };

  hangul_ic_reset (hangul->context);
  hangul_ic_process (hangul->context, keyval);
  commit_ucs4 (hangul, completed);
  update_preedit (hangul);

  return TRUE;
}

static gboolean
is_device_key (guint32 keyval)
{
  switch (keyval)
  {
    case NIMFX_KEY_Print:
    case XKB_KEY_XF86MonBrightnessUp:
    case XKB_KEY_XF86MonBrightnessDown:
    case XKB_KEY_XF86MonBrightnessCycle:
    case XKB_KEY_XF86KbdLightOnOff:
    case XKB_KEY_XF86KbdBrightnessUp:
    case XKB_KEY_XF86KbdBrightnessDown:
    case XKB_KEY_XF86AudioLowerVolume:
    case XKB_KEY_XF86AudioMute:
    case XKB_KEY_XF86AudioRaiseVolume:
    case XKB_KEY_XF86AudioMicMute:
    case XKB_KEY_XF86AudioPlay:
    case XKB_KEY_XF86AudioPause:
    case XKB_KEY_XF86AudioStop:
    case XKB_KEY_XF86AudioPrev:
    case XKB_KEY_XF86AudioNext:
    case XKB_KEY_XF86AudioRewind:
    case XKB_KEY_XF86AudioForward:
    case XKB_KEY_XF86AudioRepeat:
    case XKB_KEY_XF86AudioRandomPlay:
    case XKB_KEY_XF86TouchpadToggle:
    case XKB_KEY_XF86TouchpadOn:
    case XKB_KEY_XF86TouchpadOff:
      return TRUE;
    default:
      return FALSE;
  }
}

static gboolean
is_hanja_key (const NimfxEvent *event)
{
  return nimfx_event_matches (event, (const NimfxKey **) shared.hanja_keys);
}

static gboolean
nimfx_libhangul_needs_surrounding (NimfxEngine      *engine,
                                   const NimfxEvent *event)
{
  return event->key.type != NIMFX_EVENT_KEY_RELEASE && is_hanja_key (event) &&
         !candidates_are_visible (NIMFX_LIBHANGUL (engine)) &&
         *nimfx_engine_get_preedit (engine) == '\0';
}

static gboolean
filter_key (NimfxLibhangul   *hangul,
            const NimfxEvent *event)
{
  const gchar *method = resolve_method (shared.method);

  /* The layout ro uses the letters that the keyboard types. The others are about
   * the positions of the keys. */
  guint keyval = g_str_equal (method, "ro") ?
    event->key.keyval : nimfx_event_keycode_to_qwerty_keyval (event);

  if (!shared.double_consonant_rule && g_str_equal (method, "2") &&
      separate_consonants (hangul, keyval))
    return TRUE;

  gboolean handled;

  {
    NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_HANGUL_PROCESS, 0);
    handled = hangul_ic_process (hangul->context, keyval);
  }

  const ucschar    *completed = hangul_ic_get_commit_string (hangul->context);
  g_autofree gchar *text      = g_ucs4_to_utf8 (completed, -1, NULL, NULL, NULL);

  if (text == NULL)
    text = g_strdup ("");

  /* A completed syllable and the character after it go into one commit. Firefox can
   * replace the first of two commits from the same key. Punctuation is always
   * committed, because the program would type it with its own layout. */
  if (!handled && keyval >= 0x20 && keyval <= 0x7e &&
      (*text || strchr ("_-+={[}]:;\"'<,>.?/", keyval)))
  {
    gchar *combined = g_strdup_printf ("%s%c", text, (gchar) keyval);

    g_free (text);
    text    = combined;
    handled = TRUE;
  }

  if (*text)
    nimfx_engine_commit (NIMFX_ENGINE (hangul), text);
  update_preedit (hangul);

  return handled;
}

static NimfxEventResult
nimfx_libhangul_filter_event (NimfxEngine      *engine,
                              const NimfxEvent *event)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxLibhangul *hangul = NIMFX_LIBHANGUL (engine);

  if (event->key.type == NIMFX_EVENT_KEY_RELEASE)
    return NIMFX_EVENT_NOT_HANDLED;

  if (hangul->settings_version != shared.version)
    apply_settings (hangul);

  if (is_hanja_key (event))
  {
    if (!candidates_are_visible (hangul))
      return open_candidates (hangul) ? NIMFX_EVENT_HANDLED : NIMFX_EVENT_NOT_HANDLED;

    close_candidates (hangul);
    return NIMFX_EVENT_HANDLED;
  }

  if (nimfx_is_modifier_key (event->key.keyval) || is_device_key (event->key.keyval))
    return NIMFX_EVENT_NOT_HANDLED;

  /* XF86Paste and navigation keys need the current syllable first. */
  if ((event->key.state & SHORTCUT_MASK) || nimfx_is_xf86_key (event->key.keyval))
  {
    nimfx_libhangul_reset (engine);
    return NIMFX_EVENT_NOT_HANDLED;
  }

  if (candidates_are_visible (hangul))
  {
    filter_candidate_key (hangul, event->key.keyval);
    return NIMFX_EVENT_HANDLED;
  }

  switch (event->key.keyval)
  {
    case NIMFX_KEY_BackSpace:
      if (!hangul_ic_backspace (hangul->context))
        return NIMFX_EVENT_NOT_HANDLED;
      update_preedit (hangul);
      return NIMFX_EVENT_HANDLED;
    case NIMFX_KEY_Return:
    case NIMFX_KEY_KP_Enter:
      /* The program gets the text first and then the key. */
      nimfx_libhangul_reset (engine);
      return NIMFX_EVENT_NOT_HANDLED;
    default:
      return filter_key (hangul, event) ? NIMFX_EVENT_HANDLED : NIMFX_EVENT_NOT_HANDLED;
  }
}

static void
nimfx_libhangul_set_method (G_GNUC_UNUSED NimfxEngine *engine,
                            const gchar               *method_id)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_settings_set_string (shared.settings, "get-method-infos", method_id);
}

static void
on_settings_changed (GSettings                 *settings,
                     G_GNUC_UNUSED const gchar *key,
                     G_GNUC_UNUSED gpointer     user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_auto(GStrv) hanja_keys = g_settings_get_strv (settings, "hanja-keys");

  g_free (shared.method);
  nimfx_key_freev (shared.hanja_keys);
  shared.method                = g_settings_get_string  (settings, "get-method-infos");
  shared.auto_reordering       = g_settings_get_boolean (settings, "auto-reordering");
  shared.double_consonant_rule = g_settings_get_boolean (settings, "double-consonant-rule");
  shared.hanja_keys            = nimfx_key_newv ((const gchar **) hanja_keys);
  shared.version++;
}

static void
nimfx_libhangul_load (GSettings *settings)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  shared.settings     = g_object_ref (settings);
  shared.hanja_table  = hanja_table_load (NULL);
  shared.symbol_table = hanja_table_load (MSSYMBOL_PATH);

  g_signal_connect (settings, "changed", G_CALLBACK (on_settings_changed), NULL);
  on_settings_changed (settings, NULL, NULL);
}

static void
nimfx_libhangul_unload (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_signal_handlers_disconnect_by_func (shared.settings, on_settings_changed, NULL);
  g_clear_object (&shared.settings);
  g_clear_pointer (&shared.hanja_table, hanja_table_delete);
  g_clear_pointer (&shared.symbol_table, hanja_table_delete);
  g_clear_pointer (&shared.hanja_keys, nimfx_key_freev);
  g_clear_pointer (&shared.method, g_free);
}

static void
nimfx_libhangul_init (NimfxLibhangul *hangul)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  hangul->context = hangul_ic_new (resolve_method (shared.method));
  apply_settings (hangul);
}

static void
nimfx_libhangul_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxLibhangul *hangul = NIMFX_LIBHANGUL (object);

  g_clear_pointer (&hangul->hanja_list, hanja_list_delete);
  g_clear_pointer (&hangul->last_method, g_free);
  hangul_ic_delete (hangul->context);

  G_OBJECT_CLASS (nimfx_libhangul_parent_class)->finalize (object);
}

static void
nimfx_libhangul_class_init (NimfxLibhangulClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GObjectClass     *object_class = G_OBJECT_CLASS (class);
  NimfxEngineClass *engine_class = NIMFX_ENGINE_CLASS (class);

  engine_class->load              = nimfx_libhangul_load;
  engine_class->unload            = nimfx_libhangul_unload;
  engine_class->filter_event      = nimfx_libhangul_filter_event;
  engine_class->needs_surrounding = nimfx_libhangul_needs_surrounding;
  engine_class->reset             = nimfx_libhangul_reset;
  engine_class->set_method        = nimfx_libhangul_set_method;
  engine_class->select_candidate  = nimfx_libhangul_select_candidate;
  engine_class->go_to_page        = nimfx_libhangul_go_to_page;

  object_class->finalize = nimfx_libhangul_finalize;
}

static void
nimfx_libhangul_class_finalize (G_GNUC_UNUSED NimfxLibhangulClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

NimfxMethodInfo **
nimfx_libhangul_get_method_infos (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  guint             n_methods = hangul_keyboard_list_get_count ();
  NimfxMethodInfo **infos     = g_new0 (NimfxMethodInfo *, n_methods + 1);

  for (guint i = 0; i < n_methods; i++)
  {
    infos[i] = nimfx_method_info_new ();
    infos[i]->method_id = g_strdup (hangul_keyboard_list_get_keyboard_id (i));
    infos[i]->label     = g_strdup (hangul_keyboard_list_get_keyboard_name (i));
  }

  return infos;
}

void
module_register_type (GTypeModule *type_module)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_libhangul_register_type (type_module);
}

GType
module_get_type (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return nimfx_libhangul_get_type ();
}

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-mozc.c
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

#include <gio/gio.h>
#include <glib/gi18n.h>
#include <nimfx-modules.h>
#include "nimfx-mozc-helper.h"
#include "nimfx-mozc-key.h"
#include "nimfx-mozc-protocol.h"

#define NIMFX_TYPE_MOZC             (nimfx_mozc_get_type ())
#define NIMFX_MOZC(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_MOZC, NimfxMozc))
#define NIMFX_MOZC_CLASS(klass)     (G_TYPE_CHECK_CLASS_CAST ((klass), NIMFX_TYPE_MOZC, NimfxMozcClass))
#define NIMFX_IS_MOZC(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_MOZC))
#define NIMFX_IS_MOZC_CLASS(klass)  (G_TYPE_CHECK_CLASS_TYPE ((klass), NIMFX_TYPE_MOZC))
#define NIMFX_MOZC_GET_CLASS(obj)   (G_TYPE_INSTANCE_GET_CLASS ((obj), NIMFX_TYPE_MOZC, NimfxMozcClass))

#define HELPER_PROGRAM    "mozc_emacs_helper"
/* A reply takes 1 to 15 ms, or about 200 ms while mozc_server starts. The program
 * waits for the key, so this has to be shorter than its own limit in libnimfx. */
#define KEY_TIMEOUT_MS    1000
#define START_TIMEOUT_MS  10000
#define RETRY_DELAY_MS    30000
#define DEFAULT_PAGE_SIZE 9
#define MAX_PAGE_BURST    10
#define ICON              "nimfx-mozc"
#define UNAVAILABLE_ICON  "dialog-warning"

typedef struct _NimfxMozc      NimfxMozc;
typedef struct _NimfxMozcClass NimfxMozcClass;

struct _NimfxMozc
{
  NimfxEngine       parent_instance;
  NimfxMozcSession *session;
  GPtrArray        *candidate_shortcuts;
  guint             reset_serial;
  gboolean          committing;
  gboolean          key_pending;
  gboolean          select_pending;
  guint             pending_pages;
  guint             stale_pages;
  guint             queued_page;
  guint             target_page;
};

struct _NimfxMozcClass
{
  /*< private >*/
  NimfxEngineClass parent_class;
};

/* What the engines of all contexts share */
static struct
{
  NimfxMozcHelper *helper;
  gboolean         is_unavailable;
} shared;

G_DEFINE_DYNAMIC_TYPE (NimfxMozc, nimfx_mozc, NIMFX_TYPE_ENGINE);

static void
apply_preedit (NimfxEngine         *engine,
               const NimfxMozcSexp *output)
{
  const NimfxMozcSexp *preedit  = nimfx_mozc_sexp_lookup (output, "preedit");
  const NimfxMozcSexp *segments = nimfx_mozc_sexp_lookup (preedit, "segment");
  g_autoptr(GString)   text     = g_string_new (NULL);
  g_autoptr(GPtrArray) attrs    =
    g_ptr_array_new_with_free_func ((GDestroyNotify) nimfx_preedit_attr_free);
  guint                offset   = 0;

  /* Item 0 of an alist entry is its key. */
  for (guint i = 1; i < nimfx_mozc_sexp_length (segments); i++)
  {
    const NimfxMozcSexp *segment    = nimfx_mozc_sexp_item (segments, i);
    const gchar         *value      = nimfx_mozc_sexp_get_text (segment, "value");
    const gchar         *annotation = nimfx_mozc_sexp_get_text (segment, "annotation");

    if (value == NULL)
      continue;

    guint length = g_utf8_strlen (value, -1);

    g_string_append (text, value);
    g_ptr_array_add (attrs, nimfx_preedit_attr_new
                     (g_strcmp0 (annotation, "highlight") == 0 ?
                        NIMFX_PREEDIT_ATTR_HIGHLIGHT : NIMFX_PREEDIT_ATTR_UNDERLINE,
                      offset, offset + length));
    offset += length;
  }

  g_ptr_array_add (attrs, NULL);
  gint cursor = CLAMP (nimfx_mozc_sexp_get_int (preedit, "cursor", 0), 0, (gint) offset);
  nimfx_engine_set_preedit (engine, text->str, (NimfxPreeditAttr **) attrs->pdata, cursor);
}

/* Suggestions that come while typing have no focused-index and no shortcut keys,
 * so a click could not select them. Only lists that work reach the user. */
static void
apply_candidates (NimfxEngine         *engine,
                  const NimfxMozcSexp *output)
{
  NimfxMozc           *mozc       = NIMFX_MOZC (engine);
  const NimfxMozcSexp *window     = nimfx_mozc_get_candidate_window (output);
  const NimfxMozcSexp *list       = nimfx_mozc_sexp_lookup (window, "candidate");
  NimfxCandidates     *candidates = nimfx_engine_get_candidates (engine);
  gint                 size       = nimfx_mozc_sexp_get_int (window, "size", 0);
  gint                 page_size  = nimfx_mozc_sexp_get_int (window, "page-size", 0);
  gint                 first      =
    MAX (0, nimfx_mozc_sexp_get_int (nimfx_mozc_sexp_item (list, 1), "index", 0));

  nimfx_candidates_clear (candidates);
  g_ptr_array_set_size (mozc->candidate_shortcuts, 0);

  if (size <= 0 || nimfx_mozc_sexp_lookup (window, "focused-index") == NULL)
    return;

  if (page_size <= 0)
    page_size = DEFAULT_PAGE_SIZE;

  for (guint i = 1; i < nimfx_mozc_sexp_length (list); i++)
  {
    const NimfxMozcSexp *candidate  = nimfx_mozc_sexp_item (list, i);
    const NimfxMozcSexp *annotation = nimfx_mozc_sexp_lookup (candidate, "annotation");
    const gchar         *shortcut   = nimfx_mozc_sexp_get_text (annotation, "shortcut");

    nimfx_candidates_append (candidates, nimfx_mozc_sexp_get_text (candidate, "value"),
                             nimfx_mozc_sexp_get_text (annotation, "description"));
    g_ptr_array_add (mozc->candidate_shortcuts, g_strdup (shortcut));
  }

  gint n_pages = (size - 1) / page_size + 1;
  gint page    = (gint) CLAMP ((gint64) first / page_size + 1, 1, (gint64) n_pages);

  nimfx_candidates_set_page (candidates, page, n_pages, page_size);
  nimfx_candidates_select (candidates,
                           nimfx_mozc_sexp_get_int (window, "focused-index", 0) - first);
}

static void
commit_text (NimfxEngine *engine,
             const gchar *text)
{
  NimfxMozc *mozc = NIMFX_MOZC (engine);

  /* A reset from the commit callback must not commit the old preedit again. */
  if (mozc->committing || !text || !*text)
    return;

  mozc->committing = TRUE;
  nimfx_engine_commit (engine, text);
  mozc->committing = FALSE;
}

static void
apply_output (NimfxEngine         *engine,
              const NimfxMozcSexp *output)
{
  const NimfxMozcSexp *result = nimfx_mozc_sexp_lookup (output, "result");
  guint                serial = NIMFX_MOZC (engine)->reset_serial;

  commit_text (engine, nimfx_mozc_sexp_get_text (result, "value"));
  if (serial != NIMFX_MOZC (engine)->reset_serial)
    return;

  apply_candidates (engine, output);
  apply_preedit (engine, output);
}

/* The program keeps what the user sees. */
static void
commit_preedit (NimfxEngine *engine)
{
  NimfxMozc *mozc   = NIMFX_MOZC (engine);
  guint      serial = mozc->reset_serial;

  mozc->key_pending    = FALSE;
  mozc->select_pending = FALSE;
  mozc->pending_pages  = 0;
  mozc->stale_pages    = 0;
  mozc->queued_page    = 0;
  mozc->target_page    = 0;
  g_ptr_array_set_size (mozc->candidate_shortcuts, 0);

  nimfx_candidates_clear (nimfx_engine_get_candidates (engine));
  commit_text (engine, nimfx_engine_get_preedit (engine));
  if (serial == mozc->reset_serial)
    nimfx_engine_set_preedit (engine, "", NULL, 0);
}

static void
on_notification_bus (G_GNUC_UNUSED GObject *source,
                     GAsyncResult *result,
                     gpointer      user_data)
{
  g_autoptr(GVariant)        parameters = user_data;
  g_autoptr(GError)          error      = NULL;
  g_autoptr(GDBusConnection) bus        = g_bus_get_finish (result, &error);

  if (bus == NULL)
  {
    g_debug ("nimfx-mozc: no session bus for the notification: %s", error->message);
    return;
  }

  g_dbus_connection_call (bus, "org.freedesktop.Notifications",
                          "/org/freedesktop/Notifications",
                          "org.freedesktop.Notifications", "Notify",
                          parameters, NULL, G_DBUS_CALL_FLAGS_NONE, -1,
                          NULL, NULL, NULL);
}

/* Keys go to the application as plain text while mozc is off. Without this
 * message the user sees Latin letters with no explanation. */
static void
notify_unavailable (const GError *error)
{
  g_autofree gchar *body = NULL;
  GVariant         *parameters;

  if (g_error_matches (error, NIMFX_MOZC_HELPER_ERROR,
                       NIMFX_MOZC_HELPER_ERROR_NOT_FOUND))
    body = g_strdup_printf (_("%s is not installed, so keys are entered as plain "
                              "text. Install the emacs-mozc-bin, mozc or "
                              "emacs-mozc package of your distribution."),
                            HELPER_PROGRAM);
  else
    body = g_strdup_printf (_("Mozc stopped responding, so keys are entered as "
                              "plain text. Nimfx tries again after %d seconds."),
                            RETRY_DELAY_MS / 1000);

  /* The bus call is asynchronous, so a missing notification daemon cannot
   * block key handling. */
  parameters = g_variant_ref_sink (
    g_variant_new ("(susssasa{sv}i)", "Nimfx", 0, ICON,
                   _("Mozc is unavailable"), body, NULL, NULL, -1));
  g_bus_get (G_BUS_TYPE_SESSION, NULL, on_notification_bus, parameters);
}

/* NOT_FOUND and FAILED leave Japanese input off until the next attempt. After the
 * other errors it works again soon. */
static void
update_availability (NimfxEngine  *engine,
                     const GError *error)
{
  if (g_error_matches (error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_LOST) ||
      g_error_matches (error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_STARTING) ||
      g_error_matches (error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_BUSY) ||
      shared.is_unavailable == (error != NULL))
    return;

  shared.is_unavailable = error != NULL;
  nimfx_engine_status_changed (engine);

  if (error)
    notify_unavailable (error);
}

/* Returns TRUE if Mozc used the key. */
static gboolean
take_reply (NimfxEngine         *engine,
            const NimfxMozcSexp *reply,
            const GError        *error)
{
  const NimfxMozcSexp *output = nimfx_mozc_sexp_lookup (reply, "output");
  guint                serial = NIMFX_MOZC (engine)->reset_serial;

  update_availability (engine, error);
  if (serial != NIMFX_MOZC (engine)->reset_serial)
    return FALSE;

  if (reply)
    apply_output (engine, output);
  else
    commit_preedit (engine);

  return g_strcmp0 (nimfx_mozc_sexp_get_text (output, "consumed"), "t") == 0;
}

static gboolean send_key (NimfxEngine       *engine,
                          const gchar       *tokens,
                          NimfxMozcReplyFunc callback);
static void queue_page_steps (NimfxEngine *engine);

static void
on_command_reply (const NimfxMozcSexp *reply,
                  const GError        *error,
                  gpointer             user_data)
{
  g_autoptr(GObject) retained = g_object_ref (user_data);

  take_reply (user_data, reply, error);
}

static void
on_select_reply (const NimfxMozcSexp *reply,
                 const GError        *error,
                 gpointer             user_data)
{
  g_autoptr(GObject) retained = g_object_ref (user_data);
  NimfxMozc         *mozc     = NIMFX_MOZC (user_data);
  guint              serial   = mozc->reset_serial;

  take_reply (user_data, reply, error);
  if (serial == mozc->reset_serial)
    mozc->select_pending = FALSE;
}

static void
on_page_reply (const NimfxMozcSexp *reply,
               const GError        *error,
               gpointer             user_data)
{
  g_autoptr(GObject) retained   = g_object_ref (user_data);
  NimfxEngine       *engine     = user_data;
  NimfxMozc         *mozc       = NIMFX_MOZC (engine);
  NimfxCandidates   *candidates = nimfx_engine_get_candidates (engine);
  guint              before     = nimfx_candidates_get_page (candidates);
  guint              serial     = mozc->reset_serial;

  if (mozc->stale_pages > 0)
  {
    mozc->stale_pages--;
    take_reply (engine, reply, error);
    return;
  }

  if (mozc->pending_pages > 0)
    mozc->pending_pages--;

  take_reply (engine, reply, error);

  if (serial != mozc->reset_serial)
    return;

  if (reply == NULL)
  {
    mozc->pending_pages = 0;
    mozc->queued_page   = 0;
    mozc->target_page   = 0;
    return;
  }

  guint after = nimfx_candidates_get_page (candidates);

  if (after == before || after == 0 || nimfx_candidates_get_length (candidates) == 0)
  {
    if (mozc->pending_pages == 0)
    {
      mozc->queued_page = 0;
      mozc->target_page = 0;
    }
    return;
  }

  if (mozc->pending_pages == 0)
  {
    mozc->queued_page = 0;
    if (mozc->target_page != 0 && after != mozc->target_page)
      queue_page_steps (engine);
    else
      mozc->target_page = 0;
  }
}

static void
on_key_reply (const NimfxMozcSexp *reply,
              const GError        *error,
              gpointer             user_data)
{
  g_autoptr(GObject) retained = g_object_ref (user_data);
  NimfxMozc         *mozc     = NIMFX_MOZC (user_data);
  guint              serial   = mozc->reset_serial;
  gboolean           handled  = take_reply (user_data, reply, error);

  /* A reset answers the old key. The program can already be typing again. */
  if (serial != mozc->reset_serial)
    return;

  mozc->key_pending = FALSE;
  nimfx_engine_finish_event (user_data, handled);
}

static gboolean
send_key (NimfxEngine       *engine,
          const gchar       *tokens,
          NimfxMozcReplyFunc callback)
{
  NimfxMozc         *mozc    = NIMFX_MOZC (engine);
  NimfxMozcSession  *session = mozc->session;
  guint              serial  = mozc->reset_serial;
  g_autoptr(GError)  error   = NULL;

  /* Committing text left by the old helper can cancel the key being sent. */
  if (!nimfx_mozc_session_is_open (session))
    commit_preedit (engine);

  if (serial != mozc->reset_serial)
    return FALSE;

  if (nimfx_mozc_session_send_key (session, tokens, callback, engine, &error))
    return TRUE;

  take_reply (engine, NULL, error);

  return FALSE;
}

static NimfxEventResult
nimfx_mozc_filter_event (NimfxEngine      *engine,
                         const NimfxEvent *event)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autofree gchar *tokens = event->key.type == NIMFX_EVENT_KEY_RELEASE ? NULL :
    nimfx_mozc_key_to_tokens (event->key.keyval, event->key.state);

  if (tokens == NULL)
    return NIMFX_EVENT_NOT_HANDLED;

  NimfxMozc *mozc = NIMFX_MOZC (engine);

  /* Keyboard input supersedes any pending mouse paging target. */
  mozc->stale_pages  += mozc->pending_pages;
  mozc->pending_pages = 0;
  mozc->queued_page   = 0;
  mozc->target_page   = 0;

  if (!send_key (engine, tokens, on_key_reply))
    return NIMFX_EVENT_NOT_HANDLED;

  mozc->key_pending = TRUE;
  return NIMFX_EVENT_PENDING;
}

/* The program needs the text now and cannot wait for the helper. Enter would commit
 * the text that the user sees, so we do that here. The helper has no command that
 * ends a composition. It gets the Enter key and learns from it as usual. */
static void
nimfx_mozc_reset (NimfxEngine *engine)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxMozcSession *session  = NIMFX_MOZC (engine)->session;
  gboolean          has_keys = nimfx_mozc_session_cancel (session);

  NIMFX_MOZC (engine)->reset_serial++;

  if (has_keys || (*nimfx_engine_get_preedit (engine) && nimfx_mozc_session_is_open (session)))
    nimfx_mozc_session_send_key (session, "enter", NULL, NULL, NULL);

  commit_preedit (engine);
}

/* The helper has no command that selects a candidate by index. Use the
 * candidate's advertised shortcut key when Mozc provides one, and fall back to
 * cursor movement plus Enter when Mozc is configured with NO_SHORTCUT. */
static void
nimfx_mozc_select_candidate (NimfxEngine *engine,
                             guint        index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxMozc       *mozc       = NIMFX_MOZC (engine);
  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);

  /* A shortcut selects a row on the helper's current page. Until the reply
   * arrives, that row can differ from the one the user clicked. */
  if (index >= nimfx_candidates_get_length (candidates) || mozc->select_pending ||
      mozc->key_pending || mozc->pending_pages > 0)
    return;

  if (!nimfx_mozc_session_is_open (mozc->session))
  {
    commit_preedit (engine);
    return;
  }

  const gchar *shortcut = index < mozc->candidate_shortcuts->len
    ? g_ptr_array_index (mozc->candidate_shortcuts, index)
    : NULL;

  mozc->target_page    = 0;
  mozc->select_pending = TRUE;

  if (shortcut && shortcut[0] > ' ' && shortcut[0] <= '~' && shortcut[1] == '\0')
  {
    g_autofree gchar *tokens = g_strdup_printf ("%u", (guint) (guchar) shortcut[0]);

    if (!send_key (engine, tokens, on_select_reply))
      mozc->select_pending = FALSE;
    return;
  }

  gint selected = nimfx_candidates_get_selected (candidates);
  gint delta    = (gint) index - MAX (selected, 0);

  for (gint i = 0; i < ABS (delta); i++)
  {
    if (!nimfx_mozc_session_is_open (mozc->session))
    {
      commit_preedit (engine);
      return;
    }

    if (!send_key (engine, delta > 0 ? "down" : "up", on_command_reply))
    {
      mozc->select_pending = FALSE;
      return;
    }
  }

  if (!nimfx_mozc_session_is_open (mozc->session))
  {
    commit_preedit (engine);
    return;
  }

  if (!send_key (engine, "enter", on_select_reply))
    mozc->select_pending = FALSE;
}

static void
queue_page_steps (NimfxEngine *engine)
{
  NimfxMozc       *mozc       = NIMFX_MOZC (engine);
  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);
  guint            n_pages    = nimfx_candidates_get_n_pages (candidates);

  if (mozc->target_page == 0 || nimfx_candidates_get_length (candidates) == 0 || n_pages == 0)
  {
    mozc->target_page = 0;
    return;
  }

  guint target = CLAMP (mozc->target_page, 1u, n_pages);
  guint base   = mozc->pending_pages > 0 ? mozc->queued_page
                                         : nimfx_candidates_get_page (candidates);

  if (base == 0 || base == target)
  {
    if (mozc->pending_pages == 0)
      mozc->target_page = 0;
    return;
  }

  gboolean forward   = target > base;
  guint    remaining = forward ? target - base : base - target;
  guint    budget    = mozc->pending_pages < MAX_PAGE_BURST
                         ? MAX_PAGE_BURST - mozc->pending_pages : 0;
  guint    steps     = MIN (remaining, budget);

  for (guint i = 0; i < steps; i++)
  {
    if (!nimfx_mozc_session_is_open (mozc->session))
    {
      commit_preedit (engine);
      break;
    }

    if (!send_key (engine, forward ? "pagedown" : "pageup", on_page_reply))
      break;

    mozc->pending_pages++;
    mozc->queued_page = forward ? base + i + 1 : base - i - 1;
  }
}

static void
nimfx_mozc_go_to_page (NimfxEngine *engine,
                       guint        page)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxMozc       *mozc       = NIMFX_MOZC (engine);
  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);
  guint            n_pages    = nimfx_candidates_get_n_pages (candidates);

  if (nimfx_candidates_get_length (candidates) == 0 || n_pages == 0 ||
      mozc->key_pending || mozc->select_pending)
    return;

  if (!nimfx_mozc_session_is_open (mozc->session))
  {
    commit_preedit (engine);
    return;
  }

  mozc->target_page = CLAMP (page, 1u, n_pages);
  queue_page_steps (engine);
}

static const gchar *
nimfx_mozc_get_icon_name (G_GNUC_UNUSED NimfxEngine *engine)
{
  return shared.is_unavailable ? UNAVAILABLE_ICON : ICON;
}

static void
nimfx_mozc_load (G_GNUC_UNUSED GSettings *settings)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  shared.helper = nimfx_mozc_helper_new (HELPER_PROGRAM, KEY_TIMEOUT_MS,
                                         START_TIMEOUT_MS, RETRY_DELAY_MS);
  shared.is_unavailable = FALSE;
}

static void
nimfx_mozc_unload (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_clear_pointer (&shared.helper, nimfx_mozc_helper_free);
}

static void
nimfx_mozc_init (NimfxMozc *mozc)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  mozc->session             = nimfx_mozc_session_new (shared.helper);
  mozc->candidate_shortcuts = g_ptr_array_new_with_free_func (g_free);
}

static void
nimfx_mozc_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxMozc *mozc = NIMFX_MOZC (object);

  nimfx_mozc_session_free (mozc->session);
  g_clear_pointer (&mozc->candidate_shortcuts, g_ptr_array_unref);

  G_OBJECT_CLASS (nimfx_mozc_parent_class)->finalize (object);
}

static void
nimfx_mozc_class_init (NimfxMozcClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GObjectClass     *object_class = G_OBJECT_CLASS (class);
  NimfxEngineClass *engine_class = NIMFX_ENGINE_CLASS (class);

  engine_class->load             = nimfx_mozc_load;
  engine_class->unload           = nimfx_mozc_unload;
  engine_class->filter_event     = nimfx_mozc_filter_event;
  engine_class->reset            = nimfx_mozc_reset;
  engine_class->select_candidate = nimfx_mozc_select_candidate;
  engine_class->go_to_page       = nimfx_mozc_go_to_page;
  engine_class->get_icon_name    = nimfx_mozc_get_icon_name;

  object_class->finalize = nimfx_mozc_finalize;
}

static void
nimfx_mozc_class_finalize (G_GNUC_UNUSED NimfxMozcClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

void
module_register_type (GTypeModule *type_module)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_mozc_register_type (type_module);
}

GType
module_get_type (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return nimfx_mozc_get_type ();
}

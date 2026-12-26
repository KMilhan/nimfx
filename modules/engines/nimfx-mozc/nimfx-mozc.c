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
#define MAX_SHORTCUTS     9
#define ICON              "nimfx-mozc"
#define UNAVAILABLE_ICON  "dialog-warning"

typedef struct _NimfxMozc      NimfxMozc;
typedef struct _NimfxMozcClass NimfxMozcClass;

struct _NimfxMozc
{
  NimfxEngine       parent_instance;
  NimfxMozcSession *session;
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
  nimfx_engine_set_preedit (engine, text->str, (NimfxPreeditAttr **) attrs->pdata,
                            nimfx_mozc_sexp_get_int (preedit, "cursor", 0));
}

/* Suggestions that come while typing have no focused-index and no shortcut keys,
 * so a click could not select them. Only lists that work reach the user. */
static void
apply_candidates (NimfxEngine         *engine,
                  const NimfxMozcSexp *output)
{
  const NimfxMozcSexp *window     = nimfx_mozc_get_candidate_window (output);
  const NimfxMozcSexp *list       = nimfx_mozc_sexp_lookup (window, "candidate");
  NimfxCandidates     *candidates = nimfx_engine_get_candidates (engine);
  gint                 size       = nimfx_mozc_sexp_get_int (window, "size", 0);
  gint                 page_size  = nimfx_mozc_sexp_get_int (window, "page-size", 0);
  gint                 first      =
    MAX (0, nimfx_mozc_sexp_get_int (nimfx_mozc_sexp_item (list, 1), "index", 0));

  nimfx_candidates_clear (candidates);

  if (size <= 0 || nimfx_mozc_sexp_lookup (window, "focused-index") == NULL)
    return;

  if (page_size <= 0)
    page_size = DEFAULT_PAGE_SIZE;

  for (guint i = 1; i < nimfx_mozc_sexp_length (list); i++)
  {
    const NimfxMozcSexp *candidate  = nimfx_mozc_sexp_item (list, i);
    const NimfxMozcSexp *annotation = nimfx_mozc_sexp_lookup (candidate, "annotation");

    nimfx_candidates_append (candidates, nimfx_mozc_sexp_get_text (candidate, "value"),
                             nimfx_mozc_sexp_get_text (annotation, "description"));
  }

  gint n_pages = (size - 1) / page_size + 1;

  nimfx_candidates_set_page (candidates, CLAMP (first / page_size + 1, 1, n_pages),
                             n_pages, page_size);
  nimfx_candidates_select (candidates,
                           nimfx_mozc_sexp_get_int (window, "focused-index", 0) - first);
}

static void
apply_output (NimfxEngine         *engine,
              const NimfxMozcSexp *output)
{
  const NimfxMozcSexp *result = nimfx_mozc_sexp_lookup (output, "result");
  const gchar         *text   = nimfx_mozc_sexp_get_text (result, "value");

  if (text)
    nimfx_engine_commit (engine, text);

  apply_preedit (engine, output);
  apply_candidates (engine, output);
}

/* The program keeps what the user sees. */
static void
commit_preedit (NimfxEngine *engine)
{
  if (*nimfx_engine_get_preedit (engine))
    nimfx_engine_commit (engine, nimfx_engine_get_preedit (engine));

  nimfx_engine_set_preedit (engine, "", NULL, 0);
  nimfx_candidates_clear (nimfx_engine_get_candidates (engine));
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

  update_availability (engine, error);

  if (reply)
    apply_output (engine, output);
  else
    commit_preedit (engine);

  return g_strcmp0 (nimfx_mozc_sexp_get_text (output, "consumed"), "t") == 0;
}

static void
on_command_reply (const NimfxMozcSexp *reply,
                  const GError        *error,
                  gpointer             user_data)
{
  take_reply (user_data, reply, error);
}

static void
on_key_reply (const NimfxMozcSexp *reply,
              const GError        *error,
              gpointer             user_data)
{
  gboolean handled = take_reply (user_data, reply, error);

  nimfx_engine_finish_event (user_data, handled);
}

static gboolean
send_key (NimfxEngine       *engine,
          const gchar       *tokens,
          NimfxMozcReplyFunc callback)
{
  NimfxMozcSession *session = NIMFX_MOZC (engine)->session;
  g_autoptr(GError) error   = NULL;

  /* A helper that started again does not know this text. */
  if (!nimfx_mozc_session_is_open (session))
    commit_preedit (engine);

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

  return tokens && send_key (engine, tokens, on_key_reply) ?
    NIMFX_EVENT_PENDING : NIMFX_EVENT_NOT_HANDLED;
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

  if (has_keys || (*nimfx_engine_get_preedit (engine) && nimfx_mozc_session_is_open (session)))
    nimfx_mozc_session_send_key (session, "enter", NULL, NULL, NULL);

  commit_preedit (engine);
}

/* The helper has no command that selects a candidate, but a digit selects one of
 * the current page. */
static void
nimfx_mozc_select_candidate (NimfxEngine *engine,
                             guint        index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (index >= nimfx_candidates_get_length (nimfx_engine_get_candidates (engine)) ||
      index >= MAX_SHORTCUTS)
    return;

  g_autofree gchar *tokens = g_strdup_printf ("%u", '1' + index);

  send_key (engine, tokens, on_command_reply);
}

static void
nimfx_mozc_go_to_page (NimfxEngine *engine,
                       guint        page)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);
  gint             n_pages    = nimfx_candidates_get_n_pages (candidates);
  gint             steps      = CLAMP ((gint) page, 1, n_pages) -
                                (gint) nimfx_candidates_get_page (candidates);

  if (nimfx_candidates_get_length (candidates) == 0)
    return;

  for (gint i = 0; i < ABS (steps); i++)
    if (!send_key (engine, steps > 0 ? "pagedown" : "pageup", on_command_reply))
      break;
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

  mozc->session = nimfx_mozc_session_new (shared.helper);
}

static void
nimfx_mozc_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_mozc_session_free (NIMFX_MOZC (object)->session);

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

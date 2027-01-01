/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-test-ic.h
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


#ifndef __NIMFX_TEST_IC_H__
#define __NIMFX_TEST_IC_H__

#include "nimfx-engine-private.h"
#include "nimfx-key-syms.h"
#include "nimfx-server-private.h"
#include "nimfx-service-ic-private.h"
#include "nimfx-test-schemas.h"

/* For unit tests of engines and services: a program that records what the input
 * method does. A test links libnimfx-server-private.la, because the functions
 * of the private headers are not in the installed library. */

typedef void (*NimfxTestICCallback) (NimfxServiceIC *ic);

typedef struct
{
  NimfxServiceIC     parent_instance;
  GString           *text; /* Everything that was committed */
  GString           *log;  /* For example "commit(가) preedit(나,1) " */
  gchar             *preedit;
  NimfxPreeditAttr **attrs;
  gint               cursor_pos;
  gint               n_waiting;
  gboolean           handled;
  NimfxTestICCallback on_next_commit;
  NimfxTestICCallback on_next_preedit;
} NimfxTestIC;

typedef struct
{
  NimfxServiceICClass parent_class;
} NimfxTestICClass;

GType nimfx_test_ic_get_type (void);

G_DEFINE_TYPE (NimfxTestIC, nimfx_test_ic, NIMFX_TYPE_SERVICE_IC)

static void
nimfx_test_ic_call_once (NimfxServiceIC      *ic,
                         NimfxTestICCallback *slot)
{
  NimfxTestICCallback callback = *slot;

  *slot = NULL;
  if (callback)
    callback (ic);
}

static void
nimfx_test_ic_commit (NimfxServiceIC *ic,
                      const gchar    *text)
{
  NimfxTestIC *test = (NimfxTestIC *) ic;

  g_string_append (test->text, text);
  g_string_append_printf (test->log, "commit(%s) ", text);
  nimfx_test_ic_call_once (ic, &test->on_next_commit);
}

static void
nimfx_test_ic_preedit_start (NimfxServiceIC *ic)
{
  g_string_append (((NimfxTestIC *) ic)->log, "start ");
}

static void
nimfx_test_ic_preedit_changed (NimfxServiceIC    *ic,
                               const gchar       *text,
                               NimfxPreeditAttr **attrs,
                               gint               cursor_pos)
{
  NimfxTestIC *test = (NimfxTestIC *) ic;

  g_free (test->preedit);
  g_clear_pointer (&test->attrs, nimfx_preedit_attr_freev);
  test->preedit    = g_strdup (text);
  test->attrs      = nimfx_preedit_attrs_copy (attrs);
  test->cursor_pos = cursor_pos;
  g_string_append_printf (test->log, "preedit(%s,%d) ", text, cursor_pos);

  nimfx_test_ic_call_once (ic, &test->on_next_preedit);
}

static void
nimfx_test_ic_preedit_end (NimfxServiceIC *ic)
{
  g_string_append (((NimfxTestIC *) ic)->log, "end ");
}

static void
nimfx_test_ic_delete_surrounding (NimfxServiceIC *ic,
                                  gint            offset,
                                  gint            n_chars)
{
  g_string_append_printf (((NimfxTestIC *) ic)->log, "delete(%d,%d) ", offset, n_chars);
}

static void
nimfx_test_ic_beep (NimfxServiceIC *ic)
{
  g_string_append (((NimfxTestIC *) ic)->log, "beep ");
}

static void
nimfx_test_ic_init (NimfxTestIC *test)
{
  test->text    = g_string_new (NULL);
  test->log     = g_string_new (NULL);
  test->preedit = g_strdup ("");
}

static void
nimfx_test_ic_finalize (GObject *object)
{
  NimfxTestIC *test = (NimfxTestIC *) object;

  g_assert_cmpint (test->n_waiting, ==, 0);
  g_string_free (test->text, TRUE);
  g_string_free (test->log, TRUE);
  g_free (test->preedit);
  g_clear_pointer (&test->attrs, nimfx_preedit_attr_freev);

  G_OBJECT_CLASS (nimfx_test_ic_parent_class)->finalize (object);
}

static void
nimfx_test_ic_class_init (NimfxTestICClass *class)
{
  NimfxServiceICClass *ic_class = NIMFX_SERVICE_IC_CLASS (class);

  ic_class->emit_commit             = nimfx_test_ic_commit;
  ic_class->emit_preedit_start      = nimfx_test_ic_preedit_start;
  ic_class->emit_preedit_changed    = nimfx_test_ic_preedit_changed;
  ic_class->emit_preedit_end        = nimfx_test_ic_preedit_end;
  ic_class->emit_delete_surrounding = nimfx_test_ic_delete_surrounding;
  ic_class->emit_beep               = nimfx_test_ic_beep;

  G_OBJECT_CLASS (class)->finalize = nimfx_test_ic_finalize;
}

/* A popup that writes down what it shows, for example "show(가,0) hide " */
typedef struct
{
  GObject  parent_instance;
  GString *log;
} NimfxTestPopup;

typedef struct
{
  GObjectClass parent_class;
} NimfxTestPopupClass;

static void
nimfx_test_popup_show (NimfxPopup     *popup,
                       NimfxServiceIC *ic)
{
  gint         cursor_pos;
  const gchar *text = nimfx_service_ic_get_popup_text (ic, &cursor_pos);

  g_string_append_printf (((NimfxTestPopup *) popup)->log, "show(%s,%u) ", text ? text : "",
                          nimfx_candidates_get_length (nimfx_service_ic_get_candidates (ic)));
}

static void
nimfx_test_popup_hide (NimfxPopup                   *popup,
                       G_GNUC_UNUSED NimfxServiceIC *ic)
{
  g_string_append (((NimfxTestPopup *) popup)->log, "hide ");
}

static void
nimfx_test_popup_iface_init (NimfxPopupInterface *iface)
{
  iface->show = nimfx_test_popup_show;
  iface->hide = nimfx_test_popup_hide;
}

GType nimfx_test_popup_get_type (void);

G_DEFINE_TYPE_WITH_CODE (NimfxTestPopup, nimfx_test_popup, G_TYPE_OBJECT,
                         G_IMPLEMENT_INTERFACE (NIMFX_TYPE_POPUP, nimfx_test_popup_iface_init))

static void
nimfx_test_popup_init (NimfxTestPopup *popup)
{
  popup->log = g_string_new (NULL);
}

static void
nimfx_test_popup_finalize (GObject *object)
{
  g_string_free (((NimfxTestPopup *) object)->log, TRUE);
  G_OBJECT_CLASS (nimfx_test_popup_parent_class)->finalize (object);
}

static void
nimfx_test_popup_class_init (NimfxTestPopupClass *class)
{
  G_OBJECT_CLASS (class)->finalize = nimfx_test_popup_finalize;
}

/* A context without a server, that has only the given engine. */
G_GNUC_UNUSED static NimfxTestIC *
nimfx_test_ic_new (GType        engine_type,
                   const gchar *engine_id)
{
  NimfxTestIC *test = g_object_new (nimfx_test_ic_get_type (), NULL);

  nimfx_service_ic_add_engine (NIMFX_SERVICE_IC (test),
                               g_object_new (engine_type, "id", engine_id,
                                             "context", test, NULL));
  return test;
}

G_GNUC_UNUSED static void
nimfx_test_ic_free (NimfxTestIC *test)
{
  g_object_run_dispose (G_OBJECT (test));
  g_assert_finalize_object (test);
}

G_GNUC_UNUSED static void
nimfx_test_ic_reset (NimfxTestIC *test)
{
  nimfx_service_ic_reset (NIMFX_SERVICE_IC (test));
}

/* Compares what has happened since the last call. */
#define nimfx_test_ic_assert_log(test, expected) G_STMT_START { \
  g_assert_cmpstr (g_strchomp ((test)->log->str), ==, expected); \
  g_string_truncate ((test)->log, 0); \
} G_STMT_END

static void
nimfx_test_ic_answer (NimfxServiceIC *ic,
                      gboolean        handled,
                      G_GNUC_UNUSED gpointer user_data)
{
  ((NimfxTestIC *) ic)->n_waiting--;
  ((NimfxTestIC *) ic)->handled = handled;
}

/* The key codes of a US keyboard, which the Korean layouts are about */
static guint
nimfx_test_get_keycode (guint keyval)
{
  static const struct { guint first; const gchar *keys; const gchar *shifted; } rows[] = {
    { 10, "1234567890-=",  "!@#$%^&*()_+" }, { 24, "qwertyuiop[]", "QWERTYUIOP{}" },
    { 38, "asdfghjkl;'",   "ASDFGHJKL:\"" }, { 52, "zxcvbnm,./",   "ZXCVBNM<>?"   },
    { 65, " ",             " "            }
  };

  for (guint i = 0; keyval >= 0x20 && keyval < 0x7f && i < G_N_ELEMENTS (rows); i++)
  {
    const gchar *found = strchr (rows[i].keys, keyval);

    if (found)
      return rows[i].first + (found - rows[i].keys);
    if ((found = strchr (rows[i].shifted, keyval)))
      return rows[i].first + (found - rows[i].shifted);
  }

  return 0;
}

/* Does not wait for the answer. */
G_GNUC_UNUSED static void
nimfx_test_ic_send (NimfxTestIC *test,
                    guint        keyval,
                    guint        state)
{
  NimfxEvent event = { .key = { NIMFX_EVENT_KEY_PRESS, state, keyval,
                                nimfx_test_get_keycode (keyval) } };

  test->n_waiting++;
  nimfx_service_ic_filter_event (NIMFX_SERVICE_IC (test), &event, nimfx_test_ic_answer, NULL);
}

/* Runs the main loop until all keys are answered. */
G_GNUC_UNUSED static void
nimfx_test_ic_wait (NimfxTestIC *test)
{
  gint64 deadline = g_get_monotonic_time () + 20 * G_TIME_SPAN_SECOND;

  while (test->n_waiting > 0)
  {
    g_assert_cmpint (g_get_monotonic_time (), <, deadline);
    if (!g_main_context_iteration (NULL, FALSE))
      g_usleep (1000);
  }
}

/* Returns TRUE if the input method used the key. */
G_GNUC_UNUSED static gboolean
nimfx_test_ic_press (NimfxTestIC *test,
                     guint        keyval,
                     guint        state)
{
  nimfx_test_ic_send (test, keyval, state);
  nimfx_test_ic_wait (test);

  return test->handled;
}

G_GNUC_UNUSED static void
nimfx_test_ic_type (NimfxTestIC *test,
                    const gchar *keys)
{
  for (; *keys; keys++)
    nimfx_test_ic_press (test, *keys, 0);
}

/* Engines register their type with a module, as in the server. */
typedef struct
{
  GTypeModule parent_instance;
} NimfxTestModule;

typedef struct
{
  GTypeModuleClass parent_class;
} NimfxTestModuleClass;

GType nimfx_test_module_get_type (void);

G_DEFINE_TYPE (NimfxTestModule, nimfx_test_module, G_TYPE_TYPE_MODULE)

static gboolean
nimfx_test_module_load (G_GNUC_UNUSED GTypeModule *module)
{
  return TRUE;
}

static void
nimfx_test_module_unload (G_GNUC_UNUSED GTypeModule *module)
{
}

static void
nimfx_test_module_init (G_GNUC_UNUSED NimfxTestModule *module)
{
}

static void
nimfx_test_module_class_init (NimfxTestModuleClass *class)
{
  G_TYPE_MODULE_CLASS (class)->load   = nimfx_test_module_load;
  G_TYPE_MODULE_CLASS (class)->unload = nimfx_test_module_unload;
}

/* The arguments are the functions that every module exports. */
G_GNUC_UNUSED static GType
nimfx_test_register_engine (void  (* register_type) (GTypeModule *module),
                            GType (* get_type)      (void))
{
  GTypeModule *module = g_object_new (nimfx_test_module_get_type (), NULL);

  g_assert_true (g_type_module_use (module));
  register_type (module);

  return get_type ();
}

/* Loads a language into a server without a module. The schemas must be available. */
G_GNUC_UNUSED static NimfxLanguage *
nimfx_test_add_language (NimfxServer *server,
                         const gchar *engine_id,
                         GType        engine_type)
{
  NimfxLanguage *language = g_new0 (NimfxLanguage, 1);

  language->id       = g_strdup (engine_id);
  language->name     = g_strdup (engine_id);
  language->class    = g_type_class_ref (engine_type);
  language->settings = g_settings_new ("org.nimfx.engines");
  g_ptr_array_add (server->priv->languages, language);

  return language;
}

#endif /* __NIMFX_TEST_IC_H__ */

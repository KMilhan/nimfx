/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-server.c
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


#include "nimfx-module-private.h"
#include "nimfx-test-ic.h"

/* An engine that composes the letters that the user types, and enters them with
 * the space bar. "?" enters the text before the cursor again, "!" gets its answer
 * later, and "1" shows candidates. */
typedef struct
{
  NimfxEngine parent_instance;
  GString    *text;
} TestEngine;

typedef struct
{
  NimfxEngineClass parent_class;
} TestEngineClass;

static GType test_engine_get_type (void);
G_DEFINE_TYPE (TestEngine, test_engine, NIMFX_TYPE_ENGINE)

static void
test_engine_update (TestEngine *self)
{
  nimfx_engine_set_preedit (NIMFX_ENGINE (self), self->text->str, NULL, self->text->len);
}

static void
test_engine_reset (NimfxEngine *engine)
{
  TestEngine *self = (TestEngine *) engine;

  if (self->text->len > 0)
    nimfx_engine_commit (engine, self->text->str);
  g_string_truncate (self->text, 0);
  test_engine_update (self);
  nimfx_candidates_clear (nimfx_engine_get_candidates (engine));
}

static NimfxEventResult
test_engine_filter_event (NimfxEngine      *engine,
                          const NimfxEvent *event)
{
  TestEngine       *self   = (TestEngine *) engine;
  g_autofree gchar *before = NULL;
  const gchar      *surrounding;
  gint              cursor;

  switch (event->key.keyval)
  {
    case '!':
      return NIMFX_EVENT_PENDING;
    case '?':
      surrounding = nimfx_engine_get_surrounding (engine, &cursor);
      if (surrounding == NULL)
        return NIMFX_EVENT_NOT_HANDLED;
      before = g_utf8_substring (surrounding, 0, cursor);
      nimfx_engine_commit (engine, before);
      return NIMFX_EVENT_HANDLED;
    case '1':
      nimfx_candidates_append (nimfx_engine_get_candidates (engine), "one", NULL);
      nimfx_candidates_append (nimfx_engine_get_candidates (engine), "two", NULL);
      return NIMFX_EVENT_HANDLED;
    case ' ':
      if (self->text->len == 0)
        return NIMFX_EVENT_NOT_HANDLED;
      test_engine_reset (engine);
      return NIMFX_EVENT_HANDLED;
    default:
      if (event->key.keyval < 'a' || event->key.keyval > 'z')
        return NIMFX_EVENT_NOT_HANDLED;
      g_string_append_c (self->text, event->key.keyval);
      test_engine_update (self);
      return NIMFX_EVENT_HANDLED;
  }
}

static gboolean
test_engine_needs_surrounding (G_GNUC_UNUSED NimfxEngine *engine,
                               const NimfxEvent          *event)
{
  return event->key.keyval == '?';
}

static void
test_engine_set_method (NimfxEngine *engine,
                        const gchar *method_id)
{
  nimfx_engine_commit (engine, method_id);
}

static void
test_engine_init (TestEngine *self)
{
  self->text = g_string_new (NULL);
}

static void
test_engine_finalize (GObject *object)
{
  g_string_free (((TestEngine *) object)->text, TRUE);
  G_OBJECT_CLASS (test_engine_parent_class)->finalize (object);
}

static void
test_engine_class_init (TestEngineClass *class)
{
  NimfxEngineClass *engine_class = NIMFX_ENGINE_CLASS (class);

  G_OBJECT_CLASS (class)->finalize = test_engine_finalize;
  engine_class->filter_event       = test_engine_filter_event;
  engine_class->needs_surrounding  = test_engine_needs_surrounding;
  engine_class->reset              = test_engine_reset;
  engine_class->set_method         = test_engine_set_method;
}

/* Like the system keyboard, it leaves every key to the program. */
typedef struct
{
  NimfxEngine parent_instance;
} PlainEngine;

typedef struct
{
  NimfxEngineClass parent_class;
} PlainEngineClass;

static GType plain_engine_get_type (void);
G_DEFINE_TYPE (PlainEngine, plain_engine, NIMFX_TYPE_ENGINE)

static void
plain_engine_init (G_GNUC_UNUSED PlainEngine *self)
{
}

static void
plain_engine_class_init (G_GNUC_UNUSED PlainEngineClass *class)
{
}

/* A server with the system keyboard, Japanese and Korean */
typedef struct
{
  NimfxServer    *server;
  NimfxTestPopup *popup;
  GString        *tray; /* What the tray would show */
} Fixture;

#define SYSTEM   NIMFX_SYSTEM_KEYBOARD_ID
#define JAPANESE "test-ja"
#define KOREAN   "test-ko"

/* The default hotkeys */
#define SWITCH_LANGUAGE(test) nimfx_test_ic_press (test, NIMFX_KEY_space, NIMFX_SHIFT_MASK)
#define NEXT_LANGUAGE(test)   nimfx_test_ic_press (test, NIMFX_KEY_space, \
                                                   NIMFX_CONTROL_MASK | NIMFX_MOD1_MASK)

static void
on_engine_changed (G_GNUC_UNUSED NimfxServer *server,
                   const gchar               *engine_id,
                   const gchar               *icon_name,
                   GString                   *tray)
{
  if (engine_id == NULL)
    g_assert_cmpstr (icon_name, ==, "input-keyboard");

  g_string_append_printf (tray, "%s ", engine_id ? engine_id : "none");
}

static void
add_language (NimfxServer *server,
              const gchar *engine_id,
              GType        engine_type)
{
  NimfxLanguage    *language  = nimfx_test_add_language (server, engine_id, engine_type);
  g_autofree gchar *schema_id = g_strconcat ("org.nimfx.engines.", engine_id, NULL);

  g_object_unref (language->settings);
  language->settings = g_settings_new (schema_id);
}

static void
set_up (Fixture                    *f,
        G_GNUC_UNUSED gconstpointer data)
{
  f->server = g_object_new (NIMFX_TYPE_SERVER, NULL);
  f->tray   = g_string_new (NULL);
  f->popup  = g_object_new (nimfx_test_popup_get_type (), NULL);
  g_signal_connect (f->server, "engine-changed", G_CALLBACK (on_engine_changed), f->tray);
  g_settings_reset (f->server->priv->settings, "hidden-last-language");
  g_settings_reset (f->server->priv->engine_settings, "default-engine");

  nimfx_test_add_language (f->server, SYSTEM, plain_engine_get_type ());
  add_language (f->server, JAPANESE, test_engine_get_type ());
  add_language (f->server, KOREAN,   test_engine_get_type ());
  f->server->priv->popup = NIMFX_POPUP (f->popup);
}

static void
tear_down (Fixture                    *f,
           G_GNUC_UNUSED gconstpointer data)
{
  g_assert_cmpuint (f->server->priv->ics->len, ==, 0);
  f->server->priv->popup = NULL;
  g_assert_finalize_object (f->server);
  g_assert_finalize_object (f->popup);
  g_string_free (f->tray, TRUE);
}

/* A program that has the focus, with a language */
static NimfxTestIC *
new_program (const gchar *engine_id)
{
  NimfxTestIC *test = g_object_new (nimfx_test_ic_get_type (), NULL);

  nimfx_service_ic_focus_in (NIMFX_SERVICE_IC (test));
  if (engine_id)
    nimfx_service_ic_change_engine (NIMFX_SERVICE_IC (test), engine_id, NULL);
  g_string_truncate (test->log, 0);

  return test;
}

static void
run_main_loop (void)
{
  while (g_main_context_iteration (NULL, FALSE))
    ;
}

#define assert_log(string, expected) G_STMT_START { \
  g_assert_cmpstr (g_strchomp ((string)->str), ==, expected); \
  g_string_truncate (string, 0); \
} G_STMT_END

#define assert_language(test, expected) \
  g_assert_cmpstr (nimfx_service_ic_get_engine_id (NIMFX_SERVICE_IC (test)), ==, expected)

/* The composition of one program must neither show up in another one nor get lost
 * when the other one is used. */
static void
test_two_programs (G_GNUC_UNUSED Fixture      *f,
                   G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *a = new_program (KOREAN);
  NimfxTestIC *b = new_program (KOREAN);

  nimfx_test_ic_type (a, "ab");
  nimfx_test_ic_type (b, "c");
  nimfx_test_ic_assert_log (a, "start preedit(a,1) preedit(ab,2)");
  nimfx_test_ic_assert_log (b, "start preedit(c,1)");

  nimfx_test_ic_type (b, " ");
  nimfx_test_ic_assert_log (b, "commit(c) preedit(,0) end");
  nimfx_test_ic_type (a, "d ");
  nimfx_test_ic_assert_log (a, "preedit(abd,3) commit(abd) preedit(,0) end");

  /* The end of one program does not touch the other one. */
  nimfx_test_ic_type (a, "e");
  nimfx_test_ic_free (b);
  nimfx_test_ic_type (a, "f ");
  nimfx_test_ic_assert_log (a, "start preedit(e,1) preedit(ef,2) commit(ef) preedit(,0) end");
  nimfx_test_ic_free (a);
}

static void
test_focus_out_commits (Fixture                    *f,
                        G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *a = new_program (KOREAN);
  NimfxTestIC *b = g_object_new (nimfx_test_ic_get_type (), NULL);

  nimfx_test_ic_type (a, "a");
  g_string_truncate (f->tray, 0);

  /* Programs do not wait for each other, so this order is normal. */
  nimfx_service_ic_focus_in (NIMFX_SERVICE_IC (b));
  nimfx_service_ic_focus_out (NIMFX_SERVICE_IC (a));
  nimfx_test_ic_assert_log (a, "start preedit(a,1) commit(a) preedit(,0) end");
  nimfx_test_ic_assert_log (b, "");
  /* The tray goes on to show the program that has the focus. */
  assert_log (f->tray, SYSTEM);

  nimfx_service_ic_focus_out (NIMFX_SERVICE_IC (b));
  assert_log (f->tray, "none");

  nimfx_test_ic_free (a);
  nimfx_test_ic_free (b);
}

/* An engine that asks another process answers later. */
static void
test_keys_stay_in_order (G_GNUC_UNUSED Fixture      *f,
                         G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *a = new_program (KOREAN);
  NimfxTestIC *b = new_program (KOREAN);

  nimfx_test_ic_send (a, '!', 0);
  nimfx_test_ic_send (a, 'a', 0);
  nimfx_test_ic_send (a, ' ', 0);
  nimfx_test_ic_send (a, '!', 0);
  nimfx_test_ic_send (a, NIMFX_KEY_Return, 0);
  g_assert_cmpint (a->n_waiting, ==, 5);
  nimfx_test_ic_assert_log (a, "");

  /* This does not hold up other programs. */
  nimfx_test_ic_type (b, "b ");
  nimfx_test_ic_assert_log (b, "start preedit(b,1) commit(b) preedit(,0) end");

  NimfxEngine *engine = nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (a));

  nimfx_engine_finish_event (engine, TRUE);
  g_assert_cmpint (a->n_waiting, ==, 2);
  g_assert_true (a->handled);
  nimfx_test_ic_assert_log (a, "start preedit(a,1) commit(a) preedit(,0) end");
  nimfx_engine_finish_event (engine, TRUE);
  g_assert_cmpint (a->n_waiting, ==, 0);
  g_assert_false (a->handled);

  /* An answer that nobody waits for does no harm. */
  nimfx_engine_finish_event (engine, TRUE);

  nimfx_test_ic_free (a);
  nimfx_test_ic_free (b);
}

/* The program gets an answer to each key, also if the composition ends while the
 * engine is busy. */
static void
test_reset_answers_keys (G_GNUC_UNUSED Fixture      *f,
                         G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test = new_program (KOREAN);
  NimfxServiceIC *ic   = NIMFX_SERVICE_IC (test);
  void         (* ways[]) (NimfxServiceIC *ic) = { nimfx_service_ic_reset,
                                                   nimfx_service_ic_focus_out };

  for (guint i = 0; i < G_N_ELEMENTS (ways); i++)
  {
    nimfx_service_ic_focus_in (ic);
    nimfx_test_ic_send (test, '!', 0);
    nimfx_test_ic_send (test, NIMFX_KEY_Return, 0);
    ways[i] (ic);
    g_assert_cmpint (test->n_waiting, ==, 0);
    g_assert_true (test->handled);
    /* The late answer is not taken for the next key. */
    nimfx_test_ic_send (test, 'a', 0);
    nimfx_engine_finish_event (nimfx_service_ic_get_engine (ic), FALSE);
    g_assert_true (test->handled);
    nimfx_test_ic_assert_log (test, "start preedit(a,1)");
    nimfx_service_ic_reset (ic);
    nimfx_test_ic_assert_log (test, "commit(a) preedit(,0) end");
  }

  /* The program goes away. */
  nimfx_test_ic_send (test, '!', 0);
  nimfx_test_ic_send (test, 'a', 0);
  nimfx_test_ic_free (test);
}

/* A hotkey that comes while the engine is busy waits for its turn too. */
static void
test_hotkey_after_slow_key (G_GNUC_UNUSED Fixture      *f,
                            G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *test = new_program (KOREAN);

  nimfx_test_ic_send (test, 'a', 0);
  nimfx_test_ic_send (test, '!', 0);
  nimfx_test_ic_send (test, NIMFX_KEY_space, NIMFX_SHIFT_MASK);
  nimfx_test_ic_send (test, 'b', 0);
  assert_language (test, KOREAN);

  nimfx_engine_finish_event (nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (test)), TRUE);
  assert_language (test, SYSTEM);
  g_assert_cmpint (test->n_waiting, ==, 0);
  g_assert_false (test->handled);
  nimfx_test_ic_assert_log (test, "start preedit(a,1) commit(a) preedit(,0) end");

  nimfx_test_ic_free (test);
}

/* Someone who uses Korean and English never wants to pass through Japanese. */
static void
test_hotkey_switches_between_two (G_GNUC_UNUSED Fixture      *f,
                                  G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *test = new_program (KOREAN);

  for (guint i = 0; i < 3; i++)
  {
    g_assert_true (SWITCH_LANGUAGE (test));
    assert_language (test, SYSTEM);
    g_assert_true (SWITCH_LANGUAGE (test));
    assert_language (test, KOREAN);
  }

  /* After a switch to Japanese, the last two are Korean and Japanese. */
  nimfx_service_ic_change_engine (NIMFX_SERVICE_IC (test), JAPANESE, NULL);
  SWITCH_LANGUAGE (test);
  assert_language (test, KOREAN);
  SWITCH_LANGUAGE (test);
  assert_language (test, JAPANESE);

  /* The text goes into the program before the language changes. */
  nimfx_test_ic_type (test, "a");
  SWITCH_LANGUAGE (test);
  nimfx_test_ic_assert_log (test, "start preedit(a,1) commit(a) preedit(,0) end");

  /* In a new program, the last language is the one of the other program. */
  NimfxTestIC *other = new_program (NULL);
  assert_language (other, SYSTEM);
  SWITCH_LANGUAGE (other);
  assert_language (other, KOREAN);
  nimfx_test_ic_free (other);

  nimfx_test_ic_free (test);
}

/* Before the first use, the language of the desktop is the best guess. */
static void
test_first_hotkey (Fixture                    *f,
                   G_GNUC_UNUSED gconstpointer data)
{
  const struct { const gchar *desktop; const gchar *engine_id; } cases[] = {
    { "ko_KR.UTF-8:en", KOREAN }, { "ja_JP.UTF-8:ko", JAPANESE }, { "de_DE.UTF-8", JAPANESE }
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    g_setenv ("LANGUAGE", cases[i].desktop, TRUE);
    g_settings_reset (f->server->priv->settings, "hidden-last-language");

    NimfxTestIC *test = new_program (NULL);
    SWITCH_LANGUAGE (test);
    assert_language (test, cases[i].engine_id);
    nimfx_test_ic_free (test);
  }
  g_unsetenv ("LANGUAGE");
}

static void
test_overlapping_shortcuts (Fixture                    *f,
                            G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC   *test     = new_program (JAPANESE);
  NimfxLanguage *japanese = g_ptr_array_index (f->server->priv->languages, 1);
  NimfxLanguage *korean   = g_ptr_array_index (f->server->priv->languages, 2);
  const gchar   *hotkeys[] = { "<Shift> space", "Hangul", "<Control> Hangul", NULL };
  const gchar   *to_sys[]  = { "<Shift> <Lock> space", NULL };

  /* Older settings include Hangul in both lists. Lock does not distinguish shortcuts. */
  g_settings_set_strv (f->server->priv->settings, "hotkeys", hotkeys);
  korean->to_lang  = nimfx_key_newv (hotkeys);
  korean->to_sys   = nimfx_key_newv (hotkeys);
  japanese->to_sys = nimfx_key_newv (to_sys);

  g_assert_true (nimfx_test_ic_press (test, NIMFX_KEY_Hangul, 0));
  assert_language (test, KOREAN);
  g_assert_true (SWITCH_LANGUAGE (test));
  assert_language (test, JAPANESE);
  g_assert_true (nimfx_test_ic_press (test, NIMFX_KEY_space, NIMFX_SHIFT_MASK | NIMFX_LOCK_MASK));
  assert_language (test, KOREAN);
  g_assert_true (nimfx_test_ic_press (test, NIMFX_KEY_Hangul, NIMFX_CONTROL_MASK));
  assert_language (test, JAPANESE);
  g_assert_true (SWITCH_LANGUAGE (test));
  assert_language (test, KOREAN);
  g_assert_true (nimfx_test_ic_press (test, NIMFX_KEY_Hangul, 0));
  assert_language (test, SYSTEM);

  g_settings_reset (f->server->priv->settings, "hotkeys");
  nimfx_test_ic_free (test);
}

static gboolean
filter_key (NimfxTestIC    *test,
            NimfxEventType  type,
            guint           keyval,
            guint           state)
{
  NimfxEvent event = { .key = { type, state, keyval, nimfx_test_get_keycode (keyval) } };

  if (type == NIMFX_EVENT_KEY_RELEASE)
    event.key.state |= NIMFX_RELEASE_MASK;

  test->n_waiting++;
  nimfx_service_ic_filter_event (NIMFX_SERVICE_IC (test), &event, nimfx_test_ic_answer, NULL);
  nimfx_test_ic_wait (test);

  return test->handled;
}

static void
release_key (NimfxTestIC *test,
             guint        keyval,
             guint        state)
{
  g_assert_false (filter_key (test, NIMFX_EVENT_KEY_RELEASE, keyval, state));
}

static void
test_space_before_shift (G_GNUC_UNUSED Fixture      *f,
                         G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *test = new_program (SYSTEM);

  g_assert_false (nimfx_test_ic_press (test, NIMFX_KEY_space, 0));
  g_assert_false (nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0));
  release_key (test, NIMFX_KEY_space, NIMFX_SHIFT_MASK);
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK);
  assert_language (test, SYSTEM);

  nimfx_test_ic_free (test);
}

static void
test_held_shortcuts (Fixture                    *f,
                     G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test   = new_program (KOREAN);
  NimfxServiceIC *ic     = NIMFX_SERVICE_IC (test);
  NimfxLanguage  *korean = g_ptr_array_index (f->server->priv->languages, 2);
  const gchar    *keys[] = { "Hangul", NULL };

  korean->to_lang = nimfx_key_newv (keys);

  /* Release Shift first, then press Hangul while Space is still down. */
  g_assert_true (SWITCH_LANGUAGE (test));
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK);
  assert_language (test, SYSTEM);
  g_assert_true (nimfx_test_ic_press (test, NIMFX_KEY_Hangul, 0));
  assert_language (test, KOREAN);
  g_assert_true (filter_key (test, NIMFX_EVENT_KEY_REPEAT, NIMFX_KEY_space, 0));
  g_assert_true (filter_key (test, NIMFX_EVENT_KEY_RELEASE, NIMFX_KEY_space, 0));
  g_assert_true (filter_key (test, NIMFX_EVENT_KEY_RELEASE, NIMFX_KEY_Hangul, 0));
  assert_language (test, KOREAN);
  nimfx_test_ic_assert_log (test, "");

  /* A fresh press supersedes a missing release. */
  g_assert_true (SWITCH_LANGUAGE (test));
  g_assert_false (nimfx_test_ic_press (test, NIMFX_KEY_space, 0));
  release_key (test, NIMFX_KEY_space, 0);

  g_assert_true (SWITCH_LANGUAGE (test));
  nimfx_service_ic_focus_out (ic);
  nimfx_service_ic_focus_in (ic);
  release_key (test, NIMFX_KEY_space, 0);
  nimfx_test_ic_free (test);
}

static void
test_shortcut_release_pairs (G_GNUC_UNUSED Fixture      *f,
                             G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test = new_program (KOREAN);
  NimfxServiceIC *ic = NIMFX_SERVICE_IC (test);

  g_assert_true (SWITCH_LANGUAGE (test));
  for (guint i = 0; i < 3; i++)
  {
    guint state = i == 0 ? NIMFX_SHIFT_MASK : 0;
    g_assert_true (filter_key (test, NIMFX_EVENT_KEY_RELEASE, NIMFX_KEY_space, state));
    g_assert_true (filter_key (test, NIMFX_EVENT_KEY_REPEAT, NIMFX_KEY_space, state));
    assert_language (test, SYSTEM);
  }
  g_assert_true (filter_key (test, NIMFX_EVENT_KEY_RELEASE, NIMFX_KEY_space, 0));
  g_assert_false (nimfx_test_ic_press (test, NIMFX_KEY_space, 0));
  release_key (test, NIMFX_KEY_space, 0);
  g_assert_false (filter_key (test, NIMFX_EVENT_KEY_REPEAT, NIMFX_KEY_space, NIMFX_SHIFT_MASK));
  assert_language (test, SYSTEM);

  g_assert_true (SWITCH_LANGUAGE (test));
  g_assert_true (filter_key (test, NIMFX_EVENT_KEY_RELEASE, NIMFX_KEY_space, 0));
  nimfx_service_ic_focus_out (ic);
  nimfx_service_ic_focus_in (ic);
  g_assert_false (filter_key (test, NIMFX_EVENT_KEY_REPEAT, NIMFX_KEY_space, 0));
  assert_language (test, KOREAN);
  nimfx_test_ic_free (test);
}

static void
test_shift_shortcut (Fixture                    *f,
                     G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test    = new_program (NULL);
  NimfxServiceIC *ic      = NIMFX_SERVICE_IC (test);
  const gchar    *keys[]  = { "Shift_L", "Shift_R", NULL };
  NimfxLanguage  *chinese = nimfx_test_add_language (f->server, "test-zh", test_engine_get_type ());

  chinese->to_lang = nimfx_key_newv (keys);
  chinese->to_sys  = nimfx_key_newv (keys);
  g_assert_false (nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0));
  assert_language (test, SYSTEM);
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK);
  assert_language (test, "test-zh");
  g_assert_false (nimfx_test_ic_press (test, NIMFX_KEY_Shift_R, 0));
  assert_language (test, "test-zh");
  release_key (test, NIMFX_KEY_Shift_R, 0);
  assert_language (test, SYSTEM);

  /* A client may miss a release. The next press starts a new tap. */
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK);
  assert_language (test, "test-zh");
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_R, 0);
  release_key (test, NIMFX_KEY_Shift_R, NIMFX_SHIFT_MASK);
  assert_language (test, SYSTEM);

  /* An uppercase letter, a shortcut and a second Shift all cancel the tap. */
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  g_assert_false (nimfx_test_ic_press (test, 'A', NIMFX_SHIFT_MASK));
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_R, NIMFX_SHIFT_MASK);
  release_key (test, NIMFX_KEY_Shift_R, NIMFX_SHIFT_MASK);
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK);
  assert_language (test, SYSTEM);
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, NIMFX_CONTROL_MASK);
  release_key (test, NIMFX_KEY_Shift_L, 0);
  assert_language (test, SYSTEM);
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_R, NIMFX_SHIFT_MASK);
  release_key (test, NIMFX_KEY_Shift_R, NIMFX_SHIFT_MASK);
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK);
  assert_language (test, SYSTEM);

  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK | NIMFX_BUTTON1_MASK);
  assert_language (test, SYSTEM);
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  g_usleep (550 * G_TIME_SPAN_MILLISECOND);
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK);
  assert_language (test, SYSTEM);

  nimfx_service_ic_change_engine (ic, JAPANESE, NULL);
  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  g_assert_true (SWITCH_LANGUAGE (test));
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK);
  assert_language (test, JAPANESE);

  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  nimfx_service_ic_focus_out (ic);
  nimfx_service_ic_focus_in (ic);
  release_key (test, NIMFX_KEY_Shift_L, 0);
  assert_language (test, JAPANESE);
  nimfx_service_ic_set_password_mode (ic, TRUE);
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  nimfx_service_ic_set_password_mode (ic, FALSE);
  release_key (test, NIMFX_KEY_Shift_L, 0);
  assert_language (test, JAPANESE);

  /* An explicit two-Shift shortcut is distinct from tapping either key alone. */
  NimfxLanguage *korean = g_ptr_array_index (f->server->priv->languages, 2);
  const gchar *both[] = { "<Shift> Shift_R", NULL };
  korean->to_lang = nimfx_key_newv (both);
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_L, 0);
  nimfx_test_ic_press (test, NIMFX_KEY_Shift_R, NIMFX_SHIFT_MASK);
  release_key (test, NIMFX_KEY_Shift_R, NIMFX_SHIFT_MASK);
  release_key (test, NIMFX_KEY_Shift_L, NIMFX_SHIFT_MASK);
  assert_language (test, KOREAN);

  nimfx_test_ic_press (test, NIMFX_KEY_Shift_R, 0);
  nimfx_server_unload_language (f->server, 3);
  release_key (test, NIMFX_KEY_Shift_R, 0);
  assert_language (test, KOREAN);
  nimfx_test_ic_free (test);
}

static void
test_hotkey_for_the_next (G_GNUC_UNUSED Fixture      *f,
                          G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *test = new_program (NULL);

  g_assert_true (NEXT_LANGUAGE (test));
  assert_language (test, JAPANESE);
  NEXT_LANGUAGE (test);
  assert_language (test, KOREAN);
  NEXT_LANGUAGE (test);
  assert_language (test, SYSTEM);

  nimfx_test_ic_free (test);
}

static void
test_shortcut_respects_case (Fixture                    *f,
                             G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC   *test     = new_program (NULL);
  NimfxLanguage *korean   = g_ptr_array_index (f->server->priv->languages, 2);
  const gchar   *nicks[]  = { "<Control> <Mod1> j", "<Shift> J", NULL };
  const gchar   *escape[] = { "Escape", NULL };

  korean->to_lang = nimfx_key_newv (nicks);
  korean->to_sys  = nimfx_key_newv (escape);

  g_assert_false (nimfx_test_ic_press (test, NIMFX_KEY_j, 0));
  g_assert_false (nimfx_test_ic_press (test, NIMFX_KEY_J, 0));
  assert_language (test, SYSTEM);
  g_assert_true (nimfx_test_ic_press (test, NIMFX_KEY_j, NIMFX_CONTROL_MASK | NIMFX_MOD1_MASK));
  assert_language (test, KOREAN);

  /* Escape also has a meaning in the program, for example in vi. */
  g_assert_false (nimfx_test_ic_press (test, NIMFX_KEY_Escape, 0));
  assert_language (test, SYSTEM);
  g_assert_true (nimfx_test_ic_press (test, NIMFX_KEY_J, NIMFX_SHIFT_MASK));
  assert_language (test, KOREAN);

  nimfx_test_ic_free (test);
}

static void
test_password_mode (Fixture                    *f,
                    G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test = new_program (KOREAN);
  NimfxServiceIC *ic   = NIMFX_SERVICE_IC (test);

  nimfx_test_ic_type (test, "a");
  g_string_truncate (f->tray, 0);
  nimfx_service_ic_set_password_mode (ic, TRUE);
  nimfx_test_ic_assert_log (test, "start preedit(a,1) commit(a) preedit(,0) end");
  assert_log (f->tray, SYSTEM);

  g_assert_false (nimfx_test_ic_press (test, 'b', 0));
  /* Shift+Space would enter an invisible space. */
  g_assert_true (SWITCH_LANGUAGE (test));
  g_assert_true (NEXT_LANGUAGE (test));
  assert_language (test, KOREAN);
  nimfx_test_ic_assert_log (test, "");

  nimfx_service_ic_set_password_mode (ic, FALSE);
  assert_log (f->tray, KOREAN);
  g_assert_true (nimfx_test_ic_press (test, 'b', 0));
  nimfx_service_ic_reset (ic);

  nimfx_test_ic_free (test);
}

/* The menu of the tray takes the focus before it changes the language. */
static void
test_tray_changes_language (Fixture                    *f,
                            G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *a = new_program (KOREAN);
  NimfxTestIC *b = new_program (SYSTEM);

  nimfx_service_ic_focus_out (NIMFX_SERVICE_IC (b));
  nimfx_server_change_engine (f->server, JAPANESE, "a method");
  assert_language (b, JAPANESE);
  nimfx_test_ic_assert_log (b, "commit(a method)");
  /* The other program keeps its language. */
  assert_language (a, KOREAN);
  nimfx_test_ic_assert_log (a, "");

  nimfx_test_ic_free (b);
  nimfx_server_change_engine (f->server, JAPANESE, NULL);
  assert_language (a, KOREAN);

  nimfx_test_ic_free (a);
}

static void
test_tray_keeps_pending_keys (Fixture                    *f,
                              G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *test   = new_program (JAPANESE);
  NimfxEngine *engine = nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (test));

  nimfx_test_ic_send (test, '!', 0);
  nimfx_test_ic_send (test, 'a', 0);
  nimfx_server_change_engine (f->server, JAPANESE, NULL);
  g_assert_cmpint (test->n_waiting, ==, 2);

  /* The menu can still list a language that the user just turned off. */
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*not loaded*");
  nimfx_server_change_engine (f->server, "missing", NULL);
  g_test_assert_expected_messages ();
  nimfx_test_ic_send (test, '!', 0);
  g_assert_cmpint (test->n_waiting, ==, 3);
  nimfx_engine_finish_event (engine, FALSE);
  g_assert_cmpint (test->n_waiting, ==, 1);
  nimfx_test_ic_assert_log (test, "start preedit(a,1)");
  nimfx_engine_finish_event (engine, TRUE);
  g_assert_cmpint (test->n_waiting, ==, 0);
  g_assert_true (test->handled);

  nimfx_test_ic_send (test, '!', 0);
  nimfx_server_change_engine (f->server, KOREAN, NULL);
  g_assert_cmpint (test->n_waiting, ==, 0);
  nimfx_test_ic_assert_log (test, "commit(a) preedit(,0) end");
  assert_language (test, KOREAN);
  nimfx_test_ic_free (test);
}

static void
test_tray_changes_method (Fixture                    *f,
                          G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC *test   = new_program (JAPANESE);
  NimfxEngine *engine = nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (test));

  /* With no pending key, the engine can keep composing. */
  nimfx_test_ic_type (test, "a");
  nimfx_server_change_engine (f->server, JAPANESE, "first");
  nimfx_test_ic_assert_log (test, "start preedit(a,1) commit(first)");

  nimfx_test_ic_send (test, '!', 0);
  nimfx_test_ic_send (test, 'b', 0);
  nimfx_server_change_engine (f->server, JAPANESE, "second");
  g_assert_cmpint (test->n_waiting, ==, 0);
  g_assert_true (test->handled);
  nimfx_test_ic_assert_log (test, "commit(a) preedit(,0) end commit(second)");

  nimfx_test_ic_send (test, '!', 0);
  nimfx_test_ic_send (test, 'c', 0);
  nimfx_engine_finish_event (engine, TRUE);
  g_assert_cmpint (test->n_waiting, ==, 0);
  nimfx_test_ic_assert_log (test, "start preedit(c,1)");
  nimfx_test_ic_free (test);
}

static void
test_default_engine (Fixture                    *f,
                     G_GNUC_UNUSED gconstpointer data)
{
  g_settings_set_string (f->server->priv->engine_settings, "default-engine", KOREAN);

  NimfxTestIC *test = new_program (NULL);

  assert_language (test, KOREAN);
  nimfx_test_ic_type (test, "a");
  nimfx_test_ic_assert_log (test, "start preedit(a,1)");

  /* The user turns the language off. */
  nimfx_server_unload_language (f->server, 2);
  nimfx_test_ic_assert_log (test, "commit(a) preedit(,0) end");
  assert_language (test, SYSTEM);
  g_assert_false (nimfx_test_ic_press (test, 'a', 0));

  nimfx_test_ic_free (test);
}

static void
test_clear_empty_page (void)
{
  NimfxTestIC     *test = nimfx_test_ic_new (test_engine_get_type (), KOREAN);
  NimfxCandidates *list = nimfx_service_ic_get_candidates (NIMFX_SERVICE_IC (test));

  nimfx_candidates_set_page (list, 3, 3, 5);
  nimfx_candidates_clear (list);
  nimfx_candidates_append (list, "one", NULL);
  g_assert_cmpuint (nimfx_candidates_get_page (list), ==, 1);
  g_assert_cmpuint (nimfx_candidates_get_n_pages (list), ==, 1);
  g_assert_cmpuint (nimfx_candidates_get_page_size (list), ==, 1);
  g_assert_cmpint (nimfx_candidates_get_selected (list), ==, -1);

  nimfx_test_ic_free (test);
}

static void
test_popup (Fixture                    *f,
            G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test = new_program (KOREAN);
  NimfxServiceIC *ic   = NIMFX_SERVICE_IC (test);

  /* The program shows the text itself. */
  nimfx_test_ic_type (test, "a");
  run_main_loop ();
  assert_log (f->popup->log, "");

  /* The program gets the answer first. All changes of a key come at once. */
  nimfx_test_ic_type (test, "1");
  assert_log (f->popup->log, "");
  run_main_loop ();
  assert_log (f->popup->log, "show(,2)");
  nimfx_test_ic_type (test, " ");
  run_main_loop ();
  assert_log (f->popup->log, "hide");

  /* The program cannot show the text. */
  nimfx_service_ic_set_use_preedit (ic, FALSE);
  g_string_truncate (test->log, 0);
  nimfx_test_ic_type (test, "ab");
  run_main_loop ();
  assert_log (f->popup->log, "show(ab,0)");
  nimfx_test_ic_assert_log (test, "");

  /* Another program gets the focus. */
  NimfxTestIC *other = new_program (KOREAN);
  run_main_loop ();
  assert_log (f->popup->log, "hide");
  nimfx_test_ic_type (test, "c");
  run_main_loop ();
  assert_log (f->popup->log, "");

  /* A program must not leave the popup behind. */
  nimfx_test_ic_type (other, "1");
  run_main_loop ();
  assert_log (f->popup->log, "show(,2)");
  nimfx_test_ic_free (other);
  assert_log (f->popup->log, "hide");

  nimfx_test_ic_free (test);
}

/* A program whose own popup stops working */
typedef struct
{
  NimfxTestIC parent_instance;
  NimfxPopup *popup;
} PopupIC;

typedef struct
{
  NimfxTestICClass parent_class;
} PopupICClass;

static GType popup_ic_get_type (void);
G_DEFINE_TYPE (PopupIC, popup_ic, nimfx_test_ic_get_type ())

static NimfxPopup *
popup_ic_get_popup (NimfxServiceIC *ic)
{
  return ((PopupIC *) ic)->popup;
}

static void
popup_ic_init (G_GNUC_UNUSED PopupIC *ic)
{
}

static void
popup_ic_class_init (PopupICClass *class)
{
  NIMFX_SERVICE_IC_CLASS (class)->get_popup = popup_ic_get_popup;
}

static void
test_other_popup (Fixture                    *f,
                  G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestPopup *own  = g_object_new (nimfx_test_popup_get_type (), NULL);
  NimfxTestIC    *test = g_object_new (popup_ic_get_type (), NULL);
  NimfxServiceIC *ic   = NIMFX_SERVICE_IC (test);

  ((PopupIC *) test)->popup = NIMFX_POPUP (own);
  nimfx_service_ic_focus_in (ic);
  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  nimfx_test_ic_type (test, "a1");
  run_main_loop ();
  assert_log (own->log, "show(,2)");
  assert_log (f->popup->log, "");

  /* The popup of the server takes over. */
  ((PopupIC *) test)->popup = NULL;
  nimfx_service_ic_update_popup (ic);
  run_main_loop ();
  assert_log (f->popup->log, "show(,2)");
  nimfx_test_ic_type (test, " ");
  run_main_loop ();
  assert_log (f->popup->log, "hide");
  assert_log (own->log, "");

  nimfx_test_ic_free (test);
  g_assert_finalize_object (own);
}

/* A context that its service drops when the program gets a text */
typedef struct
{
  NimfxTestIC parent_instance;
} ShortIC;

typedef struct
{
  NimfxTestICClass parent_class;
} ShortICClass;

static GType short_ic_get_type (void);
G_DEFINE_TYPE (ShortIC, short_ic, nimfx_test_ic_get_type ())

static void
short_ic_commit (NimfxServiceIC            *ic,
                 G_GNUC_UNUSED const gchar *text)
{
  g_object_unref (ic);
}

static void
short_ic_init (G_GNUC_UNUSED ShortIC *ic)
{
}

static void
short_ic_class_init (ShortICClass *class)
{
  NIMFX_SERVICE_IC_CLASS (class)->emit_commit = short_ic_commit;
}

static void
test_unload_during_commit (Fixture                    *f,
                           G_GNUC_UNUSED gconstpointer data)
{
  gpointer     first = g_object_new (short_ic_get_type (), NULL);
  NimfxTestIC *last  = new_program (KOREAN);

  g_object_add_weak_pointer (first, &first);
  nimfx_service_ic_change_engine (first, KOREAN, NULL);
  nimfx_test_ic_type (first, "x");
  nimfx_test_ic_type (last, "y");
  nimfx_server_unload_language (f->server, 2);
  g_assert_null (first);
  assert_language (last, SYSTEM);
  nimfx_test_ic_assert_log (last, "start preedit(y,1) commit(y) preedit(,0) end");
  nimfx_test_ic_free (last);
}

/* The programs get the texts that are being composed when the server ends. */
static void
test_end_keeps_text (Fixture                    *f,
                     G_GNUC_UNUSED gconstpointer data)
{
  gpointer     first = g_object_new (short_ic_get_type (), NULL);
  NimfxTestIC *a     = new_program (KOREAN);
  NimfxTestIC *b     = new_program (KOREAN);

  g_object_add_weak_pointer (first, &first);
  nimfx_service_ic_change_engine (first, KOREAN, NULL);
  nimfx_test_ic_type (first, "x");
  nimfx_test_ic_type (a, "ab");
  nimfx_test_ic_type (b, "c");
  g_string_truncate (a->log, 0);
  g_string_truncate (b->log, 0);

  f->server->priv->popup = NULL; /* It is not a service. */
  g_assert_finalize_object (f->server);
  g_assert_null (first);
  nimfx_test_ic_assert_log (a, "commit(ab) preedit(,0) end");
  nimfx_test_ic_assert_log (b, "commit(c) preedit(,0) end");

  nimfx_test_ic_free (a);
  nimfx_test_ic_free (b);
  f->server = g_object_new (NIMFX_TYPE_SERVER, NULL); /* For tear_down () */
}

static void
test_surrounding_text (G_GNUC_UNUSED Fixture      *f,
                       G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test  = new_program (KOREAN);
  NimfxServiceIC *ic    = NIMFX_SERVICE_IC (test);
  NimfxEvent      event = { .key = { NIMFX_EVENT_KEY_PRESS, 0, '?', 0 } };
  const struct { const gchar *text; gint length; gint cursor; const gchar *log; } cases[] = {
    { "한글 테스트", -1,  2, "commit(한글)"   },
    { "가나다",       6,  1, "commit(가)"     },
    { "가나다",       6,  9, "commit(가나)"   }, /* behind the end */
    { "가나다",      -1, -1, ""               }, /* before the start */
    { "가나다",       0,  1, ""               },
    { "가나다",       4,  1, ""               }, /* cuts a character in two */
    { NULL,           0,  0, ""               }, /* The program does not tell it. */
  };

  g_assert_true (nimfx_service_ic_needs_surrounding (ic, &event));
  event.key.keyval = 'a';
  g_assert_false (nimfx_service_ic_needs_surrounding (ic, &event));

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    nimfx_service_ic_set_surrounding (ic, cases[i].text, cases[i].length, cases[i].cursor);
    nimfx_test_ic_type (test, "?");
    nimfx_test_ic_assert_log (test, cases[i].log);
  }

  nimfx_test_ic_free (test);
}

static void
test_negative_length (Fixture *f,
                      G_GNUC_UNUSED gconstpointer data)
{
  if (g_test_subprocess ())
  {
    g_assert_nonnull (f->server);
    nimfx_service_ic_set_surrounding (NIMFX_SERVICE_IC (new_program (KOREAN)), "abc", -2, 0);
    return;
  }

  g_test_trap_subprocess (NULL, 0, 0);
  g_test_trap_assert_failed ();
  g_test_trap_assert_stderr ("*len >= -1*");
}

static void
record_event_handled (G_GNUC_UNUSED NimfxServiceIC *ic,
                      gboolean                      handled,
                      gpointer                      user_data)
{
  *(gboolean *) user_data = handled;
}

static void
test_shortcut_release_swallowed_after_modifier_up (Fixture                    *f,
                                                   G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test    = new_program (KOREAN);
  NimfxServiceIC *ic      = NIMFX_SERVICE_IC (test);
  NimfxEvent      ev      = { 0 };
  gboolean        handled = FALSE;

  (void) f;

  /* Press Shift+Space to switch, release Shift first, then release Space.
   * The matching Space release must be swallowed rather than leaked to the engine. */
  ev.key.type             = NIMFX_EVENT_KEY_PRESS;
  ev.key.state            = NIMFX_SHIFT_MASK;
  ev.key.keyval           = NIMFX_KEY_space;
  ev.key.hardware_keycode = 65;
  nimfx_service_ic_filter_event (ic, &ev, record_event_handled, &handled);
  g_assert_true (handled);
  assert_language (test, SYSTEM);

  ev.key.type             = NIMFX_EVENT_KEY_RELEASE;
  ev.key.state            = 0;
  ev.key.keyval           = NIMFX_KEY_space;
  ev.key.hardware_keycode = 65;
  handled                 = FALSE;
  nimfx_service_ic_filter_event (ic, &ev, record_event_handled, &handled);
  g_assert_true (handled);

  /* Subsequent unrelated release is not swallowed. */
  handled = TRUE;
  nimfx_service_ic_filter_event (ic, &ev, record_event_handled, &handled);
  g_assert_false (handled);

  /* hardware_keycode 0 with keyval 0 must never be swallowed. */
  ev.key.type             = NIMFX_EVENT_KEY_RELEASE;
  ev.key.state            = 0;
  ev.key.keyval           = 0;
  ev.key.hardware_keycode = 0;
  handled                 = TRUE;
  nimfx_service_ic_filter_event (ic, &ev, record_event_handled, &handled);
  g_assert_false (handled);

  /* Virtual keyboard shortcut (hardware_keycode 0, keyval space) swallows release. */
  ev.key.type             = NIMFX_EVENT_KEY_PRESS;
  ev.key.state            = NIMFX_SHIFT_MASK;
  ev.key.keyval           = NIMFX_KEY_space;
  ev.key.hardware_keycode = 0;
  handled                 = FALSE;
  nimfx_service_ic_filter_event (ic, &ev, record_event_handled, &handled);
  g_assert_true (handled);
  assert_language (test, KOREAN);

  ev.key.type             = NIMFX_EVENT_KEY_RELEASE;
  ev.key.state            = 0;
  ev.key.keyval           = NIMFX_KEY_space;
  ev.key.hardware_keycode = 0;
  handled                 = FALSE;
  nimfx_service_ic_filter_event (ic, &ev, record_event_handled, &handled);
  g_assert_true (handled);

  handled = TRUE;
  nimfx_service_ic_filter_event (ic, &ev, record_event_handled, &handled);
  g_assert_false (handled);

  nimfx_test_ic_free (test);
}

typedef struct
{
  NimfxEngine parent_instance;
  gchar      *marker;
  gboolean    armed;
} ReentrantEngine;

typedef struct
{
  NimfxEngineClass parent_class;
} ReentrantEngineClass;

static GType reentrant_engine_get_type (void);
G_DEFINE_TYPE (ReentrantEngine, reentrant_engine, NIMFX_TYPE_ENGINE)

static void
reentrant_engine_touch (NimfxEngine *engine)
{
  ReentrantEngine *self = (ReentrantEngine *) engine;

  if (!self->armed)
    return;
  self->armed = FALSE;
  nimfx_engine_commit (engine, "bye");
  /* Safe only while NimfxEngine holds a strong ref across the vfunc call. */
  g_assert_cmpstr (self->marker, ==, "live");
  g_assert_nonnull (nimfx_engine_get_id (engine));
}

static NimfxEventResult
reentrant_engine_filter_event (NimfxEngine             *engine,
                               G_GNUC_UNUSED const NimfxEvent *event)
{
  reentrant_engine_touch (engine);
  return NIMFX_EVENT_HANDLED;
}

static void
reentrant_engine_reset (NimfxEngine *engine)
{
  reentrant_engine_touch (engine);
}

static void
reentrant_engine_set_method (NimfxEngine             *engine,
                             G_GNUC_UNUSED const gchar *method_id)
{
  reentrant_engine_touch (engine);
}

static void
reentrant_engine_select_candidate (NimfxEngine        *engine,
                                   G_GNUC_UNUSED guint index)
{
  reentrant_engine_touch (engine);
}

static void
reentrant_engine_go_to_page (NimfxEngine        *engine,
                             G_GNUC_UNUSED guint page)
{
  reentrant_engine_touch (engine);
}

static void
reentrant_engine_init (ReentrantEngine *self)
{
  self->marker = g_strdup ("live");
}

static void
reentrant_engine_finalize (GObject *object)
{
  g_free (((ReentrantEngine *) object)->marker);
  G_OBJECT_CLASS (reentrant_engine_parent_class)->finalize (object);
}

static void
reentrant_engine_class_init (ReentrantEngineClass *class)
{
  NimfxEngineClass *engine_class = NIMFX_ENGINE_CLASS (class);

  G_OBJECT_CLASS (class)->finalize = reentrant_engine_finalize;
  engine_class->filter_event       = reentrant_engine_filter_event;
  engine_class->reset              = reentrant_engine_reset;
  engine_class->set_method         = reentrant_engine_set_method;
  engine_class->select_candidate   = reentrant_engine_select_candidate;
  engine_class->go_to_page         = reentrant_engine_go_to_page;
}

static void
test_engine_retained_across_vfuncs (Fixture                    *f,
                                    G_GNUC_UNUSED gconstpointer data)
{
  nimfx_test_add_language (f->server, "test-re", reentrant_engine_get_type ());

  for (guint mode = 0; mode < 5; mode++)
  {
    ShortIC        *short_ic    = g_object_new (short_ic_get_type (), NULL);
    NimfxServiceIC *ic          = NIMFX_SERVICE_IC (short_ic);
    gpointer        weak_ic     = ic;
    gpointer        weak_engine;
    NimfxEngine    *engine;
    NimfxEvent      ev          = { .key = { NIMFX_EVENT_KEY_PRESS, 0, 'a', 0 } };
    gboolean        handled     = FALSE;

    g_object_add_weak_pointer (G_OBJECT (ic), &weak_ic);
    nimfx_service_ic_focus_in (ic);
    nimfx_service_ic_change_engine (ic, "test-re", NULL);
    engine = nimfx_service_ic_get_engine (ic);
    weak_engine = engine;
    g_object_add_weak_pointer (G_OBJECT (engine), &weak_engine);
    ((ReentrantEngine *) engine)->armed = TRUE;

    switch (mode)
    {
      case 0: nimfx_service_ic_filter_event (ic, &ev, record_event_handled, &handled); break;
      case 1: nimfx_service_ic_reset (ic); break;
      case 2: nimfx_service_ic_change_engine (ic, "test-re", "m1"); break;
      case 3: nimfx_service_ic_select_candidate (ic, 0); break;
      case 4: nimfx_service_ic_go_to_page (ic, 2); break;
    }

    g_assert_null (weak_ic);
    g_assert_null (weak_engine);
  }
}

typedef enum
{
  PREEDIT_HOOK_NONE,
  PREEDIT_HOOK_DISABLE_PREEDIT,
  PREEDIT_HOOK_CHANGE_ENGINE,
  PREEDIT_HOOK_RESET,
  PREEDIT_HOOK_REPLACE,
  PREEDIT_HOOK_REOPEN,
  PREEDIT_HOOK_DISPOSE_ON_CLEAR,
  PREEDIT_HOOK_DISPOSE_IC
} PreeditHookMode;

typedef struct
{
  NimfxTestIC     parent_instance;
  PreeditHookMode mode;
  guint           non_empty_preedits;
  gboolean        disposed;
} PreeditStartHookIC;

typedef struct
{
  NimfxTestICClass parent_class;
} PreeditStartHookICClass;

static GType preedit_start_hook_ic_get_type (void);
G_DEFINE_TYPE (PreeditStartHookIC, preedit_start_hook_ic, nimfx_test_ic_get_type ())

static void
preedit_hook_start (NimfxServiceIC *ic)
{
  PreeditStartHookIC *self = (PreeditStartHookIC *) ic;
  PreeditHookMode     mode = self->mode;

  NIMFX_SERVICE_IC_CLASS (preedit_start_hook_ic_parent_class)->emit_preedit_start (ic);
  self->mode = PREEDIT_HOOK_NONE;
  if (mode == PREEDIT_HOOK_DISABLE_PREEDIT)
    nimfx_service_ic_set_use_preedit (ic, FALSE);
  else if (mode == PREEDIT_HOOK_CHANGE_ENGINE)
    nimfx_service_ic_change_engine (ic, JAPANESE, NULL);
  else if (mode == PREEDIT_HOOK_RESET)
    nimfx_service_ic_reset (ic);
  else if (mode == PREEDIT_HOOK_REPLACE)
    nimfx_engine_set_preedit (nimfx_service_ic_get_engine (ic), "b", NULL, 1);
  else if (mode == PREEDIT_HOOK_DISPOSE_IC)
  {
    self->disposed = TRUE;
    g_object_run_dispose (G_OBJECT (ic));
  }
}

static void
preedit_hook_changed (NimfxServiceIC    *ic,
                      const gchar       *preedit_string,
                      NimfxPreeditAttr **attrs,
                      gint               cursor_pos)
{
  PreeditStartHookIC *self = (PreeditStartHookIC *) ic;

  if (preedit_string && *preedit_string)
    self->non_empty_preedits++;
  NIMFX_SERVICE_IC_CLASS (preedit_start_hook_ic_parent_class)->emit_preedit_changed (
    ic, preedit_string, attrs, cursor_pos);
  if (!*preedit_string && self->mode == PREEDIT_HOOK_REOPEN)
  {
    self->mode = PREEDIT_HOOK_NONE;
    nimfx_service_ic_set_use_preedit (ic, TRUE);
  }
  else if (!*preedit_string && self->mode == PREEDIT_HOOK_DISPOSE_ON_CLEAR)
    g_object_run_dispose (G_OBJECT (ic));
}

static void
preedit_start_hook_ic_init (G_GNUC_UNUSED PreeditStartHookIC *self)
{
}

static void
preedit_start_hook_ic_class_init (PreeditStartHookICClass *class)
{
  NimfxServiceICClass *ic_class = NIMFX_SERVICE_IC_CLASS (class);

  ic_class->emit_preedit_start   = preedit_hook_start;
  ic_class->emit_preedit_changed = preedit_hook_changed;
}

static void
test_preedit_during_start (G_GNUC_UNUSED Fixture      *f,
                           G_GNUC_UNUSED gconstpointer data)
{
  PreeditStartHookIC *test    = g_object_new (preedit_start_hook_ic_get_type (), NULL);
  NimfxServiceIC     *ic      = NIMFX_SERVICE_IC (test);
  NimfxTestIC        *program = (NimfxTestIC *) test;

  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  test->mode = PREEDIT_HOOK_RESET;
  nimfx_test_ic_type (program, "a");
  nimfx_test_ic_assert_log (program, "start commit(a) preedit(,0) end");

  test->mode = PREEDIT_HOOK_REPLACE;
  nimfx_test_ic_type (program, "a");
  nimfx_test_ic_assert_log (program, "start preedit(b,1)");
  nimfx_test_ic_free (program);
}

static void
test_preedit_during_clear (G_GNUC_UNUSED Fixture      *f,
                           G_GNUC_UNUSED gconstpointer data)
{
  PreeditStartHookIC *test    = g_object_new (preedit_start_hook_ic_get_type (), NULL);
  NimfxServiceIC     *ic      = NIMFX_SERVICE_IC (test);
  NimfxTestIC        *program = (NimfxTestIC *) test;

  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  nimfx_test_ic_type (program, "a");
  nimfx_test_ic_assert_log (program, "start preedit(a,1)");
  test->mode = PREEDIT_HOOK_REOPEN;
  nimfx_service_ic_set_use_preedit (ic, FALSE);
  nimfx_test_ic_assert_log (program, "preedit(,0) end start preedit(a,1)");

  test->mode = PREEDIT_HOOK_DISPOSE_ON_CLEAR;
  nimfx_service_ic_set_use_preedit (ic, FALSE);
  nimfx_test_ic_assert_log (program, "preedit(,0)");
  nimfx_test_ic_free (program);
}

static void
test_update_preedit_reentrancy_and_post_dispose_popup (Fixture                    *f,
                                                       G_GNUC_UNUSED gconstpointer data)
{
  PreeditStartHookIC *test;
  NimfxServiceIC     *ic;

  (void) f;

  test = g_object_new (preedit_start_hook_ic_get_type (), NULL);
  ic = NIMFX_SERVICE_IC (test);
  nimfx_service_ic_focus_in (ic);
  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  test->mode = PREEDIT_HOOK_DISABLE_PREEDIT;
  nimfx_test_ic_type ((NimfxTestIC *) test, "a");
  g_assert_cmpuint (test->non_empty_preedits, ==, 0);
  nimfx_test_ic_free ((NimfxTestIC *) test);

  test = g_object_new (preedit_start_hook_ic_get_type (), NULL);
  ic = NIMFX_SERVICE_IC (test);
  nimfx_service_ic_focus_in (ic);
  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  test->mode = PREEDIT_HOOK_CHANGE_ENGINE;
  nimfx_test_ic_type ((NimfxTestIC *) test, "a");
  g_assert_cmpuint (test->non_empty_preedits, ==, 0);
  nimfx_test_ic_free ((NimfxTestIC *) test);

  test = g_object_new (preedit_start_hook_ic_get_type (), NULL);
  ic = NIMFX_SERVICE_IC (test);
  gpointer weak_ic = ic;
  g_object_add_weak_pointer (G_OBJECT (ic), &weak_ic);
  nimfx_service_ic_focus_in (ic);
  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  test->mode = PREEDIT_HOOK_DISPOSE_IC;
  nimfx_test_ic_type ((NimfxTestIC *) test, "a");
  g_assert_true (test->disposed);
  nimfx_service_ic_update_popup (ic);
  nimfx_service_ic_focus_out (ic);
  g_object_unref (ic);
  g_assert_null (weak_ic);
  while (g_main_context_iteration (NULL, FALSE))
    ;
}

typedef struct
{
  NimfxTestIC  parent_instance;
  NimfxServer *server;
  gboolean     unload_on_commit;
  gboolean     dispose_on_preedit_end;
} SelectHookIC;

typedef struct
{
  NimfxTestICClass parent_class;
} SelectHookICClass;

static GType select_hook_ic_get_type (void);
G_DEFINE_TYPE (SelectHookIC, select_hook_ic, nimfx_test_ic_get_type ())

static void
select_hook_emit_commit (NimfxServiceIC *ic,
                         const gchar    *text)
{
  SelectHookIC *self = (SelectHookIC *) ic;

  NIMFX_SERVICE_IC_CLASS (select_hook_ic_parent_class)->emit_commit (ic, text);
  if (self->unload_on_commit)
  {
    self->unload_on_commit = FALSE;
    nimfx_server_unload_language (self->server, 1); /* JAPANESE */
  }
}

static void
select_hook_emit_preedit_end (NimfxServiceIC *ic)
{
  SelectHookIC *self = (SelectHookIC *) ic;

  NIMFX_SERVICE_IC_CLASS (select_hook_ic_parent_class)->emit_preedit_end (ic);
  if (self->dispose_on_preedit_end)
  {
    self->dispose_on_preedit_end = FALSE;
    g_object_run_dispose (G_OBJECT (ic));
  }
}

static void
select_hook_ic_init (G_GNUC_UNUSED SelectHookIC *self)
{
}

static void
select_hook_ic_class_init (SelectHookICClass *class)
{
  NimfxServiceICClass *ic_class = NIMFX_SERVICE_IC_CLASS (class);

  ic_class->emit_commit      = select_hook_emit_commit;
  ic_class->emit_preedit_end = select_hook_emit_preedit_end;
}

static void
test_select_engine_reentrancy (Fixture                    *f,
                               G_GNUC_UNUSED gconstpointer data)
{
  SelectHookIC   *test = g_object_new (select_hook_ic_get_type (), NULL);
  NimfxServiceIC *ic   = NIMFX_SERVICE_IC (test);

  test->server = f->server;
  nimfx_service_ic_focus_in (ic);
  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  nimfx_test_ic_type ((NimfxTestIC *) test, "a");
  test->unload_on_commit = TRUE;
  nimfx_service_ic_change_engine (ic, JAPANESE, NULL);
  /* Target JAPANESE was unloaded mid-switch; engine must stay KOREAN, not dangling. */
  assert_language ((NimfxTestIC *) test, KOREAN);
  nimfx_test_ic_free ((NimfxTestIC *) test);

  test = g_object_new (select_hook_ic_get_type (), NULL);
  ic = NIMFX_SERVICE_IC (test);
  test->server = f->server;
  nimfx_service_ic_focus_in (ic);
  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  nimfx_test_ic_type ((NimfxTestIC *) test, "a");
  test->dispose_on_preedit_end = TRUE;
  nimfx_service_ic_change_engine (ic, SYSTEM, NULL);
  g_assert_finalize_object (test);
}

typedef struct
{
  NimfxTestIC parent_instance;
  gboolean    disposed;
} DisposeOnCommitIC;

typedef struct
{
  NimfxTestICClass parent_class;
} DisposeOnCommitICClass;

static GType dispose_on_commit_ic_get_type (void);
G_DEFINE_TYPE (DisposeOnCommitIC, dispose_on_commit_ic, nimfx_test_ic_get_type ())

static void
dispose_on_commit_emit_commit (NimfxServiceIC *ic,
                               const gchar    *text)
{
  DisposeOnCommitIC *self = (DisposeOnCommitIC *) ic;

  NIMFX_SERVICE_IC_CLASS (dispose_on_commit_ic_parent_class)->emit_commit (ic, text);
  if (!self->disposed)
  {
    self->disposed = TRUE;
    g_object_run_dispose (G_OBJECT (ic));
  }
}

static void
dispose_on_commit_ic_init (G_GNUC_UNUSED DisposeOnCommitIC *ic)
{
}

static void
dispose_on_commit_ic_class_init (DisposeOnCommitICClass *class)
{
  NIMFX_SERVICE_IC_CLASS (class)->emit_commit = dispose_on_commit_emit_commit;
}

static void
test_dispose_during_remove_engine (Fixture                    *f,
                                   G_GNUC_UNUSED gconstpointer data)
{
  DisposeOnCommitIC *test = g_object_new (dispose_on_commit_ic_get_type (), NULL);
  NimfxServiceIC    *ic   = NIMFX_SERVICE_IC (test);

  nimfx_service_ic_focus_in (ic);
  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  nimfx_test_ic_type ((NimfxTestIC *) test, "a");
  nimfx_server_unload_language (f->server, 2); /* KOREAN */
  g_assert_true (test->disposed);
  g_assert_finalize_object (test);
}

static void
test_surrounding_text_per_event_snapshot (Fixture                    *f,
                                          G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test   = new_program (KOREAN);
  NimfxServiceIC *ic     = NIMFX_SERVICE_IC (test);
  NimfxEngine    *engine = nimfx_service_ic_get_engine (ic);
  gint            cursor = 0;

  (void) f;

  nimfx_service_ic_set_surrounding (ic, "가나다", -1, 2);
  nimfx_test_ic_send (test, '!', 0);
  /* Newer surrounding update must not overwrite the in-flight event snapshot. */
  nimfx_service_ic_set_surrounding (ic, "라마바사", -1, 3);
  g_assert_cmpstr (nimfx_engine_get_surrounding (engine, &cursor), ==, "가나다");
  g_assert_cmpint (cursor, ==, 2);

  /* Queue '?' capturing "라마바사", 3, then update to "최신", 1. */
  nimfx_test_ic_send (test, '?', 0);
  nimfx_service_ic_set_surrounding (ic, "최신", -1, 1);

  nimfx_engine_finish_event (engine, TRUE);
  nimfx_test_ic_assert_log (test, "commit(라마바)");

  g_assert_cmpstr (nimfx_engine_get_surrounding (engine, &cursor), ==, "최신");
  g_assert_cmpint (cursor, ==, 1);
  nimfx_test_ic_type (test, "?");
  nimfx_test_ic_assert_log (test, "commit(최)");

  /* Queued snapshots are freed cleanly on reset (checked by LSan). */
  nimfx_service_ic_set_surrounding (ic, "초기", -1, 1);
  nimfx_test_ic_send (test, '!', 0);
  nimfx_service_ic_set_surrounding (ic, "다음", -1, 1);
  nimfx_test_ic_send (test, '?', 0);
  nimfx_service_ic_reset (ic);

  nimfx_test_ic_free (test);
}

static void
test_dispose_during_select_engine (Fixture                    *f,
                                   G_GNUC_UNUSED gconstpointer data)
{
  DisposeOnCommitIC *test = g_object_new (dispose_on_commit_ic_get_type (), NULL);
  NimfxServiceIC    *ic   = NIMFX_SERVICE_IC (test);

  nimfx_service_ic_focus_in (ic);
  nimfx_service_ic_change_engine (ic, KOREAN, NULL);
  nimfx_test_ic_type ((NimfxTestIC *) test, "a");
  /* Simulate a client disconnecting and running dispose during commit flush. */
  nimfx_server_change_engine (f->server, JAPANESE, NULL);
  g_assert_true (test->disposed);
  g_object_unref (test);
}

static void
test_aliasing_setters (Fixture                    *f,
                       G_GNUC_UNUSED gconstpointer data)
{
  NimfxTestIC    *test   = new_program (KOREAN);
  NimfxServiceIC *ic     = NIMFX_SERVICE_IC (test);
  NimfxEngine    *engine = nimfx_service_ic_get_engine (ic);
  gint            cursor = 0;

  (void) f;

  nimfx_service_ic_set_surrounding (ic, "한글", -1, 2);
  const gchar *surrounding = nimfx_engine_get_surrounding (engine, &cursor);
  g_assert_cmpstr (surrounding, ==, "한글");
  nimfx_service_ic_set_surrounding (ic, surrounding, -1, 1);
  g_assert_cmpstr (nimfx_engine_get_surrounding (engine, &cursor), ==, "한글");
  g_assert_cmpint (cursor, ==, 1);

  nimfx_service_ic_set_use_preedit (ic, FALSE);
  nimfx_engine_set_auxiliary_text (engine, "ni hao", 3);
  const gchar *aux = nimfx_service_ic_get_popup_text (ic, &cursor);
  g_assert_cmpstr (aux, ==, "ni hao");
  nimfx_engine_set_auxiliary_text (engine, aux, 6);
  g_assert_cmpstr (nimfx_service_ic_get_popup_text (ic, &cursor), ==, "ni hao");
  g_assert_cmpint (cursor, ==, 6);

  nimfx_test_ic_free (test);
}

static void
test_module_load_failure_clears_library (void)
{
  NimfxModule *module = nimfx_module_new ("/nonexistent/libnimfx-missing.so");

  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*");
  g_assert_false (g_type_module_use (G_TYPE_MODULE (module)));
  g_test_assert_expected_messages ();
  g_assert_null (module->library);
  g_object_unref (module);
}

/* Adds the settings of the two languages to the real schemas. */
static gchar *
use_schemas (void)
{
  static const gchar languages[] =
    "<schemalist>"
    "<schema id='org.nimfx.engines." JAPANESE "' path='/test/ja/'>"
    "<key type='as' name='hidden-languages'><default>['ja']</default></key></schema>"
    "<schema id='org.nimfx.engines." KOREAN "' path='/test/ko/'>"
    "<key type='as' name='hidden-languages'><default>['ko']</default></key></schema>"
    "</schemalist>";
  g_autoptr(GError) error     = NULL;
  g_autofree gchar *dir       = g_dir_make_tmp ("nimfx-schemas-XXXXXX", &error);
  g_autofree gchar *real      = g_build_filename (SCHEMA_SRCDIR, "org.nimfx.gschema.xml", NULL);
  g_autofree gchar *copy      = g_build_filename (dir, "org.nimfx.gschema.xml", NULL);
  g_autofree gchar *additions = g_build_filename (dir, "test.gschema.xml", NULL);
  g_autofree gchar *text      = NULL;

  g_assert_no_error (error);
  g_assert_true (g_file_get_contents (real, &text, NULL, NULL));
  g_assert_true (g_file_set_contents (copy, text, -1, NULL));
  g_assert_true (g_file_set_contents (additions, languages, -1, NULL));

  gchar *compiled = nimfx_test_use_schemas (dir);

  g_unlink (copy);
  g_unlink (additions);
  g_rmdir (dir);

  return compiled;
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);

  gchar *schema_dir = use_schemas ();

#define ADD(path, function) g_test_add (path, Fixture, NULL, set_up, function, tear_down)
  ADD ("/server/two-programs", test_two_programs);
  ADD ("/server/focus-out-commits", test_focus_out_commits);
  ADD ("/server/keys-stay-in-order", test_keys_stay_in_order);
  ADD ("/server/reset-answers-keys", test_reset_answers_keys);
  ADD ("/server/hotkey-after-slow-key", test_hotkey_after_slow_key);
  ADD ("/server/hotkey-switches-between-two", test_hotkey_switches_between_two);
  ADD ("/server/overlapping-shortcuts", test_overlapping_shortcuts);
  ADD ("/server/space-before-shift", test_space_before_shift);
  ADD ("/server/held-shortcuts", test_held_shortcuts);
  ADD ("/server/shortcut-release-pairs", test_shortcut_release_pairs);
  ADD ("/server/shift-shortcut", test_shift_shortcut);
  ADD ("/server/first-hotkey", test_first_hotkey);
  ADD ("/server/hotkey-for-the-next", test_hotkey_for_the_next);
  ADD ("/server/shortcut-respects-case", test_shortcut_respects_case);
  ADD ("/server/password-mode", test_password_mode);
  ADD ("/server/tray-changes-language", test_tray_changes_language);
  ADD ("/server/tray-keeps-pending-keys", test_tray_keeps_pending_keys);
  ADD ("/server/tray-changes-method", test_tray_changes_method);
  ADD ("/server/unload-during-commit", test_unload_during_commit);
  ADD ("/server/default-engine", test_default_engine);
  ADD ("/server/popup", test_popup);
  ADD ("/server/other-popup", test_other_popup);
  ADD ("/server/end-keeps-text", test_end_keeps_text);
  ADD ("/server/surrounding-text", test_surrounding_text);
  ADD ("/server/surrounding-rejects-negative-length", test_negative_length);
  ADD ("/server/shortcut-release-swallowed", test_shortcut_release_swallowed_after_modifier_up);
  ADD ("/server/engine-retained-across-vfuncs", test_engine_retained_across_vfuncs);
  ADD ("/server/preedit-during-start", test_preedit_during_start);
  ADD ("/server/preedit-during-clear", test_preedit_during_clear);
  ADD ("/server/update-preedit-reentrancy", test_update_preedit_reentrancy_and_post_dispose_popup);
  ADD ("/server/select-engine-reentrancy", test_select_engine_reentrancy);
  ADD ("/server/dispose-during-remove-engine", test_dispose_during_remove_engine);
  ADD ("/server/surrounding-per-event-snapshot", test_surrounding_text_per_event_snapshot);
  ADD ("/server/dispose-during-select-engine", test_dispose_during_select_engine);
  ADD ("/server/aliasing-setters", test_aliasing_setters);
#undef ADD
  g_test_add_func ("/candidates/clear-empty-page", test_clear_empty_page);
  g_test_add_func ("/module/load-failure-clears-library",
                   test_module_load_failure_clears_library);

  gint status = g_test_run ();
  nimfx_test_remove_schemas (schema_dir);
  return status;
}

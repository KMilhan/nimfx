/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nimfx-mozc.c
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

#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>
#include "nimfx-mozc-helper.h"
#include "nimfx-mozc-key.h"
#include "nimfx-mozc-protocol.h"
#include "nimfx-mozc-sexp.h"
#include "nimfx-test-ic.h"

#define KEY_MS   300
#define START_MS 5000
#define NO_DELAY 0
#define LONG     60000

extern void  module_register_type (GTypeModule *type_module);
extern GType module_get_type      (void);

/* Recorded from mozc_emacs_helper 2.29.5160.102, shortened to the used fields. */
static const gchar conversion_reply[] =
  "((emacs-event-id . 58)(emacs-session-id . 1)(output . ("
  "(id . \"9606594367642925272\")(mode . hiragana)(consumed . t)"
  "(preedit . ((cursor . 9)"
  "(segment ((annotation . underline)(value . \"私の\")(value-length . 2)(key . \"わたしの\"))"
  "((annotation . highlight)(value . \"生絵は\")(value-length . 3)(key . \"なまえは\")))"
  "(highlighted-position . 2)))"
  "(candidates . ((focused-index . 10)(size . 17)"
  "(candidate ((index . 9)(value . \"名前は\")(annotation . ((description . \"ひらがな\")(shortcut . \"1\")))(id . -3))"
  "((index . 10)(value . \"生絵は\")(annotation . ((shortcut . \"2\")))(id . 1)))"
  "(page-size . 9))))))";

static const gchar passthrough_reply[] =
  "((emacs-event-id . 8)(emacs-session-id . 1)(output . ((consumed . nil)"
  "(key . ((key-code . 99)(modifier-keys ctrl))))))";

static void
test_sexp_reply (void)
{
  NimfxMozcSexp       *reply = nimfx_mozc_sexp_parse (conversion_reply);
  const NimfxMozcSexp *output;
  const NimfxMozcSexp *preedit;
  const NimfxMozcSexp *segments;
  const NimfxMozcSexp *candidates;
  const NimfxMozcSexp *candidate;
  const NimfxMozcSexp *first;

  g_assert_nonnull (reply);
  g_assert_cmpint (nimfx_mozc_sexp_get_int (reply, "emacs-event-id", -1), ==, 58);

  output = nimfx_mozc_sexp_lookup (reply, "output");
  g_assert_cmpstr (nimfx_mozc_sexp_get_text (output, "consumed"), ==, "t");
  g_assert_cmpstr (nimfx_mozc_sexp_get_text (output, "id"), ==, "9606594367642925272");

  preedit = nimfx_mozc_sexp_lookup (output, "preedit");
  g_assert_cmpint (nimfx_mozc_sexp_get_int (preedit, "cursor", -1), ==, 9);

  segments = nimfx_mozc_sexp_lookup (preedit, "segment");
  g_assert_cmpuint (nimfx_mozc_sexp_length (segments), ==, 3);
  g_assert_cmpstr (nimfx_mozc_sexp_get_text (nimfx_mozc_sexp_item (segments, 2), "value"),
                   ==, "生絵は");

  candidates = nimfx_mozc_get_candidate_window (output);
  g_assert_cmpint (nimfx_mozc_sexp_get_int (candidates, "focused-index", -1), ==, 10);
  g_assert_cmpint (nimfx_mozc_sexp_get_int (candidates, "page-size", -1), ==, 9);

  candidate = nimfx_mozc_sexp_lookup (candidates, "candidate");
  first     = nimfx_mozc_sexp_item (candidate, 1);
  g_assert_cmpint (nimfx_mozc_sexp_get_int (first, "index", -1), ==, 9);
  g_assert_cmpint (nimfx_mozc_sexp_get_int (first, "id", 0), ==, -3);
  g_assert_cmpstr (nimfx_mozc_sexp_get_text (nimfx_mozc_sexp_lookup (first, "annotation"),
                                             "shortcut"), ==, "1");

  nimfx_mozc_sexp_free (reply);
}

static void
test_candidate_window (void)
{
  /* Mozc 3.34, reduced to the fields used by the candidate UI. */
  NimfxMozcSexp *output = nimfx_mozc_sexp_parse (
    "((candidate-window . ((focused-index . 1)(size . 10)(page-size . 9)"
    "(candidate ((index . 0)(value . \"日本語\")(id . 0))"
    "((index . 1)(value . \"ニホンゴ\")(id . 1))))))");
  const NimfxMozcSexp *window = nimfx_mozc_get_candidate_window (output);
  const NimfxMozcSexp *candidates = nimfx_mozc_sexp_lookup (window, "candidate");

  g_assert_cmpint (nimfx_mozc_sexp_get_int (window, "focused-index", -1), ==, 1);
  g_assert_cmpint (nimfx_mozc_sexp_get_int (window, "size", 0), ==, 10);
  g_assert_cmpint (nimfx_mozc_sexp_get_int (window, "page-size", 0), ==, 9);
  g_assert_cmpstr (nimfx_mozc_sexp_get_text (nimfx_mozc_sexp_item (candidates, 2),
                                          "value"), ==, "ニホンゴ");
  nimfx_mozc_sexp_free (output);

  /* all-candidate-words is not a visible, selectable candidate window. */
  output = nimfx_mozc_sexp_parse (
    "((all-candidate-words . ((candidates ((id . 0)(value . \"日本語\"))))))");
  g_assert_null (nimfx_mozc_get_candidate_window (output));
  nimfx_mozc_sexp_free (output);
}

static void
test_sexp_forms (void)
{
  NimfxMozcSexp       *sexp;
  const NimfxMozcSexp *key;

  sexp = nimfx_mozc_sexp_parse (passthrough_reply);
  g_assert_nonnull (sexp);
  key = nimfx_mozc_sexp_lookup (nimfx_mozc_sexp_lookup (sexp, "output"), "key");
  g_assert_cmpint (nimfx_mozc_sexp_get_int (key, "key-code", -1), ==, 99);
  g_assert_cmpstr (nimfx_mozc_sexp_get_text (key, "modifier-keys"), ==, "ctrl");
  nimfx_mozc_sexp_free (sexp);

  sexp = nimfx_mozc_sexp_parse ("((output . ()))");
  g_assert_nonnull (sexp);
  g_assert_cmpuint (nimfx_mozc_sexp_length (nimfx_mozc_sexp_lookup (sexp, "output")), ==, 1);
  g_assert_null (nimfx_mozc_sexp_get_text (sexp, "output"));
  nimfx_mozc_sexp_free (sexp);

  sexp = nimfx_mozc_sexp_parse ("((value . \"a\\\"b\\\\c\"))");
  g_assert_nonnull (sexp);
  g_assert_cmpstr (nimfx_mozc_sexp_get_text (sexp, "value"), ==, "a\"b\\c");
  nimfx_mozc_sexp_free (sexp);
}

static void
test_sexp_malformed (void)
{
  const gchar *inputs[] = {
    "", "(", ")", "((a . 1)", "(a . )", "(. a)", "(a . 1 2)", "(\"open)", "(a) b",
    /* A character that lacks its end */
    "((value . \"\xe6\x97\"))"
  };
  GString *deep = g_string_new (NULL);
  guint    i;

  for (i = 0; i < G_N_ELEMENTS (inputs); i++)
    g_assert_null (nimfx_mozc_sexp_parse (inputs[i]));

  for (i = 0; i < 100000; i++)
    g_string_append_c (deep, '(');

  g_assert_null (nimfx_mozc_sexp_parse (deep->str));
  g_string_free (deep, TRUE);
}

static void
test_sexp_dotted_tail (void)
{
  /* A dotted list tail is spliced into the parent list. */
  NimfxMozcSexp *sexp = nimfx_mozc_sexp_parse ("((a . 1) . ((b . 2)))");
  g_assert_nonnull (sexp);
  g_assert_cmpuint (nimfx_mozc_sexp_length (sexp), ==, 2);
  g_assert_cmpint (nimfx_mozc_sexp_get_int (sexp, "a", 0), ==, 1);
  g_assert_cmpint (nimfx_mozc_sexp_get_int (sexp, "b", 0), ==, 2);
  nimfx_mozc_sexp_free (sexp);

  /* A dotted atom tail appends the atom to the list. */
  sexp = nimfx_mozc_sexp_parse ("(a . b)");
  g_assert_nonnull (sexp);
  g_assert_cmpuint (nimfx_mozc_sexp_length (sexp), ==, 2);
  nimfx_mozc_sexp_free (sexp);

  /* Malformed dotted tails are rejected. */
  g_assert_null (nimfx_mozc_sexp_parse ("(a . b c)"));
  g_assert_null (nimfx_mozc_sexp_parse ("(. a)"));
  g_assert_null (nimfx_mozc_sexp_parse ("(a . )"));
}

static void
test_sexp_numbers (void)
{
  static const struct
  {
    const gchar *text;
    gint         value;
  } cases[] = {
    { "((n . 0))",                    0          },
    { "((n . -3))",                   -3         },
    { "((n . 2147483647))",           G_MAXINT   },
    /* These are no numbers for us. */
    { "((n . 4294967297))",           77         },
    { "((n . 99999999999999999999))", 77         },
    { "((n . 1x))",                   77         },
    { "((n . \"\"))",                 77         },
    { "((n . (1)))",                  1          },
    { "((m . 1))",                    77         }
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    NimfxMozcSexp *sexp = nimfx_mozc_sexp_parse (cases[i].text);

    g_assert_nonnull (sexp);
    g_assert_cmpint (nimfx_mozc_sexp_get_int (sexp, "n", 77), ==, cases[i].value);
    nimfx_mozc_sexp_free (sexp);
  }
}

static void
assert_tokens (guint32 keyval, guint32 state, const gchar *expected)
{
  gchar *tokens = nimfx_mozc_key_to_tokens (keyval, state);

  g_assert_cmpstr (tokens, ==, expected);
  g_free (tokens);
}

static void
test_key_tokens (void)
{
  assert_tokens (NIMFX_KEY_a, 0, "97");
  assert_tokens (NIMFX_KEY_A, NIMFX_SHIFT_MASK, "65");
  assert_tokens (NIMFX_KEY_a, NIMFX_CONTROL_MASK, "ctrl 97");
  assert_tokens (NIMFX_KEY_a, NIMFX_MOD1_MASK, "alt 97");
  assert_tokens (NIMFX_KEY_space, 0, "space");
  assert_tokens (NIMFX_KEY_space, NIMFX_SHIFT_MASK, "shift space");
  assert_tokens (NIMFX_KEY_Return, 0, "enter");
  assert_tokens (NIMFX_KEY_KP_Enter, 0, "enter");
  assert_tokens (NIMFX_KEY_Page_Down, 0, "pagedown");
  assert_tokens (NIMFX_KEY_F7, 0, "f7");
  assert_tokens (NIMFX_KEY_ISO_Left_Tab, NIMFX_SHIFT_MASK, "shift tab");
  assert_tokens (0xff23, 0, "henkan");
  assert_tokens (0xff22, 0, "muhenkan");
  assert_tokens (0xff25, 0, "hiragana");
  assert_tokens (0xff26, 0, "katakana");
  assert_tokens (0xff27, 0, "hiragana");
  assert_tokens (0xff27, NIMFX_SHIFT_MASK, "katakana");
  assert_tokens (0xff27, NIMFX_CONTROL_MASK, "ctrl hiragana");
  assert_tokens (0xff27, NIMFX_MOD1_MASK, "alt hiragana");
  assert_tokens (0xff27, NIMFX_CONTROL_MASK | NIMFX_SHIFT_MASK, "ctrl katakana");
  assert_tokens (0xff30, 0, "eisu");
  assert_tokens (0xff30, NIMFX_SHIFT_MASK, "shift eisu");
  assert_tokens (NIMFX_KEY_KP_0, 0, "numpad0");
  assert_tokens (NIMFX_KEY_KP_1, 0, "numpad1");
  assert_tokens (NIMFX_KEY_KP_2, 0, "numpad2");
  assert_tokens (NIMFX_KEY_KP_3, 0, "numpad3");
  assert_tokens (NIMFX_KEY_KP_4, 0, "numpad4");
  assert_tokens (NIMFX_KEY_KP_5, 0, "numpad5");
  assert_tokens (NIMFX_KEY_KP_6, 0, "numpad6");
  assert_tokens (NIMFX_KEY_KP_7, 0, "numpad7");
  assert_tokens (NIMFX_KEY_KP_8, 0, "numpad8");
  assert_tokens (NIMFX_KEY_KP_9, 0, "numpad9");
  assert_tokens (NIMFX_KEY_KP_Add, 0, "add");
  assert_tokens (NIMFX_KEY_KP_Subtract, 0, "subtract");
  assert_tokens (NIMFX_KEY_KP_Multiply, 0, "multiply");
  assert_tokens (NIMFX_KEY_KP_Divide, 0, "divide");
  assert_tokens (NIMFX_KEY_KP_Decimal, 0, "decimal");
  assert_tokens (0xffbd, 0, "equals");
  assert_tokens (NIMFX_KEY_KP_Left, 0, "left");
  assert_tokens (NIMFX_KEY_KP_Right, 0, "right");
  assert_tokens (NIMFX_KEY_KP_Up, 0, "up");
  assert_tokens (NIMFX_KEY_KP_Down, 0, "down");
  assert_tokens (NIMFX_KEY_KP_Page_Up, 0, "pageup");
  assert_tokens (NIMFX_KEY_KP_Page_Down, 0, "pagedown");
  assert_tokens (0xff95, 0, "home");
  assert_tokens (0xff9c, 0, "end");

  assert_tokens (NIMFX_KEY_Shift_L, 0, NULL);
  assert_tokens (NIMFX_KEY_a, NIMFX_MOD4_MASK, NULL);
  assert_tokens (NIMFX_KEY_a, NIMFX_SUPER_MASK, NULL);
  assert_tokens (0x20ac, 0, NULL);
}

/* The fake helper reads this when it starts. */
static void
set_mode (const gchar *mode)
{
  g_setenv ("FAKE_MODE", mode, TRUE);
}

static void
expect_warning (const gchar *pattern)
{
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, pattern);
}

typedef struct
{
  gboolean arrived;
  gchar   *preedit;
  GError  *error;
} Reply;

static void
on_reply (const NimfxMozcSexp *sexp,
          const GError        *error,
          gpointer             user_data)
{
  Reply               *reply   = user_data;
  const NimfxMozcSexp *preedit =
    nimfx_mozc_sexp_lookup (nimfx_mozc_sexp_lookup (sexp, "output"), "preedit");
  const NimfxMozcSexp *segment =
    nimfx_mozc_sexp_item (nimfx_mozc_sexp_lookup (preedit, "segment"), 1);

  g_assert_false (reply->arrived);
  g_assert_true ((sexp == NULL) == (error != NULL));
  reply->arrived = TRUE;
  reply->preedit = g_strdup (nimfx_mozc_sexp_get_text (segment, "value"));
  reply->error   = error ? g_error_copy (error) : NULL;
}

static void
reply_clear (Reply *reply)
{
  g_free (reply->preedit);
  g_clear_error (&reply->error);
  memset (reply, 0, sizeof *reply);
}

static void
wait_for (gboolean *condition)
{
  gint64 deadline = g_get_monotonic_time () + 20 * G_TIME_SPAN_SECOND;

  while (!*condition)
  {
    g_assert_cmpint (g_get_monotonic_time (), <, deadline);
    if (!g_main_context_iteration (NULL, FALSE))
      g_usleep (1000);
  }
}

/* Types an a and checks the text of the session after it. */
static void
assert_key_works (NimfxMozcSession *session,
                  const gchar      *preedit)
{
  g_autoptr(GError) error = NULL;
  Reply             reply = { 0 };

  nimfx_mozc_session_send_key (session, "97", on_reply, &reply, &error);
  g_assert_no_error (error);
  wait_for (&reply.arrived);
  g_assert_no_error (reply.error);
  g_assert_cmpstr (reply.preedit, ==, preedit);
  reply_clear (&reply);
}

/* The helper takes the key, and then something goes wrong. */
static void
assert_key_fails (NimfxMozcSession    *session,
                  NimfxMozcHelperError code)
{
  g_autoptr(GError) error = NULL;
  Reply             reply = { 0 };

  nimfx_mozc_session_send_key (session, "97", on_reply, &reply, &error);
  g_assert_no_error (error);
  wait_for (&reply.arrived);
  g_assert_error (reply.error, NIMFX_MOZC_HELPER_ERROR, (gint) code);
  reply_clear (&reply);
}

/* The helper takes no keys now. */
static void
assert_key_is_refused (NimfxMozcSession    *session,
                       NimfxMozcHelperError code)
{
  g_autoptr(GError) error = NULL;

  g_assert_false (nimfx_mozc_session_send_key (session, "97", on_reply, NULL, &error));
  g_assert_error (error, NIMFX_MOZC_HELPER_ERROR, (gint) code);
}

static void
test_helper_sessions (void)
{
  set_mode ("");

  NimfxMozcHelper  *helper = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, NO_DELAY);
  NimfxMozcSession *one    = nimfx_mozc_session_new (helper);
  NimfxMozcSession *two    = nimfx_mozc_session_new (helper);
  Reply             replies[3] = { 0 };

  g_assert_false (nimfx_mozc_session_is_open (one));
  assert_key_works (one, "a");
  assert_key_works (one, "aa");
  assert_key_works (two, "a");
  assert_key_works (one, "aaa");
  g_assert_true (nimfx_mozc_session_is_open (one));

  /* Keys that come before the reply to the last one keep their order. */
  g_assert_true (nimfx_mozc_session_send_key (one, "98", on_reply, &replies[0], NULL));
  g_assert_true (nimfx_mozc_session_send_key (two, "98", on_reply, &replies[1], NULL));
  g_assert_true (nimfx_mozc_session_send_key (one, "99", on_reply, &replies[2], NULL));
  wait_for (&replies[2].arrived);
  g_assert_cmpstr (replies[0].preedit, ==, "aaab");
  g_assert_cmpstr (replies[1].preedit, ==, "ab");
  g_assert_cmpstr (replies[2].preedit, ==, "aaabc");
  for (guint i = 0; i < G_N_ELEMENTS (replies); i++)
    reply_clear (&replies[i]);

  nimfx_mozc_session_free (one);
  assert_key_works (two, "aba");
  nimfx_mozc_session_free (two);
  nimfx_mozc_helper_free (helper);
}

static void
test_helper_failures (void)
{
  static const struct
  {
    const gchar         *mode;
    const gchar         *warning;
    NimfxMozcHelperError code;
  } cases[] = {
    { "exit",               "*process exited*",   NIMFX_MOZC_HELPER_ERROR_LOST   },
    /* mozc_server inherits the pipe of the helper, so that the end of the helper
     * does not close it. */
    { "orphan",             "*process exited*",   NIMFX_MOZC_HELPER_ERROR_LOST   },
    { "garbage",            "*malformed reply*",  NIMFX_MOZC_HELPER_ERROR_FAILED },
    { "error",              "*unexpected reply*", NIMFX_MOZC_HELPER_ERROR_FAILED },
    { "wrong-event",        "*unexpected reply*", NIMFX_MOZC_HELPER_ERROR_FAILED },
    { "oversized",          "*too large*",        NIMFX_MOZC_HELPER_ERROR_FAILED },
    { "embedded-nul",       "*malformed reply*",  NIMFX_MOZC_HELPER_ERROR_FAILED },
    { "multi-line-garbage", "*malformed reply*",  NIMFX_MOZC_HELPER_ERROR_FAILED }
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    set_mode (cases[i].mode);

    NimfxMozcHelper  *helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, NO_DELAY);
    NimfxMozcSession *session = nimfx_mozc_session_new (helper);
    gint64            start   = g_get_monotonic_time ();

    expect_warning (cases[i].warning);
    assert_key_fails (session, cases[i].code);
    g_test_assert_expected_messages ();
    g_assert_cmpint (g_get_monotonic_time () - start, <, 2 * G_TIME_SPAN_SECOND);
    g_assert_false (nimfx_mozc_session_is_open (session));

    /* Without a delay the next key starts a new helper. */
    set_mode ("");
    assert_key_works (session, "a");

    nimfx_mozc_session_free (session);
    nimfx_mozc_helper_free (helper);
  }
}

typedef struct
{
  NimfxMozcSession *session;
  guint             n_replies;
  gboolean          had_keys;
} Cancellation;

static void
on_reply_cancel (G_GNUC_UNUSED const NimfxMozcSexp *sexp,
                 G_GNUC_UNUSED const GError        *error,
                 gpointer                           user_data)
{
  Cancellation *cancellation = user_data;

  cancellation->n_replies++;
  cancellation->had_keys = nimfx_mozc_session_cancel (cancellation->session);
}

/* A program can reset its context when it gets the answer for a lost key. Then there
 * is no key that a helper still has to end. */
static void
test_helper_cancel_after_exit (void)
{
  set_mode ("exit");

  NimfxMozcHelper  *helper       = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  Cancellation      cancellation = { nimfx_mozc_session_new (helper), 0, FALSE };

  expect_warning ("*process exited*");
  for (gint i = 0; i < 3; i++)
    g_assert_true (nimfx_mozc_session_send_key (cancellation.session, "97", on_reply_cancel,
                                                &cancellation, NULL));
  while (cancellation.n_replies == 0)
    g_main_context_iteration (NULL, TRUE);
  g_test_assert_expected_messages ();
  g_assert_false (cancellation.had_keys);
  g_assert_cmpuint (cancellation.n_replies, ==, 1);

  nimfx_mozc_session_free (cancellation.session);
  nimfx_mozc_helper_free (helper);
}

/* An exit is cheap to notice, so it does not wait for the delay. */
static void
test_helper_restarts_after_exit (void)
{
  set_mode ("exit");

  NimfxMozcHelper  *helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);

  expect_warning ("*process exited*");
  assert_key_fails (session, NIMFX_MOZC_HELPER_ERROR_LOST);
  g_test_assert_expected_messages ();

  set_mode ("");
  assert_key_works (session, "a");

  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
}

/* Repeated exits before answering any key must escalate to FAILED backoff. */
static void
test_helper_repeated_exits_back_off (void)
{
  set_mode ("exit");

  NimfxMozcHelper  *helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);

  expect_warning ("*process exited*");
  assert_key_fails (session, NIMFX_MOZC_HELPER_ERROR_LOST);
  g_test_assert_expected_messages ();

  expect_warning ("*process exited*");
  assert_key_fails (session, NIMFX_MOZC_HELPER_ERROR_FAILED);
  g_test_assert_expected_messages ();

  /* Now in backoff: immediately refused without spawning another helper. */
  assert_key_is_refused (session, NIMFX_MOZC_HELPER_ERROR_FAILED);

  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
}

static void
test_helper_exit_counter_resets_after_work (void)
{
  set_mode ("exit");
  NimfxMozcHelper  *helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);

  /* First quick exit returns LOST (count = 1). */
  expect_warning ("*process exited*");
  assert_key_fails (session, NIMFX_MOZC_HELPER_ERROR_LOST);
  g_test_assert_expected_messages ();

  /* Answering a key resets consecutive_exits to 0. */
  set_mode ("exit-later");
  assert_key_works (session, "a");
  expect_warning ("*process exited*");
  for (gint i = 0; i < 5000 && nimfx_mozc_session_is_open (session); i++)
    g_usleep (1000);
  g_test_assert_expected_messages ();

  /* Next quick exit must return LOST again (not FAILED backoff). */
  set_mode ("exit");
  expect_warning ("*process exited*");
  assert_key_fails (session, NIMFX_MOZC_HELPER_ERROR_LOST);
  g_test_assert_expected_messages ();

  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
}

static void
test_helper_write_errors (void)
{
  /* Case 1: close-stdin-after-key triggers write error without leaking. */
  set_mode ("close-stdin-after-key");
  NimfxMozcHelper  *helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);
  assert_key_works (session, "a");
  expect_warning ("*nimfx-mozc:*");
  assert_key_fails (session, NIMFX_MOZC_HELPER_ERROR_LOST);
  g_test_assert_expected_messages ();
  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);

  /* Case 2: stall-stdin with 1 MiB payload fails non-blockingly. */
  set_mode ("stall-stdin");
  helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  session = nimfx_mozc_session_new (helper);
  gchar *big = g_malloc (1024 * 1024 + 1);
  memset (big, 'x', 1024 * 1024);
  big[1024 * 1024] = '\0';
  Reply reply = { 0 };
  gint64 start = g_get_monotonic_time ();
  expect_warning ("*nimfx-mozc:*");
  g_assert_true (nimfx_mozc_session_send_key (session, big, on_reply, &reply, NULL));
  wait_for (&reply.arrived);
  g_test_assert_expected_messages ();
  g_assert_cmpint (g_get_monotonic_time () - start, <, 2 * G_TIME_SPAN_SECOND);
  g_assert_error (reply.error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_FAILED);
  reply_clear (&reply);
  g_free (big);
  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
}

/* Nobody types while the helper exits. Then no key is lost. */
static void
test_helper_exits_while_idle (void)
{
  set_mode ("exit-later");

  NimfxMozcHelper  *helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);

  assert_key_works (session, "a");
  set_mode ("");
  expect_warning ("*process exited*");
  for (gint i = 0; i < 5000 && nimfx_mozc_session_is_open (session); i++)
    g_usleep (1000);
  g_test_assert_expected_messages ();
  assert_key_works (session, "a");

  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
}

static void
test_helper_hangs (void)
{
  set_mode ("");

  NimfxMozcHelper  *helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);
  Reply             reply   = { 0 };

  assert_key_works (session, "a");

  /* A key that needs a second, in a helper that worked before */
  gint64 start = g_get_monotonic_time ();

  expect_warning ("*timed out*");
  g_assert_true (nimfx_mozc_session_send_key (session, "wait", on_reply, &reply, NULL));
  /* Other programs must not wait. */
  g_assert_cmpint (g_get_monotonic_time () - start, <, KEY_MS * G_TIME_SPAN_MILLISECOND);
  g_assert_false (reply.arrived);
  wait_for (&reply.arrived);
  g_test_assert_expected_messages ();
  g_assert_error (reply.error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_FAILED);
  g_assert_cmpint (g_get_monotonic_time () - start, <, 900 * G_TIME_SPAN_MILLISECOND);
  reply_clear (&reply);

  /* The delay is not over, so there is neither a new process nor a warning. */
  assert_key_is_refused (session, NIMFX_MOZC_HELPER_ERROR_FAILED);

  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
}

/* CreateSession and SendKey each take 220 ms. Together they exceed KEY_MS.
 * The key in the third session expires in the queue. */
static void
test_helper_key_deadline (void)
{
  set_mode ("slow-session=0.22");

  NimfxMozcHelper  *helper = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  NimfxMozcSession *one    = nimfx_mozc_session_new (helper);
  NimfxMozcSession *two    = nimfx_mozc_session_new (helper);
  NimfxMozcSession *three  = nimfx_mozc_session_new (helper);
  Reply             replies[2] = { 0 };

  assert_key_works (one, "a");
  g_assert_true (nimfx_mozc_session_send_key (two, "97", on_reply, &replies[0], NULL));
  g_assert_true (nimfx_mozc_session_send_key (three, "97", on_reply, &replies[1], NULL));
  for (guint i = 0; i < G_N_ELEMENTS (replies); i++)
  {
    wait_for (&replies[i].arrived);
    g_assert_error (replies[i].error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_BUSY);
    reply_clear (&replies[i]);
  }

  /* The late reply must leave the first session intact and both others empty. */
  assert_key_works (one, "aa");
  assert_key_works (two, "a");
  assert_key_works (three, "a");

  nimfx_mozc_session_free (one);
  nimfx_mozc_session_free (two);
  nimfx_mozc_session_free (three);
  nimfx_mozc_helper_free (helper);
}

/* After a login the start can take longer than a key may wait. */
static void
test_helper_starts_slowly (void)
{
  set_mode ("slow");

  NimfxMozcHelper  *helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, START_MS, LONG);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);
  g_autoptr(GError) error   = NULL;
  gint64            start   = g_get_monotonic_time ();

  assert_key_fails (session, NIMFX_MOZC_HELPER_ERROR_STARTING);
  g_assert_cmpint (g_get_monotonic_time () - start, <, 900 * G_TIME_SPAN_MILLISECOND);

  /* The user has waited once. */
  assert_key_is_refused (session, NIMFX_MOZC_HELPER_ERROR_STARTING);

  /* The program got the first key itself, so Mozc must have forgotten it. */
  while (!nimfx_mozc_session_send_key (session, "enter", NULL, NULL, &error))
  {
    g_assert_error (error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_STARTING);
    g_clear_error (&error);
    g_assert_cmpint (g_get_monotonic_time () - start, <, 10 * G_TIME_SPAN_SECOND);
    g_main_context_iteration (NULL, TRUE);
  }
  assert_key_works (session, "a");

  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
}

static void
test_helper_never_starts (void)
{
  set_mode ("hang");

  NimfxMozcHelper  *helper  = nimfx_mozc_helper_new (FAKE_HELPER, KEY_MS, 2 * KEY_MS, LONG);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);
  g_autoptr(GError) error   = NULL;

  assert_key_fails (session, NIMFX_MOZC_HELPER_ERROR_STARTING);
  expect_warning ("*timed out*");
  do
  {
    g_clear_error (&error);
    g_main_context_iteration (NULL, TRUE);
    g_assert_false (nimfx_mozc_session_send_key (session, "97", NULL, NULL, &error));
  }
  while (g_error_matches (error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_STARTING));
  g_assert_error (error, NIMFX_MOZC_HELPER_ERROR, NIMFX_MOZC_HELPER_ERROR_FAILED);
  g_test_assert_expected_messages ();

  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
}

static void
test_helper_is_missing (void)
{
  NimfxMozcHelper  *helper  = nimfx_mozc_helper_new ("/nonexistent/mozc_emacs_helper",
                                                     KEY_MS, START_MS, LONG);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);

  expect_warning ("*nimfx-mozc:*");
  assert_key_is_refused (session, NIMFX_MOZC_HELPER_ERROR_NOT_FOUND);
  g_test_assert_expected_messages ();

  /* The reason stays the same during the delay, because it tells the user what to
   * install. */
  assert_key_is_refused (session, NIMFX_MOZC_HELPER_ERROR_NOT_FOUND);

  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
}

/* The engine finds this helper in PATH. */
typedef struct
{
  gchar            *directory;
  gchar            *program;
  gchar            *log;
  gchar            *path;
  NimfxEngineClass *class;
  NimfxTestIC      *one;
  NimfxTestIC      *two;
} Fixture;

static void
fixture_set_up (Fixture      *fixture,
                gconstpointer mode)
{
  fixture->directory = g_dir_make_tmp ("nimfx-test-mozc-XXXXXX", NULL);
  fixture->program   = g_build_filename (fixture->directory, "mozc_emacs_helper", NULL);
  fixture->log       = g_build_filename (fixture->directory, "log", NULL);
  fixture->path      = g_strdup (g_getenv ("PATH"));

  g_autofree gchar *path = g_strconcat (fixture->directory, ":", fixture->path, NULL);

  g_assert_cmpint (symlink (FAKE_HELPER, fixture->program), ==, 0);
  g_setenv ("PATH", path, TRUE);
  g_setenv ("FAKE_LOG", fixture->log, TRUE);
  set_mode (mode);

  fixture->class = g_type_class_ref (module_get_type ());
  fixture->class->load (NULL);
  fixture->one = nimfx_test_ic_new (module_get_type (), "nimfx-mozc");
  fixture->two = nimfx_test_ic_new (module_get_type (), "nimfx-mozc");
}

static void
fixture_tear_down (Fixture                    *fixture,
                   G_GNUC_UNUSED gconstpointer mode)
{
  nimfx_test_ic_free (fixture->one);
  nimfx_test_ic_free (fixture->two);
  fixture->class->unload ();
  g_type_class_unref (fixture->class);

  g_setenv ("PATH", fixture->path, TRUE);
  g_unsetenv ("FAKE_LOG");
  g_unlink (fixture->log);
  g_unlink (fixture->program);
  g_rmdir (fixture->directory);
  g_free (fixture->log);
  g_free (fixture->program);
  g_free (fixture->directory);
  g_free (fixture->path);
}

static NimfxCandidates *
get_candidates (NimfxTestIC *program)
{
  return nimfx_service_ic_get_candidates (NIMFX_SERVICE_IC (program));
}

static void
test_engine_composes (Fixture                    *fixture,
                      G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;

  g_assert_true (nimfx_test_ic_press (program, 'a', 0));
  nimfx_test_ic_assert_log (program, "start preedit(a,1)");
  g_assert_cmpuint (program->attrs[0]->end_index, ==, 1);
  nimfx_test_ic_type (program, "b");
  nimfx_test_ic_type (fixture->two, "c");
  nimfx_test_ic_assert_log (program, "preedit(ab,2)");
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Return, 0));
  nimfx_test_ic_assert_log (program, "commit(ab) preedit(,0) end");
  g_assert_cmpstr (fixture->two->preedit, ==, "c");

  /* Without a composition Enter is for the program. */
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Return, 0));
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Shift_L, 0));
}

/* The program needs the text before the reset returns, so nothing waits here. */
static void
test_engine_resets_at_once (Fixture                    *fixture,
                            G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;

  nimfx_test_ic_type (program, "ab");
  g_string_truncate (program->log, 0);
  nimfx_test_ic_reset (program);
  nimfx_test_ic_assert_log (program, "commit(ab) preedit(,0) end");
  nimfx_test_ic_reset (program);
  nimfx_test_ic_assert_log (program, "");

  /* The helper has ended its composition too. */
  nimfx_test_ic_type (program, "c");
  g_assert_cmpstr (program->preedit, ==, "c");
  nimfx_test_ic_reset (program);
  g_string_truncate (program->log, 0);

  /* A reset answers a key that still waits. Its reply changes nothing. */
  nimfx_test_ic_send (program, 'd', 0);
  nimfx_test_ic_send (program, 'e', 0);
  g_assert_cmpint (program->n_waiting, ==, 2);
  nimfx_test_ic_reset (program);
  g_assert_cmpint (program->n_waiting, ==, 0);
  g_assert_true (program->handled);
  nimfx_test_ic_type (program, "f");
  nimfx_test_ic_assert_log (program, "start preedit(f,1)");
}

static void
restart_composition (NimfxServiceIC *ic)
{
  nimfx_service_ic_reset (ic);
  nimfx_test_ic_send ((NimfxTestIC *) ic, 'b', 0);
}

static void
test_engine_restart_in_preedit (Fixture                    *fixture,
                                G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;

  program->on_next_preedit = restart_composition;
  nimfx_test_ic_type (program, "a");
  g_assert_null (program->on_next_preedit);
  g_assert_cmpstr (program->text->str, ==, "a");
  g_assert_cmpstr (program->preedit, ==, "b");
  nimfx_test_ic_type (program, "c");
  g_assert_cmpstr (program->preedit, ==, "bc");
}

static void
test_engine_reset_in_commit (Fixture                    *fixture,
                             G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;

  nimfx_test_ic_type (program, "a ");
  program->on_next_commit = nimfx_service_ic_reset;
  nimfx_test_ic_press (program, NIMFX_KEY_Return, 0);
  g_assert_null (program->on_next_commit);
  g_assert_cmpstr (program->text->str, ==, "a0");
  g_assert_cmpstr (program->preedit, ==, "");
  g_assert_cmpuint (nimfx_candidates_get_length (get_candidates (program)), ==, 0);
  nimfx_test_ic_type (program, "b");
  g_assert_cmpstr (program->preedit, ==, "b");
}

static void
test_engine_candidates (Fixture                    *fixture,
                        G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC     *program    = fixture->one;
  NimfxServiceIC  *ic         = NIMFX_SERVICE_IC (program);
  NimfxCandidates *candidates = get_candidates (program);

  nimfx_test_ic_type (program, "a  ");
  g_assert_cmpuint (nimfx_candidates_get_length (candidates), ==, 9);
  g_assert_cmpstr (nimfx_candidates_get_text (candidates, 1), ==, "a1");
  g_assert_cmpstr (nimfx_candidates_get_comment (candidates, 1), ==, "d1");
  g_assert_cmpint (nimfx_candidates_get_selected (candidates), ==, 1);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 1);
  g_assert_cmpuint (nimfx_candidates_get_n_pages (candidates), ==, 3);

  nimfx_service_ic_go_to_page (ic, 3);
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_space, 0));
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 3);
  g_assert_cmpuint (nimfx_candidates_get_length (candidates), ==, 2);
  g_assert_cmpint (nimfx_candidates_get_selected (candidates), ==, 1);

  /* A click */
  g_string_truncate (program->log, 0);
  nimfx_service_ic_select_candidate (ic, 0);
  nimfx_test_ic_type (program, "b");
  nimfx_test_ic_assert_log (program, "commit(a18) preedit(,0) end start preedit(b,1)");
  g_assert_cmpuint (nimfx_candidates_get_length (candidates), ==, 0);

  /* A reset closes the list, and later clicks do nothing. */
  nimfx_test_ic_type (program, " ");
  g_assert_cmpuint (nimfx_candidates_get_length (candidates), ==, 9);
  nimfx_test_ic_reset (program);
  g_assert_cmpuint (nimfx_candidates_get_length (candidates), ==, 0);
  g_string_truncate (program->log, 0);
  nimfx_service_ic_select_candidate (ic, 0);
  nimfx_service_ic_go_to_page (ic, 2);
  nimfx_test_ic_type (program, "c");
  nimfx_test_ic_assert_log (program, "start preedit(c,1)");
  /* Large unsigned page clamps to last page instead of wrapping negative. */
  nimfx_test_ic_type (program, " ");
  nimfx_service_ic_go_to_page (ic, G_MAXUINT);
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_space, 0));
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 3);
  nimfx_test_ic_reset (program);
}

static void
test_engine_candidates_asdf_and_no_shortcuts (Fixture                    *fixture,
                                              G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC     *program    = fixture->one;
  NimfxServiceIC  *ic         = NIMFX_SERVICE_IC (program);
  NimfxCandidates *candidates = get_candidates (program);

  nimfx_test_ic_type (program, "a  ");
  g_assert_cmpuint (nimfx_candidates_get_length (candidates), ==, 9);
  g_string_truncate (program->log, 0);
  /* Double-click must only select once. */
  nimfx_service_ic_select_candidate (ic, 2);
  nimfx_service_ic_select_candidate (ic, 2);
  nimfx_test_ic_type (program, "b");
  nimfx_test_ic_assert_log (program, "commit(a2) preedit(,0) end start preedit(b,1)");
}

static void
test_engine_ignores_an_empty_list (Fixture                    *fixture,
                                   G_GNUC_UNUSED gconstpointer mode)
{
  g_assert_true (nimfx_test_ic_press (fixture->one, 'a', 0));
  g_assert_cmpuint (nimfx_candidates_get_length (get_candidates (fixture->one)), ==, 0);
}

/* Each command takes 800 ms in the second field. The program gives up on
 * the whole connection if it waits 1.5 seconds for a key. */
static void
test_engine_key_deadline (Fixture                    *fixture,
                          G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *slow   = fixture->two;
  NimfxEngine *engine = nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (slow));

  g_assert_true (nimfx_test_ic_press (fixture->one, 'a', 0));
  nimfx_test_ic_assert_log (fixture->one, "start preedit(a,1)");

  gint64 start = g_get_monotonic_time ();

  g_assert_false (nimfx_test_ic_press (slow, 'b', 0));
  g_assert_cmpint (g_get_monotonic_time () - start, <, 1500 * G_TIME_SPAN_MILLISECOND);
  nimfx_test_ic_assert_log (slow, "");
  g_assert_cmpstr (nimfx_engine_get_icon_name (engine), ==, "nimfx-mozc");

  /* The helper answers 'b' before it sees 'c'. Only 'c' starts a composition. */
  g_assert_true (nimfx_test_ic_press (slow, 'c', 0));
  nimfx_test_ic_assert_log (slow, "start preedit(c,1)");
  g_assert_true (nimfx_test_ic_press (fixture->one, 'd', 0));
  nimfx_test_ic_assert_log (fixture->one, "preedit(ad,2)");
}

/* The program keeps the text that the user saw. */
static void
test_engine_loses_the_helper (Fixture                    *fixture,
                              G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;
  NimfxEngine *engine  = nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (program));

  nimfx_test_ic_type (program, "ab");
  g_string_truncate (program->log, 0);

  gint64 start = g_get_monotonic_time ();

  expect_warning ("*timed out*");
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_F1, 0));
  g_test_assert_expected_messages ();
  nimfx_test_ic_assert_log (program, "commit(ab) preedit(,0) end");
  /* libnimfx gives up after 1.5 seconds. */
  g_assert_cmpint (g_get_monotonic_time () - start, <, 1300 * G_TIME_SPAN_MILLISECOND);

  /* Japanese stays off for a while, and the tray shows it. */
  g_assert_cmpstr (nimfx_engine_get_icon_name (engine), ==, "dialog-warning");
  g_assert_false (nimfx_test_ic_press (program, 'a', 0));
  g_assert_false (nimfx_test_ic_press (fixture->two, 'a', 0));
  nimfx_test_ic_assert_log (program, "");
}

/* Closed programs do not leave sessions behind. */
static void
test_engine_deletes_sessions (Fixture                    *fixture,
                              G_GNUC_UNUSED gconstpointer mode)
{
  g_autofree gchar *log = NULL;

  for (gint i = 0; i < 3; i++)
  {
    NimfxTestIC *program = nimfx_test_ic_new (module_get_type (), "nimfx-mozc");

    nimfx_test_ic_type (program, "a");
    nimfx_test_ic_free (program);
    nimfx_test_ic_type (fixture->one, "a");
  }

  nimfx_test_ic_type (fixture->one, "a");
  g_assert_true (g_file_get_contents (fixture->log, &log, NULL, NULL));

  g_auto(GStrv) lines     = g_strsplit (log, "\n", -1);
  guint         n_created = 0, n_deleted = 0;

  for (guint i = 0; lines[i]; i++)
  {
    n_created += g_str_has_prefix (lines[i], "CreateSession");
    n_deleted += g_str_has_prefix (lines[i], "DeleteSession");
  }

  g_assert_cmpuint (n_created, ==, 4);
  g_assert_cmpuint (n_deleted, ==, 3);
}

static void
test_engine_clamps_cursor (Fixture                    *fixture,
                           G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;
  g_assert_true (nimfx_test_ic_press (program, 'a', 0));
  g_assert_cmpstr (program->preedit, ==, "ab");
  g_assert_cmpint (program->cursor_pos, ==, 2);
}

static void
test_engine_max_candidate_index (Fixture                    *fixture,
                                 G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;
  g_assert_true (nimfx_test_ic_press (program, 'a', 0));
  NimfxCandidates *c = get_candidates (program);
  g_assert_cmpuint (nimfx_candidates_get_length (c), ==, 1);
  g_assert_cmpuint (nimfx_candidates_get_page (c), ==,
                    nimfx_candidates_get_n_pages (c));
}

static void
dispose_on_commit (NimfxServiceIC *ic)
{
  g_object_run_dispose (G_OBJECT (ic));
}

static void
test_engine_disposed_in_reply (Fixture                    *fixture,
                               G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC    *program = fixture->one;
  NimfxServiceIC *ic      = NIMFX_SERVICE_IC (program);

  program->on_next_commit = dispose_on_commit;
  nimfx_test_ic_type (program, "a");
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Return, 0));
  g_assert_cmpstr (program->text->str, ==, "a");
  g_assert_null (nimfx_service_ic_get_engine (ic));
}

static void
test_engine_candidates_wide_and_invalid_shortcuts (Fixture                    *fixture,
                                                   G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC    *program = fixture->one;
  NimfxServiceIC *ic      = NIMFX_SERVICE_IC (program);

  /* The first two shortcuts cannot be sent as one ASCII key. */
  for (guint i = 0; i < 3; i++)
  {
    nimfx_test_ic_type (program, "a ");
    nimfx_service_ic_select_candidate (ic, i);
    nimfx_test_ic_type (fixture->two, "z");
  }
  g_assert_cmpstr (program->text->str, ==, "a0a1a2");
}

static void
test_engine_burst_paging (Fixture                    *fixture,
                          G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;
  NimfxServiceIC *ic = NIMFX_SERVICE_IC (program);
  NimfxCandidates *c = get_candidates (program);
  nimfx_test_ic_type (program, "a ");
  g_assert_cmpuint (nimfx_candidates_get_n_pages (c), ==, 10);
  nimfx_service_ic_go_to_page (ic, 4);
  nimfx_service_ic_go_to_page (ic, 7);
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_space, 0));
  g_assert_cmpuint (nimfx_candidates_get_page (c), ==, 7);
  nimfx_test_ic_reset (program);
}

static void
test_engine_click_during_page_change (Fixture                    *fixture,
                                      G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC     *program    = fixture->one;
  NimfxServiceIC  *ic         = NIMFX_SERVICE_IC (program);
  NimfxCandidates *candidates = get_candidates (program);

  nimfx_test_ic_type (program, "a ");
  nimfx_service_ic_go_to_page (ic, 2);
  g_assert_cmpstr (nimfx_candidates_get_text (candidates, 1), ==, "a1");
  nimfx_service_ic_select_candidate (ic, 1);

  /* A key in another context waits for the earlier commands to finish. */
  nimfx_test_ic_type (fixture->two, "z");
  g_assert_cmpstr (program->text->str, ==, "");
  g_assert_cmpstr (nimfx_candidates_get_text (candidates, 1), ==, "a10");
  nimfx_service_ic_select_candidate (ic, 1);
  nimfx_service_ic_go_to_page (ic, 1);
  nimfx_test_ic_type (fixture->two, "x");
  g_assert_cmpstr (program->text->str, ==, "a10");

  g_autofree gchar *log = NULL;

  g_assert_true (g_file_get_contents (fixture->log, &log, NULL, NULL));
  g_assert_null (strstr (log, "pageup"));
}

static void
test_engine_click_during_key (Fixture                    *fixture,
                              G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC    *program = fixture->one;
  NimfxServiceIC *ic      = NIMFX_SERVICE_IC (program);

  nimfx_test_ic_type (program, "a ");
  nimfx_test_ic_send (program, NIMFX_KEY_Return, 0);
  nimfx_service_ic_select_candidate (ic, 1);
  nimfx_service_ic_go_to_page (ic, 2);
  nimfx_test_ic_type (program, "b");
  g_assert_cmpstr (program->text->str, ==, "a0");
  g_assert_cmpstr (program->preedit, ==, "b");

  g_autofree gchar *log = NULL;

  g_assert_true (g_file_get_contents (fixture->log, &log, NULL, NULL));
  g_assert_null (strstr (log, "pagedown"));
}

static void
test_engine_stuck_page (Fixture                    *fixture,
                        G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;
  NimfxServiceIC *ic = NIMFX_SERVICE_IC (program);
  NimfxCandidates *c = get_candidates (program);
  nimfx_test_ic_type (program, "a ");
  nimfx_service_ic_go_to_page (ic, 3);
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_space, 0));
  g_assert_cmpuint (nimfx_candidates_get_page (c), ==, 1);
  nimfx_test_ic_reset (program);
}

static void
test_engine_stale_page_isolation (Fixture                    *fixture,
                                  G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;
  NimfxServiceIC *ic = NIMFX_SERVICE_IC (program);
  nimfx_test_ic_type (program, "a ");
  nimfx_service_ic_go_to_page (ic, 3);
  nimfx_test_ic_reset (program);
  nimfx_test_ic_type (program, "b ");
  g_assert_cmpuint (nimfx_candidates_get_page (get_candidates (program)), ==, 1);
  nimfx_test_ic_reset (program);
}

static void
lose_helper_with_candidates (NimfxTestIC *program)
{
  expect_warning ("*process exited*");
  nimfx_test_ic_type (program, "a ");
  g_assert_cmpuint (nimfx_candidates_get_length (get_candidates (program)), >, 0);
  /* Wait for the helper exit EOF / timer (TIMER_MS = 50ms) to report lost process. */
  for (gint i = 0; i < 500; i++)
  {
    g_main_context_iteration (NULL, FALSE);
    g_usleep (1000);
  }
  g_test_assert_expected_messages ();
}

static void
test_engine_restart_after_exit (Fixture                    *fixture,
                                G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC *program = fixture->one;

  lose_helper_with_candidates (program);
  set_mode ("");
  program->on_next_commit = restart_composition;
  nimfx_test_ic_type (program, "x");
  nimfx_test_ic_type (fixture->two, "z");
  g_assert_null (program->on_next_commit);
  g_assert_cmpstr (program->text->str, ==, "a");
  g_assert_cmpstr (program->preedit, ==, "b");
  nimfx_test_ic_type (program, "c");
  g_assert_cmpstr (program->preedit, ==, "bc");
}

static void
test_engine_no_respawn_on_candidate_actions (Fixture                    *fixture,
                                             G_GNUC_UNUSED gconstpointer mode)
{
  NimfxTestIC    *program = fixture->one;
  NimfxServiceIC *ic      = NIMFX_SERVICE_IC (program);

  lose_helper_with_candidates (program);
  nimfx_service_ic_select_candidate (ic, 0);
  nimfx_service_ic_go_to_page (ic, 2);
  g_autofree gchar *log = NULL;
  g_assert_true (g_file_get_contents (fixture->log, &log, NULL, NULL));
  g_auto(GStrv) lines = g_strsplit (log, "\n", -1);
  guint creates = 0;
  for (guint i = 0; lines[i]; i++)
    creates += g_str_has_prefix (lines[i], "CreateSession");
  g_assert_cmpuint (creates, ==, 1);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  nimfx_test_register_engine (module_register_type, module_get_type);

  g_test_add_func ("/mozc/sexp/reply", test_sexp_reply);
  g_test_add_func ("/mozc/protocol/candidate-window", test_candidate_window);
  g_test_add_func ("/mozc/sexp/forms", test_sexp_forms);
  g_test_add_func ("/mozc/sexp/malformed", test_sexp_malformed);
  g_test_add_func ("/mozc/sexp/dotted-tail", test_sexp_dotted_tail);
  g_test_add_func ("/mozc/sexp/numbers", test_sexp_numbers);
  g_test_add_func ("/mozc/key/tokens", test_key_tokens);
  g_test_add_func ("/mozc/helper/sessions", test_helper_sessions);
  g_test_add_func ("/mozc/helper/failures", test_helper_failures);
  g_test_add_func ("/mozc/helper/cancel-after-exit", test_helper_cancel_after_exit);
  g_test_add_func ("/mozc/helper/restarts-after-exit", test_helper_restarts_after_exit);
  g_test_add_func ("/mozc/helper/repeated-exits-back-off", test_helper_repeated_exits_back_off);
  g_test_add_func ("/mozc/helper/exit-counter-resets-after-work",
                   test_helper_exit_counter_resets_after_work);
  g_test_add_func ("/mozc/helper/write-errors", test_helper_write_errors);
  g_test_add_func ("/mozc/helper/exits-while-idle", test_helper_exits_while_idle);
  g_test_add_func ("/mozc/helper/hangs", test_helper_hangs);
  g_test_add_func ("/mozc/helper/key-deadline", test_helper_key_deadline);
  g_test_add_func ("/mozc/helper/starts-slowly", test_helper_starts_slowly);
  g_test_add_func ("/mozc/helper/never-starts", test_helper_never_starts);
  g_test_add_func ("/mozc/helper/is-missing", test_helper_is_missing);

#define ADD_ENGINE_TEST(name, mode, function) \
  g_test_add ("/mozc/engine/" name, Fixture, mode, fixture_set_up, function, fixture_tear_down)

  ADD_ENGINE_TEST ("composes", "", test_engine_composes);
  ADD_ENGINE_TEST ("resets-at-once", "", test_engine_resets_at_once);
  ADD_ENGINE_TEST ("restart-in-preedit", "", test_engine_restart_in_preedit);
  ADD_ENGINE_TEST ("reset-in-commit", "", test_engine_reset_in_commit);
  ADD_ENGINE_TEST ("candidates", "", test_engine_candidates);
  ADD_ENGINE_TEST ("candidates-asdf", "asdf-shortcuts", test_engine_candidates_asdf_and_no_shortcuts);
  ADD_ENGINE_TEST ("candidates-no-shortcuts", "no-shortcuts", test_engine_candidates_asdf_and_no_shortcuts);
  ADD_ENGINE_TEST ("empty-list", "no-candidates", test_engine_ignores_an_empty_list);
  ADD_ENGINE_TEST ("key-deadline", "slow-session=0.80", test_engine_key_deadline);
  ADD_ENGINE_TEST ("loses-the-helper", "", test_engine_loses_the_helper);
  ADD_ENGINE_TEST ("deletes-sessions", "", test_engine_deletes_sessions);
  ADD_ENGINE_TEST ("clamps-cursor", "cursor-oob", test_engine_clamps_cursor);
  ADD_ENGINE_TEST ("max-candidate-index", "max-index", test_engine_max_candidate_index);
  ADD_ENGINE_TEST ("disposed-in-reply", "", test_engine_disposed_in_reply);
  ADD_ENGINE_TEST ("wide-and-invalid-shortcuts", "wide-bad-shortcuts",
                   test_engine_candidates_wide_and_invalid_shortcuts);
  ADD_ENGINE_TEST ("burst-paging", "many-candidates", test_engine_burst_paging);
  ADD_ENGINE_TEST ("click-during-page-change", "", test_engine_click_during_page_change);
  ADD_ENGINE_TEST ("click-during-key", "", test_engine_click_during_key);
  ADD_ENGINE_TEST ("stuck-page", "stuck-page", test_engine_stuck_page);
  ADD_ENGINE_TEST ("stale-page-isolation", "", test_engine_stale_page_isolation);
  ADD_ENGINE_TEST ("restart-after-exit", "orphan-after-candidates", test_engine_restart_after_exit);
  ADD_ENGINE_TEST ("no-respawn-on-candidate-actions", "orphan-after-candidates",
                   test_engine_no_respawn_on_candidate_actions);

  return g_test_run ();
}

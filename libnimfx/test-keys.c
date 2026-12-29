/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-keys.c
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


#include "nimfx.h"

static gboolean
matches (guint        state,
         guint        keyval,
         const gchar *shortcut)
{
  const gchar *shortcuts[] = { "F1", shortcut, NULL };
  NimfxKey   **keys        = nimfx_key_newv (shortcuts);
  NimfxEvent   event       = { .key = { NIMFX_EVENT_KEY_PRESS, state, keyval, 0 } };
  gboolean     found       = nimfx_event_matches (&event, (const NimfxKey **) keys);

  nimfx_key_freev (keys);
  return found;
}

static void
test_matches (void)
{
  g_assert_true  (matches (0, NIMFX_KEY_Hangul, "Hangul"));
  g_assert_true  (matches (NIMFX_CONTROL_MASK, NIMFX_KEY_space, "<Control> space"));
  g_assert_false (matches (0, NIMFX_KEY_space, "<Control> space"));
  g_assert_false (matches (NIMFX_CONTROL_MASK | NIMFX_SHIFT_MASK, NIMFX_KEY_space,
                           "<Control> space"));
  g_assert_false (matches (NIMFX_CONTROL_MASK, NIMFX_KEY_a, "<Control> space"));

  /* A locked key or the mouse does not change a shortcut. */
  g_assert_true  (matches (NIMFX_CONTROL_MASK | NIMFX_LOCK_MASK | NIMFX_MOD2_MASK |
                           NIMFX_BUTTON1_MASK, NIMFX_KEY_space, "<Control> space"));

  /* Caps Lock flips ASCII letter case; matching must still recognize shortcuts. */
  g_assert_true  (matches (NIMFX_CONTROL_MASK | NIMFX_MOD1_MASK | NIMFX_LOCK_MASK,
                           NIMFX_KEY_J, "<Control> <Mod1> j"));
  g_assert_true  (matches (NIMFX_SHIFT_MASK | NIMFX_LOCK_MASK,
                           NIMFX_KEY_j, "<Shift> J"));
  g_assert_false (matches (NIMFX_CONTROL_MASK | NIMFX_MOD1_MASK,
                           NIMFX_KEY_J, "<Control> <Mod1> j"));

  /* Invalid shortcut strings must be ignored and never match keyval 0. */
  const gchar *invalid[] = { "", "<Control> NotAValidKey", NULL };
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*NotAValidKey*");
  NimfxKey   **parsed    = nimfx_key_newv (invalid);
  g_test_assert_expected_messages ();
  NimfxEvent   nosym     = { .key = { NIMFX_EVENT_KEY_PRESS, 0, 0, 0 } };
  NimfxEvent   ctrl_zero = { .key = { NIMFX_EVENT_KEY_PRESS, NIMFX_CONTROL_MASK, 0, 0 } };

  g_assert_null (parsed[0]);
  g_assert_false (nimfx_event_matches (&nosym, (const NimfxKey **) parsed));
  g_assert_false (nimfx_event_matches (&ctrl_zero, (const NimfxKey **) parsed));
  nimfx_key_freev (parsed);

  /* NULL key list, manual keyval 0 entry, and non-letter ASCII under Caps Lock. */
  g_assert_false (nimfx_event_matches (&nosym, NULL));
  NimfxKey        zero_key = { NIMFX_CONTROL_MASK, 0 };
  const NimfxKey *manual[] = { &zero_key, NULL };
  NimfxEvent      ctrl_a   = { .key = { NIMFX_EVENT_KEY_PRESS, NIMFX_CONTROL_MASK, NIMFX_KEY_a, 0 } };
  g_assert_false (nimfx_event_matches (&ctrl_zero, manual));
  g_assert_false (nimfx_event_matches (&ctrl_a, manual));
  g_assert_false (matches (NIMFX_CONTROL_MASK | NIMFX_LOCK_MASK, '@', "<Control> grave"));
}

static void
test_key_newv_invalid_and_compaction (void)
{
  NimfxKey **empty = nimfx_key_newv (NULL);

  g_assert_nonnull (empty);
  g_assert_null (empty[0]);
  nimfx_key_freev (empty);

  const gchar *mixed[] = { "", "<Control>", "<Control> NotAValidKey", "<Shift> space", NULL };
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*NotAValidKey*");
  NimfxKey **parsed = nimfx_key_newv (mixed);
  g_test_assert_expected_messages ();

  g_assert_nonnull (parsed[0]);
  g_assert_cmpuint (parsed[0]->state, ==, NIMFX_SHIFT_MASK);
  g_assert_cmpuint (parsed[0]->keyval, ==, NIMFX_KEY_space);
  g_assert_null (parsed[1]);
  nimfx_key_freev (parsed);
}

static void
test_qwerty_keycodes (void)
{
  const struct { guint16 code; guint state; guint expected; } cases[] = {
    { 10, 0,                '1'  },
    { 10, NIMFX_SHIFT_MASK, '!'  },
    { 11, 0,                '2'  },
    { 11, NIMFX_SHIFT_MASK, '@'  },
    { 12, 0,                '3'  },
    { 12, NIMFX_SHIFT_MASK, '#'  },
    { 13, 0,                '4'  },
    { 13, NIMFX_SHIFT_MASK, '$'  },
    { 14, 0,                '5'  },
    { 14, NIMFX_SHIFT_MASK, '%'  },
    { 15, 0,                '6'  },
    { 15, NIMFX_SHIFT_MASK, '^'  },
    { 16, 0,                '7'  },
    { 16, NIMFX_SHIFT_MASK, '&'  },
    { 17, 0,                '8'  },
    { 17, NIMFX_SHIFT_MASK, '*'  },
    { 18, 0,                '9'  },
    { 18, NIMFX_SHIFT_MASK, '('  },
    { 19, 0,                '0'  },
    { 19, NIMFX_SHIFT_MASK, ')'  },
    { 49, 0,                '`'  },
    { 49, NIMFX_SHIFT_MASK, '~'  },
    { 51, 0,                '\\' },
    { 51, NIMFX_SHIFT_MASK, '|'  },
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    NimfxEvent event = { .key = { NIMFX_EVENT_KEY_PRESS, cases[i].state, 0, cases[i].code } };

    g_assert_cmpuint (nimfx_event_keycode_to_qwerty_keyval (&event), ==, cases[i].expected);
  }

  NimfxEvent unmapped = { .key = { NIMFX_EVENT_KEY_PRESS, 0, 'x', 99 } };
  g_assert_cmpuint (nimfx_event_keycode_to_qwerty_keyval (&unmapped), ==, 'x');
}

/* The user records the shortcut in one toolkit and uses it in all. */
static void
test_super_key (void)
{
  const guint        events[]    = { NIMFX_MOD4_MASK, NIMFX_SUPER_MASK,
                                     NIMFX_MOD4_MASK | NIMFX_SUPER_MASK | NIMFX_HYPER_MASK };
  const gchar *const shortcuts[] = { "<Super> space", "<Mod4> space" };

  for (guint i = 0; i < G_N_ELEMENTS (shortcuts); i++)
  {
    for (guint j = 0; j < G_N_ELEMENTS (events); j++)
      g_assert_true (matches (events[j], NIMFX_KEY_space, shortcuts[i]));

    g_assert_false (matches (0, NIMFX_KEY_space, shortcuts[i]));
    g_assert_false (matches (NIMFX_MOD1_MASK, NIMFX_KEY_space, shortcuts[i]));
  }

  g_assert_true  (matches (NIMFX_MOD1_MASK, NIMFX_KEY_space, "<Mod1> <Meta> space"));
  g_assert_false (matches (0, NIMFX_KEY_space, "<Meta> space"));
}

static void
test_text (void)
{
  const struct { NimfxKey key; const gchar *text; } cases[] = {
    { { 0, NIMFX_KEY_Hangul },                                    "Hangul" },
    { { 0, NIMFX_KEY_Zenkaku_Hankaku },                           "Zenkaku_Hankaku" },
    { { NIMFX_CONTROL_MASK, NIMFX_KEY_space },                    "<Control> space" },
    { { NIMFX_CONTROL_MASK | NIMFX_MOD1_MASK, NIMFX_KEY_j },      "<Control> <Mod1> j" },
    { { NIMFX_SHIFT_MASK | NIMFX_SUPER_MASK, NIMFX_KEY_Return },  "<Shift> <Super> Return" },
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    g_autofree gchar *text   = nimfx_key_to_string (&cases[i].key);
    const gchar      *read[] = { text, NULL };
    NimfxKey        **keys   = nimfx_key_newv (read);

    g_assert_cmpstr (text, ==, cases[i].text);
    g_assert_cmpuint (keys[0]->state, ==, cases[i].key.state);
    g_assert_cmpuint (keys[0]->keyval, ==, cases[i].key.keyval);
    nimfx_key_freev (keys);
  }

  /* A key that this version does not know, and a bit without a meaning */
  g_assert_null (nimfx_key_to_string (&(NimfxKey) { 0, 0x12345678 }));
  g_autofree gchar *text = nimfx_key_to_string (&(NimfxKey) { NIMFX_MODIFIER_RESERVED_13_MASK,
                                                              NIMFX_KEY_a });
  g_assert_cmpstr (text, ==, "a");
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/keys/matches", test_matches);
  g_test_add_func ("/keys/invalid-and-compaction", test_key_newv_invalid_and_compaction);
  g_test_add_func ("/keys/qwerty-keycodes", test_qwerty_keycodes);
  g_test_add_func ("/keys/super-key", test_super_key);
  g_test_add_func ("/keys/text", test_text);
  return g_test_run ();
}

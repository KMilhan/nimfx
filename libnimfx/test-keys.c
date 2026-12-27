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
  g_test_add_func ("/keys/super-key", test_super_key);
  g_test_add_func ("/keys/text", test_text);
  return g_test_run ();
}

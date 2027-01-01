/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nimfx-libhangul.c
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
#include <xkbcommon/xkbcommon-keysyms.h>
#include "nimfx-test-ic.h"

#define ENGINE_ID "nimfx-libhangul"

extern void  module_register_type (GTypeModule *type_module);
extern GType module_get_type      (void);

static GSettings *settings;

static NimfxTestIC *
program_new (void)
{
  return nimfx_test_ic_new (module_get_type (), ENGINE_ID);
}

static NimfxCandidates *
get_candidates (NimfxTestIC *program)
{
  return nimfx_service_ic_get_candidates (NIMFX_SERVICE_IC (program));
}

static guint
count_candidates (NimfxTestIC *program)
{
  return nimfx_candidates_get_length (get_candidates (program));
}

/* The text comes before the next syllable, so that a program never shows both in
 * the wrong order. */
static void
test_compose (void)
{
  NimfxTestIC *program = program_new ();

  nimfx_test_ic_type (program, "gks");
  nimfx_test_ic_assert_log (program, "start preedit(ㅎ,1) preedit(하,1) preedit(한,1)");
  nimfx_test_ic_type (program, "r");
  nimfx_test_ic_assert_log (program, "commit(한) preedit(ㄱ,1)");
  nimfx_test_ic_type (program, "mf");
  nimfx_test_ic_reset (program);
  nimfx_test_ic_assert_log (program, "preedit(그,1) preedit(글,1) commit(글) preedit(,0) end");
  g_assert_cmpstr (program->text->str, ==, "한글");

  nimfx_test_ic_free (program);
}

/* A syllable has three bytes. Attributes and the cursor count characters. */
static void
test_preedit_counts_characters (void)
{
  NimfxTestIC *program = program_new ();

  nimfx_test_ic_type (program, "gks");
  g_assert_nonnull (program->attrs[0]);
  g_assert_cmpint (program->attrs[0]->type, ==, NIMFX_PREEDIT_ATTR_UNDERLINE);
  g_assert_cmpuint (program->attrs[0]->start_index, ==, 0);
  g_assert_cmpuint (program->attrs[0]->end_index, ==, 1);
  g_assert_null (program->attrs[1]);
  g_assert_cmpint (program->cursor_pos, ==, 1);

  nimfx_test_ic_reset (program);
  g_assert_null (program->attrs[0]);

  nimfx_test_ic_free (program);
}

/* What the user types in one program must not change another one. */
static void
test_programs_are_independent (void)
{
  NimfxTestIC *one = program_new ();
  NimfxTestIC *two = program_new ();

  nimfx_test_ic_type (one, "gk");
  nimfx_test_ic_type (two, "dk");
  nimfx_test_ic_reset (two);
  g_assert_cmpstr (two->text->str, ==, "아");
  g_assert_cmpstr (one->text->str, ==, "");
  g_assert_cmpstr (one->preedit, ==, "하");

  nimfx_test_ic_type (one, "s");
  nimfx_test_ic_free (two);
  nimfx_test_ic_reset (one);
  g_assert_cmpstr (one->text->str, ==, "한");

  nimfx_test_ic_free (one);
}

/* Firefox can replace the first of two commits from the same key. */
static void
test_delimiter_joins_the_syllable (void)
{
  NimfxTestIC *program = program_new ();

  nimfx_test_ic_type (program, "gks");
  g_string_truncate (program->log, 0);
  g_assert_true (nimfx_test_ic_press (program, '.', 0));
  nimfx_test_ic_assert_log (program, "commit(한.) preedit(,0) end");

  nimfx_test_ic_type (program, "rmf");
  g_string_truncate (program->log, 0);
  g_assert_true (nimfx_test_ic_press (program, ' ', 0));
  nimfx_test_ic_assert_log (program, "commit(글 ) preedit(,0) end");

  /* Without a syllable only punctuation is ours. */
  g_assert_false (nimfx_test_ic_press (program, ' ', 0));
  g_assert_false (nimfx_test_ic_press (program, '1', 0));
  g_assert_true (nimfx_test_ic_press (program, '?', NIMFX_SHIFT_MASK));
  nimfx_test_ic_assert_log (program, "commit(?)");

  nimfx_test_ic_free (program);
}

static void
test_shortcuts_reach_the_program (void)
{
  static const guint modifiers[] = { NIMFX_CONTROL_MASK, NIMFX_MOD1_MASK, NIMFX_MOD4_MASK,
                                     NIMFX_SUPER_MASK };
  NimfxTestIC       *program = program_new ();

  for (guint i = 0; i < G_N_ELEMENTS (modifiers); i++)
  {
    nimfx_test_ic_type (program, "gk");
    g_string_truncate (program->log, 0);
    g_assert_false (nimfx_test_ic_press (program, '.', modifiers[i]));
    nimfx_test_ic_assert_log (program, "commit(하) preedit(,0) end");
    g_assert_false (nimfx_test_ic_press (program, '/', modifiers[i]));
    g_assert_false (nimfx_test_ic_press (program, 'r', modifiers[i]));
    nimfx_test_ic_assert_log (program, "");
  }

  nimfx_test_ic_free (program);
}

static void
test_editing_keys (void)
{
  NimfxTestIC *program = program_new ();

  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_BackSpace, 0));
  nimfx_test_ic_type (program, "gk");
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_BackSpace, 0));
  g_assert_cmpstr (program->preedit, ==, "ㅎ");
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_BackSpace, 0));
  g_assert_cmpstr (program->preedit, ==, "");
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_BackSpace, 0));

  /* The new line comes after the text. */
  nimfx_test_ic_type (program, "gk");
  g_string_truncate (program->log, 0);
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Return, 0));
  nimfx_test_ic_assert_log (program, "commit(하) preedit(,0) end");

  /* Pure modifier and lock keys must not flush or split an active syllable. */
  const guint modifiers[] = {
    NIMFX_KEY_Shift_L, NIMFX_KEY_Shift_R,
    NIMFX_KEY_Control_L, NIMFX_KEY_Control_R,
    NIMFX_KEY_Caps_Lock, NIMFX_KEY_Shift_Lock,
    NIMFX_KEY_Meta_L, NIMFX_KEY_Meta_R,
    NIMFX_KEY_Alt_L, NIMFX_KEY_Alt_R,
    NIMFX_KEY_Super_L, NIMFX_KEY_Super_R,
    NIMFX_KEY_ISO_Level3_Shift, NIMFX_KEY_Scroll_Lock,
    0xff7f, 0xffed, 0xffee
  };
  nimfx_test_ic_type (program, "gk");
  g_string_truncate (program->log, 0);
  for (guint i = 0; i < G_N_ELEMENTS (modifiers); i++)
    g_assert_false (nimfx_test_ic_press (program, modifiers[i], 0));
  nimfx_test_ic_assert_log (program, "");
  nimfx_test_ic_type (program, "s");
  g_assert_cmpstr (program->preedit, ==, "한");
  nimfx_test_ic_reset (program);

  /* Single modifier as hanja-key asks for surrounding on press only, never release. */
  const gchar *ctrl_r[] = { "Control_R", NULL };
  g_settings_set_strv (settings, "hanja-keys", ctrl_r);
  NimfxEvent press_cr   = { .key = { NIMFX_EVENT_KEY_PRESS, 0, NIMFX_KEY_Control_R, 0 } };
  NimfxEvent release_cr = { .key = { NIMFX_EVENT_KEY_RELEASE, 0, NIMFX_KEY_Control_R, 0 } };
  g_assert_true (nimfx_service_ic_needs_surrounding (NIMFX_SERVICE_IC (program), &press_cr));
  g_assert_false (nimfx_service_ic_needs_surrounding (NIMFX_SERVICE_IC (program), &release_cr));
  g_settings_reset (settings, "hanja-keys");

  /* A modifier-based Hanja shortcut works on active preedit without flushing it. */
  const gchar *ctrl_h[] = { "<Control> h", NULL };
  g_settings_set_strv (settings, "hanja-keys", ctrl_h);
  nimfx_test_ic_type (program, "gks");
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Control_L, 0));
  g_assert_cmpstr (program->preedit, ==, "한");
  g_assert_true (nimfx_test_ic_press (program, 'h', NIMFX_CONTROL_MASK));
  g_assert_cmpuint (count_candidates (program), >, 1);
  /* Pure modifier while candidates are visible is not swallowed. */
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Alt_L, 0));
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Escape, 0));
  g_settings_reset (settings, "hanja-keys");
  nimfx_test_ic_reset (program);

  nimfx_test_ic_free (program);
}

static void
test_media_keys (void)
{
  NimfxTestIC *program = program_new ();

  nimfx_test_ic_type (program, "gk");
  g_assert_false (nimfx_test_ic_press (program, XKB_KEY_XF86AudioRaiseVolume, 0));
  g_assert_false (nimfx_test_ic_press (program, XKB_KEY_XF86MonBrightnessDown, 0));
  nimfx_test_ic_type (program, "s");
  g_assert_cmpstr (program->preedit, ==, "한");
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0));
  g_assert_false (nimfx_test_ic_press (program, XKB_KEY_XF86AudioMute, 0));
  g_assert_false (nimfx_test_ic_press (program, XKB_KEY_XF86TouchpadToggle, 0));
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Print, 0));
  g_assert_cmpuint (count_candidates (program), >, 0);
  g_assert_cmpstr (program->preedit, ==, "한");

  g_assert_false (nimfx_test_ic_press (program, XKB_KEY_XF86Paste, 0));
  g_assert_cmpuint (count_candidates (program), ==, 0);
  g_assert_cmpstr (program->text->str, ==, "한");
  nimfx_test_ic_type (program, "rk");
  g_assert_false (nimfx_test_ic_press (program, XKB_KEY_XF86Back, 0));
  g_assert_cmpstr (program->preedit, ==, "");
  g_assert_cmpstr (program->text->str, ==, "한가");

  nimfx_test_ic_free (program);
}

static void
test_double_consonant_rule (void)
{
  NimfxTestIC *program = program_new ();

  g_settings_set_boolean (settings, "double-consonant-rule", TRUE);
  nimfx_test_ic_type (program, "rr");
  g_assert_cmpstr (program->preedit, ==, "ㄲ");
  nimfx_test_ic_reset (program);
  g_string_truncate (program->log, 0);

  g_settings_set_boolean (settings, "double-consonant-rule", FALSE);
  nimfx_test_ic_type (program, "rr");
  /* Qt clears the preedit on commit, even when the next letter is the same. */
  nimfx_test_ic_assert_log (program, "start preedit(ㄱ,1) commit(ㄱ) preedit(ㄱ,1)");
  g_assert_cmpstr (program->preedit, ==, "ㄱ");
  nimfx_test_ic_type (program, "k");
  g_assert_cmpstr (program->preedit, ==, "가");
  nimfx_test_ic_reset (program);

  /* Jongseong double consonants and remaining standalone initials split when FALSE. */
  const struct {
    const gchar *keys;
    const gchar *commit;
    const gchar *preedit;
  } splits[] = {
    { "rkrr", "각", "ㄱ" },
    { "rktt", "갓", "ㅅ" },
    { "rkfr", "",   "갉" },
    { "ee",   "ㄷ", "ㄷ" },
    { "qq",   "ㅂ", "ㅂ" },
    { "tt",   "ㅅ", "ㅅ" },
    { "ww",   "ㅈ", "ㅈ" },
  };
  for (guint i = 0; i < G_N_ELEMENTS (splits); i++)
  {
    g_string_truncate (program->text, 0);
    nimfx_test_ic_type (program, splits[i].keys);
    g_assert_cmpstr (program->text->str, ==, splits[i].commit);
    g_assert_cmpstr (program->preedit, ==, splits[i].preedit);
    nimfx_test_ic_reset (program);
  }
  g_settings_reset (settings, "double-consonant-rule");

  nimfx_test_ic_free (program);
}

static void
test_reset_when_splitting_a_syllable (void)
{
  NimfxTestIC *program = program_new ();

  nimfx_test_ic_type (program, "rkr");
  g_assert_cmpstr (program->preedit, ==, "각");

  program->on_next_commit = nimfx_service_ic_reset;
  nimfx_test_ic_type (program, "r");
  g_assert_null (program->on_next_commit);
  g_assert_cmpstr (program->text->str, ==, "각ㄱ");
  g_assert_cmpstr (program->preedit, ==, "");

  nimfx_test_ic_type (program, "k");
  g_assert_cmpstr (program->preedit, ==, "ㅏ");
  nimfx_test_ic_free (program);
}

/* A program that already runs gets a new layout too. */
static void
test_layout_changes (void)
{
  NimfxTestIC *program = program_new ();

  /* Switching layout mid-composition flushes the old buffer cleanly. */
  nimfx_test_ic_type (program, "gk");
  g_assert_cmpstr (program->preedit, ==, "하");
  nimfx_engine_set_method (nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (program)), "3f");
  nimfx_test_ic_type (program, "k");
  g_assert_cmpstr (program->text->str, ==, "하");
  g_assert_cmpstr (program->preedit, ==, "ㄱ");
  /* Non-layout setting changes keep the active preedit intact. */
  nimfx_engine_set_method (nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (program)), "2");
  nimfx_test_ic_type (program, "gk");
  g_assert_cmpstr (program->preedit, ==, "하");
  g_settings_set_boolean (settings, "double-consonant-rule", FALSE);
  nimfx_test_ic_type (program, "s");
  g_assert_cmpstr (program->preedit, ==, "한");
  g_settings_reset (settings, "double-consonant-rule");
  nimfx_test_ic_reset (program);
  g_settings_reset (settings, "get-method-infos");

  nimfx_test_ic_free (program);
}

static void
test_unknown_layout_fallback (void)
{
  NimfxTestIC *program = program_new ();
  nimfx_engine_set_method (nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (program)), "nonexistent-layout");
  nimfx_test_ic_type (program, "gks");
  g_assert_cmpstr (program->preedit, ==, "한");
  nimfx_test_ic_reset (program);
  nimfx_test_ic_free (program);
}

static void
test_hanja_replaces_the_composition (void)
{
  NimfxTestIC *program = program_new ();

  nimfx_test_ic_type (program, "gks");
  g_string_truncate (program->log, 0);
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0));
  g_assert_cmpuint (count_candidates (program), >, 1);
  g_assert_cmpint (nimfx_candidates_get_selected (get_candidates (program)), ==, 0);

  g_autofree gchar *second   = g_strdup (nimfx_candidates_get_text (get_candidates (program), 1));
  g_autofree gchar *expected = g_strdup_printf ("commit(%s) preedit(,0) end", second);

  /* No other key reaches the program or the composition. */
  g_assert_true (nimfx_test_ic_press (program, 'k', 0));
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Down, 0));
  g_assert_cmpint (nimfx_candidates_get_selected (get_candidates (program)), ==, 1);
  nimfx_test_ic_assert_log (program, "");
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Return, 0));
  nimfx_test_ic_assert_log (program, expected);
  g_assert_cmpuint (count_candidates (program), ==, 0);

  /* The same with a digit */
  nimfx_test_ic_type (program, "gks");
  nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0);
  g_string_truncate (program->log, 0);
  g_assert_true (nimfx_test_ic_press (program, '2', 0));
  nimfx_test_ic_assert_log (program, expected);

  /* Escape and the Hanja key close the list, and the syllable stays. */
  nimfx_test_ic_type (program, "gks");
  nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0);
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Escape, 0));
  g_assert_cmpuint (count_candidates (program), ==, 0);
  nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0);
  g_assert_cmpuint (count_candidates (program), >, 1);
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0));
  g_assert_cmpuint (count_candidates (program), ==, 0);
  g_assert_cmpstr (program->preedit, ==, "한");

  nimfx_test_ic_free (program);
}

static void
test_hanja_replaces_the_previous_character (void)
{
  NimfxTestIC    *program = program_new ();
  NimfxServiceIC *ic      = NIMFX_SERVICE_IC (program);
  NimfxEvent      hanja   = { .key = { NIMFX_EVENT_KEY_PRESS, 0, NIMFX_KEY_Hangul_Hanja, 0 } };
  NimfxEvent      letter  = { .key = { NIMFX_EVENT_KEY_PRESS, 0, 'g', 42 } };

  /* Programs are asked for their text only when it is needed. */
  g_assert_true (nimfx_service_ic_needs_surrounding (ic, &hanja));
  g_assert_false (nimfx_service_ic_needs_surrounding (ic, &letter));

  nimfx_service_ic_set_surrounding (ic, "대한", -1, 2);
  g_assert_true (nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0));
  g_assert_false (nimfx_service_ic_needs_surrounding (ic, &hanja));

  g_autofree gchar *first    = g_strdup (nimfx_candidates_get_text (get_candidates (program), 0));
  g_autofree gchar *expected = g_strdup_printf ("delete(-1,1) commit(%s)", first);

  nimfx_test_ic_press (program, '1', 0);
  nimfx_test_ic_assert_log (program, expected);

  nimfx_test_ic_type (program, "g");
  g_assert_false (nimfx_service_ic_needs_surrounding (ic, &hanja));
  nimfx_test_ic_reset (program);

  /* Nothing to replace */
  nimfx_service_ic_set_surrounding (ic, "한글", -1, 0);
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0));
  nimfx_service_ic_set_surrounding (ic, "\xff\xfe", -1, 1);
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0));
  nimfx_service_ic_set_surrounding (ic, NULL, 0, 0);
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0));
  g_assert_cmpuint (count_candidates (program), ==, 0);

  nimfx_test_ic_free (program);
}

static void
test_pages (void)
{
  NimfxTestIC     *program    = program_new ();
  NimfxServiceIC  *ic         = NIMFX_SERVICE_IC (program);
  NimfxCandidates *candidates = get_candidates (program);

  /* Without a list there are no pages. */
  nimfx_service_ic_go_to_page (ic, 5);
  g_assert_cmpuint (nimfx_candidates_get_length (candidates), ==, 0);

  nimfx_test_ic_type (program, "r");
  nimfx_test_ic_press (program, NIMFX_KEY_Hangul_Hanja, 0);

  guint n_pages = nimfx_candidates_get_n_pages (candidates);

  g_assert_cmpuint (n_pages, >, 1);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 1);

  nimfx_service_ic_go_to_page (ic, 999);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, n_pages);
  nimfx_service_ic_go_to_page (ic, 0);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 1);
  nimfx_service_ic_go_to_page (ic, G_MAXUINT);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, n_pages);

  /* The keys stop at both ends. */
  nimfx_test_ic_press (program, NIMFX_KEY_Page_Down, 0);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, n_pages);
  g_assert_cmpint (nimfx_candidates_get_selected (candidates), ==,
                   nimfx_candidates_get_length (candidates) - 1);
  nimfx_test_ic_press (program, NIMFX_KEY_Home, 0);
  nimfx_test_ic_press (program, NIMFX_KEY_Up, 0);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 1);
  g_assert_cmpint (nimfx_candidates_get_selected (candidates), ==, 0);

  /* Down on the last item goes to the next page, and Up comes back. */
  for (guint i = 0; i < nimfx_candidates_get_page_size (candidates); i++)
    nimfx_test_ic_press (program, NIMFX_KEY_Down, 0);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 2);
  g_assert_cmpint (nimfx_candidates_get_selected (candidates), ==, 0);
  nimfx_test_ic_press (program, NIMFX_KEY_Up, 0);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 1);
  g_assert_cmpint (nimfx_candidates_get_selected (candidates), ==,
                   nimfx_candidates_get_length (candidates) - 1);

  /* KP_End and KP_Home navigate pages too. */
  nimfx_test_ic_press (program, 0xff9c, 0);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, n_pages);
  nimfx_test_ic_press (program, 0xff95, 0);
  g_assert_cmpuint (nimfx_candidates_get_page (candidates), ==, 1);

  nimfx_test_ic_free (program);
}

/* The popup shows what a program without preedit support cannot show. */
static void
test_popup_text (void)
{
  NimfxTestIC    *program = program_new ();
  NimfxServiceIC *ic      = NIMFX_SERVICE_IC (program);
  gint            cursor_pos;

  nimfx_test_ic_type (program, "gk");
  g_assert_null (nimfx_service_ic_get_popup_text (ic, &cursor_pos));
  nimfx_service_ic_set_use_preedit (ic, FALSE);
  g_assert_cmpstr (nimfx_service_ic_get_popup_text (ic, &cursor_pos), ==, "하");
  g_assert_cmpint (cursor_pos, ==, 1);
  g_assert_cmpstr (program->preedit, ==, "");
  nimfx_test_ic_reset (program);
  g_assert_null (nimfx_service_ic_get_popup_text (ic, &cursor_pos));
  g_assert_cmpstr (program->text->str, ==, "하");

  nimfx_test_ic_free (program);
}

int
main (int argc, char **argv)
{
  gchar *schemas = nimfx_test_use_schemas (SCHEMA_SRCDIR);

  g_test_init (&argc, &argv, NULL);
  settings = g_settings_new ("org.nimfx.engines.nimfx-libhangul");

  NimfxEngineClass *class =
    g_type_class_ref (nimfx_test_register_engine (module_register_type, module_get_type));

  class->load (settings);
  g_test_add_func ("/libhangul/compose", test_compose);
  g_test_add_func ("/libhangul/preedit-counts-characters", test_preedit_counts_characters);
  g_test_add_func ("/libhangul/programs-are-independent", test_programs_are_independent);
  g_test_add_func ("/libhangul/delimiter-joins-the-syllable", test_delimiter_joins_the_syllable);
  g_test_add_func ("/libhangul/shortcuts-reach-the-program", test_shortcuts_reach_the_program);
  g_test_add_func ("/libhangul/editing-keys", test_editing_keys);
  g_test_add_func ("/libhangul/media-keys", test_media_keys);
  g_test_add_func ("/libhangul/double-consonant-rule", test_double_consonant_rule);
  g_test_add_func ("/libhangul/reset-when-splitting", test_reset_when_splitting_a_syllable);
  g_test_add_func ("/libhangul/layout-changes", test_layout_changes);
  g_test_add_func ("/libhangul/unknown-layout-fallback", test_unknown_layout_fallback);
  g_test_add_func ("/libhangul/hanja/composition", test_hanja_replaces_the_composition);
  g_test_add_func ("/libhangul/hanja/previous-character",
                   test_hanja_replaces_the_previous_character);
  g_test_add_func ("/libhangul/hanja/pages", test_pages);
  g_test_add_func ("/libhangul/popup-text", test_popup_text);

  int status = g_test_run ();

  class->unload ();
  g_type_class_unref (class);
  g_object_unref (settings);
  nimfx_test_remove_schemas (schemas);

  return status;
}

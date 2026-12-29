/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-mozc-key.c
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

#include "nimfx-mozc-key.h"
#include <nimfx.h>

typedef struct {
  guint32      keyval;
  const gchar *token;
} SpecialKey;

/* Standard X11 keysyms not listed in NimfxKeySym */
#define KEYSYM_MUHENKAN          0xff22
#define KEYSYM_HENKAN            0xff23
#define KEYSYM_HIRAGANA          0xff25
#define KEYSYM_KATAKANA          0xff26
#define KEYSYM_HIRAGANA_KATAKANA 0xff27
#define KEYSYM_EISU_SHIFT        0xff2f
#define KEYSYM_EISU_TOGGLE       0xff30
#define KEYSYM_KP_SPACE          0xff80
#define KEYSYM_KP_HOME           0xff95
#define KEYSYM_KP_END            0xff9c
#define KEYSYM_KP_INSERT         0xff9e
#define KEYSYM_KP_SEPARATOR      0xffac
#define KEYSYM_KP_EQUAL          0xffbd

static const SpecialKey special_keys[] = {
  {NIMFX_KEY_space,          "space"},
  {KEYSYM_KP_SPACE,          "space"},
  {NIMFX_KEY_Return,         "enter"},
  {NIMFX_KEY_KP_Enter,       "enter"},
  {NIMFX_KEY_Tab,            "tab"},
  {NIMFX_KEY_BackSpace,      "backspace"},
  {NIMFX_KEY_Delete,         "delete"},
  {NIMFX_KEY_KP_Delete,      "delete"},
  {NIMFX_KEY_Insert,         "insert"},
  {KEYSYM_KP_INSERT,         "insert"},
  {NIMFX_KEY_Escape,         "escape"},
  {NIMFX_KEY_Home,           "home"},
  {KEYSYM_KP_HOME,           "home"},
  {NIMFX_KEY_End,            "end"},
  {KEYSYM_KP_END,            "end"},
  {NIMFX_KEY_Left,           "left"},
  {NIMFX_KEY_KP_Left,        "left"},
  {NIMFX_KEY_Right,          "right"},
  {NIMFX_KEY_KP_Right,       "right"},
  {NIMFX_KEY_Up,             "up"},
  {NIMFX_KEY_KP_Up,          "up"},
  {NIMFX_KEY_Down,           "down"},
  {NIMFX_KEY_KP_Down,        "down"},
  {NIMFX_KEY_Page_Up,        "pageup"},
  {NIMFX_KEY_KP_Page_Up,     "pageup"},
  {NIMFX_KEY_Page_Down,      "pagedown"},
  {NIMFX_KEY_KP_Page_Down,   "pagedown"},
  {NIMFX_KEY_KP_Multiply,    "multiply"},
  {NIMFX_KEY_KP_Add,         "add"},
  {KEYSYM_KP_SEPARATOR,      "separator"},
  {NIMFX_KEY_KP_Subtract,    "subtract"},
  {NIMFX_KEY_KP_Decimal,     "decimal"},
  {NIMFX_KEY_KP_Divide,      "divide"},
  {KEYSYM_KP_EQUAL,          "equals"},
  {KEYSYM_MUHENKAN,          "muhenkan"},
  {KEYSYM_HENKAN,            "henkan"},
  {KEYSYM_HIRAGANA,          "hiragana"},
  {KEYSYM_KATAKANA,          "katakana"},
  {KEYSYM_EISU_SHIFT,        "eisu"},
  {KEYSYM_EISU_TOGGLE,       "eisu"}
};

static gchar *
special_key_token (guint32 keyval)
{
  guint i;

  if (keyval >= NIMFX_KEY_F1 && keyval <= NIMFX_KEY_F12)
    return g_strdup_printf ("f%u", keyval - NIMFX_KEY_F1 + 1);

  if (keyval >= NIMFX_KEY_KP_0 && keyval <= NIMFX_KEY_KP_9)
    return g_strdup_printf ("numpad%u", keyval - NIMFX_KEY_KP_0);

  for (i = 0; i < G_N_ELEMENTS (special_keys); i++)
    if (special_keys[i].keyval == keyval)
      return g_strdup (special_keys[i].token);

  return NULL;
}

/**
 * nimfx_mozc_key_to_tokens:
 * @keyval: the key symbol
 * @state: the modifier mask
 *
 * Builds the SendKey arguments for a key press. A printable key goes as its
 * keyval because Shift is already applied there: mozc ignores "shift 97" but
 * reads 65 as "A".
 *
 * Returns: (nullable): the tokens, or %NULL when mozc cannot take this key
 */
gchar *
nimfx_mozc_key_to_tokens (guint32 keyval, guint32 state)
{
  GString *tokens;
  gchar   *key;
  gboolean is_printable = keyval > NIMFX_KEY_space && keyval <= NIMFX_KEY_asciitilde;

  if (state & (NIMFX_MOD4_MASK | NIMFX_SUPER_MASK | NIMFX_HYPER_MASK | NIMFX_META_MASK))
    return NULL;

  if (keyval == NIMFX_KEY_ISO_Left_Tab)
  {
    keyval = NIMFX_KEY_Tab;
    state |= NIMFX_SHIFT_MASK;
  }
  else if (keyval == KEYSYM_HIRAGANA_KATAKANA)
  {
    if (state & NIMFX_SHIFT_MASK)
    {
      keyval = KEYSYM_KATAKANA;
      state &= ~NIMFX_SHIFT_MASK;
    }
    else
    {
      keyval = KEYSYM_HIRAGANA;
    }
  }

  key = is_printable ? g_strdup_printf ("%u", keyval)
                     : special_key_token (keyval);

  if (key == NULL)
    return NULL;

  tokens = g_string_new (NULL);

  if (state & NIMFX_CONTROL_MASK)
    g_string_append (tokens, "ctrl ");

  if (state & NIMFX_MOD1_MASK)
    g_string_append (tokens, "alt ");

  if ((state & NIMFX_SHIFT_MASK) && !is_printable)
    g_string_append (tokens, "shift ");

  g_string_append (tokens, key);
  g_free (key);

  return g_string_free (tokens, FALSE);
}

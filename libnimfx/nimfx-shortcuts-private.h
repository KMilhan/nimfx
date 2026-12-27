/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#ifndef __NIMFX_SHORTCUTS_PRIVATE_H__
#define __NIMFX_SHORTCUTS_PRIVATE_H__

#include "nimfx-events.h"
#include "nimfx-key-syms.h"

/* Programs and compositors name the modifier of the same key in different ways.
 * For the Super key, X11 says Mod4, GTK 4 says Super and GTK 3 says both. Locked
 * keys such as Num Lock (Mod2) do not count. */
static inline guint
nimfx_shortcut_modifiers (guint state)
{
  guint modifiers = state & (NIMFX_SHIFT_MASK | NIMFX_CONTROL_MASK | NIMFX_MOD1_MASK |
                             NIMFX_MOD3_MASK  | NIMFX_MOD4_MASK    | NIMFX_MOD5_MASK);

  if (state & (NIMFX_SUPER_MASK | NIMFX_HYPER_MASK))
    modifiers |= NIMFX_MOD4_MASK;
  if (state & NIMFX_META_MASK)
    modifiers |= NIMFX_MOD1_MASK;

  return modifiers;
}

typedef enum
{
  NIMFX_SHORTCUT_NONE,
  NIMFX_SHORTCUT_LAST_TWO,
  NIMFX_SHORTCUT_LANGUAGE,
  NIMFX_SHORTCUT_NEXT
} NimfxShortcut;

/* The settings window shows which action takes precedence on a shared key. */
static inline NimfxShortcut
nimfx_shortcut_action (const NimfxEvent *event,
                       gboolean          language_matches,
                       NimfxKey        **last_two,
                       NimfxKey        **next)
{
  if (last_two && nimfx_event_matches (event, (const NimfxKey **) last_two))
  {
    /* Older defaults listed the unmodified Hangul key in both lists. */
    static const NimfxKey hangul = { 0, NIMFX_KEY_Hangul };
    const NimfxKey *legacy[] = { &hangul, NULL };

    return language_matches && nimfx_event_matches (event, legacy) ?
      NIMFX_SHORTCUT_LANGUAGE : NIMFX_SHORTCUT_LAST_TWO;
  }

  if (language_matches)
    return NIMFX_SHORTCUT_LANGUAGE;

  if (next && nimfx_event_matches (event, (const NimfxKey **) next))
    return NIMFX_SHORTCUT_NEXT;

  return NIMFX_SHORTCUT_NONE;
}

#endif /* __NIMFX_SHORTCUTS_PRIVATE_H__ */

/* SPDX-License-Identifier: LGPL-3.0-or-later */
#ifndef NIMFX_KEY_STATE_H
#define NIMFX_KEY_STATE_H

#include <nimfx.h>

typedef struct
{
  GHashTable *down;
  guint       released_code;
  guint32     released_at;
} NimfxKeyState;

static inline void
nimfx_key_state_clear (NimfxKeyState *keys)
{
  g_clear_pointer (&keys->down, g_hash_table_unref);
  keys->released_at = 0;
}

/* A held key can change symbols as modifiers change. Core X11 can also send
 * a release and a press at the same time. Pass zero for untimed events. */
static inline NimfxEventType
nimfx_key_event_type (NimfxKeyState *keys,
                      guint          code,
                      gboolean       press,
                      guint32        x11_time)
{
  gboolean pair = x11_time && keys->released_at == x11_time && keys->released_code == code;
  keys->released_at = 0;

  if (!code)
    return press ? NIMFX_EVENT_KEY_PRESS : NIMFX_EVENT_KEY_RELEASE;

  gpointer key = GUINT_TO_POINTER (code);
  if (!press)
  {
    /* Synthetic taps can put the whole press, release and next press in a
     * single millisecond. A repeat follows a key that was already down. */
    gpointer pressed_at;
    if (keys->down && g_hash_table_steal_extended (keys->down, key, NULL, &pressed_at) &&
        GPOINTER_TO_UINT (pressed_at) != x11_time)
    {
      keys->released_code = code;
      keys->released_at = x11_time;
    }
    return NIMFX_EVENT_KEY_RELEASE;
  }

  if (!keys->down)
    keys->down = g_hash_table_new (g_direct_hash, g_direct_equal);

  gboolean fresh = g_hash_table_insert (keys->down, key, GUINT_TO_POINTER (x11_time));
  return fresh && !pair ? NIMFX_EVENT_KEY_PRESS : NIMFX_EVENT_KEY_REPEAT;
}

#endif

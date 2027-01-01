/* SPDX-License-Identifier: LGPL-3.0-or-later */
#ifndef NIMFX_KEY_STATE_H
#define NIMFX_KEY_STATE_H

#include <nimfx.h>

/* GDK and IBus send another press for a held key. The modifiers and key value can
 * change before the release, so match the physical key. */
static inline NimfxEventType
nimfx_key_event_type (GHashTable **keys_down,
                      guint        code,
                      gboolean     press)
{
  if (!press)
  {
    if (*keys_down)
      g_hash_table_remove (*keys_down, GUINT_TO_POINTER (code));
    return NIMFX_EVENT_KEY_RELEASE;
  }

  if (!code)
    return NIMFX_EVENT_KEY_PRESS;

  if (!*keys_down)
    *keys_down = g_hash_table_new (g_direct_hash, g_direct_equal);

  return g_hash_table_add (*keys_down, GUINT_TO_POINTER (code)) ?
    NIMFX_EVENT_KEY_PRESS : NIMFX_EVENT_KEY_REPEAT;
}

#endif

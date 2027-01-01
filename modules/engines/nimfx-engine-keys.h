/* SPDX-License-Identifier: LGPL-3.0-or-later */
#ifndef NIMFX_ENGINE_KEYS_H
#define NIMFX_ENGINE_KEYS_H

#include <nimfx.h>

static inline gboolean
nimfx_is_modifier_key (guint32 keyval)
{
  switch (keyval)
  {
    case NIMFX_KEY_Shift_L:
    case NIMFX_KEY_Shift_R:
    case NIMFX_KEY_Control_L:
    case NIMFX_KEY_Control_R:
    case NIMFX_KEY_Caps_Lock:
    case NIMFX_KEY_Shift_Lock:
    case NIMFX_KEY_Meta_L:
    case NIMFX_KEY_Meta_R:
    case NIMFX_KEY_Alt_L:
    case NIMFX_KEY_Alt_R:
    case NIMFX_KEY_Super_L:
    case NIMFX_KEY_Super_R:
    case NIMFX_KEY_ISO_Level3_Shift:
    case NIMFX_KEY_Scroll_Lock:
    case 0xff7f: /* Num_Lock */
    case 0xffed: /* Hyper_L */
    case 0xffee: /* Hyper_R */
      return TRUE;
    default:
      return FALSE;
  }
}

static inline gboolean
nimfx_is_xf86_key (guint32 keyval)
{
  return keyval >= 0x10080000 && keyval <= 0x1008ffff;
}

#endif

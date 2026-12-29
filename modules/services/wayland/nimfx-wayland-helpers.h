/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-wayland-helpers.h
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

#ifndef __NIMFX_WAYLAND_HELPERS_H__
#define __NIMFX_WAYLAND_HELPERS_H__

#include <string.h>
#include <xkbcommon/xkbcommon.h>
#include "nimfx.h"

/* The protocol counts in bytes, Nimfx in characters. */
static inline guint
byte_offset_uint (const gchar *text, glong n_chars, guint char_index)
{
  return g_utf8_offset_to_pointer (text, MIN (char_index, (guint) n_chars)) - text;
}

static inline guint
byte_offset_int (const gchar *text, glong n_chars, gint char_index)
{
  return g_utf8_offset_to_pointer (text, CLAMP (char_index, 0, n_chars)) - text;
}

/* Validate surrounding text and confirm cursor sits on a UTF-8 boundary. */
static inline gboolean
nimfx_wayland_surrounding_is_valid (const char *text, uint32_t cursor)
{
  size_t len;

  if (text == NULL || !g_utf8_validate (text, -1, NULL))
    return FALSE;

  len = strlen (text);
  if (cursor > len)
    return FALSE;

  if (cursor < len && (text[cursor] & 0xc0) == 0x80)
    return FALSE;

  return TRUE;
}

/* Converts a range in characters, relative to the cursor, to the bytes before and
 * after the cursor. The protocols cannot delete a text that does not touch the
 * cursor. */
static inline gboolean
nimfx_wayland_get_delete_lengths (const gchar *text,
                                  guint        cursor_bytes,
                                  gint         offset_chars,
                                  gint         n_chars,
                                  uint32_t    *before_length,
                                  uint32_t    *after_length)
{
  const gchar *cursor;
  const gchar *start;
  const gchar *end;
  glong        cursor_index;
  glong        text_chars;

  if (text == NULL || n_chars < 0 ||
      offset_chars > 0 || offset_chars + n_chars < 0 ||
      !nimfx_wayland_surrounding_is_valid (text, cursor_bytes))
    return FALSE;

  cursor       = text + cursor_bytes;
  cursor_index = g_utf8_pointer_to_offset (text, cursor);
  text_chars   = g_utf8_strlen (text, -1);

  if (cursor_index + offset_chars < 0 ||
      n_chars > text_chars - (cursor_index + offset_chars))
    return FALSE;

  start = g_utf8_offset_to_pointer (text, cursor_index + offset_chars);
  end   = g_utf8_offset_to_pointer (start, n_chars);

  *before_length = (uint32_t) (cursor - start);
  *after_length  = (uint32_t) (end - cursor);

  return TRUE;
}

typedef struct
{
  xkb_mod_mask_t  shift_mask;
  xkb_mod_mask_t  lock_mask;
  xkb_mod_mask_t  control_mask;
  xkb_mod_mask_t  mod1_mask;
  xkb_mod_mask_t  mod2_mask;
  xkb_mod_mask_t  mod3_mask;
  xkb_mod_mask_t  mod4_mask;
  xkb_mod_mask_t  mod5_mask;
  xkb_mod_index_t super_index;
  xkb_mod_index_t hyper_index;
  xkb_mod_index_t meta_index;
} NimfxWaylandModMasks;

static inline xkb_mod_mask_t
nimfx_wayland_modifier_mask (struct xkb_keymap *keymap, const char *name)
{
  xkb_mod_index_t index = xkb_keymap_mod_get_index (keymap, name);
  return index < sizeof (xkb_mod_mask_t) * 8 ? ((xkb_mod_mask_t) 1 << index) : 0;
}

static inline void
nimfx_wayland_mod_masks_init (NimfxWaylandModMasks *masks,
                              struct xkb_keymap    *keymap)
{
  *masks = (NimfxWaylandModMasks) {
    .super_index = XKB_MOD_INVALID,
    .hyper_index = XKB_MOD_INVALID,
    .meta_index  = XKB_MOD_INVALID
  };
  if (keymap == NULL)
    return;

  masks->shift_mask   = nimfx_wayland_modifier_mask (keymap, "Shift");
  masks->lock_mask    = nimfx_wayland_modifier_mask (keymap, "Lock");
  masks->control_mask = nimfx_wayland_modifier_mask (keymap, "Control");
  masks->mod1_mask    = nimfx_wayland_modifier_mask (keymap, "Mod1");
  masks->mod2_mask    = nimfx_wayland_modifier_mask (keymap, "Mod2");
  masks->mod3_mask    = nimfx_wayland_modifier_mask (keymap, "Mod3");
  masks->mod4_mask    = nimfx_wayland_modifier_mask (keymap, "Mod4");
  masks->mod5_mask    = nimfx_wayland_modifier_mask (keymap, "Mod5");
  /* Super, Hyper, and Meta are virtual modifiers (>= index 8) and are not
   * represented in the 8-bit real modifier mask returned by serialize_mods(). */
  masks->super_index  = xkb_keymap_mod_get_index (keymap, "Super");
  masks->hyper_index  = xkb_keymap_mod_get_index (keymap, "Hyper");
  masks->meta_index   = xkb_keymap_mod_get_index (keymap, "Meta");
}

static inline NimfxModifierType
nimfx_wayland_modifiers_from_xkb_state (struct xkb_state            *state,
                                        const NimfxWaylandModMasks  *masks)
{
  enum xkb_state_component components = XKB_STATE_MODS_DEPRESSED |
                                        XKB_STATE_MODS_LATCHED |
                                        XKB_STATE_MODS_LOCKED;
  xkb_mod_mask_t mask;
  NimfxModifierType modifiers = 0;

  if (state == NULL || masks == NULL)
    return 0;

  /* Include locked modifiers so CapsLock and NumLock are preserved. */
  mask = xkb_state_serialize_mods (state, components);
  if (mask & masks->shift_mask)
    modifiers |= NIMFX_SHIFT_MASK;
  if (mask & masks->lock_mask)
    modifiers |= NIMFX_LOCK_MASK;
  if (mask & masks->control_mask)
    modifiers |= NIMFX_CONTROL_MASK;
  if (mask & masks->mod1_mask)
    modifiers |= NIMFX_MOD1_MASK;
  if (mask & masks->mod2_mask)
    modifiers |= NIMFX_MOD2_MASK;
  if (mask & masks->mod3_mask)
    modifiers |= NIMFX_MOD3_MASK;
  if (mask & masks->mod4_mask)
    modifiers |= NIMFX_MOD4_MASK;
  if (mask & masks->mod5_mask)
    modifiers |= NIMFX_MOD5_MASK;
  if (masks->super_index != XKB_MOD_INVALID &&
      xkb_state_mod_index_is_active (state, masks->super_index, components) > 0)
    modifiers |= NIMFX_SUPER_MASK;
  if (masks->hyper_index != XKB_MOD_INVALID &&
      xkb_state_mod_index_is_active (state, masks->hyper_index, components) > 0)
    modifiers |= NIMFX_HYPER_MASK;
  if (masks->meta_index != XKB_MOD_INVALID &&
      xkb_state_mod_index_is_active (state, masks->meta_index, components) > 0)
    modifiers |= NIMFX_META_MASK;

  return modifiers;
}

#endif /* __NIMFX_WAYLAND_HELPERS_H__ */

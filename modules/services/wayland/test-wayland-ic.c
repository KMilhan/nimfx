/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
/*
 * test-wayland-ic.c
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

#include "nimfx-wayland.h"
#include "nimfx-test-ic.h"
#include <string.h>

#ifdef HAVE_WAYLAND_SERVER_TESTS
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#include <wayland-server.h>
#include "input-method-unstable-v1-server-protocol.h"
#include "input-method-unstable-v2-server-protocol.h"
#include "virtual-keyboard-unstable-v1-server-protocol.h"
#endif

static void
test_byte_offset_uint (void)
{
  const gchar *text = "a한😀";
  glong n_chars = g_utf8_strlen (text, -1);
  guint total_bytes = (guint) strlen (text);

  g_assert_cmpint (n_chars, ==, 3);
  g_assert_cmpuint (total_bytes, ==, 8);
  g_assert_cmpuint (byte_offset_uint (text, n_chars, 0), ==, 0);
  g_assert_cmpuint (byte_offset_uint (text, n_chars, 1), ==, 1);
  g_assert_cmpuint (byte_offset_uint (text, n_chars, 2), ==, 4);
  g_assert_cmpuint (byte_offset_uint (text, n_chars, 3), ==, 8);
  g_assert_cmpuint (byte_offset_uint (text, n_chars, 100), ==, 8);
  g_assert_cmpuint (byte_offset_uint (text, n_chars, G_MAXUINT), ==, 8);
}

static void
test_byte_offset_int (void)
{
  const gchar *text = "a한😀";
  glong n_chars = g_utf8_strlen (text, -1);

  g_assert_cmpuint (byte_offset_int (text, n_chars, -100), ==, 0);
  g_assert_cmpuint (byte_offset_int (text, n_chars, G_MININT), ==, 0);
  g_assert_cmpuint (byte_offset_int (text, n_chars, 0), ==, 0);
  g_assert_cmpuint (byte_offset_int (text, n_chars, 1), ==, 1);
  g_assert_cmpuint (byte_offset_int (text, n_chars, 2), ==, 4);
  g_assert_cmpuint (byte_offset_int (text, n_chars, 3), ==, 8);
  g_assert_cmpuint (byte_offset_int (text, n_chars, 100), ==, 8);
  g_assert_cmpuint (byte_offset_int (text, n_chars, G_MAXINT), ==, 8);
}

static void
test_v2_surrounding_and_delete (void)
{
  const gchar *text = "a한😀b";
  uint32_t before = 0;
  uint32_t after = 0;

  /* Valid UTF-8 cursor boundaries: 0, 1, 4, 8, 9 */
  g_assert_true (nimfx_wayland_surrounding_is_valid (text, 0));
  g_assert_true (nimfx_wayland_surrounding_is_valid (text, 1));
  g_assert_true (nimfx_wayland_surrounding_is_valid (text, 4));
  g_assert_true (nimfx_wayland_surrounding_is_valid (text, 8));
  g_assert_true (nimfx_wayland_surrounding_is_valid (text, 9));

  /* Mid-character byte offsets and out-of-bounds must be rejected. */
  g_assert_false (nimfx_wayland_surrounding_is_valid (text, 2));
  g_assert_false (nimfx_wayland_surrounding_is_valid (text, 5));
  g_assert_false (nimfx_wayland_surrounding_is_valid (text, 10));
  g_assert_false (nimfx_wayland_surrounding_is_valid (NULL, 0));

  /* Cursor at char 2 (byte 4, right after "a한"): delete 1 char before and 1 after. */
  g_assert_true (nimfx_wayland_get_delete_lengths (text, 4, -1, 2, &before, &after));
  g_assert_cmpuint (before, ==, 3);
  g_assert_cmpuint (after, ==, 4);

  /* Delete strictly before cursor (offset -2, n_chars 2 -> "a한" = 4 bytes). */
  g_assert_true (nimfx_wayland_get_delete_lengths (text, 4, -2, 2, &before, &after));
  g_assert_cmpuint (before, ==, 4);
  g_assert_cmpuint (after, ==, 0);

  /* The protocols cannot delete ranges that do not touch the cursor. */
  g_assert_false (nimfx_wayland_get_delete_lengths (text, 4, 1, 1, &before, &after));
  g_assert_false (nimfx_wayland_get_delete_lengths (text, 4, -2, 1, &before, &after));
  g_assert_false (nimfx_wayland_get_delete_lengths (text, 4, -3, 3, &before, &after));

  /* The program does not tell its text. */
  g_assert_false (nimfx_wayland_get_delete_lengths (NULL, 0, -1, 1, &before, &after));
}

static void
test_xkb_locked_modifiers (void)
{
  struct xkb_context  *ctx;
  struct xkb_keymap   *keymap;
  struct xkb_state    *state;
  NimfxWaylandModMasks masks;
  xkb_mod_mask_t       locked;
  NimfxModifierType    mods;

  ctx = xkb_context_new (XKB_CONTEXT_NO_FLAGS);
  g_assert_nonnull (ctx);

  keymap = xkb_keymap_new_from_names (ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);
  g_assert_nonnull (keymap);

  state = xkb_state_new (keymap);
  g_assert_nonnull (state);

  nimfx_wayland_mod_masks_init (&masks, keymap);
  g_assert_cmpuint (masks.lock_mask, !=, 0);
  g_assert_cmpuint (masks.mod2_mask, !=, 0);

  /* Verify non-NUL-terminated buffer compilation matches the keymap helper. */
  gchar *keymap_str = xkb_keymap_get_as_string (keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
  size_t keymap_len = strlen (keymap_str);
  gchar *raw_buf = g_malloc (keymap_len);
  memcpy (raw_buf, keymap_str, keymap_len);
  struct xkb_keymap *from_buf =
    xkb_keymap_new_from_buffer (ctx, raw_buf, strnlen (raw_buf, keymap_len),
                                XKB_KEYMAP_FORMAT_TEXT_V1,
                                XKB_KEYMAP_COMPILE_NO_FLAGS);
  g_assert_nonnull (from_buf);
  xkb_keymap_unref (from_buf);
  g_free (raw_buf);
  g_free (keymap_str);

  locked = masks.lock_mask | masks.mod2_mask;
  xkb_state_update_mask (state, masks.shift_mask, masks.control_mask, locked,
                         0, 0, 0);
  mods = nimfx_wayland_modifiers_from_xkb_state (state, &masks);
  g_assert_true ((mods & NIMFX_SHIFT_MASK) != 0);
  g_assert_true ((mods & NIMFX_CONTROL_MASK) != 0);
  g_assert_true ((mods & NIMFX_LOCK_MASK) != 0);
  g_assert_true ((mods & NIMFX_MOD2_MASK) != 0);

  xkb_state_update_mask (state, 0, 0, masks.lock_mask, 0, 0, 0);
  mods = nimfx_wayland_modifiers_from_xkb_state (state, &masks);
  g_assert_cmpuint (mods, ==, NIMFX_LOCK_MASK);

  xkb_state_update_mask (state, 0, 0, masks.mod2_mask, 0, 0, 0);
  mods = nimfx_wayland_modifiers_from_xkb_state (state, &masks);
  g_assert_cmpuint (mods, ==, NIMFX_MOD2_MASK);

  xkb_state_unref (state);
  xkb_keymap_unref (keymap);
  xkb_context_unref (ctx);
}

static void
test_xkb_virtual_modifiers (void)
{
  struct xkb_context  *ctx = xkb_context_new (XKB_CONTEXT_NO_FLAGS);
  struct xkb_keymap   *keymap = xkb_keymap_new_from_names (ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);
  struct xkb_state    *state = xkb_state_new (keymap);
  NimfxWaylandModMasks masks;

  nimfx_wayland_mod_masks_init (&masks, keymap);
  g_assert_cmpuint (masks.super_index, !=, XKB_MOD_INVALID);
  g_assert_cmpuint (masks.hyper_index, !=, XKB_MOD_INVALID);
  g_assert_cmpuint (masks.meta_index, !=, XKB_MOD_INVALID);

  /* Custom minimal keymap where Super/Hyper/Meta are virtual modifiers. */
  const char *custom_keymap =
    "xkb_keymap {\n"
    "  xkb_keycodes { <SUP> = 133; <HYP> = 207; <MET> = 205; };\n"
    "  xkb_types { type \"ONE_LEVEL\" { modifiers = none; map[none] = Level1; }; };\n"
    "  xkb_compatibility {\n"
    "    virtual_modifiers Super, Hyper, Meta;\n"
    "    interpret Super_L { virtualModifier = Super; };\n"
    "    interpret Hyper_L { virtualModifier = Hyper; };\n"
    "    interpret Meta_L  { virtualModifier = Meta; };\n"
    "  };\n"
    "  xkb_symbols {\n"
    "    virtual_modifiers Super, Hyper, Meta;\n"
    "    key <SUP> { [ Super_L ] };\n"
    "    key <HYP> { [ Hyper_L ] };\n"
    "    key <MET> { [ Meta_L ] };\n"
    "    modifier_map Mod4 { <SUP> };\n"
    "    modifier_map Mod3 { <HYP> };\n"
    "    modifier_map Mod1 { <MET> };\n"
    "  };\n"
    "};\n";
  struct xkb_keymap *custom =
    xkb_keymap_new_from_string (ctx, custom_keymap, XKB_KEYMAP_FORMAT_TEXT_V1,
                                XKB_KEYMAP_COMPILE_NO_FLAGS);
  g_assert_nonnull (custom);
  struct xkb_state *cstate = xkb_state_new (custom);
  NimfxWaylandModMasks cmasks;
  nimfx_wayland_mod_masks_init (&cmasks, custom);
  g_assert_cmpuint (cmasks.super_index, !=, XKB_MOD_INVALID);
  g_assert_cmpuint (cmasks.hyper_index, !=, XKB_MOD_INVALID);
  g_assert_cmpuint (cmasks.meta_index, !=, XKB_MOD_INVALID);

  /* Set both real and virtual modifier bits so libxkbcommon < 1.8 and >= 1.8 both match. */
  xkb_state_update_mask (cstate, cmasks.mod4_mask | ((xkb_mod_mask_t) 1 << cmasks.super_index),
                         0, 0, 0, 0, 0);
  g_assert_true ((nimfx_wayland_modifiers_from_xkb_state (cstate, &cmasks) & NIMFX_SUPER_MASK) != 0);
  xkb_state_update_mask (cstate, cmasks.mod3_mask | ((xkb_mod_mask_t) 1 << cmasks.hyper_index),
                         0, 0, 0, 0, 0);
  g_assert_true ((nimfx_wayland_modifiers_from_xkb_state (cstate, &cmasks) & NIMFX_HYPER_MASK) != 0);
  xkb_state_update_mask (cstate, cmasks.mod1_mask | ((xkb_mod_mask_t) 1 << cmasks.meta_index),
                         0, 0, 0, 0, 0);
  g_assert_true ((nimfx_wayland_modifiers_from_xkb_state (cstate, &cmasks) & NIMFX_META_MASK) != 0);
  xkb_state_unref (cstate);
  xkb_keymap_unref (custom);

  /* NULL keymap sets virtual indices to XKB_MOD_INVALID so Shift index 0 returns 0. */
  nimfx_wayland_mod_masks_init (&masks, NULL);
  g_assert_cmpuint (masks.shift_mask, ==, 0);
  g_assert_cmpuint (masks.super_index, ==, XKB_MOD_INVALID);
  g_assert_cmpuint (masks.hyper_index, ==, XKB_MOD_INVALID);
  g_assert_cmpuint (masks.meta_index, ==, XKB_MOD_INVALID);
  xkb_state_update_mask (state, 1, 0, 0, 0, 0, 0);
  g_assert_cmpuint (nimfx_wayland_modifiers_from_xkb_state (state, &masks), ==, 0);

  xkb_state_unref (state);
  xkb_keymap_unref (keymap);
  xkb_context_unref (ctx);
}

#ifdef HAVE_WAYLAND_SERVER_TESTS
/* A compositor that runs in its own thread. Only that thread uses the resources. */
typedef struct
{
  struct wl_display  *display;
  struct wl_global   *im_global;
  struct wl_resource *im_resource;
  struct wl_resource *grab_resource;
  struct wl_resource *vk_resource;
  struct wl_resource *keyboard_resource;  /* of input-method-v1 */
  struct wl_resource *context_resource;   /* of input-method-v1 */
  struct wl_resource *pointer_resource;
  struct wl_resource *output_resource;
  struct wl_resource *popup_surface;      /* The wl_surface of the popup */
  gboolean            ignores_popup;      /* Like Sway before 1.10 */
  gint                stop;
  gint                got_im;
  gint                got_grab;
  gint                got_vk;
  gint                got_vk_keymap;
  gint                got_keyboard;
  uint32_t            last_commit_serial;
  uint32_t            vk_mod_depressed;
  uint32_t            vk_mod_latched;
  uint32_t            vk_mod_locked;
  uint32_t            vk_mod_group;
  gint                vk_mod_calls;
  GAsyncQueue        *calls;  /* functions to run in the compositor thread */
  GMutex              lock;
  GPtrArray          *log;    /* requests from the input method, in order */
} MockCompositor;

typedef void (* MockCall) (MockCompositor *comp);

static void
mock_log (MockCompositor *comp, const gchar *format, ...)
{
  va_list args;

  va_start (args, format);
  g_mutex_lock (&comp->lock);
  g_ptr_array_add (comp->log, g_strdup_vprintf (format, args));
  g_mutex_unlock (&comp->lock);
  va_end (args);
}

static void
mock_destroy (G_GNUC_UNUSED struct wl_client *client,
              struct wl_resource             *resource)
{
  wl_resource_destroy (resource);
}

/* wl_compositor and wl_surface */
typedef struct
{
  MockCompositor     *comp;
  struct wl_resource *buffer;
  struct wl_resource *frame; /* The callback for the next picture */
  gint                scale;
} MockSurface;

static void
mock_surface_attach (G_GNUC_UNUSED struct wl_client *client,
                     struct wl_resource             *resource,
                     struct wl_resource             *buffer,
                     G_GNUC_UNUSED int32_t           x,
                     G_GNUC_UNUSED int32_t           y)
{
  ((MockSurface *) wl_resource_get_user_data (resource))->buffer = buffer;
}

static void
mock_surface_damage (G_GNUC_UNUSED struct wl_client   *client,
                     G_GNUC_UNUSED struct wl_resource *resource,
                     G_GNUC_UNUSED int32_t             x,
                     G_GNUC_UNUSED int32_t             y,
                     G_GNUC_UNUSED int32_t             width,
                     G_GNUC_UNUSED int32_t             height)
{
}

static void
mock_surface_frame (struct wl_client   *client,
                    struct wl_resource *resource,
                    uint32_t            id)
{
  ((MockSurface *) wl_resource_get_user_data (resource))->frame =
    wl_resource_create (client, &wl_callback_interface, 1, id);
}

static void
mock_surface_set_buffer_scale (G_GNUC_UNUSED struct wl_client *client,
                               struct wl_resource             *resource,
                               int32_t                         scale)
{
  ((MockSurface *) wl_resource_get_user_data (resource))->scale = scale;
}

/* Says how large the picture is, and whether something is drawn on it. */
static void
mock_surface_commit (G_GNUC_UNUSED struct wl_client *client,
                     struct wl_resource             *resource)
{
  MockSurface          *surface = wl_resource_get_user_data (resource);
  struct wl_shm_buffer *buffer  = surface->buffer ? wl_shm_buffer_get (surface->buffer) : NULL;

  if (buffer == NULL || resource != surface->comp->popup_surface)
    return;

  gint     width   = wl_shm_buffer_get_width (buffer);
  gint     height  = wl_shm_buffer_get_height (buffer);
  gint     n_dark  = 0;

  wl_shm_buffer_begin_access (buffer);
  const guint32 *pixels = wl_shm_buffer_get_data (buffer);

  for (gint i = 0; i < width * height; i++)
    n_dark += (pixels[i] & 0xff) < 0x60;
  wl_shm_buffer_end_access (buffer);
  wl_buffer_send_release (surface->buffer);
  surface->buffer = NULL;

  if (surface->frame && !surface->comp->ignores_popup)
  {
    wl_callback_send_done (surface->frame, 0);
    g_clear_pointer (&surface->frame, wl_resource_destroy);
  }

  mock_log (surface->comp, "popup %dx%d scale %d%s", width, height, surface->scale,
            n_dark > 20 ? "" : " empty");
}

static const struct wl_surface_interface mock_surface_iface = {
  .destroy          = mock_destroy,
  .attach           = mock_surface_attach,
  .damage           = mock_surface_damage,
  .frame            = mock_surface_frame,
  .commit           = mock_surface_commit,
  .set_buffer_scale = mock_surface_set_buffer_scale,
};

static void
mock_surface_destroyed (struct wl_resource *resource)
{
  MockSurface *surface = wl_resource_get_user_data (resource);

  if (surface->comp->popup_surface == resource)
  {
    surface->comp->popup_surface = NULL;
    mock_log (surface->comp, "popup gone");
  }
  g_clear_pointer (&surface->frame, wl_resource_destroy);
  g_free (surface);
}

static void
mock_create_surface (struct wl_client   *client,
                     struct wl_resource *resource,
                     uint32_t            id)
{
  MockSurface        *surface = g_new0 (MockSurface, 1);
  struct wl_resource *res     = wl_resource_create (client, &wl_surface_interface,
                                                    wl_resource_get_version (resource), id);

  surface->comp  = wl_resource_get_user_data (resource);
  surface->scale = 1;
  wl_resource_set_implementation (res, &mock_surface_iface, surface, mock_surface_destroyed);
}

static const struct wl_compositor_interface mock_compositor_iface = {
  .create_surface = mock_create_surface,
};

static void
bind_compositor (struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
  struct wl_resource *res = wl_resource_create (client, &wl_compositor_interface, version, id);
  wl_resource_set_implementation (res, &mock_compositor_iface, data, NULL);
}

static void
bind_output (struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
  struct wl_resource *res = wl_resource_create (client, &wl_output_interface, version, id);
  wl_resource_set_implementation (res, NULL, data, NULL);
  ((MockCompositor *) data)->output_resource = res;
  wl_output_send_scale (res, 2);
  wl_output_send_done (res);
}

/* wl_seat with a pointer */
static void
mock_pointer_set_cursor (G_GNUC_UNUSED struct wl_client   *client,
                         struct wl_resource               *resource,
                         G_GNUC_UNUSED uint32_t            serial,
                         G_GNUC_UNUSED struct wl_resource *surface,
                         G_GNUC_UNUSED int32_t             hotspot_x,
                         G_GNUC_UNUSED int32_t             hotspot_y)
{
  mock_log (wl_resource_get_user_data (resource), "pointer image");
}

static const struct wl_pointer_interface mock_pointer_iface = {
  .set_cursor = mock_pointer_set_cursor,
};

static void
mock_pointer_destroyed (struct wl_resource *resource)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);

  if (comp->pointer_resource == resource)
    comp->pointer_resource = NULL;
}

static void
mock_seat_get_pointer (struct wl_client   *client,
                       struct wl_resource *resource,
                       uint32_t            id)
{
  MockCompositor     *comp = wl_resource_get_user_data (resource);
  struct wl_resource *res  = wl_resource_create (client, &wl_pointer_interface,
                                                 wl_resource_get_version (resource), id);

  wl_resource_set_implementation (res, &mock_pointer_iface, comp, mock_pointer_destroyed);
  comp->pointer_resource = res;
}

static const struct wl_seat_interface mock_seat_iface = {
  .get_pointer = mock_seat_get_pointer,
};

static void
bind_seat (struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
  struct wl_resource *res = wl_resource_create (client, &wl_seat_interface, version, id);
  wl_resource_set_implementation (res, &mock_seat_iface, data, NULL);
  wl_seat_send_capabilities (res, WL_SEAT_CAPABILITY_POINTER);
}

/* virtual-keyboard-v1 */
static void
mock_vk_keymap (G_GNUC_UNUSED struct wl_client   *client,
                struct wl_resource               *resource,
                G_GNUC_UNUSED uint32_t            format,
                int32_t                           fd,
                G_GNUC_UNUSED uint32_t            size)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);
  if (fd >= 0)
    close (fd);
  g_atomic_int_inc (&comp->got_vk_keymap);
}

static const gchar *
get_state_name (uint32_t state)
{
  static const gchar *names[] = { "up", "down", "repeat" };

  g_assert_cmpuint (state, <, G_N_ELEMENTS (names));
  return names[state];
}

static void
mock_vk_key (G_GNUC_UNUSED struct wl_client   *client,
             struct wl_resource               *resource,
             G_GNUC_UNUSED uint32_t            time,
             uint32_t                          key,
             uint32_t                          state)
{
  mock_log (wl_resource_get_user_data (resource), "key %u %s", key, get_state_name (state));
}

static void
mock_vk_modifiers (G_GNUC_UNUSED struct wl_client   *client,
                   struct wl_resource               *resource,
                   uint32_t                          mods_depressed,
                   uint32_t                          mods_latched,
                   uint32_t                          mods_locked,
                   uint32_t                          group)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);
  g_mutex_lock (&comp->lock);
  comp->vk_mod_depressed = mods_depressed;
  comp->vk_mod_latched = mods_latched;
  comp->vk_mod_locked = mods_locked;
  comp->vk_mod_group = group;
  comp->vk_mod_calls++;
  g_mutex_unlock (&comp->lock);
  mock_log (comp, "modifiers %u", mods_depressed);
}

static const struct zwp_virtual_keyboard_v1_interface mock_vk_iface = {
  .keymap    = mock_vk_keymap,
  .key       = mock_vk_key,
  .modifiers = mock_vk_modifiers,
  .destroy   = mock_destroy,
};

static void
mock_vk_manager_create (struct wl_client   *client,
                        struct wl_resource *resource,
                        G_GNUC_UNUSED struct wl_resource *seat,
                        uint32_t            id)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);
  struct wl_resource *vk = wl_resource_create (client,
                                               &zwp_virtual_keyboard_v1_interface,
                                               1, id);
  wl_resource_set_implementation (vk, &mock_vk_iface, comp, NULL);
  comp->vk_resource = vk;
  g_atomic_int_inc (&comp->got_vk);
}

static const struct zwp_virtual_keyboard_manager_v1_interface mock_vk_manager_iface = {
  .create_virtual_keyboard = mock_vk_manager_create,
};

static void
bind_vk_manager_v1 (struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
  struct wl_resource *res = wl_resource_create (client,
                                                &zwp_virtual_keyboard_manager_v1_interface,
                                                version, id);
  wl_resource_set_implementation (res, &mock_vk_manager_iface, data, NULL);
}

/* input-method-v2 */
static void
mock_grab_release (G_GNUC_UNUSED struct wl_client *client,
                   struct wl_resource             *resource)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);

  mock_log (comp, "ungrab");
  comp->grab_resource = NULL;
  wl_resource_destroy (resource);
}

static const struct zwp_input_method_keyboard_grab_v2_interface mock_grab_iface = {
  .release = mock_grab_release,
};

static void
mock_im_commit_string (G_GNUC_UNUSED struct wl_client   *client,
                       struct wl_resource               *resource,
                       const char                       *text)
{
  mock_log (wl_resource_get_user_data (resource), "text %s", text);
}

static void
mock_im_set_preedit_string (G_GNUC_UNUSED struct wl_client   *client,
                            struct wl_resource               *resource,
                            const char                       *text,
                            int32_t                           cursor_begin,
                            int32_t                           cursor_end)
{
  g_assert_cmpint (cursor_begin, ==, cursor_end);
  mock_log (wl_resource_get_user_data (resource), "preedit %s", text);
}

static void
mock_im_delete_surrounding (G_GNUC_UNUSED struct wl_client   *client,
                            struct wl_resource               *resource,
                            uint32_t                          before_length,
                            uint32_t                          after_length)
{
  mock_log (wl_resource_get_user_data (resource), "delete %u %u", before_length, after_length);
}

static void
mock_im_commit (G_GNUC_UNUSED struct wl_client   *client,
                struct wl_resource               *resource,
                uint32_t                          serial)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);
  g_mutex_lock (&comp->lock);
  comp->last_commit_serial = serial;
  g_mutex_unlock (&comp->lock);
  mock_log (comp, "commit");
}

static const struct zwp_input_popup_surface_v2_interface mock_popup_iface = {
  .destroy = mock_destroy,
};

static void
mock_im_get_popup (struct wl_client   *client,
                   struct wl_resource *resource,
                   uint32_t            id,
                   struct wl_resource *surface)
{
  MockCompositor     *comp = wl_resource_get_user_data (resource);
  struct wl_resource *res  = wl_resource_create (client, &zwp_input_popup_surface_v2_interface,
                                                 1, id);

  wl_resource_set_implementation (res, &mock_popup_iface, comp, NULL);
  comp->popup_surface = surface;
}

static int
mock_open_keymap (uint32_t *size)
{
  struct xkb_context *ctx = xkb_context_new (XKB_CONTEXT_NO_FLAGS);
  struct xkb_keymap  *keymap = xkb_keymap_new_from_names (ctx, NULL,
                                                          XKB_KEYMAP_COMPILE_NO_FLAGS);
  char *keymap_str = xkb_keymap_get_as_string (keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
  size_t len = strlen (keymap_str) + 1;
  gchar *tmpl = g_build_filename (g_get_tmp_dir (), "nimfx-wl-keymap-XXXXXX", NULL);
  int fd = g_mkstemp (tmpl);

  g_assert_cmpint (fd, >=, 0);
  g_unlink (tmpl);
  g_free (tmpl);
  g_assert_cmpint (write (fd, keymap_str, len), ==, (gssize) len);
  free (keymap_str);
  xkb_keymap_unref (keymap);
  xkb_context_unref (ctx);

  *size = (uint32_t) len;
  return fd;
}

static void
mock_im_grab_keyboard (struct wl_client   *client,
                       struct wl_resource *resource,
                       uint32_t            keyboard_id)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);
  struct wl_resource *grab = wl_resource_create (client,
                                                 &zwp_input_method_keyboard_grab_v2_interface,
                                                 1, keyboard_id);
  uint32_t size;
  int fd = mock_open_keymap (&size);

  wl_resource_set_implementation (grab, &mock_grab_iface, comp, NULL);
  comp->grab_resource = grab;
  g_atomic_int_inc (&comp->got_grab);

  zwp_input_method_keyboard_grab_v2_send_keymap (grab,
                                                 WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,
                                                 fd, size);
  close (fd);
}

static const struct zwp_input_method_v2_interface mock_im_iface = {
  .commit_string           = mock_im_commit_string,
  .set_preedit_string      = mock_im_set_preedit_string,
  .delete_surrounding_text = mock_im_delete_surrounding,
  .commit                  = mock_im_commit,
  .get_input_popup_surface = mock_im_get_popup,
  .grab_keyboard           = mock_im_grab_keyboard,
  .destroy                 = mock_destroy,
};

static void
mock_im_manager_get_im (struct wl_client   *client,
                        struct wl_resource *resource,
                        G_GNUC_UNUSED struct wl_resource *seat,
                        uint32_t            id)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);
  struct wl_resource *im = wl_resource_create (client,
                                               &zwp_input_method_v2_interface,
                                               1, id);
  wl_resource_set_implementation (im, &mock_im_iface, comp, NULL);
  comp->im_resource = im;
  g_atomic_int_inc (&comp->got_im);

  zwp_input_method_v2_send_activate (im);
  zwp_input_method_v2_send_surrounding_text (im, "a한b", 4, 4);
  zwp_input_method_v2_send_done (im);
}

static const struct zwp_input_method_manager_v2_interface mock_im_manager_iface = {
  .get_input_method = mock_im_manager_get_im,
  .destroy          = mock_destroy,
};

static void
bind_im_manager_v2 (struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
  struct wl_resource *res = wl_resource_create (client,
                                                &zwp_input_method_manager_v2_interface,
                                                version, id);
  wl_resource_set_implementation (res, &mock_im_manager_iface, data, NULL);
}

/* input-method-v1 as KWin implements it */
static void
mock_context_commit_string (G_GNUC_UNUSED struct wl_client   *client,
                            struct wl_resource               *resource,
                            G_GNUC_UNUSED uint32_t            serial,
                            const char                       *text)
{
  mock_log (wl_resource_get_user_data (resource), "text %s", text);
}

static void
mock_context_preedit_string (G_GNUC_UNUSED struct wl_client   *client,
                             struct wl_resource               *resource,
                             G_GNUC_UNUSED uint32_t            serial,
                             const char                       *text,
                             G_GNUC_UNUSED const char         *commit)
{
  mock_log (wl_resource_get_user_data (resource), "preedit %s", text);
}

static void
mock_context_preedit_styling (G_GNUC_UNUSED struct wl_client   *client,
                              G_GNUC_UNUSED struct wl_resource *resource,
                              G_GNUC_UNUSED uint32_t            index,
                              G_GNUC_UNUSED uint32_t            length,
                              G_GNUC_UNUSED uint32_t            style)
{
}

static void
mock_context_preedit_cursor (G_GNUC_UNUSED struct wl_client   *client,
                             G_GNUC_UNUSED struct wl_resource *resource,
                             G_GNUC_UNUSED int32_t             index)
{
}

static void
mock_context_delete_surrounding (G_GNUC_UNUSED struct wl_client   *client,
                                 struct wl_resource               *resource,
                                 int32_t                           index,
                                 uint32_t                          length)
{
  mock_log (wl_resource_get_user_data (resource), "delete %d %u", index, length);
}

static const struct wl_keyboard_interface mock_keyboard_iface = {
  .release = mock_destroy,
};

static void
mock_keyboard_destroyed (struct wl_resource *resource)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);

  if (comp->keyboard_resource == resource)
    comp->keyboard_resource = NULL;
}

static void
mock_context_grab_keyboard (struct wl_client   *client,
                            struct wl_resource *resource,
                            uint32_t            id)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);
  /* KWin ignores that the client expects version 1 here. */
  struct wl_resource *keyboard = wl_resource_create (client,
                                                     &wl_keyboard_interface,
                                                     10, id);
  uint32_t size;
  int fd = mock_open_keymap (&size);

  wl_resource_set_implementation (keyboard, &mock_keyboard_iface, comp,
                                  mock_keyboard_destroyed);
  comp->keyboard_resource = keyboard;
  wl_keyboard_send_repeat_info (keyboard, 0, 60);
  wl_keyboard_send_keymap (keyboard, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, size);
  close (fd);
  g_atomic_int_inc (&comp->got_keyboard);
}

static void
mock_context_key (G_GNUC_UNUSED struct wl_client   *client,
                  struct wl_resource               *resource,
                  G_GNUC_UNUSED uint32_t            serial,
                  G_GNUC_UNUSED uint32_t            time,
                  uint32_t                          key,
                  uint32_t                          state)
{
  mock_log (wl_resource_get_user_data (resource), "key %u %s", key, get_state_name (state));
}

static void
mock_context_modifiers (G_GNUC_UNUSED struct wl_client   *client,
                        struct wl_resource               *resource,
                        G_GNUC_UNUSED uint32_t            serial,
                        uint32_t                          mods_depressed,
                        G_GNUC_UNUSED uint32_t            mods_latched,
                        G_GNUC_UNUSED uint32_t            mods_locked,
                        G_GNUC_UNUSED uint32_t            group)
{
  mock_log (wl_resource_get_user_data (resource), "modifiers %u", mods_depressed);
}

static const struct zwp_input_method_context_v1_interface mock_context_iface = {
  .destroy                 = mock_destroy,
  .commit_string           = mock_context_commit_string,
  .preedit_string          = mock_context_preedit_string,
  .preedit_styling         = mock_context_preedit_styling,
  .preedit_cursor          = mock_context_preedit_cursor,
  .delete_surrounding_text = mock_context_delete_surrounding,
  .grab_keyboard           = mock_context_grab_keyboard,
  .key                     = mock_context_key,
  .modifiers               = mock_context_modifiers,
};

static void
mock_context_destroyed (struct wl_resource *resource)
{
  MockCompositor *comp = wl_resource_get_user_data (resource);

  if (comp->context_resource == resource)
    comp->context_resource = NULL;
}

static void
activate_v1 (MockCompositor *comp)
{
  struct wl_client *client = wl_resource_get_client (comp->im_resource);

  comp->context_resource = wl_resource_create (client, &zwp_input_method_context_v1_interface,
                                               1, 0);
  wl_resource_set_implementation (comp->context_resource, &mock_context_iface, comp,
                                  mock_context_destroyed);
  zwp_input_method_v1_send_activate (comp->im_resource, comp->context_resource);
}

static void
bind_im_v1 (struct wl_client *client, void *data, G_GNUC_UNUSED uint32_t version, uint32_t id)
{
  MockCompositor *comp = data;

  comp->im_resource = wl_resource_create (client, &zwp_input_method_v1_interface, 1, id);
  wl_resource_set_implementation (comp->im_resource, NULL, comp, NULL);
  activate_v1 (comp);
}

/* input-panel-v1 */
static void
mock_panel_set_toplevel (G_GNUC_UNUSED struct wl_client   *client,
                         G_GNUC_UNUSED struct wl_resource *resource,
                         G_GNUC_UNUSED struct wl_resource *output,
                         G_GNUC_UNUSED uint32_t            position)
{
  g_assert_not_reached ();
}

static void
mock_panel_set_overlay (G_GNUC_UNUSED struct wl_client *client,
                        struct wl_resource             *resource)
{
  mock_log (wl_resource_get_user_data (resource), "overlay");
}

static const struct zwp_input_panel_surface_v1_interface mock_panel_surface_iface = {
  .set_toplevel      = mock_panel_set_toplevel,
  .set_overlay_panel = mock_panel_set_overlay,
};

static void
mock_panel_get_surface (struct wl_client   *client,
                        struct wl_resource *resource,
                        uint32_t            id,
                        struct wl_resource *surface)
{
  MockCompositor     *comp = wl_resource_get_user_data (resource);
  struct wl_resource *res  = wl_resource_create (client, &zwp_input_panel_surface_v1_interface,
                                                 1, id);

  wl_resource_set_implementation (res, &mock_panel_surface_iface, comp, NULL);
  comp->popup_surface = surface;
}

static const struct zwp_input_panel_v1_interface mock_panel_iface = {
  .get_input_panel_surface = mock_panel_get_surface,
};

static void
bind_panel_v1 (struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
  struct wl_resource *res = wl_resource_create (client, &zwp_input_panel_v1_interface,
                                                version, id);
  wl_resource_set_implementation (res, &mock_panel_iface, data, NULL);
}

static void
switch_to_v1 (MockCompositor *comp)
{
  wl_global_destroy (comp->im_global);
  comp->im_global = wl_global_create (comp->display, &zwp_input_method_v1_interface,
                                      1, comp, bind_im_v1);
  wl_global_create (comp->display, &zwp_input_panel_v1_interface, 1, comp, bind_panel_v1);
}

static gpointer
serve (gpointer data)
{
  MockCompositor *comp = data;
  struct wl_event_loop *loop = wl_display_get_event_loop (comp->display);

  while (!g_atomic_int_get (&comp->stop))
  {
    MockCall call;

    while ((call = (MockCall) g_async_queue_try_pop (comp->calls)) != NULL)
      call (comp);

    wl_display_flush_clients (comp->display);
    wl_event_loop_dispatch (loop, 5);
  }
  return NULL;
}

/* Composes one jamo per "z" like a Hangul engine and leaves other keys alone. It
 * shows candidates for F8. */
typedef struct
{
  NimfxEngine parent_instance;
  gboolean    composing;
  gboolean    consume_releases;
  gboolean    is_slow;  /* The test decides when it answers. */
  gboolean    is_waiting;
  NimfxEvent  event;
} TestEngine;

typedef struct
{
  NimfxEngineClass parent_class;
} TestEngineClass;

static GType test_engine_get_type (void);
G_DEFINE_TYPE (TestEngine, test_engine, NIMFX_TYPE_ENGINE)

#define TEST_KEY_BACKSPACE 14
#define TEST_KEY_ENTER     28
#define TEST_KEY_A         30
#define TEST_KEY_SHIFT     42
#define TEST_KEY_Z         44
#define TEST_KEY_SPACE     57
#define TEST_KEY_F7        65
#define TEST_KEY_F8        66
#define TEST_KEY_F9        67
#define TEST_KEY_F10       68
#define TEST_KEY_HANGUL    122

static void
test_engine_set_composing (TestEngine *self,
                           gboolean    composing)
{
  self->composing = composing;
  nimfx_engine_set_preedit (NIMFX_ENGINE (self), composing ? "ㅋ" : "", NULL,
                            composing ? 1 : 0);
}

static void
test_engine_commit (TestEngine *self)
{
  if (self->composing)
    nimfx_engine_commit (NIMFX_ENGINE (self), "ㅋ");
}

static void
test_engine_reset (NimfxEngine *engine)
{
  TestEngine *self = (TestEngine *) engine;

  self->is_waiting = FALSE;
  test_engine_commit (self);
  test_engine_set_composing (self, FALSE);
  nimfx_candidates_clear (nimfx_engine_get_candidates (engine));
}

static void
show_page (NimfxEngine *engine,
           guint        page)
{
  NimfxCandidates *candidates = nimfx_engine_get_candidates (engine);

  nimfx_candidates_clear (candidates);
  nimfx_candidates_append (candidates, page == 1 ? "가나" : "다라", "comment");
  nimfx_candidates_append (candidates, "마바", NULL);
  nimfx_candidates_select (candidates, 0);
  nimfx_candidates_set_page (candidates, page, 2, 3);
}

static gboolean
test_engine_process (TestEngine       *self,
                     const NimfxEvent *event)
{
  NimfxEngine *engine = NIMFX_ENGINE (self);
  gint         cursor;

  if (event->key.type == NIMFX_EVENT_KEY_RELEASE)
    return self->consume_releases;

  switch (event->key.hardware_keycode - 8)
  {
    case TEST_KEY_Z:
      test_engine_commit (self);
      test_engine_set_composing (self, TRUE);
      return TRUE;
    case TEST_KEY_F7:
      /* Replaces the character before the cursor. */
      if (nimfx_engine_get_surrounding (engine, &cursor) == NULL)
        return FALSE;
      nimfx_engine_delete_surrounding (engine, -1, 1);
      nimfx_engine_commit (engine, "漢");
      return TRUE;
    case TEST_KEY_F8:
      show_page (engine, 1);
      return TRUE;
    case TEST_KEY_BACKSPACE:
      if (self->composing)
      {
        test_engine_set_composing (self, FALSE);
        return TRUE;
      }
      break;
    default:
      break;
  }

  if (event->key.hardware_keycode != TEST_KEY_SHIFT + 8)
    test_engine_reset (engine);
  return FALSE;
}

static NimfxEventResult
test_engine_filter_event (NimfxEngine      *engine,
                          const NimfxEvent *event)
{
  TestEngine *self = (TestEngine *) engine;

  if (!self->is_slow)
    return test_engine_process (self, event) ? NIMFX_EVENT_HANDLED : NIMFX_EVENT_NOT_HANDLED;

  self->is_waiting = TRUE;
  self->event      = *event;
  return NIMFX_EVENT_PENDING;
}

static gboolean
test_engine_needs_surrounding (G_GNUC_UNUSED NimfxEngine *engine,
                               const NimfxEvent          *event)
{
  return event->key.hardware_keycode == TEST_KEY_F7 + 8;
}

static void
test_engine_select_candidate (NimfxEngine *engine,
                              guint        index)
{
  nimfx_engine_commit (engine, nimfx_candidates_get_text (nimfx_engine_get_candidates (engine),
                                                          index));
  nimfx_candidates_clear (nimfx_engine_get_candidates (engine));
}

static const gchar *
test_engine_get_icon_name (G_GNUC_UNUSED NimfxEngine *engine)
{
  return "test-icon";
}

static void
test_engine_init (G_GNUC_UNUSED TestEngine *self)
{
}

static void
test_engine_class_init (TestEngineClass *klass)
{
  NimfxEngineClass *engine_class = NIMFX_ENGINE_CLASS (klass);

  engine_class->filter_event      = test_engine_filter_event;
  engine_class->needs_surrounding = test_engine_needs_surrounding;
  engine_class->reset             = test_engine_reset;
  engine_class->select_candidate  = test_engine_select_candidate;
  engine_class->go_to_page        = show_page;
  engine_class->get_icon_name     = test_engine_get_icon_name;
}

/* One daemon session shared by all tests, since the module can register its type
 * only once in a process. */
static struct
{
  gboolean          started;
  gchar            *runtime_dir;
  gchar            *schema_dir;
  NimfxServer      *server;
  NimfxService     *service;
  gchar            *tray_icon;
  guint             tray_changes;
  MockCompositor    comp;
  GThread          *thread;
} session;

/* The context and the engine of the text input that has the focus */
static NimfxServiceIC *
get_ic (void)
{
  return NIMFX_SERVICE_IC (NIMFX_WAYLAND (session.service)->wic);
}

static TestEngine *
get_engine (void)
{
  return (TestEngine *) nimfx_service_ic_get_engine (get_ic ());
}

static void
pump (guint milliseconds)
{
  gint64 end = g_get_monotonic_time () + milliseconds * 1000;

  do
  {
    while (g_main_context_iteration (NULL, FALSE))
      ;
    g_usleep (2000);
  } while (g_get_monotonic_time () < end);
}

static void
on_compositor (MockCall call)
{
  g_async_queue_push (session.comp.calls, (gpointer) call);
}

static guint
count_logged (const gchar *entry)
{
  guint count = 0;

  g_mutex_lock (&session.comp.lock);
  for (guint i = 0; i < session.comp.log->len; i++)
    count += g_str_equal (g_ptr_array_index (session.comp.log, i), entry);
  g_mutex_unlock (&session.comp.lock);

  return count;
}

static gboolean
wait_logged (const gchar *entry,
             guint        count)
{
  for (guint i = 0; i < 400 && count_logged (entry) < count; i++)
    pump (5);

  return count_logged (entry) >= count;
}

/* Counts what the program got. Texts that come at the same time are sent together. */
static guint
count_committed (void)
{
  guint count = 0;

  g_mutex_lock (&session.comp.lock);
  for (guint i = 0; i < session.comp.log->len; i++)
  {
    const gchar *entry = g_ptr_array_index (session.comp.log, i);

    if (g_str_has_prefix (entry, "text "))
      count += g_utf8_strlen (entry, -1) - strlen ("text ");
  }
  g_mutex_unlock (&session.comp.lock);

  return count;
}

static gchar *
steal_log (void)
{
  gchar *joined;

  g_mutex_lock (&session.comp.lock);
  g_ptr_array_add (session.comp.log, NULL);
  joined = g_strjoinv (", ", (gchar **) session.comp.log->pdata);
  g_ptr_array_set_size (session.comp.log, 0);
  g_mutex_unlock (&session.comp.lock);

  return joined;
}

static void
clear_log (void)
{
  pump (30);
  g_free (steal_log ());
}

/* Waits until everything has arrived, and compares it. */
static void
assert_log (const gchar *expected)
{
  pump (50);
  g_autofree gchar *log = steal_log ();
  g_assert_cmpstr (log, ==, expected);
}

/* The slow engine answers the key that it got. */
static void
answer (void)
{
  for (guint i = 0; i < 400 && !get_engine ()->is_waiting; i++)
    pump (5);
  g_assert_true (get_engine ()->is_waiting);

  TestEngine *engine = get_engine ();
  NimfxEvent  event  = engine->event;

  engine->is_waiting = FALSE;
  nimfx_engine_finish_event (NIMFX_ENGINE (engine), test_engine_process (engine, &event));
}

static void
mock_send_key (MockCompositor *comp, uint32_t key, uint32_t state)
{
  static uint32_t serial = 100;

  serial++;
  if (comp->keyboard_resource != NULL)
  {
    wl_keyboard_send_key (comp->keyboard_resource, serial, serial * 10, key, state);
    return;
  }

  g_assert_nonnull (comp->grab_resource);
  zwp_input_method_keyboard_grab_v2_send_key (comp->grab_resource, serial,
                                              serial * 10, key, state);
}

static void
mock_send_modifiers (MockCompositor *comp, uint32_t mods)
{
  if (comp->keyboard_resource != NULL)
    wl_keyboard_send_modifiers (comp->keyboard_resource, 1, mods, 0, 0, 0);
  else
    zwp_input_method_keyboard_grab_v2_send_modifiers (comp->grab_resource, 1, mods, 0, 0, 0);
}

static void press_a   (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_A, 1); }
static void release_a (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_A, 0); }
static void press_z   (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_Z, 1); }
static void release_z (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_Z, 0); }
static void press_space   (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_SPACE, 1); }
static void release_space (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_SPACE, 0); }
static void press_f7       (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_F7, 1); }
static void release_f7     (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_F7, 0); }
static void press_f8       (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_F8, 1); }
static void release_f8     (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_F8, 0); }
static void press_f9       (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_F9, 1); }
static void release_f9     (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_F9, 0); }
static void press_f10      (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_F10, 1); }
static void release_f10    (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_F10, 0); }
static void press_hangul   (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_HANGUL, 1); }
static void release_hangul (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_HANGUL, 0); }
static void press_enter       (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_ENTER, 1); }
static void release_enter     (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_ENTER, 0); }
static void press_backspace   (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_BACKSPACE, 1); }
static void release_backspace (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_BACKSPACE, 0); }
/* The "repeated" state of wl_keyboard version 10 */
static void repeat_z         (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_Z, 2); }
static void repeat_space     (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_SPACE, 2); }
static void repeat_enter     (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_ENTER, 2); }
static void repeat_backspace (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_BACKSPACE, 2); }
static void repeat_hangul    (MockCompositor *comp) { mock_send_key (comp, TEST_KEY_HANGUL, 2); }

/* A compositor sends the modifiers after the key that changes them. */
static void
press_shift (MockCompositor *comp)
{
  mock_send_key (comp, TEST_KEY_SHIFT, 1);
  mock_send_modifiers (comp, 1);
}

static void
release_shift (MockCompositor *comp)
{
  mock_send_key (comp, TEST_KEY_SHIFT, 0);
  mock_send_modifiers (comp, 0);
}

static void no_modifiers (MockCompositor *comp) { mock_send_modifiers (comp, 0); }

static void
fast_repeat (MockCompositor *comp)
{
  if (comp->keyboard_resource != NULL)
    wl_keyboard_send_repeat_info (comp->keyboard_resource, 50, 60);
  else
    zwp_input_method_keyboard_grab_v2_send_repeat_info (comp->grab_resource, 50, 60);
}

static void
no_repeat (MockCompositor *comp)
{
  zwp_input_method_keyboard_grab_v2_send_repeat_info (comp->grab_resource, 0, 60);
}

static void
activate (MockCompositor *comp)
{
  zwp_input_method_v2_send_activate (comp->im_resource);
  zwp_input_method_v2_send_done (comp->im_resource);
}

static void
deactivate (MockCompositor *comp)
{
  zwp_input_method_v2_send_deactivate (comp->im_resource);
  zwp_input_method_v2_send_done (comp->im_resource);
}

static void
change_text (MockCompositor *comp)
{
  zwp_input_method_v2_send_surrounding_text (comp->im_resource, "ab", 0, 0);
  zwp_input_method_v2_send_text_change_cause (comp->im_resource, 1 /* other */);
  zwp_input_method_v2_send_done (comp->im_resource);
}

/* The cursor is after the second character. */
static void
tell_text (MockCompositor *comp)
{
  if (comp->context_resource != NULL)
  {
    zwp_input_method_context_v1_send_surrounding_text (comp->context_resource, "a한b", 4, 4);
    return;
  }

  zwp_input_method_v2_send_surrounding_text (comp->im_resource, "a한b", 4, 4);
  zwp_input_method_v2_send_done (comp->im_resource);
}

static void
send_content_type (MockCompositor *comp, uint32_t hint, uint32_t purpose)
{
  if (comp->context_resource != NULL)
  {
    zwp_input_method_context_v1_send_content_type (comp->context_resource,
                                                   hint, purpose);
    return;
  }

  zwp_input_method_v2_send_content_type (comp->im_resource, hint, purpose);
  zwp_input_method_v2_send_done (comp->im_resource);
}

static void normal_field   (MockCompositor *comp) { send_content_type (comp, 0x0, 0); }
static void password_field (MockCompositor *comp) { send_content_type (comp, 0x0, 8); }
static void hidden_field   (MockCompositor *comp) { send_content_type (comp, 0x40, 0); }
/* A PIN in text-input-v3, a date in text-input-v1 */
static void purpose_9      (MockCompositor *comp) { send_content_type (comp, 0x0, 9); }

static void
send_reset_v1 (MockCompositor *comp)
{
  zwp_input_method_context_v1_send_reset (comp->context_resource);
}

static void
press_z_and_reset (MockCompositor *comp)
{
  press_z (comp);
  send_reset_v1 (comp);
}

static void
type_z_and_reset (MockCompositor *comp)
{
  press_z (comp);
  release_z (comp);
  send_reset_v1 (comp);
}

static void
deactivate_v1 (MockCompositor *comp)
{
  zwp_input_method_v1_send_deactivate (comp->im_resource, comp->context_resource);
}

/* Points at the second candidate. The first one starts below the border. */
static void
point_at_second_row (MockCompositor *comp)
{
  wl_pointer_send_enter (comp->pointer_resource, 1, comp->popup_surface,
                         wl_fixed_from_int (50), wl_fixed_from_int (32 + 10));
}

static void
click (MockCompositor *comp)
{
  wl_pointer_send_button (comp->pointer_resource, 2, 0, BTN_LEFT, 1);
  wl_pointer_send_button (comp->pointer_resource, 3, 0, BTN_LEFT, 0);
}

static void
scroll_down (MockCompositor *comp)
{
  wl_pointer_send_axis (comp->pointer_resource, 0, WL_POINTER_AXIS_VERTICAL_SCROLL,
                        wl_fixed_from_int (15));
}

static void
scroll_then_click (MockCompositor *comp)
{
  wl_pointer_send_enter (comp->pointer_resource, 1, comp->popup_surface,
                         wl_fixed_from_int (50), wl_fixed_from_int (10));
  scroll_down (comp);
  click (comp);
}

static void low_scale  (MockCompositor *comp) { wl_output_send_scale (comp->output_resource, 1); }
static void high_scale (MockCompositor *comp) { wl_output_send_scale (comp->output_resource, 2); }

static void ignore_popup (MockCompositor *comp) { comp->ignores_popup = TRUE; }
static void show_popup   (MockCompositor *comp) { comp->ignores_popup = FALSE; }

static void
on_engine_changed (G_GNUC_UNUSED NimfxServer *server,
                   G_GNUC_UNUSED const gchar *engine_id,
                   const gchar               *icon_name,
                   G_GNUC_UNUSED gpointer     user_data)
{
  g_free (session.tray_icon);
  session.tray_icon = g_strdup (icon_name);
  session.tray_changes++;
}

static void
session_start (void)
{
  if (session.started)
    return;

  session.started = TRUE;
  session.runtime_dir = g_dir_make_tmp ("nimfx-wayland-test-XXXXXX", NULL);
  g_assert_nonnull (session.runtime_dir);
  session.schema_dir = nimfx_test_use_schemas (SCHEMA_SRCDIR);

  g_setenv ("XDG_RUNTIME_DIR", session.runtime_dir, TRUE);
  g_setenv ("XDG_SESSION_TYPE", "wayland", TRUE);

  session.server = g_object_new (NIMFX_TYPE_SERVER, NULL);
  g_assert_nonnull (session.server);
  const gchar *hotkeys[] = { "Hangul", "<Shift> space", NULL };
  g_settings_set_strv (session.server->priv->settings, "hotkeys", hotkeys);
  nimfx_test_add_language (session.server, NIMFX_SYSTEM_KEYBOARD_ID, test_engine_get_type ());
  g_signal_connect (session.server, "engine-changed", G_CALLBACK (on_engine_changed), NULL);

  MockCompositor *comp = &session.comp;

  comp->display = wl_display_create ();
  g_assert_nonnull (comp->display);
  comp->calls = g_async_queue_new ();
  comp->log = g_ptr_array_new_with_free_func (g_free);
  g_mutex_init (&comp->lock);
  wl_display_init_shm (comp->display);
  wl_global_create (comp->display, &wl_compositor_interface, 4, comp, bind_compositor);
  wl_global_create (comp->display, &wl_output_interface, 2, comp, bind_output);
  wl_global_create (comp->display, &wl_seat_interface, 5, comp, bind_seat);
  comp->im_global = wl_global_create (comp->display, &zwp_input_method_manager_v2_interface,
                                      1, comp, bind_im_manager_v2);
  wl_global_create (comp->display, &zwp_virtual_keyboard_manager_v1_interface, 1,
                    comp, bind_vk_manager_v1);

  const char *socket_name = wl_display_add_socket_auto (comp->display);
  g_assert_nonnull (socket_name);
  g_setenv ("WAYLAND_DISPLAY", socket_name, TRUE);

  session.thread = g_thread_new ("mock-compositor", serve, comp);

  session.service = g_object_new (nimfx_test_register_engine (module_register_type,
                                                              module_get_type), NULL);
  g_assert_true (nimfx_service_start (session.service));
  g_assert_true (nimfx_service_is_active (session.service));
}

static void
session_stop (void)
{
  if (!session.started)
    return;

  clear_log (); /* The compositor finishes its calls. */
  nimfx_service_stop (session.service);
  g_assert_false (nimfx_service_is_active (session.service));
  g_object_unref (session.service);
  g_object_unref (session.server);

  g_atomic_int_set (&session.comp.stop, 1);
  g_thread_join (session.thread);
  wl_display_destroy_clients (session.comp.display);
  wl_display_destroy (session.comp.display);
  g_async_queue_unref (session.comp.calls);
  g_ptr_array_unref (session.comp.log);
  g_mutex_clear (&session.comp.lock);

  nimfx_test_remove_schemas (session.schema_dir);
  g_rmdir (session.runtime_dir);
  g_free (session.runtime_dir);
  g_free (session.tray_icon);
}

static void
begin (void)
{
  TestEngine *engine = get_engine ();

  engine->is_slow          = FALSE;
  engine->consume_releases = FALSE;
  nimfx_service_ic_reset (get_ic ());
  clear_log ();
}

/* Leaves an active, idle input method with an empty log. */
static void
v2_begin (void)
{
  session_start ();

  for (gint i = 0; i < 400 && g_atomic_int_get (&session.comp.got_vk_keymap) == 0; i++)
    pump (5);
  g_assert_cmpint (g_atomic_int_get (&session.comp.got_vk_keymap), >=, 1);

  on_compositor (fast_repeat);
  pump (30);
  begin ();
}

static void
v2_reactivate (void)
{
  gint grabs = g_atomic_int_get (&session.comp.got_vk_keymap);

  on_compositor (activate);
  for (gint i = 0; i < 400 && g_atomic_int_get (&session.comp.got_vk_keymap) == grabs; i++)
    pump (5);
  g_assert_cmpint (g_atomic_int_get (&session.comp.got_vk_keymap), >, grabs);
}

static void
v2_start (void)
{
  gint grabs = g_atomic_int_get (&session.comp.got_vk_keymap);

  g_assert_true (nimfx_service_start (session.service));
  for (gint i = 0; i < 400 && g_atomic_int_get (&session.comp.got_vk_keymap) == grabs; i++)
    pump (5);
  g_assert_cmpint (g_atomic_int_get (&session.comp.got_vk_keymap), >, grabs);
  clear_log ();
}

static void
v2_restart (void)
{
  nimfx_service_stop (session.service);
  v2_start ();
}

static void
test_v2_compositor_handshake (void)
{
  v2_begin ();

  g_assert_cmpint (g_atomic_int_get (&session.comp.got_im), ==, 1);
  g_assert_cmpint (g_atomic_int_get (&session.comp.got_grab), ==, 1);
  g_assert_cmpint (g_atomic_int_get (&session.comp.got_vk), ==, 1);
  g_assert_cmpint (g_atomic_int_get (&session.comp.got_vk_keymap), ==, 1);
}

/* Every commit of input-method-v2 also ends the preedit, so both have to go out
 * together, also if the preedit stays the same. */
static void
test_v2_text_and_preedit (void)
{
  v2_begin ();

  on_compositor (press_z);
  on_compositor (release_z);
  assert_log ("preedit ㅋ, commit, key 44 up");
  on_compositor (press_z);
  on_compositor (release_z);
  assert_log ("text ㅋ, preedit ㅋ, commit, key 44 up");
  /* The text comes before the key. */
  on_compositor (press_enter);
  on_compositor (release_enter);
  assert_log ("text ㅋ, commit, key 28 down, key 28 up");
}

static void
check_replacing_text (const gchar *expected)
{
  get_engine ()->consume_releases = TRUE;
  on_compositor (tell_text);
  on_compositor (press_f7);
  on_compositor (release_f7);
  assert_log (expected);

  /* The program has not told its new text yet. */
  on_compositor (press_f7);
  on_compositor (release_f7);
  assert_log ("key 65 down, key 65 up");
}

static void
test_v2_replaces_text (void)
{
  v2_begin ();
  check_replacing_text ("delete 3 0, text 漢, commit");
}

/* Enter closes the entry while the key is still down. */
static void
test_v2_deactivate_releases_keys (void)
{
  v2_begin ();

  on_compositor (press_enter);
  g_assert_true (wait_logged ("key 28 down", 1));
  on_compositor (deactivate);
  g_assert_true (wait_logged ("ungrab", 1));
  assert_log ("key 28 down, key 28 up, ungrab");

  v2_reactivate ();
}

/* Nobody can get the text any more, least of all the next text input. */
static void
test_v2_deactivate_drops_text (void)
{
  v2_begin ();

  on_compositor (press_z);
  on_compositor (release_z);
  clear_log ();
  on_compositor (deactivate);
  on_compositor (activate);
  g_assert_true (wait_logged ("ungrab", 1));
  assert_log ("ungrab");
}

static void
test_v2_consumed_release_reaches_client (void)
{
  v2_begin ();

  on_compositor (press_enter);
  g_assert_true (wait_logged ("key 28 down", 1));
  get_engine ()->consume_releases = TRUE;
  on_compositor (release_enter);
  g_assert_true (wait_logged ("key 28 up", 1));

  /* A key that the engine consumed never reached the client. */
  on_compositor (press_z);
  on_compositor (release_z);
  pump (50);
  g_assert_cmpuint (count_logged ("key 44 down"), ==, 0);
  g_assert_cmpuint (count_logged ("key 44 up"), ==, 0);
}

/* The user clicks elsewhere in the text while composing. */
static void
test_v2_external_change_keeps_text (void)
{
  v2_begin ();

  on_compositor (press_z);
  on_compositor (release_z);
  g_assert_true (wait_logged ("preedit ㅋ", 1));
  clear_log ();

  /* A commit without a preedit clears the one that the client shows. */
  on_compositor (change_text);
  assert_log ("text ㅋ, commit");
  g_assert_false (get_engine ()->composing);
}

/* An engine that asks another process answers later. The program must get the
 * keys and modifiers in the order in which the user pressed them. */
static void
check_slow_engine (const gchar *commit)
{
  g_autofree gchar *expected =
    g_strdup_printf ("key 30 down, key 30 up, key 42 down, "
                     "preedit ㅋ, %smodifiers 1, key 44 up, "
                     "text ㅋ, %skey 30 down, key 30 up, key 42 up, modifiers 0", commit, commit);

  on_compositor (no_modifiers);
  clear_log ();
  get_engine ()->is_slow = TRUE;

  on_compositor (press_a);
  on_compositor (release_a);
  on_compositor (press_shift);
  on_compositor (press_z);
  on_compositor (release_z);
  on_compositor (press_a);
  on_compositor (release_a);
  on_compositor (release_shift);
  assert_log ("");

  for (gint i = 0; i < 8; i++)
    answer ();
  assert_log (expected);
}

static void
test_v2_slow_engine (void)
{
  v2_begin ();
  check_slow_engine ("commit, ");
}

/* The compositor asks for the text input to go away while a key waits. */
static void
test_v2_deactivate_while_waiting (void)
{
  v2_begin ();

  on_compositor (press_enter);
  g_assert_true (wait_logged ("key 28 down", 1));
  get_engine ()->is_slow = TRUE;
  on_compositor (press_z);
  on_compositor (release_enter);
  pump (50);
  on_compositor (deactivate);
  g_assert_true (wait_logged ("ungrab", 1));
  /* The program saw this key pressed. */
  assert_log ("key 28 down, key 28 up, ungrab");
  g_assert_false (get_engine ()->is_waiting);

  v2_reactivate ();
}

static void
test_v2_repeat_consumed_key (void)
{
  v2_begin ();

  on_compositor (press_z);
  g_assert_true (wait_logged ("text ㅋ", 4));
  on_compositor (release_z);
  pump (150);

  guint count = count_logged ("text ㅋ");
  pump (200);
  g_assert_cmpuint (count_logged ("text ㅋ"), ==, count);
  g_assert_cmpuint (count_logged ("key 44 down"), ==, 0);
}

/* Backspace first empties the preedit, then deletes the client's own text. */
static void
test_v2_repeat_falls_through (void)
{
  v2_begin ();

  on_compositor (press_z);
  on_compositor (release_z);
  g_assert_true (wait_logged ("preedit ㅋ", 1));

  on_compositor (press_backspace);
  g_assert_true (wait_logged ("key 14 down", 3));
  on_compositor (release_backspace);
  pump (150);

  guint count = count_logged ("key 14 down");
  g_assert_cmpuint (count_logged ("key 14 up"), ==, count);
  pump (200);
  g_assert_cmpuint (count_logged ("key 14 down"), ==, count);
}

/* The client repeats the keys that it receives. */
static void
test_v2_no_repeat_for_forwarded_key (void)
{
  v2_begin ();

  on_compositor (press_enter);
  pump (250);
  on_compositor (release_enter);
  g_assert_true (wait_logged ("key 28 up", 1));
  g_assert_cmpuint (count_logged ("key 28 down"), ==, 1);
}

static void
test_v2_repeat_stops (void)
{
  v2_begin ();

  /* The compositor disables repeating. */
  on_compositor (no_repeat);
  on_compositor (press_z);
  pump (250);
  g_assert_cmpuint (count_logged ("preedit ㅋ"), ==, 1);
  on_compositor (release_z);

  /* The text input goes away while the key is down. */
  on_compositor (fast_repeat);
  on_compositor (press_z);
  g_assert_true (wait_logged ("text ㅋ", 2));
  on_compositor (deactivate);
  g_assert_true (wait_logged ("ungrab", 1));

  g_free (steal_log ());
  pump (200);
  assert_log ("");

  v2_reactivate ();
}

static void
test_v2_repeat_with_slow_engine (void)
{
  v2_begin ();
  get_engine ()->is_slow = TRUE;

  /* The user releases the key before the engine answers. */
  on_compositor (press_z);
  on_compositor (release_z);
  answer ();
  answer ();
  assert_log ("preedit ㅋ, commit, key 44 up");
  pump (200);
  assert_log ("");
  g_assert_false (get_engine ()->is_waiting);

  /* Repeats do not pile up while the engine is busy. */
  on_compositor (press_z);
  answer ();
  pump (300);
  answer ();
  assert_log ("text ㅋ, preedit ㅋ, commit, text ㅋ, preedit ㅋ, commit");
  on_compositor (release_z);
  answer ();
  pump (50);
  while (get_engine ()->is_waiting)
    answer ();
  clear_log ();
  pump (200);
  assert_log ("");
}

/* Types "z" and returns what the compositor saw. */
static gchar *
type_z (void)
{
  clear_log ();
  on_compositor (press_z);
  on_compositor (release_z);
  pump (50);
  return steal_log ();
}

static void
assert_composes (void)
{
  g_autofree gchar *log = type_z ();
  g_assert_nonnull (strstr (log, "preedit ㅋ"));
  g_assert_null (strstr (log, "key 44 down"));
  g_assert_cmpstr (session.tray_icon, ==, "test-icon");
}

static void
assert_types_as_system_keyboard (void)
{
  g_autofree gchar *log = type_z ();
  g_assert_cmpstr (log, ==, "key 44 down, key 44 up");
  g_assert_cmpstr (session.tray_icon, ==, "nimfx-system-keyboard");
}

/* The text input can turn into a password field and back while it has the
 * focus, as a dialog with several fields does. */
static void
check_password_fields (void)
{
  assert_composes ();
  g_assert_true (get_engine ()->composing);

  /* The composed text stays in the field. */
  on_compositor (password_field);
  g_assert_true (wait_logged ("text ㅋ", 1));
  assert_types_as_system_keyboard ();

  on_compositor (normal_field);
  assert_composes ();

  on_compositor (hidden_field);
  assert_types_as_system_keyboard ();

  /* A hotkey neither selects a language nor reaches the client. */
  guint changes = session.tray_changes;
  on_compositor (press_hangul);
  on_compositor (release_hangul);
  assert_log ("");
  g_assert_cmpuint (session.tray_changes, ==, changes);
  assert_types_as_system_keyboard ();

  on_compositor (normal_field);
  assert_composes ();
}

static void
test_v2_password_fields (void)
{
  v2_begin ();

  check_password_fields ();

  on_compositor (purpose_9);
  assert_types_as_system_keyboard ();

  /* Other changes of the text input keep the content type. */
  on_compositor (change_text);
  assert_types_as_system_keyboard ();

  /* A new text input starts without one. */
  on_compositor (deactivate);
  g_assert_true (wait_logged ("ungrab", 1));
  v2_reactivate ();
  assert_composes ();
}

/* Adds a second language, which F9 selects and F10 leaves, so that no key does
 * both. */
static NimfxLanguage *
add_language (void)
{
  NimfxLanguage *language  = nimfx_test_add_language (session.server, "test-language",
                                                      test_engine_get_type ());
  const gchar   *to_lang[] = { "F9", NULL };
  const gchar   *to_sys[]  = { "F10", NULL };

  language->to_lang = nimfx_key_newv (to_lang);
  language->to_sys  = nimfx_key_newv (to_sys);

  return language;
}

static void
remove_language (NimfxLanguage *language)
{
  nimfx_service_ic_change_engine (get_ic (), NIMFX_SYSTEM_KEYBOARD_ID, NULL);
  nimfx_service_ic_remove_engine (get_ic (), "test-language");
  g_ptr_array_remove (session.server->priv->languages, language);
}

static void
assert_language (const gchar *engine_id)
{
  pump (50);
  g_assert_cmpstr (nimfx_service_ic_get_engine_id (get_ic ()), ==, engine_id);
}

static void
test_v2_language_keys_in_password_fields (void)
{
  v2_begin ();

  NimfxLanguage *language = add_language ();

  on_compositor (press_f9);
  on_compositor (release_f9);
  assert_language ("test-language");

  on_compositor (password_field);
  clear_log ();
  on_compositor (press_f9);
  on_compositor (release_f9);
  on_compositor (press_f10);
  on_compositor (release_f10);
  assert_log ("");
  assert_language ("test-language");

  on_compositor (normal_field);
  on_compositor (press_f10);
  on_compositor (release_f10);
  assert_language (NIMFX_SYSTEM_KEYBOARD_ID);

  remove_language (language);
}

static void
test_v2_shift_tap (void)
{
  v2_begin ();

  NimfxLanguage *language = add_language ();
  const gchar   *keys[]   = { "Shift_L", NULL };
  nimfx_key_freev (language->to_lang);
  language->to_lang = nimfx_key_newv (keys);

  on_compositor (no_modifiers);
  clear_log ();
  on_compositor (press_shift);
  assert_language (NIMFX_SYSTEM_KEYBOARD_ID);
  on_compositor (release_shift);
  assert_language ("test-language");
  assert_log ("key 42 down, modifiers 1, key 42 up, modifiers 0");

  on_compositor (press_shift);
  on_compositor (press_space);
  on_compositor (release_space);
  on_compositor (release_shift);
  assert_language (NIMFX_SYSTEM_KEYBOARD_ID);
  assert_log ("key 42 down, modifiers 1, key 42 up, modifiers 0");

  remove_language (language);
}

/* Without this, the language would change with every repeat. */
static void
test_v2_held_hotkey (void)
{
  v2_begin ();

  NimfxLanguage *language = add_language ();

  on_compositor (press_hangul);
  pump (250);
  assert_language ("test-language");
  on_compositor (release_hangul);
  on_compositor (press_hangul);
  pump (250);
  assert_language (NIMFX_SYSTEM_KEYBOARD_ID);
  on_compositor (release_hangul);

  remove_language (language);
}

/* The next program can get the focus before the last one loses it. */
static void
test_v2_password_mode_of_the_last_program (void)
{
  v2_begin ();

  NimfxServiceIC *ic    = get_ic ();
  NimfxServiceIC *other = g_object_new (nimfx_test_ic_get_type (), NULL);

  nimfx_service_ic_focus_in (other);
  nimfx_service_ic_focus_in (ic);
  assert_composes ();

  guint changes = session.tray_changes;
  nimfx_service_ic_set_password_mode (other, TRUE);
  g_assert_true (get_engine ()->composing);
  g_assert_cmpuint (session.tray_changes, ==, changes);
  nimfx_service_ic_focus_out (other);
  g_assert_cmpuint (session.tray_changes, ==, changes);

  nimfx_service_ic_focus_in (other);
  g_assert_cmpstr (session.tray_icon, ==, "nimfx-system-keyboard");
  nimfx_service_ic_focus_in (ic);
  g_assert_cmpstr (session.tray_icon, ==, "test-icon");
  g_object_unref (other);
}

/* The popup has two of three rows and a line for the pages, on a monitor with
 * twice as many pixels. */
static void
check_popup (const gchar *role)
{
  g_autofree gchar *shown = g_strconcat (role, "popup 400x248 scale 2", NULL);

  /* With the text cursor of the first row, it is the compositor that places it. */
  on_compositor (press_f8);
  on_compositor (release_f8);
  g_assert_true (wait_logged ("popup 400x248 scale 2", 1));
  pump (50);
  g_autofree gchar *log = steal_log ();
  g_assert_nonnull (strstr (log, shown));

  /* The mouse wheel shows the other page, and only that one. */
  on_compositor (point_at_second_row);
  g_assert_true (wait_logged ("pointer image", 1));
  clear_log ();
  on_compositor (scroll_down);
  assert_log ("popup 400x248 scale 2");
  g_assert_cmpstr (nimfx_candidates_get_text (nimfx_service_ic_get_candidates (get_ic ()), 0),
                   ==, "다라");
  on_compositor (scroll_down);
  assert_log ("");

  /* A click selects a candidate. */
  on_compositor (click);
  g_assert_true (wait_logged ("popup gone", 1));
  pump (50);
  g_autofree gchar *click_log = steal_log ();
  g_assert_nonnull (strstr (click_log, "text 마바"));

  /* It opens again, and goes away with the list. */
  on_compositor (press_f8);
  on_compositor (release_f8);
  g_assert_true (wait_logged ("popup 400x248 scale 2", 1));
  on_compositor (press_enter);
  on_compositor (release_enter);
  g_assert_true (wait_logged ("popup gone", 1));
}

static void
test_v2_popup (void)
{
  v2_begin ();
  check_popup ("");

  /* It must not stay behind for the next text input. */
  on_compositor (press_f8);
  g_assert_true (wait_logged ("popup 400x248 scale 2", 2));
  on_compositor (deactivate);
  g_assert_true (wait_logged ("popup gone", 2));
  v2_reactivate ();
}

static void
test_v2_click_before_redraw (void)
{
  v2_begin ();
  on_compositor (press_f8);
  on_compositor (release_f8);
  g_assert_true (wait_logged ("popup 400x248 scale 2", 1));
  clear_log ();

  /* Both events arrive before the main loop draws the second page. */
  on_compositor (scroll_then_click);
  g_assert_true (wait_logged ("popup 400x248 scale 2", 1));
  g_assert_cmpuint (count_committed (), ==, 0);
  on_compositor (click);
  g_assert_true (wait_logged ("text 다라", 1));
  g_assert_true (wait_logged ("popup gone", 1));
  g_assert_cmpuint (count_logged ("text 다라"), ==, 1);
}

/* The user sets another scale, or takes the best monitor away. */
static void
test_v2_popup_scale (void)
{
  v2_begin ();

  on_compositor (press_f8);
  on_compositor (release_f8);
  g_assert_true (wait_logged ("popup 400x248 scale 2", 1));
  on_compositor (point_at_second_row);
  on_compositor (low_scale);
  g_assert_true (wait_logged ("pointer image", 1));
  clear_log ();
  on_compositor (scroll_down);
  assert_log ("popup 200x124 scale 1");

  on_compositor (high_scale);
  on_compositor (press_enter);
  on_compositor (release_enter);
  g_assert_true (wait_logged ("popup gone", 1));
}

static void
test_v2_popup_oversized_page (void)
{
  v2_begin ();

  NimfxCandidates *candidates = nimfx_service_ic_get_candidates (get_ic ());

  nimfx_candidates_append (candidates, "가", NULL);
  /* Overflow the logical height, scaled height and shared memory size in turn. */
  const guint sizes[] = { (1u << 27) + 3, 1u << 25, 1u << 15 };
  for (guint i = 0; i < G_N_ELEMENTS (sizes); i++)
  {
    nimfx_candidates_set_page (candidates, 1, 2, sizes[i]);
    g_assert_true (wait_logged ("popup gone", 1));
    assert_log ("popup gone");
  }

  nimfx_candidates_set_page (candidates, 1, 2, 3);
  g_assert_true (wait_logged ("popup 400x248 scale 2", 1));
  nimfx_candidates_clear (candidates);
  g_assert_true (wait_logged ("popup gone", 1));
}

/* Without an answer, the popup of the server shows the list. */
static void
test_v2_ignored_popup (void)
{
  NimfxTestPopup *popup = g_object_new (nimfx_test_popup_get_type (), NULL);

  v2_begin ();
  session.server->priv->popup = NIMFX_POPUP (popup);
  on_compositor (ignore_popup);

  /* A new connection tries it again. */
  for (guint i = 1; i <= 2; i++)
  {
    v2_restart ();
    g_test_expect_message ("nimfx", G_LOG_LEVEL_MESSAGE, "*does not show*");
    on_compositor (press_f8);
    on_compositor (release_f8);
    g_assert_true (wait_logged ("popup 400x248 scale 2", 1));
    g_assert_cmpstr (popup->log->str, ==, "");
    g_assert_true (wait_logged ("popup gone", 1));
    pump (50);
    g_test_assert_expected_messages ();
    g_assert_cmpstr (popup->log->str, ==, "show(,2) ");

    on_compositor (press_enter);
    on_compositor (release_enter);
    clear_log ();
    g_assert_cmpstr (popup->log->str, ==, "show(,2) hide ");

    /* The next list opens there at once. */
    on_compositor (press_f8);
    on_compositor (release_f8);
    assert_log ("key 66 up");
    g_assert_cmpstr (popup->log->str, ==, "show(,2) hide show(,2) ");
    on_compositor (press_enter);
    on_compositor (release_enter);
    clear_log ();
    g_string_truncate (popup->log, 0);
  }

  /* A popup that is open for a short time only says nothing about the next one. */
  v2_restart ();
  on_compositor (press_f8);
  on_compositor (release_f8);
  g_assert_true (wait_logged ("popup 400x248 scale 2", 1));
  on_compositor (press_enter);
  on_compositor (release_enter);
  g_assert_true (wait_logged ("popup gone", 1));
  on_compositor (show_popup);
  pump (1500);
  clear_log ();
  on_compositor (press_f8);
  on_compositor (release_f8);
  g_assert_true (wait_logged ("popup 400x248 scale 2", 1));
  pump (1500);
  g_assert_cmpuint (count_logged ("popup gone"), ==, 0);
  g_assert_cmpstr (popup->log->str, ==, "");

  begin ();
  session.server->priv->popup = NULL;
  g_assert_finalize_object (popup);
}

/* When the server ends, the program keeps the text that is being composed and sees
 * the release of every key that it saw pressed. */
static void
test_v2_stop (void)
{
  v2_begin ();

  on_compositor (press_enter);
  on_compositor (press_z);
  g_assert_true (wait_logged ("preedit ㅋ", 1));
  clear_log ();
  nimfx_service_ic_reset (get_ic ());
  nimfx_service_stop (session.service);
  assert_log ("text ㅋ, commit, key 28 up, ungrab");

  v2_start ();
}

static void
read_nothing (G_GNUC_UNUSED MockCompositor *comp)
{
  g_usleep (100 * G_TIME_SPAN_MILLISECOND);
}

/* The last requests have to wait until the compositor makes room for them. */
static void
test_v2_stop_when_socket_is_full (void)
{
  gint size = 0; /* The system uses its lowest limit. */

  v2_begin ();

  struct wl_display *display = NIMFX_WAYLAND (session.service)->display;

  on_compositor (press_z);
  g_assert_true (wait_logged ("preedit ㅋ", 1));
  clear_log ();
  g_assert_cmpint (setsockopt (wl_display_get_fd (display), SOL_SOCKET, SO_SNDBUF,
                               &size, sizeof size), ==, 0);
  on_compositor (read_nothing);
  while (wl_display_flush (display) >= 0)
    wl_callback_destroy (wl_display_sync (display));
  g_assert_cmpint (errno, ==, EAGAIN);

  nimfx_service_ic_reset (get_ic ());
  nimfx_service_stop (session.service);
  assert_log ("text ㅋ, commit, ungrab");

  v2_start ();
}

/* Restarts the service against a compositor that has only input-method-v1.
 * The v2 tests cannot run after this. */
static void
v1_begin (void)
{
  session_start ();

  if (g_atomic_int_get (&session.comp.got_keyboard) == 0)
  {
    nimfx_service_stop (session.service);
    on_compositor (switch_to_v1);
    pump (50);
    g_assert_true (nimfx_service_start (session.service));
    for (gint i = 0; i < 400 && g_atomic_int_get (&session.comp.got_keyboard) == 0; i++)
      pump (5);
  }
  g_assert_cmpint (g_atomic_int_get (&session.comp.got_keyboard), >=, 1);

  pump (50);
  begin ();
}

static void
v1_reactivate (void)
{
  gint grabs = g_atomic_int_get (&session.comp.got_keyboard);

  on_compositor (activate_v1);
  for (gint i = 0; i < 400 && g_atomic_int_get (&session.comp.got_keyboard) == grabs; i++)
    pump (5);
  g_assert_cmpint (g_atomic_int_get (&session.comp.got_keyboard), >, grabs);
  pump (50);
}

static void
test_v1_text_and_preedit (void)
{
  v1_begin ();

  on_compositor (press_z);
  on_compositor (release_z);
  assert_log ("preedit ㅋ, key 44 up");
  on_compositor (press_z);
  on_compositor (release_z);
  assert_log ("text ㅋ, preedit ㅋ, key 44 up");
  on_compositor (press_backspace);
  on_compositor (release_backspace);
  assert_log ("preedit , key 14 up");
}

static void
test_v1_replaces_text (void)
{
  v1_begin ();
  check_replacing_text ("delete -3 3, text 漢");
}

/* The client has replaced the preedit itself, so the text must not come twice. A
 * preedit that the client got after its reset must not stay. What an earlier key has
 * entered does stay. */
static void
test_v1_reset (void)
{
  v1_begin ();

  on_compositor (press_z);
  on_compositor (release_z);
  clear_log ();
  on_compositor (send_reset_v1);
  assert_log ("preedit ");
  g_assert_false (get_engine ()->composing);
  on_compositor (send_reset_v1);
  assert_log ("");

  /* The keys arrive together with the reset. */
  on_compositor (type_z_and_reset);
  assert_log ("preedit ㅋ, key 44 up, preedit ");
  g_assert_false (get_engine ()->composing);
  on_compositor (press_z);
  on_compositor (release_z);
  clear_log ();
  on_compositor (press_z_and_reset);
  assert_log ("text ㅋ, preedit ㅋ, preedit ");
}

/* The next text input can come before the last one goes. */
static void
test_v1_deactivate_keeps_text (void)
{
  v1_begin ();

  on_compositor (press_z);
  on_compositor (release_z);
  clear_log ();
  on_compositor (deactivate_v1);
  assert_log ("text ㅋ");
  v1_reactivate ();

  on_compositor (press_z);
  on_compositor (release_z);
  clear_log ();
  v1_reactivate ();
  assert_log ("text ㅋ");
}

static void
test_v1_slow_engine (void)
{
  v1_begin ();
  check_slow_engine ("");
}

static void
test_v1_queued_hotkey (void)
{
  v1_begin ();

  NimfxLanguage *language = add_language ();

  nimfx_service_ic_change_engine (get_ic (), "test-language", NULL);
  on_compositor (no_modifiers);
  clear_log ();
  get_engine ()->is_slow = TRUE;
  guint changes = session.tray_changes;

  /* The compositor repeats Space before the engine answers Shift. */
  on_compositor (press_shift);
  on_compositor (press_space);
  on_compositor (repeat_space);
  on_compositor (release_space);
  on_compositor (release_shift);

  /* The next press of Space types spaces again. */
  on_compositor (press_space);
  on_compositor (repeat_space);
  on_compositor (release_space);
  assert_log ("");

  answer ();
  assert_language (NIMFX_SYSTEM_KEYBOARD_ID);
  g_assert_cmpuint (session.tray_changes, ==, changes + 1);
  assert_log ("key 42 down, modifiers 1, key 42 up, modifiers 0, "
              "key 57 down, key 57 repeat, key 57 up");

  remove_language (language);
}

/* KWin sends repeat_info since 6.7 and the repeats themselves since 6.6. */
static void
test_v1_compositor_repeats (void)
{
  v1_begin ();

  on_compositor (press_z);
  on_compositor (repeat_z);
  on_compositor (repeat_z);
  on_compositor (release_z);
  g_assert_true (wait_logged ("key 44 up", 1));
  g_assert_cmpuint (count_committed (), ==, 2);

  /* No second repeat of ours, although KWin 6.6 does not announce a rate. */
  on_compositor (fast_repeat);
  on_compositor (press_z);
  on_compositor (repeat_z);
  on_compositor (repeat_z);
  pump (250);
  g_assert_cmpuint (count_committed (), ==, 5);
  on_compositor (release_z);
  pump (30);
  g_assert_cmpuint (count_logged ("key 44 down"), ==, 0);
  g_assert_cmpuint (count_logged ("key 44 repeat"), ==, 0);
  g_free (steal_log ());

  /* The client never saw Backspace pressed, so its first repeat is a press. */
  on_compositor (press_backspace);
  on_compositor (repeat_backspace);
  on_compositor (repeat_backspace);
  on_compositor (release_backspace);
  g_assert_true (wait_logged ("key 14 up", 1));
  g_autofree gchar *log = steal_log ();
  g_assert_true (g_str_has_suffix (log, "key 14 down, key 14 repeat, key 14 up"));

  on_compositor (press_enter);
  on_compositor (repeat_enter);
  on_compositor (release_enter);
  g_assert_true (wait_logged ("key 28 up", 1));
  assert_log ("key 28 down, key 28 repeat, key 28 up");

  /* A hotkey that is held down switches the language only once. */
  NimfxLanguage *language = add_language ();
  on_compositor (press_hangul);
  on_compositor (repeat_hangul);
  assert_language ("test-language");
  on_compositor (repeat_hangul);
  assert_language ("test-language");
  on_compositor (release_hangul);

  /* Releasing Shift first must not let the held Space type a space. */
  on_compositor (press_shift);
  on_compositor (press_space);
  on_compositor (release_shift);
  on_compositor (repeat_space);
  assert_language (NIMFX_SYSTEM_KEYBOARD_ID);
  assert_log ("key 42 down, modifiers 1, key 42 up, modifiers 0");
  on_compositor (release_space);
  pump (30);
  remove_language (language);
}

/* KWin leaves the repeat to the input method for clients that repeat keys. */
static void
test_v1_own_repeats (void)
{
  v1_begin ();

  on_compositor (fast_repeat);
  on_compositor (press_z);
  g_assert_true (wait_logged ("text ㅋ", 4));
  on_compositor (release_z);
  pump (150);

  guint count = count_logged ("text ㅋ");
  pump (200);
  g_assert_cmpuint (count_logged ("text ㅋ"), ==, count);
}

static void
test_v1_password_fields (void)
{
  v1_begin ();

  check_password_fields ();

  on_compositor (purpose_9);
  assert_composes ();
}

static void
test_v1_popup (void)
{
  v1_begin ();
  check_popup ("overlay, ");
}

static void
end_connection (MockCompositor *comp)
{
  wl_client_destroy (wl_resource_get_client (comp->im_resource));
}

/* The server goes on for the programs that use an input module. */
static void
test_v1_compositor_ends (void)
{
  v1_begin ();
  on_compositor (press_z);
  on_compositor (release_z);
  clear_log ();

  g_test_expect_message ("nimfx", G_LOG_LEVEL_MESSAGE, "*compositor has ended*");
  on_compositor (end_connection);
  for (guint i = 0; i < 400 && nimfx_service_is_active (session.service); i++)
    pump (5);
  g_test_assert_expected_messages ();
  g_assert_false (nimfx_service_is_active (session.service));
  g_assert_cmpuint (session.server->priv->ics->len, ==, 0);
}

static guint
count_open_files (void)
{
  g_autoptr(GDir) dir   = g_dir_open ("/proc/self/fd", 0, NULL);
  guint           count = 0;

  while (g_dir_read_name (dir))
    count++;

  return count;
}

static void
remove_protocol (MockCompositor *comp)
{
  wl_global_destroy (comp->im_global);
}

/* GNOME has no protocol for input methods. This must be the last test. */
static void
test_none_start_fails (void)
{
  session_start ();
  nimfx_service_stop (session.service);
  on_compositor (remove_protocol);
  pump (50);

  guint before = count_open_files ();

  for (guint i = 0; i < 20; i++)
  {
    g_test_expect_message ("nimfx", G_LOG_LEVEL_MESSAGE, "*offers no input method protocol*");
    g_assert_false (nimfx_service_start (session.service));
    g_test_assert_expected_messages ();
    g_assert_false (nimfx_service_is_active (session.service));
  }

  /* The compositor closes its side of the connections a little later. */
  for (guint i = 0; i < 400 && count_open_files () > before; i++)
    pump (5);
  g_assert_cmpuint (count_open_files (), ==, before);
}

static void
send_repeated_utf8 (GString *buf, const gchar *ch, guint target_bytes)
{
  g_string_set_size (buf, 0);
  gsize ch_len = strlen (ch);
  while (buf->len + ch_len <= target_bytes)
    g_string_append_len (buf, ch, (gssize) ch_len);
}

static GPtrArray *
steal_entries (void)
{
  GPtrArray *out = g_ptr_array_new_with_free_func (g_free);
  g_mutex_lock (&session.comp.lock);
  for (guint i = 0; i < session.comp.log->len; i++)
    g_ptr_array_add (out, g_strdup (g_ptr_array_index (session.comp.log, i)));
  g_ptr_array_set_size (session.comp.log, 0);
  g_mutex_unlock (&session.comp.lock);
  return out;
}

static void
assert_chunked_commits (const gchar *ch, guint total_bytes,
                        guint first_len, guint second_len, gboolean v2)
{
  g_autoptr(GString) text = g_string_new (NULL);
  send_repeated_utf8 (text, ch, total_bytes);
  g_assert_cmpuint (text->len, ==, total_bytes);

  clear_log ();
  nimfx_engine_commit (NIMFX_ENGINE (get_engine ()), text->str);
  pump (80);
  g_autoptr(GPtrArray) entries = steal_entries ();

  GPtrArray *chunks = g_ptr_array_new ();
  guint commits = 0;
  for (guint i = 0; i < entries->len; i++)
  {
    const gchar *e = g_ptr_array_index (entries, i);
    if (g_str_has_prefix (e, "text "))
      g_ptr_array_add (chunks, (gpointer) (e + 5));
    else if (g_str_equal (e, "commit"))
      commits++;
  }

  guint expected_chunks = second_len > 0 ? 2 : 1;
  g_assert_cmpuint (chunks->len, ==, expected_chunks);
  g_assert_cmpuint (strlen (g_ptr_array_index (chunks, 0)), ==, first_len);
  g_assert_true (g_utf8_validate (g_ptr_array_index (chunks, 0), -1, NULL));
  if (second_len > 0)
  {
    g_assert_cmpuint (strlen (g_ptr_array_index (chunks, 1)), ==, second_len);
    g_assert_true (g_utf8_validate (g_ptr_array_index (chunks, 1), -1, NULL));
  }
  if (v2)
    g_assert_cmpuint (commits, ==, expected_chunks);
  g_ptr_array_unref (chunks);
}

static void
test_v2_long_commit_splits_utf8 (void)
{
  v2_begin ();
  /* 4002B emoji (1000 * 4 + 2? use 1000 emoji + "ab" = 4002 -> 3996 + 6 or 999*4+2=3998+4). */
  g_autoptr(GString) emoji = g_string_new ("aa");
  while (emoji->len < 4002)
    g_string_append (emoji, "😀");
  g_assert_cmpuint (emoji->len, ==, 4002);
  clear_log ();
  nimfx_engine_commit (NIMFX_ENGINE (get_engine ()), emoji->str);
  pump (80);
  g_autoptr(GPtrArray) entries = steal_entries ();
  GPtrArray *chunks = g_ptr_array_new ();
  guint commits = 0;
  for (guint i = 0; i < entries->len; i++)
  {
    const gchar *e = g_ptr_array_index (entries, i);
    if (g_str_has_prefix (e, "text "))
      g_ptr_array_add (chunks, (gpointer) (e + 5));
    else if (g_str_equal (e, "commit"))
      commits++;
  }
  g_assert_cmpuint (chunks->len, ==, 2);
  g_assert_cmpuint (strlen (g_ptr_array_index (chunks, 0)), ==, 3998);
  g_assert_cmpuint (strlen (g_ptr_array_index (chunks, 1)), ==, 4);
  g_assert_true (g_utf8_validate (g_ptr_array_index (chunks, 0), -1, NULL));
  g_assert_true (g_utf8_validate (g_ptr_array_index (chunks, 1), -1, NULL));
  g_assert_cmpuint (commits, ==, 2);
  g_ptr_array_unref (chunks);

  /* 4501B Hangul ("a" + 1500 * "한" -> 3997 + 504). */
  g_autoptr(GString) hangul = g_string_new ("a");
  while (hangul->len < 4501)
    g_string_append (hangul, "한");
  g_assert_cmpuint (hangul->len, ==, 4501);
  clear_log ();
  nimfx_engine_commit (NIMFX_ENGINE (get_engine ()), hangul->str);
  pump (80);
  g_clear_pointer (&entries, g_ptr_array_unref);
  entries = steal_entries ();
  chunks = g_ptr_array_new ();
  for (guint i = 0; i < entries->len; i++)
  {
    const gchar *e = g_ptr_array_index (entries, i);
    if (g_str_has_prefix (e, "text "))
      g_ptr_array_add (chunks, (gpointer) (e + 5));
  }
  g_assert_cmpuint (chunks->len, ==, 2);
  g_assert_cmpuint (strlen (g_ptr_array_index (chunks, 0)), ==, 3997);
  g_assert_cmpuint (strlen (g_ptr_array_index (chunks, 1)), ==, 504);
  g_ptr_array_unref (chunks);

  /* Exact 3999B ASCII fits in a single chunk. */
  assert_chunked_commits ("a", 3999, 3999, 0, TRUE);
}

static void
test_v2_long_preedit_truncates_utf8 (void)
{
  v2_begin ();
  g_autoptr(GString) emoji = g_string_new ("aa");
  while (emoji->len < 4002)
    g_string_append (emoji, "😀");
  NimfxPreeditAttr attr = { .type = NIMFX_PREEDIT_ATTR_HIGHLIGHT, .start_index = 0, .end_index = 2000 };
  NimfxPreeditAttr *attrs[] = { &attr, NULL };

  clear_log ();
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*exceeded 3999 bytes*");
  nimfx_engine_set_preedit (NIMFX_ENGINE (get_engine ()), emoji->str, attrs, 2000);
  pump (80);
  g_test_assert_expected_messages ();

  g_autoptr(GPtrArray) entries = steal_entries ();
  gboolean saw_preedit = FALSE;
  for (guint i = 0; i < entries->len; i++)
  {
    const gchar *e = g_ptr_array_index (entries, i);
    if (g_str_has_prefix (e, "preedit "))
    {
      saw_preedit = TRUE;
      g_assert_cmpuint (strlen (e + 8), ==, 3998);
      g_assert_true (g_utf8_validate (e + 8, -1, NULL));
    }
  }
  g_assert_true (saw_preedit);
  nimfx_engine_set_preedit (NIMFX_ENGINE (get_engine ()), "", NULL, 0);
  clear_log ();
}

static void
test_v2_deactivate_resets_vk_modifiers (void)
{
  v2_begin ();
  on_compositor (press_shift);
  g_assert_true (wait_logged ("modifiers 1", 1));

  g_mutex_lock (&session.comp.lock);
  gint before = session.comp.vk_mod_calls;
  g_mutex_unlock (&session.comp.lock);

  on_compositor (deactivate);
  g_assert_true (wait_logged ("ungrab", 1));
  pump (30);

  g_mutex_lock (&session.comp.lock);
  g_assert_cmpint (session.comp.vk_mod_calls, >, before);
  g_assert_cmpuint (session.comp.vk_mod_depressed, ==, 0);
  g_assert_cmpuint (session.comp.vk_mod_latched, ==, 0);
  g_mutex_unlock (&session.comp.lock);

  v2_reactivate ();
  on_compositor (release_shift);
  clear_log ();
}

static void
send_sealed_keymap_now (MockCompositor *comp)
{
  struct xkb_context *ctx = xkb_context_new (XKB_CONTEXT_NO_FLAGS);
  struct xkb_keymap  *keymap = xkb_keymap_new_from_names (ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);
  char *str = xkb_keymap_get_as_string (keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
  size_t len = strlen (str) + 1;
  int memfd = memfd_create ("nimfx-sealed-keymap", MFD_CLOEXEC | MFD_ALLOW_SEALING);
  g_assert_cmpint (memfd, >=, 0);
  g_assert_cmpint (write (memfd, str, len), ==, (gssize) len);
  g_assert_cmpint (fcntl (memfd, F_ADD_SEALS,
                          F_SEAL_WRITE | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL), ==, 0);
  g_autofree gchar *proc_path = g_strdup_printf ("/proc/self/fd/%d", memfd);
  int ro_fd = open (proc_path, O_RDONLY | O_CLOEXEC);
  g_assert_cmpint (ro_fd, >=, 0);
  zwp_input_method_keyboard_grab_v2_send_keymap (comp->grab_resource,
                                                 WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,
                                                 ro_fd, (uint32_t) len);
  close (ro_fd);
  close (memfd);
  free (str);
  xkb_keymap_unref (keymap);
  xkb_context_unref (ctx);
}

static void
test_v2_sealed_readonly_keymap (void)
{
  v2_begin ();
  gint before = g_atomic_int_get (&session.comp.got_vk_keymap);
  on_compositor (send_sealed_keymap_now);
  for (gint i = 0; i < 400 && g_atomic_int_get (&session.comp.got_vk_keymap) == before; i++)
    pump (5);
  g_assert_cmpint (g_atomic_int_get (&session.comp.got_vk_keymap), >, before);
}

static void
press_z_and_deactivate_v2 (MockCompositor *comp)
{
  press_z (comp);
  deactivate (comp);
}

static void
test_v2_deactivate_drops_unflushed_pending_text (void)
{
  v2_begin ();
  on_compositor (press_enter);
  g_assert_true (wait_logged ("key 28 down", 1));
  on_compositor (press_z);
  on_compositor (release_z);
  g_assert_true (wait_logged ("preedit ㅋ", 1));
  clear_log ();

  /* Single compositor batch: commit queued text then deactivate before prepare(). */
  on_compositor (press_z_and_deactivate_v2);
  g_assert_true (wait_logged ("ungrab", 1));
  pump (50);
  g_assert_cmpuint (count_logged ("text ㅋ"), ==, 0);
  v2_reactivate ();
}

static void
test_v2_reactivate_while_active_and_serial (void)
{
  v2_begin ();
  on_compositor (press_z);
  on_compositor (release_z);
  g_assert_true (wait_logged ("preedit ㅋ", 1));
  clear_log ();

  uint32_t s1 = NIMFX_WAYLAND (session.service)->serial;
  on_compositor (activate);
  pump (80);
  uint32_t s2 = NIMFX_WAYLAND (session.service)->serial;
  g_assert_cmpuint (s2, ==, s1 + 1);
  g_assert_true (wait_logged ("ungrab", 1));
  clear_log ();
}

static void
change_text_without_surrounding (MockCompositor *comp)
{
  zwp_input_method_v2_send_text_change_cause (comp->im_resource, 1 /* other */);
  zwp_input_method_v2_send_done (comp->im_resource);
}

static void
test_v2_external_change_without_surrounding_clears_stale (void)
{
  v2_begin ();
  on_compositor (tell_text);
  pump (40);
  g_assert_nonnull (NIMFX_WAYLAND (session.service)->wic->surrounding_text);

  on_compositor (change_text_without_surrounding);
  pump (40);
  g_assert_null (NIMFX_WAYLAND (session.service)->wic->surrounding_text);
}

static void
test_v1_long_commit_splits_utf8 (void)
{
  v1_begin ();
  g_autoptr(GString) emoji = g_string_new ("aa");
  while (emoji->len < 4002)
    g_string_append (emoji, "😀");
  clear_log ();
  nimfx_engine_commit (NIMFX_ENGINE (get_engine ()), emoji->str);
  pump (80);
  g_autoptr(GPtrArray) entries = steal_entries ();
  GPtrArray *chunks = g_ptr_array_new ();
  for (guint i = 0; i < entries->len; i++)
  {
    const gchar *e = g_ptr_array_index (entries, i);
    if (g_str_has_prefix (e, "text "))
      g_ptr_array_add (chunks, (gpointer) (e + 5));
  }
  g_assert_cmpuint (chunks->len, ==, 2);
  g_assert_cmpuint (strlen (g_ptr_array_index (chunks, 0)), ==, 3998);
  g_assert_cmpuint (strlen (g_ptr_array_index (chunks, 1)), ==, 4);
  g_ptr_array_unref (chunks);

  /* Delete-only commit on v1 sends delete plus empty commit_string. */
  clear_log ();
  on_compositor (tell_text);
  pump (30);
  nimfx_engine_delete_surrounding (NIMFX_ENGINE (get_engine ()), -1, 1);
  pump (60);
  assert_log ("delete -3 3, text ");
}

static void
test_v1_long_preedit_truncates_utf8 (void)
{
  v1_begin ();
  g_autoptr(GString) emoji = g_string_new ("aa");
  while (emoji->len < 4002)
    g_string_append (emoji, "😀");
  NimfxPreeditAttr attr = { .type = NIMFX_PREEDIT_ATTR_HIGHLIGHT, .start_index = 0, .end_index = 2000 };
  NimfxPreeditAttr *attrs[] = { &attr, NULL };

  clear_log ();
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*exceeded 1999 bytes*");
  nimfx_engine_set_preedit (NIMFX_ENGINE (get_engine ()), emoji->str, attrs, 2000);
  pump (80);
  g_test_assert_expected_messages ();

  g_autoptr(GPtrArray) entries = steal_entries ();
  gboolean saw_preedit = FALSE;
  for (guint i = 0; i < entries->len; i++)
  {
    const gchar *e = g_ptr_array_index (entries, i);
    if (g_str_has_prefix (e, "preedit "))
    {
      saw_preedit = TRUE;
      g_assert_cmpuint (strlen (e + 8), ==, 1998);
      g_assert_true (g_utf8_validate (e + 8, -1, NULL));
    }
  }
  g_assert_true (saw_preedit);
  nimfx_engine_set_preedit (NIMFX_ENGINE (get_engine ()), "", NULL, 0);
  clear_log ();
}

static void
test_v1_deactivate_releases_keys (void)
{
  v1_begin ();
  on_compositor (press_enter);
  g_assert_true (wait_logged ("key 28 down", 1));
  on_compositor (deactivate_v1);
  g_assert_true (wait_logged ("key 28 up", 1));
  v1_reactivate ();
}

static gboolean
unexpected_dispatch (G_GNUC_UNUSED gpointer data)
{
  g_assert_not_reached ();
}

static void
test_wayland_socket_no_registry (gconstpointer data)
{
  if (g_test_subprocess ())
  {
    gboolean disconnected = GPOINTER_TO_INT (data);
    int      fds[2];

    g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM, 0, fds), ==, 0);
    if (disconnected)
      close (fds[1]);

    g_autofree gchar *fd_str = g_strdup_printf ("%d", fds[0]);
    g_setenv ("XDG_SESSION_TYPE", "wayland", TRUE);
    g_setenv ("NIMFX_WAYLAND_SOCKET", fd_str, TRUE);

    NimfxService *service = g_object_new (nimfx_test_register_engine (module_register_type,
                                                                      module_get_type), NULL);

    guint idle = g_idle_add (unexpected_dispatch, NULL);

    g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*Wayland registry*");
    g_assert_false (nimfx_service_start (service));
    g_test_assert_expected_messages ();
    g_assert_false (nimfx_service_is_active (service));
    g_assert_null (NIMFX_WAYLAND (service)->display);
    g_assert_null (NIMFX_WAYLAND (service)->event_source);
    g_assert_true (g_source_remove (idle));
    g_object_unref (service);
    if (!disconnected)
      close (fds[1]);
    return;
  }

  g_test_trap_subprocess (NULL, 5 * G_TIME_SPAN_SECOND, 0);
  g_test_trap_assert_passed ();
}

static gpointer
serve_single_fd (gpointer data)
{
  MockCompositor *comp = data;
  struct wl_event_loop *loop = wl_display_get_event_loop (comp->display);

  /* The compositor may still be starting when it passes the socket. */
  g_usleep (100 * G_TIME_SPAN_MILLISECOND);
  while (!g_atomic_int_get (&comp->stop))
  {
    wl_display_flush_clients (comp->display);
    wl_event_loop_dispatch (loop, 5);
  }
  return NULL;
}

static void
test_wayland_socket_fd_consumed_once (void)
{
  if (g_test_subprocess ())
  {
    g_autofree gchar *empty_rt = g_dir_make_tmp ("nimfx-wl-empty-XXXXXX", NULL);
    g_setenv ("XDG_RUNTIME_DIR", empty_rt, TRUE);
    g_setenv ("XDG_SESSION_TYPE", "wayland", TRUE);
    g_unsetenv ("WAYLAND_DISPLAY");

    MockCompositor comp = { 0 };
    comp.display = wl_display_create ();
    comp.log = g_ptr_array_new_with_free_func (g_free);
    g_mutex_init (&comp.lock);
    wl_display_init_shm (comp.display);
    wl_global_create (comp.display, &wl_compositor_interface, 4, &comp, bind_compositor);
    wl_global_create (comp.display, &wl_seat_interface, 5, &comp, bind_seat);
    wl_global_create (comp.display, &zwp_input_method_manager_v2_interface, 1, &comp, bind_im_manager_v2);
    wl_global_create (comp.display, &zwp_virtual_keyboard_manager_v1_interface, 1, &comp, bind_vk_manager_v1);

    int fds[2];
    g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM, 0, fds), ==, 0);
    g_assert_nonnull (wl_client_create (comp.display, fds[1]));
    g_autofree gchar *fd_str = g_strdup_printf ("%d", fds[0]);
    g_setenv ("NIMFX_WAYLAND_SOCKET", fd_str, TRUE);

    GThread *thread = g_thread_new ("single-fd-comp", serve_single_fd, &comp);

    NimfxService *svc = g_object_new (nimfx_test_register_engine (module_register_type,
                                                                  module_get_type), NULL);
    g_assert_true (nimfx_service_start (svc));
    nimfx_service_stop (svc);

    /* Second start must NOT reuse the already-consumed NIMFX_WAYLAND_SOCKET. */
    g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*wl_display_connect() failed*");
    g_assert_false (nimfx_service_start (svc));
    g_test_assert_expected_messages ();

    g_object_unref (svc);
    g_atomic_int_set (&comp.stop, 1);
    g_thread_join (thread);
    wl_display_destroy_clients (comp.display);
    wl_display_destroy (comp.display);
    g_ptr_array_unref (comp.log);
    g_mutex_clear (&comp.lock);
    g_rmdir (empty_rt);
    return;
  }

  g_test_trap_subprocess (NULL, 5 * G_TIME_SPAN_SECOND, 0);
  g_test_trap_assert_passed ();
}
#endif

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/wayland/ic/byte_offset_uint", test_byte_offset_uint);
  g_test_add_func ("/wayland/ic/byte_offset_int", test_byte_offset_int);
  g_test_add_func ("/wayland/ic/surrounding_and_delete", test_v2_surrounding_and_delete);
  g_test_add_func ("/wayland/ic/xkb_locked_modifiers", test_xkb_locked_modifiers);
  g_test_add_func ("/wayland/ic/xkb_virtual_modifiers", test_xkb_virtual_modifiers);
#ifdef HAVE_WAYLAND_SERVER_TESTS
  g_test_add_func ("/wayland/v2/compositor_handshake", test_v2_compositor_handshake);
  g_test_add_func ("/wayland/v2/text_and_preedit", test_v2_text_and_preedit);
  g_test_add_func ("/wayland/v2/long_commit_splits_utf8", test_v2_long_commit_splits_utf8);
  g_test_add_func ("/wayland/v2/long_preedit_truncates_utf8", test_v2_long_preedit_truncates_utf8);
  g_test_add_func ("/wayland/v2/replaces_text", test_v2_replaces_text);
  g_test_add_func ("/wayland/v2/deactivate_releases_keys", test_v2_deactivate_releases_keys);
  g_test_add_func ("/wayland/v2/deactivate_resets_vk_modifiers", test_v2_deactivate_resets_vk_modifiers);
  g_test_add_func ("/wayland/v2/sealed_readonly_keymap", test_v2_sealed_readonly_keymap);
  g_test_add_func ("/wayland/v2/deactivate_drops_text", test_v2_deactivate_drops_text);
  g_test_add_func ("/wayland/v2/deactivate_drops_unflushed_pending_text",
                   test_v2_deactivate_drops_unflushed_pending_text);
  g_test_add_func ("/wayland/v2/reactivate_while_active_and_serial",
                   test_v2_reactivate_while_active_and_serial);
  g_test_add_func ("/wayland/v2/consumed_release_reaches_client", test_v2_consumed_release_reaches_client);
  g_test_add_func ("/wayland/v2/external_change_keeps_text", test_v2_external_change_keeps_text);
  g_test_add_func ("/wayland/v2/external_change_without_surrounding_clears_stale",
                   test_v2_external_change_without_surrounding_clears_stale);
  g_test_add_func ("/wayland/v2/slow_engine", test_v2_slow_engine);
  g_test_add_func ("/wayland/v2/deactivate_while_waiting", test_v2_deactivate_while_waiting);
  g_test_add_func ("/wayland/v2/repeat_consumed_key", test_v2_repeat_consumed_key);
  g_test_add_func ("/wayland/v2/repeat_falls_through", test_v2_repeat_falls_through);
  g_test_add_func ("/wayland/v2/no_repeat_for_forwarded_key", test_v2_no_repeat_for_forwarded_key);
  g_test_add_func ("/wayland/v2/repeat_stops", test_v2_repeat_stops);
  g_test_add_func ("/wayland/v2/repeat_with_slow_engine", test_v2_repeat_with_slow_engine);
  g_test_add_func ("/wayland/v2/password_fields", test_v2_password_fields);
  g_test_add_func ("/wayland/v2/language_keys_in_password_fields",
                   test_v2_language_keys_in_password_fields);
  g_test_add_func ("/wayland/v2/held_hotkey", test_v2_held_hotkey);
  g_test_add_func ("/wayland/v2/shift_tap", test_v2_shift_tap);
  g_test_add_func ("/wayland/v2/password_mode_of_the_last_program",
                   test_v2_password_mode_of_the_last_program);
  g_test_add_func ("/wayland/v2/popup", test_v2_popup);
  g_test_add_func ("/wayland/v2/click_before_redraw", test_v2_click_before_redraw);
  g_test_add_func ("/wayland/v2/popup_scale", test_v2_popup_scale);
  g_test_add_func ("/wayland/v2/popup_oversized_page", test_v2_popup_oversized_page);
  g_test_add_func ("/wayland/v2/ignored_popup", test_v2_ignored_popup);
  g_test_add_func ("/wayland/v2/stop", test_v2_stop);
  g_test_add_func ("/wayland/v2/stop_when_socket_is_full", test_v2_stop_when_socket_is_full);
  g_test_add_func ("/wayland/v1/text_and_preedit", test_v1_text_and_preedit);
  g_test_add_func ("/wayland/v1/long_commit_splits_utf8", test_v1_long_commit_splits_utf8);
  g_test_add_func ("/wayland/v1/long_preedit_truncates_utf8", test_v1_long_preedit_truncates_utf8);
  g_test_add_func ("/wayland/v1/deactivate_releases_keys", test_v1_deactivate_releases_keys);
  g_test_add_func ("/wayland/v1/replaces_text", test_v1_replaces_text);
  g_test_add_func ("/wayland/v1/reset", test_v1_reset);
  g_test_add_func ("/wayland/v1/deactivate_keeps_text", test_v1_deactivate_keeps_text);
  g_test_add_func ("/wayland/v1/slow_engine", test_v1_slow_engine);
  g_test_add_func ("/wayland/v1/queued_hotkey", test_v1_queued_hotkey);
  g_test_add_func ("/wayland/v1/compositor_repeats", test_v1_compositor_repeats);
  g_test_add_func ("/wayland/v1/own_repeats", test_v1_own_repeats);
  g_test_add_func ("/wayland/v1/password_fields", test_v1_password_fields);
  g_test_add_func ("/wayland/v1/popup", test_v1_popup);
  g_test_add_func ("/wayland/v1/compositor_ends", test_v1_compositor_ends);
  g_test_add_func ("/wayland/none/start_fails", test_none_start_fails);
  g_test_add_data_func ("/wayland/socket/no_registry", GINT_TO_POINTER (FALSE),
                        test_wayland_socket_no_registry);
  g_test_add_data_func ("/wayland/socket/disconnect_during_start", GINT_TO_POINTER (TRUE),
                        test_wayland_socket_no_registry);
  g_test_add_func ("/wayland/socket/consumed_once", test_wayland_socket_fd_consumed_once);

  gint status = g_test_run ();
  session_stop ();
  return status;
#else
  return g_test_run ();
#endif
}

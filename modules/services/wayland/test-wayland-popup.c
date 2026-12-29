/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
/*
 * test-wayland-popup.c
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

#include <wayland-client.h>
#include "nimfx-candidates-private.h"

static uint32_t
test_wl_surface_get_version (G_GNUC_UNUSED struct wl_surface *surface)
{
  return 1;
}

static gint wl_surface_destroy_calls = 0;

static void
test_wl_surface_destroy (G_GNUC_UNUSED struct wl_surface *surface)
{
  wl_surface_destroy_calls++;
}

static gint wl_cursor_theme_load_calls = 0;

static struct wl_cursor_theme *
test_wl_cursor_theme_load (G_GNUC_UNUSED const char    *name,
                           G_GNUC_UNUSED int            size,
                           G_GNUC_UNUSED struct wl_shm *shm)
{
  wl_cursor_theme_load_calls++;
  return NULL;
}

#define wl_surface_get_version test_wl_surface_get_version
#define wl_surface_destroy test_wl_surface_destroy
#define wl_cursor_theme_load test_wl_cursor_theme_load
#include "nimfx-wayland-popup.c"
#undef wl_surface_get_version
#undef wl_surface_destroy
#undef wl_cursor_theme_load

static void
noop_changed (G_GNUC_UNUSED gpointer user_data)
{
}

static void
test_create_buffer_and_draw_failure_guards (void)
{
  g_autoptr(NimfxWaylandPopup) popup = nimfx_wayland_popup_new ();
  struct wl_buffer *buffer = NULL;

  /* Invalid dimensions or NULL shm must return NULL without creating memfd/mmap. */
  g_assert_null (create_buffer (popup, 0, 10, 40, &buffer));
  g_assert_null (create_buffer (popup, 10, 0, 40, &buffer));
  g_assert_null (create_buffer (popup, 10, 10, 0, &buffer));
  g_assert_null (create_buffer (popup, 10, 10, -4, &buffer));
  g_assert_null (create_buffer (popup, 10, 10, 40, &buffer));

  /* draw() with NULL shm tears down surface and clears draw_timer safely. */
  NimfxCandidates *candidates = nimfx_candidates_new (noop_changed, NULL);
  nimfx_candidates_append (candidates, "가", NULL);
  nimfx_candidates_set_page (candidates, 1, 1, 1);
  wl_surface_destroy_calls = 0;
  popup->surface = (struct wl_surface *) 0x1;
  popup->draw_timer = g_timeout_add (5000, on_draw_timeout, popup);
  draw (popup, candidates);
  g_assert_cmpuint (popup->draw_timer, ==, 0);
  g_assert_null (popup->surface);
  g_assert_cmpint (wl_surface_destroy_calls, ==, 1);
  nimfx_candidates_free (candidates);
}

static void
test_set_pointer_image_missing_theme (void)
{
  if (g_test_subprocess ())
  {
    g_autoptr(NimfxWaylandPopup) popup = nimfx_wayland_popup_new ();
    g_setenv ("XCURSOR_THEME", "nimfx-nonexistent-cursor-theme-xyz", TRUE);
    g_setenv ("XCURSOR_SIZE", "24", TRUE);
    set_pointer_image (popup, 1);
    g_assert_null (popup->pointer_theme);
    g_assert_null (popup->pointer_image);
    return;
  }

  g_test_trap_subprocess (NULL, 0, 0);
  g_test_trap_assert_passed ();
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/wayland/popup/create_buffer_and_draw_failure_guards",
                   test_create_buffer_and_draw_failure_guards);
  g_test_add_func ("/wayland/popup/set_pointer_image_missing_theme",
                   test_set_pointer_image_missing_theme);
  return g_test_run ();
}

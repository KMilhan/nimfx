/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-popup-position.c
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


#include "nimfx-popup-position.h"

static void
assert_position (NimfxRectangle cursor,
                 NimfxRectangle monitor,
                 gint           width,
                 gint           height,
                 gint           expected_x,
                 gint           expected_y)
{
  gint x, y;

  nimfx_popup_compute_position (&cursor, &monitor, width, height, &x, &y);
  g_assert_cmpint (x, ==, expected_x);
  g_assert_cmpint (y, ==, expected_y);
}

static void
test_one_monitor (void)
{
  const NimfxRectangle monitor = { 0, 0, 1920, 1080 };

  /* Below the left end of the cursor, however wide the cursor is */
  assert_position ((NimfxRectangle) { 100, 200, 40, 20 }, monitor, 300, 200, 100, 220);
  /* In the corner there is only room above. */
  assert_position ((NimfxRectangle) { 1800, 950, 10, 20 }, monitor, 300, 200, 1620, 750);
  /* The start of a popup that is too large must be visible. */
  assert_position ((NimfxRectangle) { 100, 150, 10, 20 }, (NimfxRectangle) { 0, 0, 200, 150 },
                   300, 250, 0, 0);
}

static void
test_other_monitors (void)
{
  const NimfxRectangle left  = { -1920, -1080, 1920, 1080 };
  const NimfxRectangle right = {  1920,     0, 1920, 1080 };

  assert_position ((NimfxRectangle) { -100, -100, 10, 20 }, left, 300, 200, -300, -300);
  assert_position ((NimfxRectangle) { -2500, -1200, 10, 20 }, left, 300, 200, -1920, -1080);
  assert_position ((NimfxRectangle) { 3700, 1000, 10, 20 }, right, 300, 200, 3540, 800);
}

static void
test_unknown_cursor (void)
{
  assert_position ((NimfxRectangle) { 0, 0, 0, 0 }, (NimfxRectangle) { 0, 0, 1920, 1080 },
                   300, 200, 810, 1080 - 200 - POPUP_MARGIN);
  assert_position ((NimfxRectangle) { 0, 0, 0, 0 }, (NimfxRectangle) { 1920, 0, 200, 150 },
                   300, 200, 1920, 0);
  /* This is the place of a cursor in the first line of a full screen window. */
  assert_position ((NimfxRectangle) { 0, 0, 1, 20 }, (NimfxRectangle) { 0, 0, 1920, 1080 },
                   300, 200, 0, 20);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/popup-position/one-monitor", test_one_monitor);
  g_test_add_func ("/popup-position/other-monitors", test_other_monitors);
  g_test_add_func ("/popup-position/unknown-cursor", test_unknown_cursor);

  return g_test_run ();
}

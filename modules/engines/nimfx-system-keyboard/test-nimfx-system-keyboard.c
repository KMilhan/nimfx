/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nimfx-system-keyboard.c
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


#include "nimfx-test-ic.h"

extern void  module_register_type (GTypeModule *type_module);
extern GType module_get_type      (void);

static void
test_program_gets_all_keys (void)
{
  NimfxTestIC *program = nimfx_test_ic_new (module_get_type (), NIMFX_SYSTEM_KEYBOARD_ID);
  NimfxEngine *engine  = nimfx_service_ic_get_engine (NIMFX_SERVICE_IC (program));

  g_assert_cmpstr (nimfx_engine_get_id (engine), ==, "nimfx-system-keyboard");
  g_assert_cmpstr (nimfx_engine_get_icon_name (engine), ==, "nimfx-system-keyboard");

  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_a, 0));
  /* A dead key. The toolkit composes the character. */
  g_assert_false (nimfx_test_ic_press (program, 0xfe51, 0));
  g_assert_false (nimfx_test_ic_press (program, NIMFX_KEY_a, NIMFX_CONTROL_MASK));
  nimfx_test_ic_reset (program);
  nimfx_test_ic_assert_log (program, "");

  nimfx_test_ic_free (program);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  nimfx_test_register_engine (module_register_type, module_get_type);
  g_test_add_func ("/system-keyboard/program-gets-all-keys", test_program_gets_all_keys);

  return g_test_run ();
}

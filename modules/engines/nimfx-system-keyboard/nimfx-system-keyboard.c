/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#include <nimfx-modules.h>

#define NIMFX_TYPE_SYSTEM_KEYBOARD (nimfx_system_keyboard_get_type ())

typedef struct
{
  NimfxEngine parent_instance;
} NimfxSystemKeyboard;

typedef struct
{
  NimfxEngineClass parent_class;
} NimfxSystemKeyboardClass;

GType nimfx_system_keyboard_get_type (void) G_GNUC_CONST;

G_DEFINE_DYNAMIC_TYPE (NimfxSystemKeyboard, nimfx_system_keyboard, NIMFX_TYPE_ENGINE);

static void
nimfx_system_keyboard_init (G_GNUC_UNUSED NimfxSystemKeyboard *keyboard)
{
}

static void
nimfx_system_keyboard_class_init (G_GNUC_UNUSED NimfxSystemKeyboardClass *class)
{
  /* The program gets all keys, so there is nothing to override. The toolkits
   * compose characters such as á themselves. */
}

static void
nimfx_system_keyboard_class_finalize (G_GNUC_UNUSED NimfxSystemKeyboardClass *class)
{
}

void
module_register_type (GTypeModule *type_module)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_system_keyboard_register_type (type_module);
}

GType
module_get_type (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return nimfx_system_keyboard_get_type ();
}

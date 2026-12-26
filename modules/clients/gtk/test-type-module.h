/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#ifndef __TEST_TYPE_MODULE_H__
#define __TEST_TYPE_MODULE_H__

#include <glib-object.h>

/* Stands in for the module that GTK loads, so that a test can register the types of
 * the module that it contains. */
typedef struct
{
  GTypeModule parent_instance;
} TestTypeModule;

typedef struct
{
  GTypeModuleClass parent_class;
} TestTypeModuleClass;

G_DEFINE_TYPE (TestTypeModule, test_type_module, G_TYPE_TYPE_MODULE)

static gboolean
test_type_module_load (G_GNUC_UNUSED GTypeModule *module)
{
  return TRUE;
}

static void
test_type_module_unload (G_GNUC_UNUSED GTypeModule *module)
{
}

static void
test_type_module_init (G_GNUC_UNUSED TestTypeModule *module)
{
}

static void
test_type_module_class_init (TestTypeModuleClass *klass)
{
  GTypeModuleClass *module_class = G_TYPE_MODULE_CLASS (klass);

  module_class->load   = test_type_module_load;
  module_class->unload = test_type_module_unload;
}

/* Registered types keep it until the process ends. */
static GTypeModule *
test_type_module_new (void)
{
  GTypeModule *module = g_object_new (test_type_module_get_type (), NULL);

  g_assert_true (g_type_module_use (module));

  return module;
}

/* GTK 4 loads the installed module of Nimfx by itself, which would register the same
 * types first. */
G_GNUC_UNUSED static void
test_hide_installed_modules (const gchar *empty_directory)
{
  g_setenv ("GTK_IM_MODULE",  "none", TRUE);
  g_setenv ("GIO_MODULE_DIR", empty_directory, TRUE);
  g_setenv ("GTK_PATH",       empty_directory, TRUE);
  g_setenv ("GTK_EXE_PREFIX", empty_directory, TRUE);
}

#endif /* __TEST_TYPE_MODULE_H__ */

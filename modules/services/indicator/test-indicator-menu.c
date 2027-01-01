/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-indicator-menu.c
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

#include <string.h>
#include "nimfx-indicator-menu.h"

static void
test_parse_engine_method (void)
{
  gchar *engine_id = NULL;
  gchar *method_id = NULL;

  g_assert_false (nimfx_indicator_parse_engine_method (NULL, &engine_id, &method_id));
  g_assert_false (nimfx_indicator_parse_engine_method ("", &engine_id, &method_id));
  g_assert_false (nimfx_indicator_parse_engine_method (",method", &engine_id, &method_id));

  g_assert_true (nimfx_indicator_parse_engine_method ("nimfx-libhangul", &engine_id, &method_id));
  g_assert_cmpstr (engine_id, ==, "nimfx-libhangul");
  g_assert_null (method_id);
  g_clear_pointer (&engine_id, g_free);

  g_assert_true (nimfx_indicator_parse_engine_method ("nimfx-libhangul,", &engine_id, &method_id));
  g_assert_cmpstr (engine_id, ==, "nimfx-libhangul");
  g_assert_null (method_id);
  g_clear_pointer (&engine_id, g_free);

  g_assert_true (nimfx_indicator_parse_engine_method ("nimfx-test,ko,han2", &engine_id, &method_id));
  g_assert_cmpstr (engine_id, ==, "nimfx-test");
  g_assert_cmpstr (method_id, ==, "ko,han2");
  g_clear_pointer (&engine_id, g_free);
  g_clear_pointer (&method_id, g_free);
}

static void
test_populate_method_submenu_groups (void)
{
  NimfxMethodInfo m0 = { "m0", "Label 0", "Group A" };
  NimfxMethodInfo m1 = { "m1", "Label 1", "Group A" };
  NimfxMethodInfo m2 = { "m2", "Label 2", "Group B" };
  NimfxMethodInfo m3 = { "m3", "Label 3", NULL };
  NimfxMethodInfo *infos[] = { &m0, &m1, &m2, &m3, NULL };

  GMenu *root = g_menu_new ();
  nimfx_indicator_populate_method_submenu (root, "nimfx-test", infos, FALSE);

  g_assert_cmpint (g_menu_model_get_n_items (G_MENU_MODEL (root)), ==, 3);

  GMenuModel *group_a = g_menu_model_get_item_link (G_MENU_MODEL (root), 0,
                                                    G_MENU_LINK_SUBMENU);
  g_assert_nonnull (group_a);
  g_assert_cmpint (g_menu_model_get_n_items (group_a), ==, 2);

  gchar *target = NULL;
  g_menu_model_get_item_attribute (group_a, 1, G_MENU_ATTRIBUTE_TARGET, "s", &target);
  g_assert_cmpstr (target, ==, "nimfx-test,m1");
  g_free (target);
  g_object_unref (group_a);

  GMenuModel *group_b = g_menu_model_get_item_link (G_MENU_MODEL (root), 1,
                                                    G_MENU_LINK_SUBMENU);
  g_assert_nonnull (group_b);
  g_assert_cmpint (g_menu_model_get_n_items (group_b), ==, 1);
  g_object_unref (group_b);

  g_object_unref (root);

  /* In GNOME mode, all items are appended flat under submenu1. */
  root = g_menu_new ();
  nimfx_indicator_populate_method_submenu (root, "nimfx-test", infos, TRUE);
  g_assert_cmpint (g_menu_model_get_n_items (G_MENU_MODEL (root)), ==, 4);
  g_object_unref (root);
}

static void
test_dbusmenu_tree_and_layout (void)
{
  GMenu     *root_menu = g_menu_new ();
  GMenu     *section1  = g_menu_new ();
  GMenu     *section2  = g_menu_new ();
  GMenu     *submenu   = g_menu_new ();
  GMenuItem *engine    = g_menu_item_new ("Korean", "indicator.engine");
  GMenuItem *settings  = g_menu_item_new ("Settings", "indicator.settings");
  GIcon     *icon      = g_themed_icon_new ("preferences-system");

  NimfxMethodInfo m0 = { "2", "Dubeolsik", NULL };
  NimfxMethodInfo *infos[] = { &m0, NULL };
  nimfx_indicator_populate_method_submenu (submenu, "nimfx-libhangul", infos, TRUE);
  g_menu_item_set_submenu (engine, G_MENU_MODEL (submenu));
  g_menu_append_item (section1, engine);

  g_menu_item_set_icon (settings, icon);
  g_menu_append_item (section2, settings);

  g_menu_append_section (root_menu, NULL, G_MENU_MODEL (section1));
  g_menu_append_section (root_menu, NULL, G_MENU_MODEL (section2));

  g_autoptr(GHashTable) ids = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  GHashTable *id_map = NULL;
  NimfxDbusMenuNode *tree = nimfx_dbus_menu_build_tree (G_MENU_MODEL (root_menu), ids, &id_map);
  g_assert_nonnull (tree);
  g_assert_nonnull (id_map);

  /* Root should contain: Korean (submenu), separator, Settings. */
  g_assert_cmpuint (tree->children->len, ==, 3);
  NimfxDbusMenuNode *eng_node = g_ptr_array_index (tree->children, 0);
  NimfxDbusMenuNode *sep_node = g_ptr_array_index (tree->children, 1);
  NimfxDbusMenuNode *set_node = g_ptr_array_index (tree->children, 2);

  g_assert_cmpstr (eng_node->label, ==, "Korean");
  g_assert_cmpuint (eng_node->children->len, ==, 1);
  NimfxDbusMenuNode *m0_node = g_ptr_array_index (eng_node->children, 0);
  g_assert_cmpstr (m0_node->action, ==, "indicator.engine");
  g_assert_cmpstr (m0_node->target, ==, "nimfx-libhangul,2");
  g_assert_true (g_hash_table_lookup (id_map, GINT_TO_POINTER (m0_node->id)) == m0_node);

  g_assert_true (sep_node->is_separator);
  g_assert_cmpstr (set_node->label, ==, "Settings");
  g_assert_cmpstr (set_node->icon_name, ==, "preferences-system");
  g_assert_cmpstr (set_node->action, ==, "indicator.settings");

  g_autoptr(GVariant) layout = g_variant_ref_sink (
    nimfx_dbus_menu_node_layout_variant (tree, -1, NULL));
  g_assert_true (g_variant_is_of_type (layout, G_VARIANT_TYPE ("(ia{sv}av)")));

  g_hash_table_unref (id_map);
  nimfx_dbus_menu_node_free (tree);
  g_object_unref (icon);
  g_object_unref (settings);
  g_object_unref (engine);
  g_object_unref (submenu);
  g_object_unref (section2);
  g_object_unref (section1);
  g_object_unref (root_menu);
}

static void
test_dbusmenu_repeated_action (void)
{
  g_autoptr(GMenu) menu = g_menu_new ();
  g_autoptr(GHashTable) ids = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_autoptr(GHashTable) id_map = NULL;

  g_menu_append (menu, "First", "indicator.settings");
  g_menu_append (menu, "Second", "indicator.settings");
  NimfxDbusMenuNode *tree = nimfx_dbus_menu_build_tree (G_MENU_MODEL (menu), ids, &id_map);
  NimfxDbusMenuNode *first = g_ptr_array_index (tree->children, 0);
  NimfxDbusMenuNode *second = g_ptr_array_index (tree->children, 1);
  g_assert_cmpint (first->id, !=, second->id);
  g_assert_cmpuint (g_hash_table_size (id_map), ==, 3);
  nimfx_dbus_menu_node_free (tree);
}

static void
test_dbusmenu_cached_click (void)
{
  NimfxMethodInfo first  = { "39", "Sebeolsik 390", NULL };
  NimfxMethodInfo second = { "3f", "Sebeolsik Final", NULL };
  NimfxMethodInfo *methods[] = { &first, &second, NULL };
  g_autoptr(GMenu) menu = g_menu_new ();
  g_autoptr(GMenuItem) japanese =
    nimfx_indicator_build_engine_menu_item ("Japanese", "nimfx-mozc", NULL, TRUE);
  g_autoptr(GMenuItem) korean =
    nimfx_indicator_build_engine_menu_item ("Korean", "nimfx-libhangul", methods, TRUE);

  g_menu_append_item (menu, japanese);
  g_menu_append_item (menu, korean);
  g_menu_append (menu, "Settings", "indicator.settings");
  g_autoptr(GHashTable) ids = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  GHashTable *id_map = NULL;
  NimfxDbusMenuNode *tree = nimfx_dbus_menu_build_tree (G_MENU_MODEL (menu), ids, &id_map);
  NimfxDbusMenuNode *submenu = g_ptr_array_index (tree->children, 1);
  NimfxDbusMenuNode *language = g_ptr_array_index (tree->children, 0);
  NimfxDbusMenuNode *method = g_ptr_array_index (submenu->children, 0);
  NimfxDbusMenuNode *preferences = g_ptr_array_index (tree->children, 2);
  gint32 removed = language->id;
  gint32 cached = method->id;
  gint32 settings = preferences->id;

  g_hash_table_unref (id_map);
  nimfx_dbus_menu_node_free (tree);
  g_menu_remove (menu, 0);
  tree = nimfx_dbus_menu_build_tree (G_MENU_MODEL (menu), ids, &id_map);

  /* A panel may send the click before it receives LayoutUpdated. */
  NimfxDbusMenuNode *clicked = g_hash_table_lookup (id_map, GINT_TO_POINTER (cached));
  g_assert_nonnull (clicked);
  g_assert_cmpstr (clicked->target, ==, "nimfx-libhangul,39");
  g_assert_false (g_hash_table_contains (id_map, GINT_TO_POINTER (removed)));
  clicked = g_hash_table_lookup (id_map, GINT_TO_POINTER (settings));
  g_assert_nonnull (clicked);
  g_assert_cmpstr (clicked->action, ==, "indicator.settings");
  g_hash_table_unref (id_map);
  nimfx_dbus_menu_node_free (tree);
}

static void
test_dbusmenu_label_escaping (void)
{
  const struct {
    const gchar *input;
    const gchar *expected;
  } cases[] = {
    { "Korean", "Korean" },
    { "hangul_2_bul", "hangul__2__bul" },
    { "_a_", "__a__" },
  };

  for (gsize i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    GMenu     *root_menu = g_menu_new ();
    GMenuItem *item      = g_menu_item_new (cases[i].input, "indicator.engine");
    GHashTable *id_map   = NULL;

    g_menu_append_item (root_menu, item);
    g_autoptr(GHashTable) ids = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    NimfxDbusMenuNode *tree = nimfx_dbus_menu_build_tree (G_MENU_MODEL (root_menu), ids, &id_map);
    g_assert_cmpuint (tree->children->len, ==, 1);

    NimfxDbusMenuNode  *node  = g_ptr_array_index (tree->children, 0);
    g_autoptr(GVariant) props = g_variant_ref_sink (nimfx_dbus_menu_node_props_variant (node, NULL));
    const gchar        *label = NULL;

    g_assert_true (g_variant_lookup (props, "label", "&s", &label));
    g_assert_cmpstr (label, ==, cases[i].expected);

    g_hash_table_unref (id_map);
    nimfx_dbus_menu_node_free (tree);
    g_object_unref (item);
    g_object_unref (root_menu);
  }
}

static void
test_engine_menu_item_empty_and_methods (void)
{
  NimfxMethodInfo *empty[] = { NULL };
  NimfxMethodInfo m0 = { "2", "Dubeolsik", NULL };
  NimfxMethodInfo *non_empty[] = { &m0, NULL };
  NimfxMethodInfo **lists[] = { NULL, empty };

  for (gsize i = 0; i < G_N_ELEMENTS (lists); i++)
  {
    g_autoptr(GMenuItem) item = nimfx_indicator_build_engine_menu_item ("Korean", "nimfx-libhangul",
                                                                        lists[i], FALSE);
    gchar *action = NULL;
    gchar *target = NULL;
    g_assert_true (g_menu_item_get_attribute (item, G_MENU_ATTRIBUTE_ACTION, "s", &action));
    g_assert_cmpstr (action, ==, "indicator.engine");
    g_assert_true (g_menu_item_get_attribute (item, G_MENU_ATTRIBUTE_TARGET, "s", &target));
    g_assert_cmpstr (target, ==, "nimfx-libhangul");
    g_assert_null (g_menu_item_get_link (item, G_MENU_LINK_SUBMENU));
    g_free (action);
    g_free (target);
  }

  g_autoptr(GMenuItem) item = nimfx_indicator_build_engine_menu_item ("Korean", "nimfx-libhangul",
                                                                      non_empty, FALSE);
  gchar *action = NULL;
  g_assert_false (g_menu_item_get_attribute (item, G_MENU_ATTRIBUTE_ACTION, "s", &action));
  g_autoptr(GMenuModel) submenu = g_menu_item_get_link (item, G_MENU_LINK_SUBMENU);
  g_assert_nonnull (submenu);
  g_assert_cmpint (g_menu_model_get_n_items (submenu), ==, 1);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/indicator/menu/parse_engine_method", test_parse_engine_method);
  g_test_add_func ("/indicator/menu/populate_groups", test_populate_method_submenu_groups);
  g_test_add_func ("/indicator/menu/dbusmenu_tree_and_layout", test_dbusmenu_tree_and_layout);
  g_test_add_func ("/indicator/menu/dbusmenu_cached_click", test_dbusmenu_cached_click);
  g_test_add_func ("/indicator/menu/dbusmenu_repeated_action", test_dbusmenu_repeated_action);
  g_test_add_func ("/indicator/menu/dbusmenu_label_escaping", test_dbusmenu_label_escaping);
  g_test_add_func ("/indicator/menu/engine_menu_item_empty_and_methods",
                   test_engine_menu_item_empty_and_methods);
  return g_test_run ();
}

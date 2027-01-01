/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-indicator-menu.h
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

#ifndef __NIMFX_INDICATOR_MENU_H__
#define __NIMFX_INDICATOR_MENU_H__

#include <gio/gio.h>
#include "nimfx.h"

static inline gboolean
nimfx_indicator_parse_engine_method (const gchar  *engine_method,
                                     gchar       **engine_id_out,
                                     gchar       **method_id_out)
{
  gchar **strv;

  if (engine_id_out)
    *engine_id_out = NULL;
  if (method_id_out)
    *method_id_out = NULL;

  if (engine_method == NULL || engine_method[0] == '\0')
    return FALSE;

  strv = g_strsplit (engine_method, ",", 2);
  if (strv == NULL || strv[0] == NULL || strv[0][0] == '\0')
  {
    g_strfreev (strv);
    return FALSE;
  }

  if (engine_id_out)
    *engine_id_out = g_strdup (strv[0]);
  if (method_id_out && strv[1] != NULL && strv[1][0] != '\0')
    *method_id_out = g_strdup (strv[1]);

  g_strfreev (strv);
  return TRUE;
}

static inline void
nimfx_indicator_populate_method_submenu (GMenu            *submenu1,
                                         const gchar      *engine_id,
                                         NimfxMethodInfo **infos,
                                         gboolean          gnome)
{
  GMenu       *submenu2 = NULL;
  const gchar *prev_group = NULL;

  if (submenu1 == NULL || engine_id == NULL || infos == NULL)
    return;

  for (gint j = 0; infos[j]; j++)
  {
    GMenuItem *menu_item;
    gchar     *engine_method;

    if (!gnome && infos[j]->group && g_strcmp0 (infos[j]->group, prev_group))
    {
      GMenuItem *lang_menu;

      g_clear_object (&submenu2);
      submenu2 = g_menu_new ();
      lang_menu = g_menu_item_new (infos[j]->group, NULL);
      g_menu_item_set_submenu (lang_menu, G_MENU_MODEL (submenu2));
      g_menu_append_item (submenu1, lang_menu);
      g_object_unref (lang_menu);
    }

    menu_item = g_menu_item_new (infos[j]->label, "indicator.engine");
    engine_method = g_strjoin (",", engine_id, infos[j]->method_id, NULL);
    g_menu_item_set_attribute (menu_item, G_MENU_ATTRIBUTE_TARGET,
                               "s", engine_method);

    if (!gnome && infos[j]->group && submenu2 != NULL)
      g_menu_append_item (submenu2, menu_item);
    else
      g_menu_append_item (submenu1, menu_item);

    prev_group = infos[j]->group;

    g_object_unref (menu_item);
    g_free (engine_method);
  }

  g_clear_object (&submenu2);
}

static inline GMenuItem *
nimfx_indicator_build_engine_menu_item (const gchar      *label,
                                        const gchar      *engine_id,
                                        NimfxMethodInfo **infos,
                                        gboolean          gnome)
{
  GMenuItem *engine_menu = NULL;

  if (infos != NULL && infos[0] != NULL)
  {
    GMenu *submenu1 = g_menu_new ();
    engine_menu = g_menu_item_new (label, NULL);
    g_menu_item_set_submenu (engine_menu, G_MENU_MODEL (submenu1));
    nimfx_indicator_populate_method_submenu (submenu1, engine_id, infos, gnome);
    g_object_unref (submenu1);
  }
  else
  {
    engine_menu = g_menu_item_new (label, "indicator.engine");
    g_menu_item_set_attribute (engine_menu, G_MENU_ATTRIBUTE_TARGET,
                               "s", engine_id);
  }

  return engine_menu;
}

/* com.canonical.dbusmenu tree materialized from a GMenuModel. */
typedef struct _NimfxDbusMenuNode NimfxDbusMenuNode;

struct _NimfxDbusMenuNode
{
  gint32     id;
  gboolean   is_separator;
  gchar     *label;
  gchar     *icon_name;
  gchar     *action;
  gchar     *target;
  GPtrArray *children; /* element-type: NimfxDbusMenuNode* */
};

static inline void
nimfx_dbus_menu_node_free (gpointer data)
{
  NimfxDbusMenuNode *node = data;

  if (node == NULL)
    return;

  g_free (node->label);
  g_free (node->icon_name);
  g_free (node->action);
  g_free (node->target);
  if (node->children != NULL)
    g_ptr_array_unref (node->children);
  g_free (node);
}

static inline NimfxDbusMenuNode *
nimfx_dbus_menu_node_new (void)
{
  NimfxDbusMenuNode *node = g_new0 (NimfxDbusMenuNode, 1);

  node->children = g_ptr_array_new_with_free_func (nimfx_dbus_menu_node_free);
  return node;
}

/* Panels can send a click from an earlier layout. Keep action IDs across
 * rebuilds, but resolve clicks only against the current tree. */
static inline void
nimfx_dbus_menu_add_child (NimfxDbusMenuNode *parent,
                           NimfxDbusMenuNode *node,
                           GHashTable        *ids,
                           GHashTable        *id_map)
{
  g_autofree gchar *name = node->action
    ? g_strconcat (node->action, "/", node->target, NULL)
    : g_strdup_printf ("/%d/%s", parent->id, node->label ? node->label : "");

  /* Separators and repeated actions need an ID for each occurrence. */
  for (guint i = 0; ; i++)
  {
    g_autofree gchar *key = g_strdup_printf ("%u:%s", i, name);
    node->id = GPOINTER_TO_INT (g_hash_table_lookup (ids, key));
    if (!node->id)
    {
      node->id = g_hash_table_size (ids) + 1;
      g_hash_table_insert (ids, g_steal_pointer (&key), GINT_TO_POINTER (node->id));
      break;
    }
    if (!g_hash_table_contains (id_map, GINT_TO_POINTER (node->id)))
      break;
  }
  g_ptr_array_add (parent->children, node);
  g_hash_table_insert (id_map, GINT_TO_POINTER (node->id), node);
}

static inline void
nimfx_dbus_menu_append_model (NimfxDbusMenuNode *parent,
                              GMenuModel        *model,
                              GHashTable        *ids,
                              GHashTable        *id_map)
{
  gint n_items;

  if (parent == NULL || model == NULL)
    return;

  n_items = g_menu_model_get_n_items (model);
  for (gint i = 0; i < n_items; i++)
  {
    g_autoptr(GMenuModel) section = g_menu_model_get_item_link (model, i, G_MENU_LINK_SECTION);

    if (section != NULL)
    {
      if (parent->children->len > 0 && g_menu_model_get_n_items (section) > 0)
      {
        NimfxDbusMenuNode *sep = nimfx_dbus_menu_node_new ();
        sep->is_separator = TRUE;
        nimfx_dbus_menu_add_child (parent, sep, ids, id_map);
      }
      nimfx_dbus_menu_append_model (parent, section, ids, id_map);
      continue;
    }

    NimfxDbusMenuNode *node = nimfx_dbus_menu_node_new ();
    g_menu_model_get_item_attribute (model, i, G_MENU_ATTRIBUTE_LABEL, "s", &node->label);
    g_menu_model_get_item_attribute (model, i, G_MENU_ATTRIBUTE_ACTION, "s", &node->action);
    g_menu_model_get_item_attribute (model, i, G_MENU_ATTRIBUTE_TARGET, "s", &node->target);

    g_autoptr(GVariant) icon_val = g_menu_model_get_item_attribute_value (model, i,
                                                                          G_MENU_ATTRIBUTE_ICON,
                                                                          NULL);
    if (icon_val != NULL)
    {
      g_autoptr(GIcon) icon = g_icon_deserialize (icon_val);
      if (G_IS_THEMED_ICON (icon))
      {
        const gchar *const *names = g_themed_icon_get_names (G_THEMED_ICON (icon));
        if (names != NULL && names[0] != NULL)
          node->icon_name = g_strdup (names[0]);
      }
    }

    nimfx_dbus_menu_add_child (parent, node, ids, id_map);

    g_autoptr(GMenuModel) submenu = g_menu_model_get_item_link (model, i, G_MENU_LINK_SUBMENU);
    if (submenu != NULL)
      nimfx_dbus_menu_append_model (node, submenu, ids, id_map);
  }
}

static inline NimfxDbusMenuNode *
nimfx_dbus_menu_build_tree (GMenuModel  *model,
                            GHashTable  *ids,
                            GHashTable **id_map_out)
{
  NimfxDbusMenuNode *root = nimfx_dbus_menu_node_new ();
  GHashTable        *id_map = g_hash_table_new (g_direct_hash, g_direct_equal);

  g_hash_table_insert (id_map, GINT_TO_POINTER (0), root);
  nimfx_dbus_menu_append_model (root, model, ids, id_map);

  if (id_map_out != NULL)
    *id_map_out = id_map;
  else
    g_hash_table_unref (id_map);

  return root;
}

static inline gboolean
nimfx_dbus_menu_want_prop (const gchar *const *property_names,
                           const gchar        *name)
{
  if (property_names == NULL || property_names[0] == NULL)
    return TRUE;

  return g_strv_contains (property_names, name);
}

static inline gchar *
nimfx_dbus_menu_escape_label (const gchar *label)
{
  if (strchr (label, '_') == NULL)
    return NULL;

  GString *escaped = g_string_sized_new (strlen (label) + 4);

  for (const gchar *p = label; *p; p++)
  {
    g_string_append_c (escaped, *p);
    if (*p == '_')
      g_string_append_c (escaped, '_');
  }

  return g_string_free (escaped, FALSE);
}

static inline GVariant *
nimfx_dbus_menu_node_props_variant (const NimfxDbusMenuNode *node,
                                    const gchar *const      *property_names)
{
  GVariantBuilder builder;

  g_variant_builder_init (&builder, G_VARIANT_TYPE ("a{sv}"));

  if (node->id == 0)
  {
    if (node->children->len > 0 &&
        nimfx_dbus_menu_want_prop (property_names, "children-display"))
      g_variant_builder_add (&builder, "{sv}", "children-display",
                             g_variant_new_string ("submenu"));
    return g_variant_builder_end (&builder);
  }

  if (node->is_separator)
  {
    if (nimfx_dbus_menu_want_prop (property_names, "type"))
      g_variant_builder_add (&builder, "{sv}", "type",
                             g_variant_new_string ("separator"));
    return g_variant_builder_end (&builder);
  }

  if (node->label != NULL && nimfx_dbus_menu_want_prop (property_names, "label"))
  {
    g_autofree gchar *escaped = nimfx_dbus_menu_escape_label (node->label);
    g_variant_builder_add (&builder, "{sv}", "label",
                           g_variant_new_string (escaped ? escaped : node->label));
  }

  if (node->icon_name != NULL && nimfx_dbus_menu_want_prop (property_names, "icon-name"))
    g_variant_builder_add (&builder, "{sv}", "icon-name",
                           g_variant_new_string (node->icon_name));

  if (nimfx_dbus_menu_want_prop (property_names, "enabled"))
    g_variant_builder_add (&builder, "{sv}", "enabled",
                           g_variant_new_boolean (TRUE));

  if (nimfx_dbus_menu_want_prop (property_names, "visible"))
    g_variant_builder_add (&builder, "{sv}", "visible",
                           g_variant_new_boolean (TRUE));

  if (node->children->len > 0 &&
      nimfx_dbus_menu_want_prop (property_names, "children-display"))
    g_variant_builder_add (&builder, "{sv}", "children-display",
                           g_variant_new_string ("submenu"));

  return g_variant_builder_end (&builder);
}

static inline GVariant *
nimfx_dbus_menu_node_layout_variant (const NimfxDbusMenuNode *node,
                                     gint32                   recursion_depth,
                                     const gchar *const      *property_names)
{
  GVariantBuilder children_builder;

  g_variant_builder_init (&children_builder, G_VARIANT_TYPE ("av"));
  if (recursion_depth != 0)
  {
    gint32 next_depth = recursion_depth > 0 ? recursion_depth - 1 : -1;
    for (guint i = 0; i < node->children->len; i++)
    {
      const NimfxDbusMenuNode *child = g_ptr_array_index (node->children, i);
      GVariant *child_layout = nimfx_dbus_menu_node_layout_variant (child,
                                                                    next_depth,
                                                                    property_names);
      g_variant_builder_add (&children_builder, "v", child_layout);
    }
  }

  return g_variant_new ("(i@a{sv}@av)",
                        node->id,
                        nimfx_dbus_menu_node_props_variant (node, property_names),
                        g_variant_builder_end (&children_builder));
}

#endif /* __NIMFX_INDICATOR_MENU_H__ */

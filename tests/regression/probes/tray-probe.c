/* A panel with one tray item, the one of Nimfx. Usage:
 *
 *   nimfx-tray-probe icon          prints the name of the icon
 *   nimfx-tray-probe click LABEL   clicks on an item of the menu
 *
 * It fails if there is no item, or no such label in its menu. */
#include <gio/gio.h>
#include <stdlib.h>
#include <string.h>

#define ITEM "org.kde.StatusNotifierItem"
#define MENU "com.canonical.dbusmenu"

static const gchar watcher_xml[] =
  "<node><interface name='org.kde.StatusNotifierWatcher'>"
  "<method name='RegisterStatusNotifierItem'><arg type='s' direction='in'/></method>"
  "</interface></node>";

static GMainLoop *loop;
static gchar     *item;

static void
on_register (G_GNUC_UNUSED GDBusConnection *bus, G_GNUC_UNUSED const gchar *sender,
             G_GNUC_UNUSED const gchar *path, G_GNUC_UNUSED const gchar *interface,
             G_GNUC_UNUSED const gchar *method, GVariant *parameters,
             GDBusMethodInvocation *invocation, G_GNUC_UNUSED gpointer data)
{
  g_free (item);
  g_variant_get (parameters, "(s)", &item);
  g_dbus_method_invocation_return_value (invocation, NULL);
  g_main_loop_quit (loop);
}

static gboolean
on_timeout (G_GNUC_UNUSED gpointer data)
{
  g_main_loop_quit (loop);
  return G_SOURCE_REMOVE;
}

/* Exits if the call fails. */
static GVariant *
call (GDBusConnection *bus, const gchar *path, const gchar *interface,
      const gchar *method, GVariant *parameters)
{
  g_autoptr(GError) error = NULL;
  GVariant         *reply = g_dbus_connection_call_sync (bus, item, path, interface, method,
                                                         parameters, NULL, G_DBUS_CALL_FLAGS_NONE,
                                                         5000, NULL, &error);

  if (reply == NULL)
  {
    g_printerr ("%s: %s\n", method, error->message);
    exit (1);
  }
  return reply;
}

static GVariant *
get_property (GDBusConnection *bus, const gchar *name)
{
  g_autoptr(GVariant) reply = call (bus, "/StatusNotifierItem", "org.freedesktop.DBus.Properties",
                                    "Get", g_variant_new ("(ss)", ITEM, name));
  GVariant           *value;

  g_variant_get (reply, "(v)", &value);
  return value;
}

/* Returns the ID of the menu item with this label, or 0, which is the menu itself. */
static gint32
find_label (GVariant *node, const gchar *label)
{
  g_autoptr(GVariant) properties = g_variant_get_child_value (node, 1);
  g_autoptr(GVariant) children   = g_variant_get_child_value (node, 2);
  const gchar        *text       = NULL;
  gint32              id         = 0;

  if (g_variant_lookup (properties, "label", "&s", &text) && strcmp (text, label) == 0)
    g_variant_get_child (node, 0, "i", &id);

  for (gsize i = 0; id == 0 && i < g_variant_n_children (children); i++)
  {
    g_autoptr(GVariant) child = NULL;

    g_variant_get_child (children, i, "v", &child);
    id = find_label (child, label);
  }

  return id;
}

static gboolean
click (GDBusConnection *bus, const gchar *label)
{
  g_autoptr(GVariant) path   = get_property (bus, "Menu");
  const gchar        *menu   = g_variant_get_string (path, NULL);
  g_autoptr(GVariant) layout = call (bus, menu, MENU, "GetLayout",
                                     g_variant_new ("(ii@as)", 0, -1,
                                                    g_variant_new_strv (NULL, 0)));
  g_autoptr(GVariant) root   = g_variant_get_child_value (layout, 1);
  gint32              id     = find_label (root, label);

  if (id == 0)
  {
    g_printerr ("the menu has no \"%s\"\n", label);
    return FALSE;
  }

  g_variant_unref (call (bus, menu, MENU, "Event",
                         g_variant_new ("(isvu)", id, "clicked", g_variant_new_int32 (0), 0)));
  return TRUE;
}

int
main (int argc, char **argv)
{
  static const GDBusInterfaceVTable vtable = { .method_call = on_register };
  g_autoptr(GDBusConnection) bus     = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
  g_autoptr(GDBusNodeInfo)   watcher = g_dbus_node_info_new_for_xml (watcher_xml, NULL);

  if (bus == NULL)
    return 1;

  loop = g_main_loop_new (NULL, FALSE);
  g_dbus_connection_register_object (bus, "/StatusNotifierWatcher", watcher->interfaces[0],
                                     &vtable, NULL, NULL, NULL);
  /* Every program with a tray item registers it when this name appears. */
  g_bus_own_name_on_connection (bus, "org.kde.StatusNotifierWatcher", G_BUS_NAME_OWNER_FLAGS_NONE,
                                NULL, NULL, NULL, NULL);
  g_timeout_add_seconds (2, on_timeout, NULL);
  g_main_loop_run (loop);

  if (item == NULL)
  {
    g_printerr ("no program has a tray item\n");
    return 1;
  }

  if (argc == 2 && strcmp (argv[1], "icon") == 0)
  {
    g_autoptr(GVariant) icon = get_property (bus, "IconName");
    g_print ("%s\n", g_variant_get_string (icon, NULL));
    return 0;
  }

  return argc == 3 && strcmp (argv[1], "click") == 0 && click (bus, argv[2]) ? 0 : 1;
}

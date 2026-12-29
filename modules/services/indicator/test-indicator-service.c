/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-indicator-service.c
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

#include <gio/gio.h>
#include "nimfx-indicator.c"
#include "nimfx-test-ic.h"

typedef struct
{
  GDBusConnection *conn;
  gboolean         done;
} ConnSlot;

typedef struct
{
  GVariant *result;
  gboolean  done;
} CallSlot;

static void
on_call_ready (GObject      *source,
               GAsyncResult *res,
               gpointer      user_data)
{
  CallSlot *slot = user_data;
  g_autoptr(GError) error = NULL;
  slot->result = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), res, &error);
  g_assert_no_error (error);
  slot->done = TRUE;
}

typedef struct
{
  GTestDBus       *dbus;
  NimfxIndicator  *indicator;
  GDBusConnection *server_conn;
  GDBusConnection *client_conn;
} BusFixture;

static void
on_bus_conn_ready (G_GNUC_UNUSED GObject *source,
                   GAsyncResult          *res,
                   gpointer               user_data)
{
  ConnSlot *slot = user_data;
  g_autoptr(GError) error = NULL;
  slot->conn = g_dbus_connection_new_for_address_finish (res, &error);
  g_assert_no_error (error);
  slot->done = TRUE;
}

static void
bus_setup (BusFixture *f)
{
  f->dbus = g_test_dbus_new (G_TEST_DBUS_NONE);
  g_test_dbus_up (f->dbus);

  const gchar *addr = g_test_dbus_get_bus_address (f->dbus);
  GDBusConnectionFlags flags = G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                               G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION;
  ConnSlot srv_slot = { 0 };
  ConnSlot cli_slot = { 0 };

  g_dbus_connection_new_for_address (addr, flags, NULL, NULL, on_bus_conn_ready, &srv_slot);
  g_dbus_connection_new_for_address (addr, flags, NULL, NULL, on_bus_conn_ready, &cli_slot);

  gint64 deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
  while (!srv_slot.done || !cli_slot.done)
  {
    g_assert_cmpint (g_get_monotonic_time (), <, deadline);
    g_main_context_iteration (NULL, TRUE);
  }

  f->server_conn = srv_slot.conn;
  f->client_conn = cli_slot.conn;
  f->indicator = g_object_new (NIMFX_TYPE_INDICATOR, NULL);
  f->indicator->active = TRUE;
  nimfx_indicator_attach_bus (f->indicator, g_object_ref (f->server_conn));
}

static void
bus_teardown (BusFixture *f)
{
  nimfx_service_stop (NIMFX_SERVICE (f->indicator));
  g_object_unref (f->indicator);
  g_dbus_connection_close_sync (f->client_conn, NULL, NULL);
  g_dbus_connection_close_sync (f->server_conn, NULL, NULL);
  g_object_unref (f->client_conn);
  g_object_unref (f->server_conn);
  g_test_dbus_down (f->dbus);
  g_object_unref (f->dbus);
}

static GVariant *
bus_call (BusFixture         *f,
          const gchar        *object_path,
          const gchar        *interface_name,
          const gchar        *method_name,
          GVariant           *parameters,
          const GVariantType *reply_type)
{
  CallSlot slot = { 0 };
  const gchar *dest = g_dbus_connection_get_unique_name (f->server_conn);
  g_dbus_connection_call (f->client_conn, dest, object_path, interface_name, method_name,
                          parameters, reply_type, G_DBUS_CALL_FLAGS_NONE, 2000,
                          NULL, on_call_ready, &slot);

  gint64 deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
  while (!slot.done)
  {
    g_assert_cmpint (g_get_monotonic_time (), <, deadline);
    g_main_context_iteration (NULL, TRUE);
  }

  return slot.result;
}

static void
test_sni_window_id_type (void)
{
  BusFixture f;
  bus_setup (&f);

  g_autoptr(GVariant) res = bus_call (
    &f, SNI_OBJECT_PATH, "org.freedesktop.DBus.Properties", "Get",
    g_variant_new ("(ss)", SNI_INTERFACE, "WindowId"),
    G_VARIANT_TYPE ("(v)"));
  g_autoptr(GVariant) inner = NULL;
  g_variant_get (res, "(v)", &inner);
  g_assert_cmpstr (g_variant_get_type_string (inner), ==, "i");
  g_assert_cmpint (g_variant_get_int32 (inner), ==, 0);

  bus_teardown (&f);
}

static void
test_dbusmenu_get_group_properties (void)
{
  BusFixture f;
  bus_setup (&f);

  /* Empty ids returns all nodes; explicit ids filters to existing ones. */
  g_autoptr(GVariant) all_res = bus_call (
    &f, DBUSMENU_PATH, DBUSMENU_IFACE, "GetGroupProperties",
    g_variant_new ("(aias)", NULL, NULL),
    G_VARIANT_TYPE ("(a(ia{sv}))"));
  g_autoptr(GVariant) all_arr = g_variant_get_child_value (all_res, 0);
  g_assert_cmpuint (g_variant_n_children (all_arr), >=, 2);

  GVariantBuilder ids;
  g_variant_builder_init (&ids, G_VARIANT_TYPE ("ai"));
  g_variant_builder_add (&ids, "i", 0);
  g_variant_builder_add (&ids, "i", 999);
  g_autoptr(GVariant) filtered_res = bus_call (
    &f, DBUSMENU_PATH, DBUSMENU_IFACE, "GetGroupProperties",
    g_variant_new ("(@aias)", g_variant_builder_end (&ids), NULL),
    G_VARIANT_TYPE ("(a(ia{sv}))"));
  g_autoptr(GVariant) filtered_arr = g_variant_get_child_value (filtered_res, 0);
  g_assert_cmpuint (g_variant_n_children (filtered_arr), ==, 1);

  bus_teardown (&f);
}

static void
test_dbusmenu_about_to_show_group (void)
{
  BusFixture f;
  bus_setup (&f);

  GVariantBuilder ids;
  g_variant_builder_init (&ids, G_VARIANT_TYPE ("ai"));
  g_variant_builder_add (&ids, "i", 0);
  g_variant_builder_add (&ids, "i", 1);
  g_variant_builder_add (&ids, "i", 999);

  g_autoptr(GVariant) res = bus_call (
    &f, DBUSMENU_PATH, DBUSMENU_IFACE, "AboutToShowGroup",
    g_variant_new ("(@ai)", g_variant_builder_end (&ids)),
    G_VARIANT_TYPE ("(aiai)"));
  g_autoptr(GVariant) updates = g_variant_get_child_value (res, 0);
  g_autoptr(GVariant) errors = g_variant_get_child_value (res, 1);
  g_assert_cmpuint (g_variant_n_children (updates), ==, 0);
  g_assert_cmpuint (g_variant_n_children (errors), ==, 1);
  g_autoptr(GVariant) err0 = g_variant_get_child_value (errors, 0);
  g_assert_cmpint (g_variant_get_int32 (err0), ==, 999);

  bus_teardown (&f);
}

static void
test_sni_register_failure_skips_watcher (void)
{
  GTestDBus *dbus = g_test_dbus_new (G_TEST_DBUS_NONE);
  g_test_dbus_up (dbus);

  const gchar *addr = g_test_dbus_get_bus_address (dbus);
  GDBusConnectionFlags flags = G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                               G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION;
  ConnSlot srv_slot = { 0 };
  g_dbus_connection_new_for_address (addr, flags, NULL, NULL, on_bus_conn_ready, &srv_slot);

  gint64 deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
  while (!srv_slot.done)
  {
    g_assert_cmpint (g_get_monotonic_time (), <, deadline);
    g_main_context_iteration (NULL, TRUE);
  }

  GDBusConnection *srv = srv_slot.conn;
  GDBusNodeInfo *sni_info = g_dbus_node_info_new_for_xml (sni_introspection_xml, NULL);
  GDBusNodeInfo *menu_info = g_dbus_node_info_new_for_xml (dbusmenu_introspection_xml, NULL);
  const GDBusInterfaceVTable empty_vtable = { NULL };
  g_autoptr(GError) error = NULL;

  guint dummy_sni = g_dbus_connection_register_object (
    srv, SNI_OBJECT_PATH, sni_info->interfaces[0], &empty_vtable, NULL, NULL, &error);
  g_assert_no_error (error);
  g_assert_cmpuint (dummy_sni, !=, 0);

  guint dummy_menu = g_dbus_connection_register_object (
    srv, DBUSMENU_PATH, menu_info->interfaces[0], &empty_vtable, NULL, NULL, &error);
  g_assert_no_error (error);
  g_assert_cmpuint (dummy_menu, !=, 0);

  NimfxIndicator *ind = g_object_new (NIMFX_TYPE_INDICATOR, NULL);
  ind->active = TRUE;
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*failed to register SNI*");
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*failed to register dbusmenu*");
  nimfx_indicator_attach_bus (ind, g_object_ref (srv));
  g_test_assert_expected_messages ();

  g_assert_cmpuint (ind->sni_reg_id, ==, 0);
  g_assert_cmpuint (ind->dbusmenu_reg_id, ==, 0);
  g_assert_cmpuint (ind->sni_watcher_id, ==, 0);

  nimfx_service_stop (NIMFX_SERVICE (ind));
  g_object_unref (ind);
  g_dbus_connection_unregister_object (srv, dummy_sni);
  g_dbus_connection_unregister_object (srv, dummy_menu);
  g_dbus_node_info_unref (sni_info);
  g_dbus_node_info_unref (menu_info);
  g_dbus_connection_close_sync (srv, NULL, NULL);
  g_object_unref (srv);
  g_test_dbus_down (dbus);
  g_object_unref (dbus);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  nimfx_test_register_engine (module_register_type, module_get_type);
  g_test_add_func ("/indicator/service/sni_window_id_type", test_sni_window_id_type);
  g_test_add_func ("/indicator/service/dbusmenu_get_group_properties",
                   test_dbusmenu_get_group_properties);
  g_test_add_func ("/indicator/service/dbusmenu_about_to_show_group",
                   test_dbusmenu_about_to_show_group);
  g_test_add_func ("/indicator/service/sni_register_failure_skips_watcher",
                   test_sni_register_failure_skips_watcher);
  return g_test_run ();
}

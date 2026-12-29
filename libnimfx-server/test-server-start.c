/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-server-start.c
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

#include "nimfx-server-private.h"
#include "nimfx-service.h"
#include "nimfx-test-schemas.h"

static gboolean saw_start = FALSE;

typedef struct
{
  NimfxService parent_instance;
} TestPopupService;

typedef struct
{
  NimfxServiceClass parent_class;
} TestPopupServiceClass;

static void test_popup_iface_init (NimfxPopupInterface *iface);
G_DEFINE_TYPE_WITH_CODE (TestPopupService, test_popup_service, NIMFX_TYPE_SERVICE,
                         G_IMPLEMENT_INTERFACE (NIMFX_TYPE_POPUP, test_popup_iface_init))

static const gchar *
test_popup_get_id (G_GNUC_UNUSED NimfxService *service)
{
  return "test-popup";
}

static gboolean
test_popup_is_active (G_GNUC_UNUSED NimfxService *service)
{
  return saw_start;
}

static gboolean
test_popup_start (G_GNUC_UNUSED NimfxService *service)
{
  g_assert_cmpstr (g_getenv ("WAYLAND_SOCKET"), ==, "99");
  saw_start = TRUE;
  return TRUE;
}

static void
test_popup_stop (G_GNUC_UNUSED NimfxService *service)
{
}

static void
test_popup_iface_init (G_GNUC_UNUSED NimfxPopupInterface *iface)
{
}

static void
test_popup_service_init (G_GNUC_UNUSED TestPopupService *self)
{
}

static void
test_popup_service_class_init (TestPopupServiceClass *class)
{
  NimfxServiceClass *service_class = NIMFX_SERVICE_CLASS (class);

  service_class->get_id    = test_popup_get_id;
  service_class->start     = test_popup_start;
  service_class->stop      = test_popup_stop;
  service_class->is_active = test_popup_is_active;
}

static void
test_server_start_preserves_wayland_socket (void)
{
  NimfxServer      *server = g_object_new (NIMFX_TYPE_SERVER, NULL);
  TestPopupService *popup  = g_object_new (test_popup_service_get_type (), NULL);

  saw_start = FALSE;
  g_ptr_array_add (server->priv->services, popup);
  g_setenv ("WAYLAND_SOCKET", "99", TRUE);

  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*cannot be loaded*");
  g_assert_true (nimfx_server_start (server));
  g_test_assert_expected_messages ();
  g_assert_true (saw_start);
  g_assert_cmpstr (g_getenv ("WAYLAND_SOCKET"), ==, "99");

  g_unsetenv ("WAYLAND_SOCKET");
  g_object_unref (server);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
  gchar *schema_dir = nimfx_test_use_schemas (SCHEMA_SRCDIR);
  g_test_add_func ("/server/start-preserves-wayland-socket",
                   test_server_start_preserves_wayland_socket);
  gint status = g_test_run ();
  nimfx_test_remove_schemas (schema_dir);
  return status;
}

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "nimfx-nim.h"
#include "nimfx-connection.h"
#include <errno.h>
#include <fcntl.h>
#include <gio/gunixsocketaddress.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

G_DEFINE_DYNAMIC_TYPE (NimfxNim, nimfx_nim, NIMFX_TYPE_SERVICE);

static const gchar *
nimfx_nim_get_id (G_GNUC_UNUSED NimfxService *service)
{
  return "nimfx-nim";
}

static void
on_connection_closed (NimfxConnection *connection,
                      gpointer         user_data)
{
  /* This frees the connection. */
  g_ptr_array_remove_fast (NIMFX_NIM (user_data)->connections, connection);
}

static gboolean
on_new_connection (G_GNUC_UNUSED GSocketService *service,
                   GSocketConnection            *socket_connection,
                   G_GNUC_UNUSED GObject        *source_object,
                   NimfxNim                     *nim)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* GSocketConnection closes its own socket after this signal. */
  gint fd = fcntl (g_socket_get_fd (g_socket_connection_get_socket (socket_connection)),
                   F_DUPFD_CLOEXEC, 0);

  if (fd < 0)
  {
    g_warning ("A program cannot connect: %s", g_strerror (errno));
    return TRUE;
  }

#ifdef SO_PEERCRED
  struct ucred cred;
  socklen_t    cred_len = sizeof cred;

  if (getsockopt (fd, SOL_SOCKET, SO_PEERCRED, &cred, &cred_len) != 0 ||
      cred_len != sizeof cred || (cred.uid != geteuid () && cred.uid != 0))
  {
    g_warning ("Rejected connection with unverified or mismatched peer credentials");
    close (fd);
    return TRUE;
  }
#endif

  g_ptr_array_add (nim->connections, nimfx_connection_new (fd, on_connection_closed, nim));

  return TRUE;
}

static gboolean
nimfx_nim_is_active (NimfxService *service)
{
  return NIMFX_NIM (service)->service != NULL;
}

static gboolean
nimfx_nim_start (NimfxService *service)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxNim *nim = NIMFX_NIM (service);

  if (nim->service)
    return TRUE;

  g_autofree gchar *path = nimfx_get_socket_path ();

  /* Clients need room for the terminating NUL in sun_path. */
  if (strlen (path) >= G_SIZEOF_MEMBER (struct sockaddr_un, sun_path))
  {
    g_critical ("The socket path is too long: %s", path);
    return FALSE;
  }

  g_autoptr(GSocketAddress) address = g_unix_socket_address_new (path);
  g_autoptr(GError)         error   = NULL;

  nim->service = g_socket_service_new ();

  if (!g_socket_listener_add_address (G_SOCKET_LISTENER (nim->service), address,
                                      G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT,
                                      NULL, NULL, &error))
  {
    g_critical ("Programs cannot connect to %s: %s", path, error->message);
    g_clear_object (&nim->service);
    return FALSE;
  }

  g_chmod (path, 0600);
  g_signal_connect (nim->service, "incoming", G_CALLBACK (on_new_connection), nim);
  g_socket_service_start (nim->service);

  return TRUE;
}

static void
nimfx_nim_stop (NimfxService *service)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxNim *nim = NIMFX_NIM (service);

  if (nim->service)
  {
    g_signal_handlers_disconnect_by_data (nim->service, nim);
    g_socket_service_stop (nim->service);
    g_socket_listener_close (G_SOCKET_LISTENER (nim->service));
    g_clear_object (&nim->service);
  }

  g_ptr_array_set_size (nim->connections, 0);
}

static void
nimfx_nim_init (NimfxNim *nim)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nim->connections = g_ptr_array_new_with_free_func ((GDestroyNotify) nimfx_connection_free);
}

static void
nimfx_nim_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_nim_stop (NIMFX_SERVICE (object));
  g_ptr_array_unref (NIMFX_NIM (object)->connections);

  G_OBJECT_CLASS (nimfx_nim_parent_class)->finalize (object);
}

static void
nimfx_nim_class_init (NimfxNimClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GObjectClass      *object_class  = G_OBJECT_CLASS (class);
  NimfxServiceClass *service_class = NIMFX_SERVICE_CLASS (class);

  service_class->get_id    = nimfx_nim_get_id;
  service_class->start     = nimfx_nim_start;
  service_class->stop      = nimfx_nim_stop;
  service_class->is_active = nimfx_nim_is_active;

  object_class->finalize = nimfx_nim_finalize;
}

static void
nimfx_nim_class_finalize (G_GNUC_UNUSED NimfxNimClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

void
module_register_type (GTypeModule *type_module)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  nimfx_nim_register_type (type_module);
}

GType
module_get_type (void)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return nimfx_nim_get_type ();
}

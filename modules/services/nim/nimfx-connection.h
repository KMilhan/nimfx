/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#ifndef __NIMFX_CONNECTION_H__
#define __NIMFX_CONNECTION_H__

#include <glib.h>
#include "nimfx-protocol-private.h"

G_BEGIN_DECLS

/* One program. It can have many contexts. */
typedef struct _NimfxConnection NimfxConnection;

typedef void (* NimfxConnectionClosed) (NimfxConnection *connection,
                                        gpointer         user_data);

NimfxConnection *nimfx_connection_new  (gint                   fd,
                                        NimfxConnectionClosed  closed,
                                        gpointer               user_data);
void             nimfx_connection_free (NimfxConnection       *connection);
void             nimfx_connection_send (NimfxConnection       *connection,
                                        GByteArray            *message);

G_END_DECLS

#endif /* __NIMFX_CONNECTION_H__ */

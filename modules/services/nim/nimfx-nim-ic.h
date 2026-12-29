/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#ifndef __NIMFX_NIM_IC_H__
#define __NIMFX_NIM_IC_H__

#include <nimfx-modules.h>
#include "nimfx-connection.h"

G_BEGIN_DECLS

#define NIMFX_TYPE_NIM_IC             (nimfx_nim_ic_get_type ())
#define NIMFX_NIM_IC(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_NIM_IC, NimfxNimIC))
#define NIMFX_NIM_IC_CLASS(class)     (G_TYPE_CHECK_CLASS_CAST ((class), NIMFX_TYPE_NIM_IC, NimfxNimICClass))
#define NIMFX_IS_NIM_IC(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_NIM_IC))
#define NIMFX_IS_NIM_IC_CLASS(class)  (G_TYPE_CHECK_CLASS_TYPE ((class), NIMFX_TYPE_NIM_IC))
#define NIMFX_NIM_IC_GET_CLASS(obj)   (G_TYPE_INSTANCE_GET_CLASS ((obj), NIMFX_TYPE_NIM_IC, NimfxNimICClass))

typedef struct _NimfxNimIC      NimfxNimIC;
typedef struct _NimfxNimICClass NimfxNimICClass;

struct _NimfxNimICClass
{
  NimfxServiceICClass parent_class;
};

struct _NimfxNimIC
{
  NimfxServiceIC   parent_instance;
  NimfxConnection *connection;   /* It owns this context. */
  guint16          icid;
  GQueue           replies;      /* The answers that are not sent yet, in order */
  GByteArray      *active_reply; /* Reply of a synchronous request running now */
};

GType       nimfx_nim_ic_get_type       (void) G_GNUC_CONST;
NimfxNimIC *nimfx_nim_ic_new            (guint16          icid,
                                         NimfxConnection *connection);
void        nimfx_nim_ic_handle_message (NimfxNimIC      *nic,
                                         NimfxMessage    *message);

G_END_DECLS

#endif /* __NIMFX_NIM_IC_H__ */

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#ifndef __NIMFX_NIM_H__
#define __NIMFX_NIM_H__

#include <gio/gio.h>
#include <nimfx-modules.h>

G_BEGIN_DECLS

#define NIMFX_TYPE_NIM               (nimfx_nim_get_type ())
#define NIMFX_NIM(object)            (G_TYPE_CHECK_INSTANCE_CAST ((object), NIMFX_TYPE_NIM, NimfxNim))
#define NIMFX_NIM_CLASS(class)       (G_TYPE_CHECK_CLASS_CAST ((class), NIMFX_TYPE_NIM, NimfxNimClass))
#define NIMFX_IS_NIM(object)         (G_TYPE_CHECK_INSTANCE_TYPE ((object), NIMFX_TYPE_NIM))
#define NIMFX_IS_NIM_CLASS(class)    (G_TYPE_CHECK_CLASS_TYPE ((class), NIMFX_TYPE_NIM))
#define NIMFX_NIM_GET_CLASS(object)  (G_TYPE_INSTANCE_GET_CLASS ((object), NIMFX_TYPE_NIM, NimfxNimClass))

typedef struct _NimfxNim      NimfxNim;
typedef struct _NimfxNimClass NimfxNimClass;

/* The service for the programs that use libnimfx. */
struct _NimfxNim
{
  NimfxService parent_instance;

  GSocketService *service;
  GPtrArray      *connections;
};

struct _NimfxNimClass
{
  NimfxServiceClass parent_class;
};

GType nimfx_nim_get_type (void) G_GNUC_CONST;

G_END_DECLS

#endif /* __NIMFX_NIM_H__ */

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#ifndef __NIMFX_SETTINGS_STATUS_H__
#define __NIMFX_SETTINGS_STATUS_H__

#include <gtk/gtk.h>
#include "nimfx-doctor-checks.h"

G_BEGIN_DECLS

/* A page that shows the results of nimfx-doctor, with a button for each change that
 * nimfx-doctor can make. */
#define NIMFX_TYPE_SETTINGS_STATUS (nimfx_settings_status_get_type ())
G_DECLARE_FINAL_TYPE (NimfxSettingsStatus, nimfx_settings_status, NIMFX, SETTINGS_STATUS, GtkBox)

/* Runs in another thread. This is nimfx_doctor_run () except in tests. */
typedef NimfxDoctorReport *(*NimfxSettingsStatusRun) (const gchar       *system_root,
                                                      NimfxDoctorChanges changes);

GtkWidget *nimfx_settings_status_new (NimfxSettingsStatusRun run);

G_END_DECLS

#endif /* __NIMFX_SETTINGS_STATUS_H__ */

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#ifndef __NIMFX_DOCTOR_CHECKS_H__
#define __NIMFX_DOCTOR_CHECKS_H__

#include <glib.h>

typedef enum
{
  NIMFX_DOCTOR_OK,
  NIMFX_DOCTOR_NOTE,   /* Only a part of the programs or languages needs it. */
  NIMFX_DOCTOR_FIXED,  /* This run has solved the problem. */
  NIMFX_DOCTOR_LOGIN,  /* A new login solves the problem. */
  NIMFX_DOCTOR_PROBLEM
} NimfxDoctorState;

/* What nimfx_doctor_run () can change */
typedef enum
{
  NIMFX_DOCTOR_START_SERVER      = 1 << 0,
  NIMFX_DOCTOR_SELECT_FOR_LOGIN  = 1 << 1,
  NIMFX_DOCTOR_START_AT_LOGIN    = 1 << 2,
  NIMFX_DOCTOR_SELECT_IN_DESKTOP = 1 << 3,
  NIMFX_DOCTOR_TURN_OFF_OTHERS   = 1 << 4,
  NIMFX_DOCTOR_ALL_CHANGES       = (1 << 5) - 1
} NimfxDoctorChanges;

typedef struct
{
  NimfxDoctorState   state;
  gchar             *title;
  gchar             *advice; /* NULL, or one or more lines */
  NimfxDoctorChanges change; /* The change that solves the problem, or 0 */
  const gchar       *action; /* What the change does, as the text of a button */
  gchar             *file;   /* The file that the user has to change, or NULL */
} NimfxDoctorResult;

typedef struct
{
  gchar     *session;     /* For example "Nimfx 1.4.19, GNOME on Wayland" */
  GPtrArray *results;
  guint      n_problems;  /* That are left */
  guint      n_fixable;   /* How many of them have a change */
  gboolean   needs_login;
} NimfxDoctorReport;

/* Makes only the changes that the caller names. This takes up to some seconds. The
 * system files are below system_root, which is "" except in tests. */
NimfxDoctorReport *nimfx_doctor_run            (const gchar             *system_root,
                                                NimfxDoctorChanges       changes);
gchar             *nimfx_doctor_report_to_text (const NimfxDoctorReport *report);
const gchar       *nimfx_doctor_state_get_name (NimfxDoctorState         state);
void               nimfx_doctor_report_free    (NimfxDoctorReport       *report);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (NimfxDoctorReport, nimfx_doctor_report_free)

#endif /* __NIMFX_DOCTOR_CHECKS_H__ */

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-mozc-helper.h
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

#ifndef __NIMFX_MOZC_HELPER_H__
#define __NIMFX_MOZC_HELPER_H__

#include <glib.h>
#include "nimfx-mozc-sexp.h"

G_BEGIN_DECLS

#define NIMFX_MOZC_HELPER_ERROR (nimfx_mozc_helper_error_quark ())

/**
 * NimfxMozcHelperError:
 * @NIMFX_MOZC_HELPER_ERROR_NOT_FOUND: the helper program is not installed
 * @NIMFX_MOZC_HELPER_ERROR_FAILED: the helper does not work; the next attempt
 *   waits for the retry delay, so Japanese input stays off until then
 * @NIMFX_MOZC_HELPER_ERROR_LOST: the helper exited; the next key starts it again
 * @NIMFX_MOZC_HELPER_ERROR_STARTING: the helper needs more time than one key can
 *   wait; keys work as soon as it is ready
 * @NIMFX_MOZC_HELPER_ERROR_BUSY: a key waited too long while the helper was
 *   processing several commands
 */
typedef enum
{
  NIMFX_MOZC_HELPER_ERROR_NOT_FOUND,
  NIMFX_MOZC_HELPER_ERROR_FAILED,
  NIMFX_MOZC_HELPER_ERROR_LOST,
  NIMFX_MOZC_HELPER_ERROR_STARTING,
  NIMFX_MOZC_HELPER_ERROR_BUSY
} NimfxMozcHelperError;

/* One mozc_emacs_helper process for all input contexts. It answers one command
 * after the other. Nothing here waits for it, so a slow Mozc delays only the
 * programs that use it. */
typedef struct _NimfxMozcHelper NimfxMozcHelper;

/* What one input context types in Japanese. */
typedef struct _NimfxMozcSession NimfxMozcSession;

/* Called from the main loop. If reply is NULL, the helper does not know the text
 * of the session any more. */
typedef void (* NimfxMozcReplyFunc) (const NimfxMozcSexp *reply,
                                     const GError        *error,
                                     gpointer             user_data);

GQuark            nimfx_mozc_helper_error_quark (void);
NimfxMozcHelper  *nimfx_mozc_helper_new         (const gchar        *program,
                                                 gint                key_timeout_ms,
                                                 gint                start_timeout_ms,
                                                 gint                retry_delay_ms);
void              nimfx_mozc_helper_free        (NimfxMozcHelper    *helper);

NimfxMozcSession *nimfx_mozc_session_new        (NimfxMozcHelper    *helper);
void              nimfx_mozc_session_free       (NimfxMozcSession   *session);
gboolean          nimfx_mozc_session_is_open    (NimfxMozcSession   *session);
gboolean          nimfx_mozc_session_send_key   (NimfxMozcSession   *session,
                                                 const gchar        *tokens,
                                                 NimfxMozcReplyFunc  callback,
                                                 gpointer            user_data,
                                                 GError            **error);
gboolean          nimfx_mozc_session_cancel     (NimfxMozcSession   *session);

G_END_DECLS

#endif /* __NIMFX_MOZC_HELPER_H__ */

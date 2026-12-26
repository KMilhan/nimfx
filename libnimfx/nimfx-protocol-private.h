/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-protocol-private.h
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

#ifndef __NIMFX_PROTOCOL_PRIVATE_H__
#define __NIMFX_PROTOCOL_PRIVATE_H__

#include <glib.h>

G_BEGIN_DECLS

/*
 * The protocol between a program and the server
 *
 * Both send messages over a Unix socket. A message is a NimfxHeader and a body.
 * All numbers have a fixed width and the byte order of the machine. A text is
 * its length as a 32-bit number and then that many bytes of UTF-8.
 *
 * The first message of a program is HELLO, which names the lowest and the
 * highest version that the program knows. The server answers HELLO_REPLY with
 * the highest version that both know, or with 0 and then closes the connection.
 * A change that the other side cannot skip needs a new version. The server skips
 * unknown requests and programs skip unknown actions, so new ones do not.
 *
 * The serial number of both greetings is NIMFX_PROTOCOL_MAGIC. Programs that run
 * during an upgrade keep the old library, and the library from before the greeting
 * waits without a limit. With the number in the header, each side can close such a
 * connection before the body arrives. The old server does the same, because it
 * reads the number as the length of a message that must be empty.
 *
 * The server answers a request that has a serial number with exactly one REPLY.
 * That REPLY also has everything that the program must do because of the request,
 * so one key press needs one round trip. Requests with the serial number 0 get
 * no answer. If the server has something to do for the program at another time,
 * for example after a click on a candidate, it sends an EVENT.
 */

#define NIMFX_PROTOCOL_MAGIC       0x58464d4e /* "NMFX" */
#define NIMFX_PROTOCOL_MIN_VERSION 1
#define NIMFX_PROTOCOL_MAX_VERSION 1

#define NIMFX_MAX_HELLO_LENGTH     256
#define NIMFX_MAX_TEXT_LENGTH      (1024 * 1024)
#define NIMFX_MAX_BODY_LENGTH      (4 * 1024 * 1024)

typedef enum
{
  /* From a program. The comments show the body. */
  NIMFX_MESSAGE_HELLO = 1,           /* uint16 lowest, uint16 highest version */
  NIMFX_MESSAGE_CREATE_CONTEXT,
  NIMFX_MESSAGE_DESTROY_CONTEXT,
  NIMFX_MESSAGE_FILTER_EVENT,        /* uint32 type, state, keyval, keycode, NimfxSurrounding;
                                      * with NIMFX_SURROUNDING_TEXT: text, int32 cursor */
  NIMFX_MESSAGE_RESET,
  NIMFX_MESSAGE_FOCUS_IN,
  NIMFX_MESSAGE_FOCUS_OUT,
  NIMFX_MESSAGE_SET_CURSOR_LOCATION, /* int32 x, y, width, height */
  NIMFX_MESSAGE_SET_USE_PREEDIT,     /* uint32 */
  NIMFX_MESSAGE_SET_PASSWORD_MODE,   /* uint32 */

  /* From the server */
  NIMFX_MESSAGE_HELLO_REPLY = 0x100, /* uint16 version, text package version */
  NIMFX_MESSAGE_REPLY,               /* uint32 NimfxStatus, actions */
  NIMFX_MESSAGE_EVENT                /* actions */
} NimfxMessageType;

typedef enum
{
  NIMFX_SURROUNDING_UNKNOWN,         /* The server may ask for the text. */
  NIMFX_SURROUNDING_NONE,            /* The program does not give the text. */
  NIMFX_SURROUNDING_TEXT
} NimfxSurrounding;

typedef enum
{
  NIMFX_STATUS_NOT_HANDLED,          /* The program uses the key itself. */
  NIMFX_STATUS_HANDLED,
  NIMFX_STATUS_NEEDS_SURROUNDING,    /* Send the key again with a NimfxSurrounding. */
  NIMFX_STATUS_UNSUPPORTED
} NimfxStatus;

/* An action is a uint16 type, a uint16 that is 0, the uint32 length of its data
 * and the data. */
typedef enum
{
  NIMFX_ACTION_PREEDIT_START = 1,
  NIMFX_ACTION_PREEDIT_CHANGED,      /* text, int32 cursor, and for each attribute
                                      * uint32 type, start, end */
  NIMFX_ACTION_PREEDIT_END,
  NIMFX_ACTION_COMMIT,               /* text */
  NIMFX_ACTION_DELETE_SURROUNDING,   /* int32 offset, int32 number of characters */
  NIMFX_ACTION_BEEP
} NimfxActionType;

typedef struct
{
  guint32 length; /* of the body */
  guint16 type;
  guint16 icid;
  guint32 serial;
} NimfxHeader;

/* Reads numbers and texts one after the other. After a value that is not there
 * or not valid, failed is TRUE and all further values are 0 or NULL. */
typedef struct
{
  const guint8 *data;
  gsize         left;
  gboolean      failed;
} NimfxReader;

typedef struct
{
  guint16     type;
  guint16     icid;
  guint32     serial;
  NimfxReader body;
  guint8      data[];
} NimfxMessage;

/* Splits the byte stream of a socket into messages and never waits. */
typedef struct
{
  gint        fd;
  gboolean    broken;
  gboolean    greeted; /* The first message has arrived. */
  GByteArray *input;
  gsize       input_start;
  GByteArray *output;
  gsize       output_start;
} NimfxChannel;

GByteArray   *nimfx_message_new       (guint16       type,
                                       guint16       icid,
                                       guint32       serial);
void          nimfx_message_free      (NimfxMessage *message);

void          nimfx_put_uint16        (GByteArray   *bytes,
                                       guint16       value);
void          nimfx_put_uint32        (GByteArray   *bytes,
                                       guint32       value);
void          nimfx_put_text          (GByteArray   *bytes,
                                       const gchar  *text);
guint         nimfx_begin_action      (GByteArray   *bytes,
                                       guint16       type);
void          nimfx_end_action        (GByteArray   *bytes,
                                       guint         start);

void          nimfx_reader_init       (NimfxReader  *reader,
                                       gconstpointer data,
                                       gsize         length);
guint16       nimfx_get_uint16        (NimfxReader  *reader);
guint32       nimfx_get_uint32        (NimfxReader  *reader);
gchar        *nimfx_get_text          (NimfxReader  *reader);
gboolean      nimfx_get_action        (NimfxReader  *reader,
                                       guint16      *type,
                                       NimfxReader  *data);

NimfxChannel *nimfx_channel_new       (gint          fd);
void          nimfx_channel_free      (NimfxChannel *channel);
gboolean      nimfx_channel_send      (NimfxChannel *channel,
                                       GByteArray   *message);
gboolean      nimfx_channel_flush     (NimfxChannel *channel);
gboolean      nimfx_channel_has_output (NimfxChannel *channel);
void          nimfx_channel_receive   (NimfxChannel *channel);
NimfxMessage *nimfx_channel_take      (NimfxChannel *channel);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (NimfxMessage, nimfx_message_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC (NimfxChannel, nimfx_channel_free)

G_END_DECLS

#endif /* __NIMFX_PROTOCOL_PRIVATE_H__ */

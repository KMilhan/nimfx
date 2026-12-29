/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#include "nimfx-profile-private.h"
#include "nimfx-nim-ic.h"
#include <string.h>

G_DEFINE_TYPE (NimfxNimIC, nimfx_nim_ic, NIMFX_TYPE_SERVICE_IC);

/* Returns the answer to a request, or NULL if the program does not want one. What
 * the program has to do because of the request goes into this message too. */
static GByteArray *
begin_reply (NimfxNimIC *nic,
             guint32     serial)
{
  if (serial == 0)
    return NULL;

  GByteArray *reply = nimfx_message_new (NIMFX_MESSAGE_REPLY, nic->icid, serial);

  nimfx_put_uint32 (reply, NIMFX_STATUS_NOT_HANDLED);
  g_queue_push_tail (&nic->replies, reply);

  return reply;
}

static void
send_reply (NimfxNimIC *nic,
            GByteArray *reply,
            guint32     status)
{
  if (reply == NULL || !g_queue_remove (&nic->replies, reply))
    return;

  memcpy (reply->data + sizeof (NimfxHeader), &status, sizeof status);
  if (nic->connection)
    nimfx_connection_send (nic->connection, reply);
  else
    g_byte_array_unref (reply);
}

/* An action belongs to the active synchronous request, or else the oldest
 * unanswered request (the key the engine works on). Otherwise it goes as an event. */
static GByteArray *
begin_message (NimfxNimIC *nic)
{
  GByteArray *reply = nic->active_reply ? nic->active_reply : g_queue_peek_head (&nic->replies);

  return reply ? reply : nimfx_message_new (NIMFX_MESSAGE_EVENT, nic->icid, 0);
}

static void
end_message (NimfxNimIC *nic,
             GByteArray *message)
{
  if (nic->active_reply == NULL && g_queue_is_empty (&nic->replies))
  {
    if (nic->connection)
      nimfx_connection_send (nic->connection, message);
    else
      g_byte_array_unref (message);
  }
}

static void
send_simple_action (NimfxServiceIC *ic,
                    guint16         type)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_SERVER_EMIT, type);
  NimfxNimIC *nic     = NIMFX_NIM_IC (ic);
  GByteArray *message = begin_message (nic);

  nimfx_end_action (message, nimfx_begin_action (message, type));
  end_message (nic, message);
}

static void
nimfx_nim_ic_emit_commit (NimfxServiceIC *ic,
                          const gchar    *text)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_SERVER_EMIT, NIMFX_ACTION_COMMIT);
  NimfxNimIC *nic     = NIMFX_NIM_IC (ic);
  GByteArray *message = begin_message (nic);
  guint       action  = nimfx_begin_action (message, NIMFX_ACTION_COMMIT);

  nimfx_put_text (message, text);
  nimfx_end_action (message, action);
  end_message (nic, message);
}

static void
nimfx_nim_ic_emit_preedit_start (NimfxServiceIC *ic)
{
  send_simple_action (ic, NIMFX_ACTION_PREEDIT_START);
}

static void
nimfx_nim_ic_emit_preedit_changed (NimfxServiceIC    *ic,
                                   const gchar       *preedit_string,
                                   NimfxPreeditAttr **attrs,
                                   gint               cursor_pos)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_SERVER_EMIT, NIMFX_ACTION_PREEDIT_CHANGED);
  NimfxNimIC *nic     = NIMFX_NIM_IC (ic);
  GByteArray *message = begin_message (nic);
  guint       action  = nimfx_begin_action (message, NIMFX_ACTION_PREEDIT_CHANGED);

  nimfx_put_text (message, preedit_string);
  nimfx_put_uint32 (message, cursor_pos);
  for (gsize i = 0; attrs[i]; i++)
  {
    nimfx_put_uint32 (message, attrs[i]->type);
    nimfx_put_uint32 (message, attrs[i]->start_index);
    nimfx_put_uint32 (message, attrs[i]->end_index);
  }
  nimfx_end_action (message, action);
  end_message (nic, message);
}

static void
nimfx_nim_ic_emit_preedit_end (NimfxServiceIC *ic)
{
  send_simple_action (ic, NIMFX_ACTION_PREEDIT_END);
}

static void
nimfx_nim_ic_emit_delete_surrounding (NimfxServiceIC *ic,
                                      gint            offset,
                                      gint            n_chars)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_SERVER_EMIT, NIMFX_ACTION_DELETE_SURROUNDING);
  NimfxNimIC *nic     = NIMFX_NIM_IC (ic);
  GByteArray *message = begin_message (nic);
  guint       action  = nimfx_begin_action (message, NIMFX_ACTION_DELETE_SURROUNDING);

  nimfx_put_uint32 (message, offset);
  nimfx_put_uint32 (message, n_chars);
  nimfx_end_action (message, action);
  end_message (nic, message);
}

static void
nimfx_nim_ic_emit_beep (NimfxServiceIC *ic)
{
  send_simple_action (ic, NIMFX_ACTION_BEEP);
}

static void
on_event_filtered (NimfxServiceIC *ic,
                   gboolean        handled,
                   gpointer        reply)
{
  send_reply (NIMFX_NIM_IC (ic), reply,
              handled ? NIMFX_STATUS_HANDLED : NIMFX_STATUS_NOT_HANDLED);
}

static void
filter_event (NimfxNimIC  *nic,
              GByteArray  *reply,
              NimfxReader *body)
{
  NimfxServiceIC *ic    = NIMFX_SERVICE_IC (nic);
  NimfxEventType  type  = nimfx_get_uint32 (body);
  NimfxEvent      event = { 0 };

  event.key.type             = type == NIMFX_EVENT_KEY_REPEAT ? NIMFX_EVENT_KEY_PRESS : type;
  event.key.state            = nimfx_get_uint32 (body);
  event.key.keyval           = nimfx_get_uint32 (body);
  event.key.hardware_keycode = nimfx_get_uint32 (body);

  NimfxSurrounding  surrounding = nimfx_get_uint32 (body);
  g_autofree gchar *text        = NULL;
  gint              cursor      = 0;

  if (surrounding == NIMFX_SURROUNDING_TEXT)
  {
    text   = nimfx_get_text (body);
    cursor = (gint) nimfx_get_uint32 (body);
  }

  if (body->failed || (event.key.type != NIMFX_EVENT_KEY_PRESS &&
                       event.key.type != NIMFX_EVENT_KEY_RELEASE))
  {
    send_reply (nic, reply, NIMFX_STATUS_UNSUPPORTED);
    return;
  }

  if (surrounding == NIMFX_SURROUNDING_UNKNOWN && reply &&
      nimfx_service_ic_needs_surrounding (ic, &event))
  {
    send_reply (nic, reply, NIMFX_STATUS_NEEDS_SURROUNDING);
    return;
  }

  nimfx_service_ic_set_surrounding (ic, text, -1, cursor);
  event.key.type = type;
  nimfx_service_ic_filter_event (ic, &event, on_event_filtered, reply);
}

void
nimfx_nim_ic_handle_message (NimfxNimIC   *nic,
                             NimfxMessage *message)
{
  g_debug (G_STRLOC ": %s: %d", G_STRFUNC, message->type);

  g_autoptr(GObject)    retained  = g_object_ref (G_OBJECT (nic));
  NimfxServiceIC       *ic        = NIMFX_SERVICE_IC (nic);
  NimfxReader          *body      = &message->body;
  GByteArray           *reply     = begin_reply (nic, message->serial);
  g_autoptr(GByteArray) reply_ref = reply ? g_byte_array_ref (reply) : NULL;
  NimfxStatus           status    = NIMFX_STATUS_HANDLED;
  gboolean              value;

  switch (message->type)
  {
    case NIMFX_MESSAGE_FILTER_EVENT:
      filter_event (nic, reply, body);
      return;
    case NIMFX_MESSAGE_RESET:
      nimfx_service_ic_reset (ic);
      break;
    case NIMFX_MESSAGE_FOCUS_IN:
      nimfx_service_ic_focus_in (ic);
      break;
    case NIMFX_MESSAGE_FOCUS_OUT:
      nimfx_service_ic_focus_out (ic);
      break;
    case NIMFX_MESSAGE_SET_CURSOR_LOCATION:
    {
      NimfxRectangle area;

      area.x      = (gint) nimfx_get_uint32 (body);
      area.y      = (gint) nimfx_get_uint32 (body);
      area.width  = (gint) nimfx_get_uint32 (body);
      area.height = (gint) nimfx_get_uint32 (body);
      if (!body->failed)
        nimfx_service_ic_set_cursor_location (ic, &area);
      break;
    }
    case NIMFX_MESSAGE_SET_USE_PREEDIT:
      value = nimfx_get_uint32 (body) != 0;
      if (!body->failed)
      {
        nic->active_reply = reply;
        nimfx_service_ic_set_use_preedit (ic, value);
        nic->active_reply = NULL;
      }
      break;
    case NIMFX_MESSAGE_SET_PASSWORD_MODE:
      value = nimfx_get_uint32 (body) != 0;
      if (!body->failed)
        nimfx_service_ic_set_password_mode (ic, value);
      break;
    case NIMFX_MESSAGE_CREATE_CONTEXT:
    case NIMFX_MESSAGE_DESTROY_CONTEXT:
      /* The connection does this. */
      break;
    default:
      g_debug ("A request of type %d is not supported", message->type);
      status = NIMFX_STATUS_UNSUPPORTED;
      break;
  }

  /* A request that is too short has changed nothing. */
  send_reply (nic, reply, body->failed ? NIMFX_STATUS_UNSUPPORTED : status);
}

NimfxNimIC *
nimfx_nim_ic_new (guint16          icid,
                  NimfxConnection *connection)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxNimIC *nic = g_object_new (NIMFX_TYPE_NIM_IC, NULL);

  nic->connection = connection;
  nic->icid       = icid;

  return nic;
}

static void
nimfx_nim_ic_dispose (GObject *object)
{
  NimfxNimIC *nic = NIMFX_NIM_IC (object);

  G_OBJECT_CLASS (nimfx_nim_ic_parent_class)->dispose (object);

  nic->active_reply = NULL;
  nic->connection   = NULL;
  g_queue_clear_full (&nic->replies, (GDestroyNotify) g_byte_array_unref);
}

static void
nimfx_nim_ic_init (NimfxNimIC *nic)
{
  g_queue_init (&nic->replies);
}

static void
nimfx_nim_ic_class_init (NimfxNimICClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GObjectClass        *object_class = G_OBJECT_CLASS (class);
  NimfxServiceICClass *ic_class     = NIMFX_SERVICE_IC_CLASS (class);

  object_class->dispose = nimfx_nim_ic_dispose;

  ic_class->has_device_pixels       = TRUE;
  ic_class->emit_commit             = nimfx_nim_ic_emit_commit;
  ic_class->emit_preedit_start      = nimfx_nim_ic_emit_preedit_start;
  ic_class->emit_preedit_changed    = nimfx_nim_ic_emit_preedit_changed;
  ic_class->emit_preedit_end        = nimfx_nim_ic_emit_preedit_end;
  ic_class->emit_delete_surrounding = nimfx_nim_ic_emit_delete_surrounding;
  ic_class->emit_beep               = nimfx_nim_ic_emit_beep;
}

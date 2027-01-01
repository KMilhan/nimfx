/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-xim-pthdr.c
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

#include <X11/Xlib.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>

#undef DefaultRootWindow
#define DefaultRootWindow(d) ((Window) 1)

#include "IMdkit/i18nPtHdr.c"

static Xi18nClient test_client;
static int test_need_swap;
static int last_sent_opcode;
static long last_sent_length;
static unsigned char *last_sent_data;
static int on_incoming_return = 1;
static int on_incoming_calls;
static IMProtocol last_incoming;

int
_Xi18nNeedSwap (G_GNUC_UNUSED NimfxXim *xim, G_GNUC_UNUSED CARD16 connect_id)
{
  return test_need_swap;
}

void
_Xi18nSendMessage (G_GNUC_UNUSED NimfxXim *xim,
                   G_GNUC_UNUSED CARD16    connect_id,
                   CARD8                   major_opcode,
                   G_GNUC_UNUSED CARD8     minor_opcode,
                   unsigned char          *data,
                   long                    length)
{
  g_clear_pointer (&last_sent_data, g_free);
  last_sent_opcode = major_opcode;
  last_sent_length = length;
  if (data != NULL && length > 0)
    last_sent_data = g_memdup2 (data, (gsize) length);
}

void
_Xi18nSetEventMask (G_GNUC_UNUSED NimfxXim *xim, G_GNUC_UNUSED CARD16 connect_id,
                    G_GNUC_UNUSED CARD16 im_id, G_GNUC_UNUSED CARD16 ic_id,
                    G_GNUC_UNUSED CARD32 forward_mask, G_GNUC_UNUSED CARD32 sync_mask)
{
}

Xi18nClient *
_Xi18nFindClient (G_GNUC_UNUSED NimfxXim *xim, CARD16 connect_id)
{
  return connect_id == test_client.connect_id ? &test_client : NULL;
}

Bool
Xi18nXDisconnect (G_GNUC_UNUSED NimfxXim *xim, G_GNUC_UNUSED CARD16 connect_id)
{
  return True;
}

int
on_incoming_message (G_GNUC_UNUSED NimfxXim *xim, IMProtocol *data)
{
  on_incoming_calls++;
  last_incoming = *data;
  return on_incoming_return;
}

static CARD16
bswap16 (CARD16 v)
{
  return (CARD16) ((v >> 8) | (v << 8));
}

static void
setup_state (NimfxXim *xim)
{
  memset (xim, 0, sizeof (*xim));
  memset (&test_client, 0, sizeof (test_client));
  test_client.connect_id = 1;
  test_need_swap = 0;
  on_incoming_return = 1;
  on_incoming_calls = 0;
  memset (&last_incoming, 0, sizeof (last_incoming));
  g_clear_pointer (&last_sent_data, g_free);
  last_sent_opcode = 0;
  last_sent_length = 0;
}

static void
dispatch_msg (NimfxXim *xim, CARD8 major, CARD8 minor, const unsigned char *payload, size_t len)
{
  size_t total = sizeof (XimProtoHdr) + len;
  unsigned char *buf = g_malloc0 (total);
  XimProtoHdr *hdr = (XimProtoHdr *) buf;
  Bool del = True;

  hdr->major_opcode = major;
  hdr->minor_opcode = minor;
  hdr->length = (CARD16) (len / 4);
  if (len > 0 && payload != NULL)
    memcpy (hdr + 1, payload, len);

  last_sent_opcode = 0;
  _Xi18nMessageHandler (xim, 1, buf, &del);
  if (del)
    g_free (buf);
}

static void
test_truncated_payloads_all_opcodes (void)
{
  NimfxXim xim;
  setup_state (&xim);

  const struct {
    CARD8 major;
    CARD8 minor;
  } cases[] = {
    { XIM_CONNECT, 0 },
    { XIM_OPEN, 0 },
    { XIM_CLOSE, 0 },
    { XIM_QUERY_EXTENSION, 0 },
    { XIM_GET_IM_VALUES, 0 },
    { XIM_CREATE_IC, 0 },
    { XIM_SET_IC_VALUES, 0 },
    { XIM_GET_IC_VALUES, 0 },
    { XIM_SET_IC_FOCUS, 0 },
    { XIM_UNSET_IC_FOCUS, 0 },
    { XIM_DESTROY_IC, 0 },
    { XIM_RESET_IC, 0 },
    { XIM_FORWARD_EVENT, 0 },
    { XIM_EXTENSION, XIM_EXT_MOVE },
    { XIM_EXTENSION, XIM_EXT_FORWARD_KEYEVENT },
    { XIM_SYNC, 0 },
    { XIM_SYNC_REPLY, 0 },
    { XIM_ENCODING_NEGOTIATION, 0 },
    { XIM_PREEDIT_START_REPLY, 0 },
    { XIM_PREEDIT_CARET_REPLY, 0 },
  };

  for (gsize i = 0; i < G_N_ELEMENTS (cases); i++)
  {
    dispatch_msg (&xim, cases[i].major, cases[i].minor, NULL, 0);
    g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);
  }

  g_clear_pointer (&last_sent_data, g_free);
}

static void
query_extensions (NimfxXim *xim, const char *names, CARD16 len)
{
  CARD16 header[] = { 3, len };
  size_t total = sizeof header + len + IMPAD (len);
  g_autofree unsigned char *payload = g_malloc0 (total);

  if (test_need_swap)
  {
    header[0] = bswap16 (header[0]);
    header[1] = bswap16 (header[1]);
  }
  memcpy (payload, header, sizeof header);
  if (len)
    memcpy (payload + sizeof header, names, len);

  dispatch_msg (xim, XIM_QUERY_EXTENSION, 0, payload, total);
  if (last_sent_opcode == XIM_QUERY_EXTENSION_REPLY)
  {
    g_assert_cmpint (last_sent_length, >=, 4);
    CARD16 reply_len = (CARD16) (last_sent_length - 4);
    header[1] = test_need_swap ? bswap16 (reply_len) : reply_len;
    g_assert_cmpmem (last_sent_data, sizeof header, header, sizeof header);
  }
}

static void
test_query_extension (void)
{
  NimfxXim xim;
  setup_state (&xim);
  _Xi18nInitExtension (&xim);
  g_assert_cmpint (xim.address.ext_num, ==, COMMON_EXTENSIONS_NUM);

  for (int swap = 0; swap <= 1; swap++)
  {
    test_need_swap = swap;
    query_extensions (&xim, NULL, 0);
    g_assert_cmpint (last_sent_opcode, ==, XIM_QUERY_EXTENSION_REPLY);
    size_t off = 4;
    for (int i = 0; i < COMMON_EXTENSIONS_NUM; i++)
    {
      XIMExt *ext = &xim.address.extension[i];
      CARD16 length = swap ? bswap16 (ext->length) : ext->length;
      g_assert_cmpuint (last_sent_length, >=, off + 4 + ext->length);
      g_assert_cmpuint (last_sent_data[off], ==, ext->major_opcode);
      g_assert_cmpuint (last_sent_data[off + 1], ==, ext->minor_opcode);
      g_assert_cmpmem (last_sent_data + off + 2, sizeof length, &length, sizeof length);
      g_assert_cmpmem (last_sent_data + off + 4, ext->length, ext->name, ext->length);
      off += 4 + ext->length + IMPAD (ext->length);
    }
    g_assert_cmpuint (last_sent_length, ==, off);

    const char repeated[] = "\x0cXIM_EXT_MOVE\x01?\x0cXIM_EXT_MOVE";
    query_extensions (&xim, repeated, sizeof repeated - 1);
    g_assert_cmpint (last_sent_opcode, ==, XIM_QUERY_EXTENSION_REPLY);
    g_assert_cmpint (last_sent_length, ==, 20);
    g_assert_cmpuint (last_sent_data[5], ==, XIM_EXT_MOVE);

    /* The name length includes the trailing NUL, so this is a different name. */
    const char unknown[] = "\x0dXIM_EXT_MOVE";
    query_extensions (&xim, unknown, sizeof unknown);
    g_assert_cmpint (last_sent_opcode, ==, XIM_QUERY_EXTENSION_REPLY);
    g_assert_cmpint (last_sent_length, ==, 4);

    const char truncated[] = "\x0cXIM_EXT_MOVE\x02?";
    query_extensions (&xim, truncated, sizeof truncated - 1);
    g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);
    query_extensions (&xim, "\x02?", 2);
    g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);
  }
  g_clear_pointer (&last_sent_data, g_free);
}

static void
test_destroy_and_reset_ic_callback_failure (void)
{
  NimfxXim xim;
  unsigned char payload[4] = { 1, 0, 2, 0 };

  setup_state (&xim);
  on_incoming_return = 0;

  dispatch_msg (&xim, XIM_DESTROY_IC, 0, payload, sizeof (payload));
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);

  dispatch_msg (&xim, XIM_RESET_IC, 0, payload, sizeof (payload));
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);

  g_clear_pointer (&last_sent_data, g_free);
}

static void
test_sync_reply_native_and_swapped (void)
{
  NimfxXim xim;
  setup_state (&xim);

  for (int swap = 0; swap <= 1; swap++)
  {
    test_need_swap = swap;
    CARD16 im_id = swap ? bswap16 (3) : 3;
    CARD16 ic_id = swap ? bswap16 (7) : 7;
    unsigned char payload[4];
    memcpy (payload, &im_id, 2);
    memcpy (payload + 2, &ic_id, 2);

    dispatch_msg (&xim, XIM_SYNC, 0, payload, sizeof (payload));
    g_assert_cmpint (last_sent_opcode, ==, XIM_SYNC_REPLY);
    g_assert_cmpint (last_sent_length, ==, 4);
    CARD16 r_im = 0, r_ic = 0;
    memcpy (&r_im, last_sent_data, 2);
    memcpy (&r_ic, last_sent_data + 2, 2);
    g_assert_cmpuint (r_im, ==, im_id);
    g_assert_cmpuint (r_ic, ==, ic_id);
  }

  g_clear_pointer (&last_sent_data, g_free);
}

static void
test_wire_event_negative_coords (void)
{
  NimfxXim xim;
  xEvent wire;
  XEvent ev;

  setup_state (&xim);
  memset (&wire, 0, sizeof (wire));
  wire.u.u.type = KeyPress;
  wire.u.u.detail = 38;
  wire.u.keyButtonPointer.rootX = -10;
  wire.u.keyButtonPointer.rootY = -20;
  wire.u.keyButtonPointer.eventX = -30;
  wire.u.keyButtonPointer.eventY = -40;

  memset (&ev, 0, sizeof (ev));
  g_assert_true (WireEventToEvent (&xim, &wire, 0, &ev, False));
  g_assert_cmpint (ev.xkey.x_root, ==, -10);
  g_assert_cmpint (ev.xkey.y_root, ==, -20);
  g_assert_cmpint (ev.xkey.x, ==, -30);
  g_assert_cmpint (ev.xkey.y, ==, -40);
}

static void
test_ext_forward_keyevent_type_validation (void)
{
  NimfxXim xim;
  unsigned char payload[20] = { 0 };

  setup_state (&xim);
  payload[8] = KeyPress;
  dispatch_msg (&xim, XIM_EXTENSION, XIM_EXT_FORWARD_KEYEVENT, payload, sizeof (payload));
  g_assert_cmpint (on_incoming_calls, ==, 1);

  payload[8] = KeyRelease;
  dispatch_msg (&xim, XIM_EXTENSION, XIM_EXT_FORWARD_KEYEVENT, payload, sizeof (payload));
  g_assert_cmpint (on_incoming_calls, ==, 2);

  payload[8] = MotionNotify;
  dispatch_msg (&xim, XIM_EXTENSION, XIM_EXT_FORWARD_KEYEVENT, payload, sizeof (payload));
  g_assert_cmpint (on_incoming_calls, ==, 2);
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);

  g_clear_pointer (&last_sent_data, g_free);
}

static void
test_encoding_negotiation_edge_cases (void)
{
  NimfxXim xim;
  setup_state (&xim);

  /* Valid names: "UTF8", "COMPOUND_TEXT" -> picks index 1. */
  const char n0[] = "UTF8";
  const char n1[] = "COMPOUND_TEXT";
  CARD16 names_len = 1 + strlen (n0) + 1 + strlen (n1);
  size_t pad = IMPAD (names_len);
  size_t total = 2 + 2 + names_len + pad + 2 + 2;
  unsigned char *pkt = g_malloc0 (total);
  CARD16 im_id = 1;
  size_t off = 0;
  memcpy (pkt + off, &im_id, 2); off += 2;
  memcpy (pkt + off, &names_len, 2); off += 2;
  pkt[off++] = (unsigned char) strlen (n0);
  memcpy (pkt + off, n0, strlen (n0)); off += strlen (n0);
  pkt[off++] = (unsigned char) strlen (n1);
  memcpy (pkt + off, n1, strlen (n1)); off += strlen (n1);
  dispatch_msg (&xim, XIM_ENCODING_NEGOTIATION, 0, pkt, total);
  g_assert_cmpint (last_sent_opcode, ==, XIM_ENCODING_NEGOTIATION_REPLY);
  CARD16 enc_idx = 99;
  memcpy (&enc_idx, last_sent_data + 4, 2);
  g_assert_cmpuint (enc_idx, ==, 1);
  g_free (pkt);

  /* Empty names list with 4-byte details list. */
  unsigned char empty_pkt[12] = { 1, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0 };
  dispatch_msg (&xim, XIM_ENCODING_NEGOTIATION, 0, empty_pkt, sizeof (empty_pkt));
  g_assert_cmpint (last_sent_opcode, ==, XIM_ENCODING_NEGOTIATION_REPLY);

  /* Truncated 2nd name inside encoding list -> XIM_ERROR without leaking 1st name. */
  unsigned char trunc_pkt[12] = { 1, 0, 4, 0, 1, 'A', 5, 'B', 0, 0, 0, 0 };
  dispatch_msg (&xim, XIM_ENCODING_NEGOTIATION, 0, trunc_pkt, sizeof (trunc_pkt));
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);

  /* Bad padding on 2nd encodinginfo entry -> XIM_ERROR without leaking 1st entry. */
  unsigned char bad_pad[16] = {
    1, 0, 0, 0,       /* im_id=1, names_len=0 */
    7, 0, 0, 0,       /* details_len=7, pad=2 */
    2, 0, 'A', 'B',   /* entry 0: len=2, "AB", pad=0 */
    1, 0, 'C', 0      /* entry 1: len=1, "C", needs 1 pad byte (total 4 > remaining 3) */
  };
  dispatch_msg (&xim, XIM_ENCODING_NEGOTIATION, 0, bad_pad, sizeof (bad_pad));
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);

  g_clear_pointer (&last_sent_data, g_free);
}

static void
test_process_queue_zeroes_minor_code (void)
{
  NimfxXim xim;
  setup_state (&xim);
  test_client.sync = True;

  size_t payload_len = sizeof (CARD16) * 4 + sizeof (xEvent);
  size_t total = sizeof (XimProtoHdr) + payload_len;
  unsigned char *fwd = g_malloc0 (total);
  XimProtoHdr *hdr = (XimProtoHdr *) fwd;
  hdr->major_opcode = XIM_FORWARD_EVENT;
  hdr->minor_opcode = 0;
  hdr->length = (CARD16) (payload_len / 4);
  xEvent *wire = (xEvent *) (fwd + sizeof (XimProtoHdr) + sizeof (CARD16) * 4);
  wire->u.u.type = KeyPress;
  wire->u.u.detail = 38;

  Bool del = True;
  _Xi18nMessageHandler (&xim, 1, fwd, &del);
  g_assert_false (del);
  g_assert_nonnull (test_client.pending);

  unsigned char sync_reply[4] = { 1, 0, 1, 0 };
  dispatch_msg (&xim, XIM_SYNC_REPLY, 0, sync_reply, sizeof (sync_reply));
  g_assert_cmpint (on_incoming_calls, ==, 1);
  g_assert_cmpuint (last_incoming.any.minor_code, ==, 0);
  g_assert_null (test_client.pending);

  g_clear_pointer (&last_sent_data, g_free);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/xim/pthdr/truncated_payloads_all_opcodes",
                   test_truncated_payloads_all_opcodes);
  g_test_add_func ("/xim/pthdr/query_extension", test_query_extension);
  g_test_add_func ("/xim/pthdr/destroy_and_reset_ic_callback_failure",
                   test_destroy_and_reset_ic_callback_failure);
  g_test_add_func ("/xim/pthdr/sync_reply_native_and_swapped",
                   test_sync_reply_native_and_swapped);
  g_test_add_func ("/xim/pthdr/wire_event_negative_coords", test_wire_event_negative_coords);
  g_test_add_func ("/xim/pthdr/ext_forward_keyevent_type_validation",
                   test_ext_forward_keyevent_type_validation);
  g_test_add_func ("/xim/pthdr/encoding_negotiation_edge_cases",
                   test_encoding_negotiation_edge_cases);
  g_test_add_func ("/xim/pthdr/process_queue_zeroes_minor_code",
                   test_process_queue_zeroes_minor_code);
  return g_test_run ();
}

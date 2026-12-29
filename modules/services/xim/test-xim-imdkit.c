/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-xim-imdkit.c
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

#include <stdlib.h>
#include <string.h>
#include <glib.h>

#include "IMdkit/i18nIc.c"

static int test_need_swap;
static int last_sent_opcode;
static long last_sent_length;
static unsigned char *last_sent_data;
static int on_incoming_calls;
static int last_ic_attr_num;
static int last_preedit_attr_num;

int
_Xi18nNeedSwap (G_GNUC_UNUSED NimfxXim *xim,
                G_GNUC_UNUSED CARD16    connect_id)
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
_Xi18nSetEventMask (G_GNUC_UNUSED NimfxXim *xim,
                    G_GNUC_UNUSED CARD16    connect_id,
                    G_GNUC_UNUSED CARD16    im_id,
                    G_GNUC_UNUSED CARD16    ic_id,
                    G_GNUC_UNUSED CARD32    forward_mask,
                    G_GNUC_UNUSED CARD32    sync_mask)
{
}

static gboolean populate_get_ic_values = TRUE;
static gboolean skip_first_ic_attr = FALSE;

static CARD16
bswap16 (CARD16 v)
{
  return (CARD16) ((v >> 8) | (v << 8));
}

int
on_incoming_message (G_GNUC_UNUSED NimfxXim *xim,
                     IMProtocol             *data)
{
  on_incoming_calls++;
  if (data->major_code == XIM_CREATE_IC || data->major_code == XIM_SET_IC_VALUES)
  {
    last_ic_attr_num = data->changeic.ic_attr_num;
    last_preedit_attr_num = data->changeic.preedit_attr_num;
    data->changeic.icid = 1;
  }
  else if (data->major_code == XIM_GET_IC_VALUES)
  {
    last_ic_attr_num = data->changeic.ic_attr_num;
    last_preedit_attr_num = data->changeic.preedit_attr_num;
    if (!populate_get_ic_values)
      return 1;
    for (int i = 0; i < data->changeic.ic_attr_num; i++)
    {
      if (skip_first_ic_attr && i == 0)
        continue;
      data->changeic.ic_attr[i].value_length = sizeof (CARD32);
      data->changeic.ic_attr[i].value = malloc (sizeof (CARD32));
      *(CARD32 *) data->changeic.ic_attr[i].value = 0x11223344U;
    }
    for (int i = 0; i < data->changeic.preedit_attr_num; i++)
    {
      data->changeic.preedit_attr[i].value_length = sizeof (CARD32);
      data->changeic.preedit_attr[i].value = malloc (sizeof (CARD32));
      *(CARD32 *) data->changeic.preedit_attr[i].value = 0;
    }
  }
  return 1;
}

static CARD16
find_ic_attr_id (NimfxXim *xim, const char *name)
{
  for (int i = 0; i < xim->address.ic_attr_num; i++)
    if (strcmp (xim->address.xic_attr[i].name, name) == 0)
      return xim->address.xic_attr[i].attribute_id;
  g_assert_not_reached ();
  return 0;
}

static void
setup_xim (NimfxXim *xim)
{
  memset (xim, 0, sizeof (*xim));
  _Xi18nInitAttrList (xim);
  test_need_swap = 0;
  populate_get_ic_values = TRUE;
  skip_first_ic_attr = FALSE;
  g_clear_pointer (&last_sent_data, g_free);
  last_sent_opcode = 0;
  last_sent_length = 0;
  on_incoming_calls = 0;
  last_ic_attr_num = 0;
  last_preedit_attr_num = 0;
}

static void
teardown_xim (NimfxXim *xim)
{
  g_clear_pointer (&last_sent_data, g_free);
  last_sent_length = 0;
  free (xim->address.xim_attr);
  free (xim->address.xic_attr);
  xim->address.xim_attr = NULL;
  xim->address.xic_attr = NULL;
}

static void
test_read_ic_value_bad_lengths (void)
{
  NimfxXim xim;
  XICAttribute attrs[4];
  unsigned char buf[16];
  unsigned char value_buf[64];
  void *value_ptr;
  CARD16 number = 0;
  CARD16 spot_id;
  CARD16 font_id;
  CARD16 rect_id;
  int count;

  setup_xim (&xim);
  spot_id = find_ic_attr_id (&xim, XNSpotLocation);
  font_id = find_ic_attr_id (&xim, XNFontSet);
  rect_id = find_ic_attr_id (&xim, XNArea);

  /* Nested attribute with length 0x8000 (negative if read as INT16). */
  memset (buf, 0, sizeof (buf));
  memset (attrs, 0, sizeof (attrs));
  memcpy (buf, &spot_id, sizeof (CARD16));
  CARD16 huge_len = 0x8000;
  memcpy (buf + 2, &huge_len, sizeof (CARD16));
  value_ptr = value_buf;
  count = ReadICValue (&xim, xim.address.preeditAttr_id, 8, buf,
                       attrs, 4, &number, 0, &value_ptr);
  g_assert_cmpint (count, ==, 0);
  g_assert_cmpuint (number, ==, 0);

  /* Nested attribute length larger than remaining value_length. */
  CARD16 too_big = 20;
  memcpy (buf + 2, &too_big, sizeof (CARD16));
  value_ptr = value_buf;
  count = ReadICValue (&xim, xim.address.preeditAttr_id, 8, buf,
                       attrs, 4, &number, 0, &value_ptr);
  g_assert_cmpint (count, ==, 0);
  g_assert_cmpuint (number, ==, 0);

  /* Unknown attribute ID and truncated XFontSet/XPoint/XRectangle. */
  value_ptr = value_buf;
  g_assert_cmpint (ReadICValue (&xim, 0xfff0, 4, buf, attrs, 4, &number, 0, &value_ptr), ==, 0);

  CARD16 base_len = 32;
  memcpy (buf, &base_len, sizeof (CARD16));
  value_ptr = value_buf;
  g_assert_cmpint (ReadICValue (&xim, font_id, 4, buf, attrs, 4, &number, 0, &value_ptr), ==, 0);
  value_ptr = value_buf;
  g_assert_cmpint (ReadICValue (&xim, spot_id, 2, buf, attrs, 4, &number, 0, &value_ptr), ==, 0);
  value_ptr = value_buf;
  g_assert_cmpint (ReadICValue (&xim, rect_id, 4, buf, attrs, 4, &number, 0, &value_ptr), ==, 0);

  teardown_xim (&xim);
}

static void
test_get_ic_value_unknown_ids (void)
{
  NimfxXim xim;
  XICAttribute attrs[8];
  CARD16 filter_id;
  CARD16 spot_id;
  int n;

  setup_xim (&xim);
  filter_id = find_ic_attr_id (&xim, XNFilterEvents);
  spot_id = find_ic_attr_id (&xim, XNSpotLocation);

  /* Unknown ID inside a nested list must terminate and still read valid IDs. */
  CARD16 nested_ids[] = {
    xim.address.preeditAttr_id,
    0xfff1,
    spot_id,
    0xfff2,
    xim.address.separatorAttr_id,
    filter_id
  };
  memset (attrs, 0, sizeof (attrs));
  n = GetICValue (&xim, attrs, 8, nested_ids, G_N_ELEMENTS (nested_ids));
  g_assert_cmpint (n, ==, 1);
  g_assert_cmpuint (attrs[0].attribute_id, ==, spot_id);
  free (attrs[0].name);

  /* Unknown top-level ID via _Xi18nGetIC must advance and terminate. */
  CARD16 req_ids[] = { 0xfff1, filter_id, xim.address.preeditAttr_id, 0xfff2, spot_id };
  CARD16 byte_len = sizeof (req_ids);
  CARD16 im_id = 1;
  CARD16 ic_id = 1;
  size_t pkt_size = 6 + byte_len + IMPAD (byte_len);
  unsigned char *pkt = g_malloc0 (pkt_size);
  memcpy (pkt, &im_id, 2);
  memcpy (pkt + 2, &ic_id, 2);
  memcpy (pkt + 4, &byte_len, 2);
  memcpy (pkt + 6, req_ids, byte_len);

  IMProtocol call_data;
  memset (&call_data, 0, sizeof (call_data));
  call_data.major_code = XIM_GET_IC_VALUES;
  call_data.any.connect_id = 1;
  _Xi18nGetIC (&xim, &call_data, pkt, pkt_size);
  g_assert_cmpint (on_incoming_calls, ==, 1);
  g_assert_cmpint (last_ic_attr_num, ==, 1);
  g_assert_cmpint (last_preedit_attr_num, ==, 1);
  g_assert_cmpint (last_sent_opcode, ==, XIM_GET_IC_VALUES_REPLY);

  g_free (pkt);
  teardown_xim (&xim);
}

static void
test_get_ic_unpopulated_nested_attrs_and_truncation (void)
{
  NimfxXim xim;
  setup_xim (&xim);

  CARD16 spot_id = find_ic_attr_id (&xim, XNSpotLocation);
  CARD16 area_id = find_ic_attr_id (&xim, XNArea);
  CARD16 font_id = find_ic_attr_id (&xim, XNFontSet);
  CARD16 req_ids[] = { xim.address.preeditAttr_id, spot_id, area_id, font_id };
  CARD16 byte_len = sizeof (req_ids);
  CARD16 im_id = 1;
  CARD16 ic_id = 1;
  size_t pkt_size = 6 + byte_len + IMPAD (byte_len);
  unsigned char *pkt = g_malloc0 (pkt_size);
  memcpy (pkt, &im_id, 2);
  memcpy (pkt + 2, &ic_id, 2);
  memcpy (pkt + 4, &byte_len, 2);
  memcpy (pkt + 6, req_ids, byte_len);

  /* Unpopulated nested XPoint/XRectangle/XFontSet must not crash or overflow. */
  populate_get_ic_values = FALSE;
  IMProtocol call_data;
  memset (&call_data, 0, sizeof (call_data));
  call_data.major_code = XIM_GET_IC_VALUES;
  call_data.any.connect_id = 1;
  _Xi18nGetIC (&xim, &call_data, pkt, pkt_size);
  populate_get_ic_values = TRUE;
  g_assert_cmpint (last_sent_opcode, ==, XIM_GET_IC_VALUES_REPLY);

  /* Truncated payload claiming more bytes than present must return XIM_ERROR. */
  last_sent_opcode = 0;
  _Xi18nGetIC (&xim, &call_data, pkt, 6);
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);

  /* Truncated _Xi18nChangeIC payload must return XIM_ERROR. */
  last_sent_opcode = 0;
  call_data.major_code = XIM_CREATE_IC;
  unsigned char short_create[4] = { 1, 0, 20, 0 };
  _Xi18nChangeIC (&xim, &call_data, short_create, sizeof (short_create), True);
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);

  g_free (pkt);
  teardown_xim (&xim);
}

static void
test_change_and_get_ic_over_ic_size (void)
{
  NimfxXim xim;
  setup_xim (&xim);

  const int count = IC_SIZE + 5;
  CARD16 style_id = find_ic_attr_id (&xim, XNInputStyle);
  CARD16 filter_id = find_ic_attr_id (&xim, XNFilterEvents);
  CARD16 attr_len = sizeof (CARD32);
  CARD32 val = 1;
  CARD16 attr_bytes = (CARD16) (count * 8);
  unsigned char *pkt = g_malloc0 (4 + attr_bytes);
  CARD16 im_id = 1;

  memcpy (pkt, &im_id, 2);
  memcpy (pkt + 2, &attr_bytes, 2);
  for (int i = 0; i < count; i++)
  {
    unsigned char *entry = pkt + 4 + i * 8;
    memcpy (entry, &style_id, 2);
    memcpy (entry + 2, &attr_len, 2);
    memcpy (entry + 4, &val, 4);
  }

  IMProtocol call_data;
  memset (&call_data, 0, sizeof (call_data));
  call_data.major_code = XIM_CREATE_IC;
  call_data.any.connect_id = 1;
  _Xi18nChangeIC (&xim, &call_data, pkt, 4 + attr_bytes, True);
  g_assert_cmpint (on_incoming_calls, ==, 1);
  g_assert_cmpint (last_ic_attr_num, ==, count);
  g_assert_cmpint (last_sent_opcode, ==, XIM_CREATE_IC_REPLY);
  g_free (pkt);

  /* _Xi18nGetIC with IC_SIZE + 5 attribute IDs. */
  on_incoming_calls = 0;
  last_ic_attr_num = 0;
  last_sent_opcode = 0;
  CARD16 ic_id = 1;
  CARD16 id_bytes = (CARD16) (count * sizeof (CARD16));
  size_t get_pkt_size = 6 + id_bytes + IMPAD (id_bytes);
  pkt = g_malloc0 (get_pkt_size);
  memcpy (pkt, &im_id, 2);
  memcpy (pkt + 2, &ic_id, 2);
  memcpy (pkt + 4, &id_bytes, 2);
  for (int i = 0; i < count; i++)
    memcpy (pkt + 6 + i * 2, &filter_id, 2);

  memset (&call_data, 0, sizeof (call_data));
  call_data.major_code = XIM_GET_IC_VALUES;
  call_data.any.connect_id = 1;
  _Xi18nGetIC (&xim, &call_data, pkt, get_pkt_size);
  g_assert_cmpint (on_incoming_calls, ==, 1);
  g_assert_cmpint (last_ic_attr_num, ==, count);
  g_assert_cmpint (last_sent_opcode, ==, XIM_GET_IC_VALUES_REPLY);
  g_free (pkt);

  teardown_xim (&xim);
}

static void
test_encoding_negotiation_empty_names_frame (void)
{
  extern XimFrameRec encoding_negotiation_fr[];
  /* im_id=1, names_byte_len=0, details_byte_len=4, pad(2)=0, detail_len=0, pad=0 */
  unsigned char pkt[12] = { 1, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0 };
  FrameMgr fm = FrameMgrInit (encoding_negotiation_fr, (char *) pkt, 0);
  FmStatus status;
  CARD16 im_id = 0, names_len = 99, details_len = 0;

  FrameMgrSetTotalSize (fm, sizeof (pkt));
  g_assert_cmpint (FrameMgrGetToken (fm, im_id), ==, FmSuccess);
  g_assert_cmpint (FrameMgrGetToken (fm, names_len), ==, FmSuccess);
  g_assert_cmpuint (im_id, ==, 1);
  g_assert_cmpuint (names_len, ==, 0);
  /* Empty first list must immediately report loop end and advance cleanly to details_len. */
  g_assert_true (FrameMgrIsIterLoopEnd (fm, &status));
  g_assert_cmpint (status, ==, FmSuccess);
  g_assert_cmpint (FrameMgrGetToken (fm, details_len), ==, FmSuccess);
  g_assert_cmpuint (details_len, ==, 4);
  FrameMgrFree (fm);
}

static void
test_framemgr_bounds_and_padding (void)
{
  XimFrameRec bit16_fr[] = { _FRAME (BIT16), _FRAME (EOL) };
  XimFrameRec bit32_fr[] = { _FRAME (BIT32), _FRAME (EOL) };
  XimFrameRec barray_pad_fr[] = { _FRAME (BARRAY), _PAD4 (1), _FRAME (EOL) };
  XimFrameRec iter_fr[] = { _BYTE_COUNTER (BIT16, 1), _FRAME (ITER), _FRAME (BIT32), _FRAME (EOL) };
  unsigned char buf[16] = { 0 };
  CARD16 c16 = 0;
  CARD32 c32 = 0;
  char *ptr = NULL;
  FmStatus status = FmSuccess;

  FrameMgr fm = FrameMgrInit (bit16_fr, (char *) buf, 0);
  FrameMgrSetTotalSize (fm, 1);
  g_assert_cmpint (FrameMgrGetToken (fm, c16), ==, FmNoMoreData);
  FrameMgrFree (fm);

  fm = FrameMgrInit (bit32_fr, (char *) buf, 0);
  FrameMgrSetTotalSize (fm, 3);
  g_assert_cmpint (FrameMgrGetToken (fm, c32), ==, FmNoMoreData);
  FrameMgrFree (fm);

  /* Unset BARRAY size must return FmInvalidCall. */
  fm = FrameMgrInit (barray_pad_fr, (char *) buf, 0);
  FrameMgrSetTotalSize (fm, sizeof (buf));
  g_assert_cmpint (FrameMgrGetToken (fm, ptr), ==, FmInvalidCall);
  FrameMgrFree (fm);

  /* Short BARRAY returns FmNoMoreData. */
  fm = FrameMgrInit (barray_pad_fr, (char *) buf, 0);
  FrameMgrSetTotalSize (fm, 2);
  FrameMgrSetSize (fm, 5);
  g_assert_cmpint (FrameMgrGetToken (fm, ptr), ==, FmNoMoreData);
  FrameMgrFree (fm);

  /* Short _PAD4 returns FmNoMoreData after reading BARRAY. */
  fm = FrameMgrInit (barray_pad_fr, (char *) buf, 0);
  FrameMgrSetTotalSize (fm, 2);
  FrameMgrSetSize (fm, 1);
  g_assert_cmpint (FrameMgrGetToken (fm, ptr), ==, FmSuccess);
  g_assert_cmpint (FrameMgrGetToken (fm, c16), ==, FmNoMoreData);
  FrameMgrFree (fm);

  /* Truncated ITER reports FmNoMoreData when remaining bytes < element size. */
  CARD16 iter_bytes = 2;
  memcpy (buf, &iter_bytes, sizeof (CARD16));
  fm = FrameMgrInit (iter_fr, (char *) buf, 0);
  FrameMgrSetTotalSize (fm, 4);
  g_assert_cmpint (FrameMgrGetToken (fm, c16), ==, FmSuccess);
  g_assert_false (FrameMgrIsIterLoopEnd (fm, &status));
  g_assert_cmpint (status, ==, FmSuccess);
  g_assert_cmpint (FrameMgrGetToken (fm, c32), ==, FmNoMoreData);
  FrameMgrFree (fm);

  /* Clean EOL returns FmSuccess. */
  fm = FrameMgrInit (bit16_fr, (char *) buf, 0);
  FrameMgrSetTotalSize (fm, 2);
  g_assert_cmpint (FrameMgrGetToken (fm, c16), ==, FmSuccess);
  g_assert_true (FrameMgrIsIterLoopEnd (fm, &status));
  g_assert_cmpint (status, ==, FmSuccess);
  FrameMgrFree (fm);
}

static void
test_framemgr_unaligned_and_swap (void)
{
  XimFrameRec pair_fr[] = { _FRAME (BIT16), _FRAME (BIT32), _FRAME (EOL) };
  unsigned char raw[16] = { 0 };
  char *unaligned = (char *) (raw + 1);

  for (int swap = 0; swap <= 1; swap++)
  {
    CARD16 w16 = 0x1234, r16 = 0;
    CARD32 w32 = 0x89abcdefU, r32 = 0;
    FrameMgr fm = FrameMgrInit (pair_fr, unaligned, swap);
    FrameMgrSetTotalSize (fm, 6);
    g_assert_cmpint (FrameMgrPutToken (fm, w16), ==, FmSuccess);
    g_assert_cmpint (FrameMgrPutToken (fm, w32), ==, FmSuccess);
    FrameMgrFree (fm);

    fm = FrameMgrInit (pair_fr, unaligned, swap);
    FrameMgrSetTotalSize (fm, 6);
    g_assert_cmpint (FrameMgrGetToken (fm, r16), ==, FmSuccess);
    g_assert_cmpint (FrameMgrGetToken (fm, r32), ==, FmSuccess);
    FrameMgrFree (fm);

    g_assert_cmpuint (r16, ==, w16);
    g_assert_cmpuint (r32, ==, w32);
  }
}

static void
test_ic_font_and_unaligned_point_rect (void)
{
  NimfxXim xim;
  XICAttribute attrs[4];
  unsigned char wire[64] = { 0 };
  unsigned char value_buf[64] = { 0 };
  void *value_ptr = value_buf;
  CARD16 number = 0;

  setup_xim (&xim);
  CARD16 font_id = find_ic_attr_id (&xim, XNFontSet);
  CARD16 spot_id = find_ic_attr_id (&xim, XNSpotLocation);
  CARD16 area_id = find_ic_attr_id (&xim, XNArea);

  size_t off = 0;
  /* XNFontSet: base_length=4, "font", pad=2 -> value_length=8 */
  CARD16 len = 8, base_len = 4;
  memcpy (wire + off, &font_id, 2); off += 2;
  memcpy (wire + off, &len, 2); off += 2;
  memcpy (wire + off, &base_len, 2); off += 2;
  memcpy (wire + off, "font", 4); off += 4;
  off += 2;

  /* XNSpotLocation: XPoint (11, -22) */
  len = 4;
  INT16 px = 11, py = -22;
  memcpy (wire + off, &spot_id, 2); off += 2;
  memcpy (wire + off, &len, 2); off += 2;
  memcpy (wire + off, &px, 2); off += 2;
  memcpy (wire + off, &py, 2); off += 2;

  /* XNArea: XRectangle (-5, 7, 100, 50) */
  len = 8;
  INT16 rx = -5, ry = 7;
  CARD16 rw = 100, rh = 50;
  memcpy (wire + off, &area_id, 2); off += 2;
  memcpy (wire + off, &len, 2); off += 2;
  memcpy (wire + off, &rx, 2); off += 2;
  memcpy (wire + off, &ry, 2); off += 2;
  memcpy (wire + off, &rw, 2); off += 2;
  memcpy (wire + off, &rh, 2); off += 2;

  memset (attrs, 0, sizeof (attrs));
  int count = ReadICValue (&xim, xim.address.preeditAttr_id, (int) off, wire,
                           attrs, 4, &number, 0, &value_ptr);
  g_assert_cmpint (count, ==, 3);
  g_assert_cmpuint (number, ==, 3);
  g_assert_cmpstr ((char *) attrs[0].value, ==, "font");
  /* Odd advance (base_length + 1 == 5) leaves XPoint/XRectangle unaligned. */
  XPoint got_pt;
  XRectangle got_rect;
  memcpy (&got_pt, attrs[1].value, sizeof (got_pt));
  memcpy (&got_rect, attrs[2].value, sizeof (got_rect));
  g_assert_cmpint (got_pt.x, ==, 11);
  g_assert_cmpint (got_pt.y, ==, -22);
  g_assert_cmpint (got_rect.x, ==, -5);
  g_assert_cmpint (got_rect.y, ==, 7);
  g_assert_cmpuint (got_rect.width, ==, 100);
  g_assert_cmpuint (got_rect.height, ==, 50);

  XICAttribute *nested = CreateNestedList (xim.address.preeditAttr_id, attrs, count, 0);
  g_assert_nonnull (nested);
  g_assert_cmpuint (nested->value_length, ==, off);
  CARD16 font_wire_len = 0;
  memcpy (&font_wire_len, (unsigned char *) nested->value + 2, 2);
  g_assert_cmpuint (font_wire_len, ==, 8);
  g_free (nested->value);
  g_free (nested);

  teardown_xim (&xim);
}

static size_t
wrap_nested (CARD16 nest_id, const unsigned char *inner, size_t inner_len, unsigned char *out)
{
  CARD16 len = (CARD16) inner_len;
  memcpy (out, &nest_id, 2);
  memcpy (out + 2, &len, 2);
  memcpy (out + 4, inner, inner_len);
  return 4 + inner_len;
}

static void
test_read_ic_value_nest_depth_limit (void)
{
  NimfxXim xim;
  XICAttribute attrs[4];
  unsigned char layers[11][128];
  size_t layer_len[11];
  unsigned char value_buf[64] = { 0 };
  void *value_ptr;
  CARD16 number = 0;

  setup_xim (&xim);
  CARD16 nest_id = xim.address.preeditAttr_id;
  CARD16 spot_id = find_ic_attr_id (&xim, XNSpotLocation);

  /* Depth 0 holds the leaf XPoint (4 bytes). */
  CARD16 attr_len = 4;
  memset (layers[0], 0, sizeof (layers[0]));
  memcpy (layers[0], &spot_id, 2);
  memcpy (layers[0] + 2, &attr_len, 2);
  layer_len[0] = 8;

  for (int d = 1; d <= 10; d++)
    layer_len[d] = wrap_nested (nest_id, layers[d - 1], layer_len[d - 1], layers[d]);

  /* Depth 1 (inner is leaf) and depth 2 succeed; depth 3 and 10 are rejected. */
  value_ptr = value_buf;
  memset (attrs, 0, sizeof (attrs));
  g_assert_cmpint (ReadICValue (&xim, nest_id, (int) layer_len[0], layers[0],
                                attrs, 4, &number, 0, &value_ptr), ==, 1);
  g_assert_cmpuint (number, ==, 1);

  value_ptr = value_buf;
  memset (attrs, 0, sizeof (attrs));
  g_assert_cmpint (ReadICValue (&xim, nest_id, (int) layer_len[1], layers[1],
                                attrs, 4, &number, 0, &value_ptr), ==, 1);
  g_assert_cmpuint (number, ==, 1);

  value_ptr = value_buf;
  memset (attrs, 0, sizeof (attrs));
  g_assert_cmpint (ReadICValue (&xim, nest_id, (int) layer_len[2], layers[2],
                                attrs, 4, &number, 0, &value_ptr), ==, 0);
  g_assert_cmpuint (number, ==, 0);

  value_ptr = value_buf;
  memset (attrs, 0, sizeof (attrs));
  g_assert_cmpint (ReadICValue (&xim, nest_id, (int) layer_len[9], layers[9],
                                attrs, 4, &number, 0, &value_ptr), ==, 0);
  g_assert_cmpuint (number, ==, 0);

  teardown_xim (&xim);
}

static void
test_create_nested_list_font_validation_and_partial_ic (void)
{
  NimfxXim xim;
  setup_xim (&xim);

  char font[] = "font";
  CARD32 dummy = 1;
  XICAttribute valid_font = {
    .attribute_id = find_ic_attr_id (&xim, XNFontSet),
    .type = XimType_XFontSet,
    .value_length = 4,
    .value = font
  };
  XICAttribute *nested = CreateNestedList (xim.address.preeditAttr_id, &valid_font, 1, 0);
  g_assert_nonnull (nested);
  CARD16 wire_len = 0;
  memcpy (&wire_len, (unsigned char *) nested->value + 2, 2);
  g_assert_cmpuint (wire_len, ==, 8);
  g_free (nested->value);
  g_free (nested);

  /* Invalid lengths, NULL value, unknown type, and > G_MAXUINT16 overflow return NULL. */
  XICAttribute bad_attrs[] = {
    { .type = XimType_XFontSet, .value_length = -1, .value = font },
    { .type = XimType_XFontSet, .value_length = G_MAXUINT16 - 4, .value = font },
    { .type = XimType_XFontSet, .value_length = 4, .value = NULL },
    { .type = 0xffff, .value_length = 4, .value = &dummy },
  };
  g_assert_null (CreateNestedList (xim.address.preeditAttr_id, bad_attrs,
                                   G_N_ELEMENTS (bad_attrs), 0));

  XICAttribute overflow_fonts[2] = {
    { .attribute_id = valid_font.attribute_id, .type = XimType_XFontSet,
      .value_length = 40000, .value = font },
    { .attribute_id = valid_font.attribute_id, .type = XimType_XFontSet,
      .value_length = 40000, .value = font },
  };
  g_assert_null (CreateNestedList (xim.address.preeditAttr_id, overflow_fonts, 2, 0));

  /* _Xi18nGetIC skips unpopulated top-level attribute while sending populated ones. */
  CARD16 filter_id = find_ic_attr_id (&xim, XNFilterEvents);
  CARD16 style_id = find_ic_attr_id (&xim, XNInputStyle);
  CARD16 req_ids[] = { filter_id, style_id };
  CARD16 byte_len = sizeof (req_ids);
  CARD16 im_id = 1, ic_id = 1;
  size_t pkt_size = 6 + byte_len + IMPAD (byte_len);
  unsigned char *pkt = g_malloc0 (pkt_size);
  memcpy (pkt, &im_id, 2);
  memcpy (pkt + 2, &ic_id, 2);
  memcpy (pkt + 4, &byte_len, 2);
  memcpy (pkt + 6, req_ids, byte_len);

  skip_first_ic_attr = TRUE;
  IMProtocol call_data;
  memset (&call_data, 0, sizeof (call_data));
  call_data.major_code = XIM_GET_IC_VALUES;
  call_data.any.connect_id = 1;
  _Xi18nGetIC (&xim, &call_data, pkt, pkt_size);
  g_assert_cmpint (last_sent_opcode, ==, XIM_GET_IC_VALUES_REPLY);
  g_assert_nonnull (last_sent_data);
  /* Header: im_id(2) + ic_id(2) + attr_bytes(2) + pad(2) + one attr(8) = 16 bytes. */
  g_assert_cmpint (last_sent_length, ==, 16);
  CARD16 returned_id = 0;
  memcpy (&returned_id, last_sent_data + 8, 2);
  g_assert_cmpuint (returned_id, ==, style_id);

  g_free (pkt);
  teardown_xim (&xim);
}

static void
test_swap_attributes (void)
{
  NimfxXim xim;
  setup_xim (&xim);

  CARD16 v16 = 0x1234;
  CARD32 v32 = 0x12345678U;
  CARD32 win = 0x01020304U;
  XPoint pt = { 0x1122, 0x3344 };
  XRectangle rect = { 0x0102, 0x0304, 0x0506, 0x0708 };
  CARD8 short_buf = 0xaa;

  XICAttribute list[] = {
    { .type = XimType_CARD16, .value_length = sizeof (v16), .value = &v16 },
    { .type = XimType_CARD32, .value_length = sizeof (v32), .value = &v32 },
    { .type = XimType_Window, .value_length = sizeof (win), .value = &win },
    { .type = XimType_XPoint, .value_length = sizeof (pt), .value = &pt },
    { .type = XimType_XRectangle, .value_length = sizeof (rect), .value = &rect },
    { .type = XimType_CARD32, .value_length = 1, .value = &short_buf },
    { .type = XimType_CARD16, .value_length = sizeof (CARD16), .value = NULL },
  };
  SwapAttributes (list, G_N_ELEMENTS (list));
  g_assert_cmpuint (v16, ==, 0x3412);
  g_assert_cmpuint (v32, ==, 0x78563412U);
  g_assert_cmpuint (win, ==, 0x04030201U);
  g_assert_cmpuint ((CARD16) pt.x, ==, 0x2211);
  g_assert_cmpuint ((CARD16) pt.y, ==, 0x4433);
  g_assert_cmpuint ((CARD16) rect.x, ==, 0x0201);
  g_assert_cmpuint ((CARD16) rect.y, ==, 0x0403);
  g_assert_cmpuint (rect.width, ==, 0x0605);
  g_assert_cmpuint (rect.height, ==, 0x0807);
  g_assert_cmpuint (short_buf, ==, 0xaa);

  /* _Xi18nGetIC with need_swap = 1 swaps reply header and attribute values. */
  test_need_swap = 1;
  CARD16 filter_id = find_ic_attr_id (&xim, XNFilterEvents);
  CARD16 im_id = bswap16 (1);
  CARD16 ic_id = bswap16 (2);
  CARD16 byte_len = bswap16 (sizeof (CARD16));
  CARD16 sw_filter = bswap16 (filter_id);
  unsigned char pkt[8] = { 0 };
  memcpy (pkt, &im_id, 2);
  memcpy (pkt + 2, &ic_id, 2);
  memcpy (pkt + 4, &byte_len, 2);
  memcpy (pkt + 6, &sw_filter, 2);

  IMProtocol call_data;
  memset (&call_data, 0, sizeof (call_data));
  call_data.major_code = XIM_GET_IC_VALUES;
  call_data.any.connect_id = 1;
  _Xi18nGetIC (&xim, &call_data, pkt, sizeof (pkt));
  g_assert_cmpint (last_sent_opcode, ==, XIM_GET_IC_VALUES_REPLY);
  g_assert_nonnull (last_sent_data);
  g_assert_cmpint (last_sent_length, ==, 16);
  CARD16 reply_im = 0, reply_ic = 0, reply_attr_id = 0;
  CARD32 reply_val = 0;
  memcpy (&reply_im, last_sent_data, 2);
  memcpy (&reply_ic, last_sent_data + 2, 2);
  memcpy (&reply_attr_id, last_sent_data + 8, 2);
  memcpy (&reply_val, last_sent_data + 12, 4);
  g_assert_cmpuint (reply_im, ==, bswap16 (1));
  g_assert_cmpuint (reply_ic, ==, bswap16 (2));
  g_assert_cmpuint (reply_attr_id, ==, bswap16 (filter_id));
  /* on_incoming_message stores 0x11223344; SwapAttributes converts it to swapped wire order. */
  g_assert_cmpuint (reply_val, ==, 0x44332211U);

  teardown_xim (&xim);
}

static void
test_change_and_get_ic_truncation_edge_cases (void)
{
  NimfxXim xim;
  IMProtocol call_data;
  unsigned char buf[16] = { 0 };

  setup_xim (&xim);
  memset (&call_data, 0, sizeof (call_data));
  call_data.any.connect_id = 1;

  call_data.major_code = XIM_GET_IC_VALUES;
  _Xi18nGetIC (&xim, &call_data, buf, 5);
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);
  g_assert_cmpint (on_incoming_calls, ==, 0);

  last_sent_opcode = 0;
  call_data.major_code = XIM_CREATE_IC;
  _Xi18nChangeIC (&xim, &call_data, buf, 3, True);
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);
  g_assert_cmpint (on_incoming_calls, ==, 0);

  last_sent_opcode = 0;
  call_data.major_code = XIM_SET_IC_VALUES;
  _Xi18nChangeIC (&xim, &call_data, buf, 7, False);
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);
  g_assert_cmpint (on_incoming_calls, ==, 0);

  /* SET_IC_VALUES claiming more attribute bytes than payload_len - 8. */
  last_sent_opcode = 0;
  CARD16 byte_len = 8;
  memcpy (buf + 4, &byte_len, 2);
  _Xi18nChangeIC (&xim, &call_data, buf, 12, False);
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);
  g_assert_cmpint (on_incoming_calls, ==, 0);

  /* Trailing unconsumed bytes inside byte_length (2 bytes < attr header 4). */
  last_sent_opcode = 0;
  call_data.major_code = XIM_CREATE_IC;
  byte_len = 2;
  memcpy (buf + 2, &byte_len, 2);
  _Xi18nChangeIC (&xim, &call_data, buf, 6, True);
  g_assert_cmpint (last_sent_opcode, ==, XIM_ERROR);
  g_assert_cmpint (on_incoming_calls, ==, 0);

  teardown_xim (&xim);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/xim/imdkit/read_ic_value_bad_lengths", test_read_ic_value_bad_lengths);
  g_test_add_func ("/xim/imdkit/get_ic_value_unknown_ids", test_get_ic_value_unknown_ids);
  g_test_add_func ("/xim/imdkit/get_ic_unpopulated_nested_attrs_and_truncation",
                   test_get_ic_unpopulated_nested_attrs_and_truncation);
  g_test_add_func ("/xim/imdkit/change_and_get_ic_over_ic_size", test_change_and_get_ic_over_ic_size);
  g_test_add_func ("/xim/imdkit/encoding_negotiation_empty_names_frame",
                   test_encoding_negotiation_empty_names_frame);
  g_test_add_func ("/xim/imdkit/framemgr_bounds_and_padding", test_framemgr_bounds_and_padding);
  g_test_add_func ("/xim/imdkit/framemgr_unaligned_and_swap", test_framemgr_unaligned_and_swap);
  g_test_add_func ("/xim/imdkit/ic_font_and_unaligned_point_rect",
                   test_ic_font_and_unaligned_point_rect);
  g_test_add_func ("/xim/imdkit/read_ic_value_nest_depth_limit",
                   test_read_ic_value_nest_depth_limit);
  g_test_add_func ("/xim/imdkit/create_nested_list_font_validation_and_partial_ic",
                   test_create_nested_list_font_validation_and_partial_ic);
  g_test_add_func ("/xim/imdkit/swap_attributes", test_swap_attributes);
  g_test_add_func ("/xim/imdkit/change_and_get_ic_truncation_edge_cases",
                   test_change_and_get_ic_truncation_edge_cases);
  return g_test_run ();
}

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-xim-method.c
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
#include <X11/Xatom.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>

static int xlib_calls;
static int prop_status = Success;
static Atom prop_realtype = None;
static int prop_realformat = 0;
static unsigned long prop_length = 0;
static unsigned char *prop_data = NULL;
static gboolean prop_write_outputs = TRUE;

static gchar *last_changed_prop = NULL;
static int change_prop_calls = 0;
static XEvent last_sent_event;
static int send_event_calls = 0;
static int xsend_calls = 0;

static Atom
test_XInternAtom (G_GNUC_UNUSED Display *d, const char *name, G_GNUC_UNUSED Bool only_if)
{
  xlib_calls++;
  if (strcmp (name, "@server=nimfx") == 0) return 10;
  if (strcmp (name, "XIM_SERVERS") == 0) return 11;
  if (strcmp (name, "LOCALES") == 0) return 12;
  if (strcmp (name, "TRANSPORT") == 0) return 13;
  return 14;
}

static int
test_XGetWindowProperty (G_GNUC_UNUSED Display *d,
                         G_GNUC_UNUSED Window w,
                         G_GNUC_UNUSED Atom prop,
                         G_GNUC_UNUSED long offset,
                         G_GNUC_UNUSED long len,
                         G_GNUC_UNUSED Bool del,
                         G_GNUC_UNUSED Atom req_type,
                         Atom *actual_type,
                         int *actual_format,
                         unsigned long *nitems,
                         unsigned long *bytes_after,
                         unsigned char **prop_return)
{
  xlib_calls++;
  if (prop_write_outputs)
  {
    *actual_type = prop_realtype;
    *actual_format = prop_realformat;
    *nitems = prop_length;
    *bytes_after = 0;
    *prop_return = prop_data;
    prop_data = NULL;
  }
  return prop_status;
}

static Window
test_XGetSelectionOwner (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED Atom sel)
{
  xlib_calls++;
  return None;
}

static int
test_XSetSelectionOwner (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED Atom sel,
                         G_GNUC_UNUSED Window owner, G_GNUC_UNUSED Time t)
{
  xlib_calls++;
  return 1;
}

static int
test_XChangeProperty (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED Window w,
                      G_GNUC_UNUSED Atom prop, G_GNUC_UNUSED Atom type,
                      G_GNUC_UNUSED int format, G_GNUC_UNUSED int mode,
                      const unsigned char *data, int nelements)
{
  xlib_calls++;
  change_prop_calls++;
  g_free (last_changed_prop);
  last_changed_prop = g_strndup ((const char *) data, (gsize) MAX (0, nelements));
  return 1;
}

static Status
test_XSendEvent (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED Window w,
                 G_GNUC_UNUSED Bool propagate, G_GNUC_UNUSED long mask,
                 XEvent *event)
{
  xlib_calls++;
  send_event_calls++;
  last_sent_event = *event;
  return 1;
}

static int
test_XFlush (G_GNUC_UNUSED Display *d)
{
  xlib_calls++;
  return 1;
}

static int
test_XFree (void *p)
{
  free (p);
  return 1;
}

#undef RootWindow
#define RootWindow(d, s) ((Window) 1)
#undef DefaultScreen
#define DefaultScreen(d) (0)
#define XInternAtom test_XInternAtom
#define XGetWindowProperty test_XGetWindowProperty
#define XGetSelectionOwner test_XGetSelectionOwner
#define XSetSelectionOwner test_XSetSelectionOwner
#define XChangeProperty test_XChangeProperty
#define XSendEvent test_XSendEvent
#define XFlush test_XFlush
#define XFree test_XFree

#include "IMdkit/i18nMethod.c"

static int malloc_fail_at;
static int malloc_count;

static void *
test_malloc (size_t size)
{
  malloc_count++;
  if (malloc_fail_at > 0 && malloc_count == malloc_fail_at)
    return NULL;
  return malloc (size);
}

#define malloc test_malloc
#include "IMdkit/i18nUtil.c"
#undef malloc

#undef XInternAtom
#undef XGetWindowProperty
#undef XGetSelectionOwner
#undef XSetSelectionOwner
#undef XChangeProperty
#undef XSendEvent
#undef XFlush
#undef XFree

Bool
Xi18nXDisconnect (NimfxXim *xim, CARD16 cid)
{
  g_assert_nonnull (_Xi18nFindClient (xim, cid));
  _Xi18nDeleteClient (xim, cid);
  return True;
}

Bool Xi18nXSend (G_GNUC_UNUSED NimfxXim *xim, G_GNUC_UNUSED CARD16 cid,
                 G_GNUC_UNUSED unsigned char *reply, G_GNUC_UNUSED long len)
{
  xsend_calls++;
  return True;
}

int _Xi18nGeometryCallback (G_GNUC_UNUSED NimfxXim *x, G_GNUC_UNUSED IMProtocol *d) { return 0; }
int _Xi18nPreeditStartCallback (G_GNUC_UNUSED NimfxXim *x, G_GNUC_UNUSED IMProtocol *d) { return 0; }
int _Xi18nPreeditDrawCallback (G_GNUC_UNUSED NimfxXim *x, G_GNUC_UNUSED IMProtocol *d) { return 0; }
int _Xi18nPreeditCaretCallback (G_GNUC_UNUSED NimfxXim *x, G_GNUC_UNUSED IMProtocol *d) { return 0; }
int _Xi18nPreeditDoneCallback (G_GNUC_UNUSED NimfxXim *x, G_GNUC_UNUSED IMProtocol *d) { return 0; }
int _Xi18nStatusStartCallback (G_GNUC_UNUSED NimfxXim *x, G_GNUC_UNUSED IMProtocol *d) { return 0; }
int _Xi18nStatusDrawCallback (G_GNUC_UNUSED NimfxXim *x, G_GNUC_UNUSED IMProtocol *d) { return 0; }
int _Xi18nStatusDoneCallback (G_GNUC_UNUSED NimfxXim *x, G_GNUC_UNUSED IMProtocol *d) { return 0; }
int _Xi18nStringConversionCallback (G_GNUC_UNUSED NimfxXim *x, G_GNUC_UNUSED IMProtocol *d) { return 0; }

static void
test_selection_owner_and_delete_bad_property (void)
{
  NimfxXim xim;
  memset (&xim, 0, sizeof (xim));
  xim.display = (Display *) 0x1;

  /* BadWindow without touching output pointers must return False cleanly. */
  prop_status = BadWindow;
  prop_write_outputs = FALSE;
  g_assert_false (SetXi18nSelectionOwner (&xim, 2));
  g_assert_false (DeleteXi18nAtom (&xim));

  /* Wrong property type/format frees data and returns False. */
  prop_status = Success;
  prop_write_outputs = TRUE;
  prop_realtype = XA_STRING;
  prop_realformat = 8;
  prop_length = 4;
  prop_data = malloc (4);
  memset (prop_data, 'x', 4);
  g_assert_false (SetXi18nSelectionOwner (&xim, 2));

  prop_realtype = XA_CARDINAL;
  prop_realformat = 16;
  prop_length = 2;
  prop_data = malloc (4);
  memset (prop_data, 0, 4);
  g_assert_false (DeleteXi18nAtom (&xim));
}

static void
test_return_selection_notify_strings (void)
{
  NimfxXim xim;
  memset (&xim, 0, sizeof (xim));
  xim.display = (Display *) 0x1;
  xim.address.selection = 10;
  xim.address.Localename = 12;
  xim.address.Transportname = 13;

  XSelectionRequestEvent ev = {
    .selection = 10,
    .requestor = 55,
    .property = 77,
    .target = 12,
    .time = 123
  };
  change_prop_calls = 0;
  send_event_calls = 0;
  g_assert_true (WaitXSelectionRequest (&xim, (XEvent *) &ev));
  g_assert_cmpint (change_prop_calls, ==, 1);
  g_assert_cmpint (send_event_calls, ==, 1);
  g_assert_true (g_str_has_prefix (last_changed_prop, "@locale=C,aa,"));
  g_assert_cmpuint (last_sent_event.xselection.property, ==, 77);

  ev.target = 13;
  ev.property = None;
  change_prop_calls = 0;
  g_assert_true (WaitXSelectionRequest (&xim, (XEvent *) &ev));
  g_assert_cmpint (change_prop_calls, ==, 1);
  g_assert_cmpstr (last_changed_prop, ==, "@transport=X/");
  g_assert_cmpuint (last_sent_event.xselection.property, ==, 13);

  ev.target = 999;
  ev.property = 77;
  change_prop_calls = 0;
  send_event_calls = 0;
  g_assert_true (WaitXSelectionRequest (&xim, (XEvent *) &ev));
  g_assert_cmpint (change_prop_calls, ==, 0);
  g_assert_cmpint (send_event_calls, ==, 1);
  g_assert_cmpuint (last_sent_event.xselection.property, ==, None);

  g_clear_pointer (&last_changed_prop, g_free);
}

static void
test_close_im_disconnects_all_clients (void)
{
  NimfxXim xim = { 0 };
  xim.display = (Display *) 0x1;
  prop_status = BadWindow;
  prop_write_outputs = FALSE;
  xlib_calls = 0;

  _Xi18nNewClient (&xim);
  _Xi18nNewClient (&xim);
  Xi18nClient *idle = _Xi18nNewClient (&xim);
  _Xi18nDeleteClient (&xim, idle->connect_id);

  g_assert_true (xi18n_closeIM (&xim));
  g_assert_cmpint (xlib_calls, >, 0);
  g_assert_null (xim.address.clients);
  g_assert_null (xim.address.free_clients);
}

static void
test_close_im_disconnected_no_xlib_and_no_leaks (void)
{
  NimfxXim xim;
  memset (&xim, 0, sizeof (xim));
  xim.display = NULL;

  Xi18nClient *c1 = _Xi18nNewClient (&xim);
  c1->trans_rec = g_malloc0 (16);
  g_free (c1->offset_cache.data);
  c1->offset_cache.data = g_malloc0 (16);
  c1->pending = g_new0 (XIMPending, 1);
  c1->pending->p = g_malloc0 (8);

  Xi18nClient *c2 = _Xi18nNewClient (&xim);
  _Xi18nDeleteClient (&xim, c2->connect_id);
  g_assert_nonnull (xim.address.clients);
  g_assert_nonnull (xim.address.free_clients);

  xlib_calls = 0;
  xi18n_closeIM_disconnected (&xim);
  g_assert_cmpint (xlib_calls, ==, 0);
  g_assert_null (xim.address.clients);
  g_assert_null (xim.address.free_clients);
}

static void
test_send_message_oom (void)
{
  NimfxXim xim;
  unsigned char payload[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };

  memset (&xim, 0, sizeof (xim));
  xim.byte_order = 'l';

  /* Fail 1st malloc inside _Xi18nSendMessage (reply_hdr). */
  xsend_calls = 0;
  malloc_count = 0;
  malloc_fail_at = 1;
  _Xi18nSendMessage (&xim, 1, XIM_ERROR, 0, payload, sizeof (payload));
  g_assert_cmpint (xsend_calls, ==, 0);

  /* Fail 2nd malloc inside _Xi18nSendMessage (reply). */
  xsend_calls = 0;
  malloc_count = 0;
  malloc_fail_at = 2;
  _Xi18nSendMessage (&xim, 1, XIM_ERROR, 0, payload, sizeof (payload));
  g_assert_cmpint (xsend_calls, ==, 0);

  malloc_fail_at = 0;
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/xim/method/selection_owner_and_delete_bad_property",
                   test_selection_owner_and_delete_bad_property);
  g_test_add_func ("/xim/method/return_selection_notify_strings",
                   test_return_selection_notify_strings);
  g_test_add_func ("/xim/method/close_im_disconnects_all_clients",
                   test_close_im_disconnects_all_clients);
  g_test_add_func ("/xim/method/close_im_disconnected_no_xlib_and_no_leaks",
                   test_close_im_disconnected_no_xlib_and_no_leaks);
  g_test_add_func ("/xim/method/send_message_oom", test_send_message_oom);
  return g_test_run ();
}

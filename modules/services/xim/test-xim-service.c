/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-xim-service.c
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
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <string.h>
#include <glib.h>

static int fake_display_fd = -1;
static int close_display_calls;
static int prev_handler_calls;
static XErrorHandler installed_handler;

static int
test_ConnectionNumber (G_GNUC_UNUSED Display *d)
{
  return fake_display_fd;
}

static Status
test_XkbLookupKeySym (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED KeyCode kc,
                      G_GNUC_UNUSED unsigned int state, G_GNUC_UNUSED unsigned int *mods_rtrn,
                      KeySym *keysym_rtrn)
{
  *keysym_rtrn = XK_a;
  return True;
}

static int
test_XEventsQueued (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED int mode)
{
  return 0;
}

static int
test_XPending (G_GNUC_UNUSED Display *d)
{
  return 0;
}

static int
test_XNextEvent (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED XEvent *ev)
{
  return 0;
}

static XErrorHandler
test_XSetErrorHandler (XErrorHandler handler)
{
  XErrorHandler old = installed_handler;
  installed_handler = handler;
  return old;
}

static int
test_XGetErrorText (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED int code, char *buf, int len)
{
  g_strlcpy (buf, "BadWindow", (gsize) len);
  return 0;
}

static int
test_XCloseDisplay (G_GNUC_UNUSED Display *d)
{
  close_display_calls++;
  return 0;
}

#undef ConnectionNumber
#define ConnectionNumber test_ConnectionNumber
#define XkbLookupKeySym test_XkbLookupKeySym
#define XEventsQueued test_XEventsQueued
#define XPending test_XPending
#define XNextEvent test_XNextEvent
#define XSetErrorHandler test_XSetErrorHandler
#define XGetErrorText test_XGetErrorText
#define XCloseDisplay test_XCloseDisplay

#include "nimfx-xim.c"
#include "nimfx-test-ic.h"

static int
sample_prev_handler (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED XErrorEvent *e)
{
  prev_handler_calls++;
  return 0;
}

static int
sample_newer_handler (G_GNUC_UNUSED Display *d, G_GNUC_UNUSED XErrorEvent *e)
{
  return 0;
}

static NimfxXim *
new_test_xim (void)
{
  NimfxXim *xim = g_object_new (NIMFX_TYPE_XIM, NULL);
  xim->display = (Display *) 0x1;
  return xim;
}

static void
reset_xim (NimfxXim *xim)
{
  g_hash_table_remove_all (xim->ics);
  xi18n_closeIM_disconnected (xim);
  xim->display = NULL;
  g_object_unref (xim);
}

static NimfxXimIC *
new_test_ic (NimfxXim *xim)
{
  IMChangeICStruct create = { .connect_id = 1 };

  if (!nimfx_xim_create_ic (xim, &create))
    g_error ("Could not create the XIM test context");

  NimfxXimIC *xic = get_ic (xim, create.connect_id, create.icid);
  if (xic == NULL)
    g_error ("Cannot find the new XIM context %u", create.icid);

  return xic;
}

static void
test_connect_id_ownership_and_icid_uniqueness (void)
{
  NimfxXim *xim = new_test_xim ();
  IMProtocol p;

  memset (&p, 0, sizeof (p));
  p.major_code = XIM_CREATE_IC;
  p.changeic.connect_id = 1;
  g_assert_true (on_incoming_message (xim, &p));
  CARD16 ic1 = p.changeic.icid;
  g_assert_cmpuint (ic1, !=, 0);

  memset (&p, 0, sizeof (p));
  p.major_code = XIM_CREATE_IC;
  p.changeic.connect_id = 2;
  g_assert_true (on_incoming_message (xim, &p));
  CARD16 ic2 = p.changeic.icid;
  g_assert_cmpuint (ic2, !=, ic1);

  /* Client 2 must be rejected across all 9 IC handlers targeting client 1's IC. */
  const struct {
    CARD8 major;
    CARD8 minor;
  } ops[] = {
    { XIM_SET_IC_VALUES, 0 },
    { XIM_GET_IC_VALUES, 0 },
    { XIM_DESTROY_IC, 0 },
    { XIM_FORWARD_EVENT, 0 },
    { XIM_SET_IC_FOCUS, 0 },
    { XIM_UNSET_IC_FOCUS, 0 },
    { XIM_RESET_IC, 0 },
    { XIM_EXTENSION, XIM_EXT_MOVE },
    { XIM_EXTENSION, XIM_EXT_FORWARD_KEYEVENT },
  };
  for (gsize i = 0; i < G_N_ELEMENTS (ops); i++)
  {
    memset (&p, 0, sizeof (p));
    p.major_code = ops[i].major;
    p.any.minor_code = ops[i].minor;
    p.any.connect_id = 2;
    p.changeic.icid = ic1;
    p.destroyic.icid = ic1;
    p.forwardevent.icid = ic1;
    p.changefocus.icid = ic1;
    p.resetic.icid = ic1;
    p.extmove.icid = ic1;
    g_assert_false (on_incoming_message (xim, &p));
  }

  reset_xim (xim);
}

static void
test_attribute_validation (void)
{
  NimfxXim *xim = new_test_xim ();
  IMProtocol p;
  CARD32 v32 = 1;
  XICAttribute unknown = { .name = (char *) "XNFictionalAttr", .value_length = 1, .value = &v32 };

  memset (&p, 0, sizeof (p));
  p.major_code = XIM_CREATE_IC;
  p.changeic.connect_id = 1;
  p.changeic.ic_attr_num = 1;
  p.changeic.ic_attr = &unknown;
  g_assert_true (on_incoming_message (xim, &p));
  CARD16 icid = p.changeic.icid;

  const struct {
    char *name;
    gboolean preedit;
  } attributes[] = {
    { XNInputStyle, FALSE },
    { XNClientWindow, FALSE },
    { XNFocusWindow, FALSE },
    { XNPreeditState, TRUE },
    { XNSpotLocation, TRUE },
  };

  for (gsize i = 0; i < G_N_ELEMENTS (attributes); i++)
  {
    XICAttribute invalid[] = {
      { .name = attributes[i].name, .value_length = 4, .value = NULL },
      { .name = attributes[i].name, .value_length = 2, .value = &v32 },
    };
    for (gsize j = 0; j < G_N_ELEMENTS (invalid); j++)
    {
      IMProtocol request = { .changeic = {
        .major_code = XIM_SET_IC_VALUES,
        .connect_id = 1,
        .icid = icid,
      } };
      if (attributes[i].preedit)
      {
        request.changeic.preedit_attr_num = 1;
        request.changeic.preedit_attr = &invalid[j];
      }
      else
      {
        request.changeic.ic_attr_num = 1;
        request.changeic.ic_attr = &invalid[j];
      }
      g_assert_false (on_incoming_message (xim, &request));
    }
  }

  reset_xim (xim);
}

static void
test_rejected_values (void)
{
  NimfxXim   *xim         = new_test_xim ();
  NimfxXimIC *xic         = new_test_ic (xim);
  gboolean    style       = nimfx_service_ic_get_use_preedit (NIMFX_SERVICE_IC (xic));
  CARD32      window      = 42;
  CARD32      other_style = style ? XIMPreeditNothing : XIMPreeditCallbacks;
  XICAttribute attrs[] = {
    { .name = XNInputStyle, .value = &other_style, .value_length = sizeof other_style },
    { .name = XNFocusWindow, .value = &window, .value_length = sizeof window }
  };
  XICAttribute bad_spot = { .name = XNSpotLocation };
  IMChangeICStruct change = {
    .connect_id = 1, .icid = xic->icid,
    .ic_attr_num = G_N_ELEMENTS (attrs), .ic_attr = attrs,
    .preedit_attr_num = 1, .preedit_attr = &bad_spot
  };

  g_assert_cmpint (nimfx_key_event_type (&xic->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_PRESS);
  g_assert_false (nimfx_xim_set_ic_values (xim, &change));
  g_assert_cmpuint (xic->focus_window, ==, None);
  g_assert_cmpint (nimfx_key_event_type (&xic->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_REPEAT);
  g_assert_cmpint (nimfx_service_ic_get_use_preedit (NIMFX_SERVICE_IC (xic)), ==, style);
  reset_xim (xim);
}

static void
test_effective_window (void)
{
  NimfxXim   *xim = new_test_xim ();
  NimfxXimIC *xic = new_test_ic (xim);

  set_windows (xic, 41, None);
  g_assert_cmpint (nimfx_key_event_type (&xic->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_PRESS);
  set_windows (xic, 41, 41);
  g_assert_cmpint (nimfx_key_event_type (&xic->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_REPEAT);
  set_windows (xic, 41, None);
  g_assert_cmpint (nimfx_key_event_type (&xic->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_REPEAT);
  set_windows (xic, 42, None);
  g_assert_cmpint (nimfx_key_event_type (&xic->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_PRESS);
  reset_xim (xim);
}

static void
test_focus_transfer (void)
{
  NimfxXim           *xim   = new_test_xim ();
  NimfxXimIC         *first = new_test_ic (xim);
  IMChangeFocusStruct focus = { .connect_id = 1, .icid = first->icid };

  g_assert_true (nimfx_xim_set_ic_focus (xim, &focus));
  g_assert_cmpint (nimfx_key_event_type (&first->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_PRESS);
  g_assert_true (nimfx_xim_set_ic_focus (xim, &focus));
  g_assert_cmpint (nimfx_key_event_type (&first->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_REPEAT);

  /* The second context receives the release before the first loses focus. */
  focus.icid = new_test_ic (xim)->icid;
  g_assert_true (nimfx_xim_set_ic_focus (xim, &focus));
  focus.icid = first->icid;
  g_assert_true (nimfx_xim_set_ic_focus (xim, &focus));
  g_assert_cmpint (nimfx_key_event_type (&first->keys, 38, TRUE, 0), ==, NIMFX_EVENT_KEY_PRESS);
  reset_xim (xim);
}

static void
test_xim_extension_dispatch (void)
{
  NimfxXim *xim = new_test_xim ();
  IMProtocol p;

  memset (&p, 0, sizeof (p));
  p.major_code = XIM_CREATE_IC;
  p.changeic.connect_id = 1;
  g_assert_true (on_incoming_message (xim, &p));
  CARD16 icid = p.changeic.icid;

  memset (&p, 0, sizeof (p));
  p.major_code = XIM_EXTENSION;
  p.any.minor_code = XIM_EXT_MOVE;
  p.extmove.connect_id = 1;
  p.extmove.icid = icid;
  p.extmove.x = 123;
  p.extmove.y = 456;
  g_assert_true (on_incoming_message (xim, &p));
  NimfxXimIC *xic = g_hash_table_lookup (xim->ics, GUINT_TO_POINTER (icid));
  g_assert_nonnull (xic);
  g_assert_true (xic->has_spot);
  g_assert_cmpint (xic->spot.x, ==, 123);
  g_assert_cmpint (xic->spot.y, ==, 456);

  memset (&p, 0, sizeof (p));
  p.major_code = XIM_EXTENSION;
  p.any.minor_code = XIM_EXT_FORWARD_KEYEVENT;
  p.forwardevent.connect_id = 1;
  p.forwardevent.icid = icid;
  p.forwardevent.event.xkey.type = KeyPress;
  p.forwardevent.event.xkey.keycode = 38;
  g_assert_true (on_incoming_message (xim, &p));

  memset (&p, 0, sizeof (p));
  p.major_code = XIM_EXTENSION;
  p.any.minor_code = 0x7f;
  p.any.connect_id = 1;
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*unknown XIM extension*");
  g_assert_false (on_incoming_message (xim, &p));
  g_test_assert_expected_messages ();

  reset_xim (xim);
}

static void
test_xerror_handler_chaining (void)
{
  NimfxXim *xim = new_test_xim ();
  XErrorEvent err = { .error_code = BadWindow, .request_code = 1, .minor_code = 0, .resourceid = 9 };

  prev_handler_calls = 0;
  active_xim = xim;
  prev_xerror_handler = sample_prev_handler;
  installed_handler = on_xerror;

  on_xerror ((Display *) 0x2, &err);
  g_assert_cmpint (prev_handler_calls, ==, 1);

  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*X error: BadWindow*");
  on_xerror (xim->display, &err);
  g_test_assert_expected_messages ();
  g_assert_cmpint (prev_handler_calls, ==, 1);

  /* Newer handler installed after nimfx-xim must stay installed. */
  installed_handler = sample_newer_handler;
  restore_xerror_handler (xim);
  g_assert_true (installed_handler == sample_newer_handler);
  g_assert_null (active_xim);
  g_assert_null (prev_xerror_handler);

  reset_xim (xim);
}

static void
test_display_closed_on_hup (void)
{
  int fds[2];
  NimfxXim *xim = new_test_xim ();

  g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM, 0, fds), ==, 0);
  fake_display_fd = fds[0];
  close_display_calls = 0;
  active_xim = xim;
  prev_xerror_handler = sample_prev_handler;
  installed_handler = on_xerror;

  _Xi18nNewClient (xim);
  Xi18nClient *c2 = _Xi18nNewClient (xim);
  _Xi18nDeleteClient (xim, c2->connect_id);
  g_hash_table_insert (xim->ics, GUINT_TO_POINTER (1), nimfx_xim_ic_new (xim, 1, 1));

  xim->xevent_source = nimfx_xevent_source_new (xim);
  g_source_attach (xim->xevent_source, NULL);

  close (fds[1]);
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*X11 connection closed*");
  gint64 end = g_get_monotonic_time () + 200 * G_TIME_SPAN_MILLISECOND;
  while (xim->display != NULL && g_get_monotonic_time () < end)
    g_main_context_iteration (NULL, FALSE);
  g_test_assert_expected_messages ();

  g_assert_null (xim->display);
  g_assert_cmpuint (g_hash_table_size (xim->ics), ==, 0);
  g_assert_null (xim->address.clients);
  g_assert_null (xim->address.free_clients);
  g_assert_cmpint (fcntl (fds[0], F_GETFD), ==, -1);
  g_assert_cmpint (errno, ==, EBADF);
  g_assert_cmpint (close_display_calls, ==, 0);
  g_assert_null (active_xim);
  g_assert_true (installed_handler == sample_prev_handler);

  fake_display_fd = -1;
  g_object_unref (xim);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  nimfx_test_register_engine (module_register_type, module_get_type);
  g_test_add_func ("/xim/service/connect_id_ownership_and_icid_uniqueness",
                   test_connect_id_ownership_and_icid_uniqueness);
  g_test_add_func ("/xim/service/attribute_validation", test_attribute_validation);
  g_test_add_func ("/xim/service/rejected-values", test_rejected_values);
  g_test_add_func ("/xim/service/effective-window", test_effective_window);
  g_test_add_func ("/xim/service/focus-transfer", test_focus_transfer);
  g_test_add_func ("/xim/service/xim_extension_dispatch", test_xim_extension_dispatch);
  g_test_add_func ("/xim/service/xerror_handler_chaining", test_xerror_handler_chaining);
  g_test_add_func ("/xim/service/display_closed_on_hup", test_display_closed_on_hup);
  return g_test_run ();
}

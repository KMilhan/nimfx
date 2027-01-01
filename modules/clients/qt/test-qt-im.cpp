/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

/* Types into a real QLineEdit through the input context of the module. Built for
 * Qt 5 and for Qt 6. */

#include "im-nimfx-qt.cpp"
#include <QtPlugin>
#include <QtWidgets/QLineEdit>
#include "nimfx-test-schemas.h"
#include "nimfx-test-server.h"

static gchar                 *original_path;
static QPlatformInputContext *context;

/* Has another name than the installed plugin. A platform without a real keyboard
 * sends no keys to the context, so the test does that. */
class TestPlugin : public NimfxInputContextPlugin
{
  Q_OBJECT
  Q_PLUGIN_METADATA (IID QPlatformInputContextFactoryInterface_iid FILE "./test-qt-im.json")

public:
  QPlatformInputContext *create (const QString &key, const QStringList &parameters) override
  {
    context = NimfxInputContextPlugin::create (key, parameters);
    return context;
  }
};

Q_IMPORT_PLUGIN (TestPlugin)

/* Writes down what the text field gets. */
class Recorder : public QObject
{
public:
  QByteArray log;

  void expect (const char *expected)
  {
    g_assert_cmpstr (log.constData (), ==, expected);
    log.clear ();
  }

protected:
  bool eventFilter (QObject *object, QEvent *event) override
  {
    if (event->type () == QEvent::InputMethod)
    {
      const QInputMethodEvent *input = static_cast<QInputMethodEvent *> (event);

      if (input->replacementLength ())
        log += "delete(" + QByteArray::number (input->replacementStart ()) + ","
                         + QByteArray::number (input->replacementLength ()) + ") ";
      if (!input->commitString ().isEmpty ())
        log += "commit(" + input->commitString ().toUtf8 () + ") ";
      if (!input->preeditString ().isEmpty ())
        log += "preedit(" + input->preeditString ().toUtf8 () + ") ";
    }

    return QObject::eventFilter (object, event);
  }
};

static void
expect_requests (TestServer *server, const QByteArray &expected)
{
  QCoreApplication::processEvents ();
  test_server_assert_requests (server, expected.constData (), TRUE);
}

static void
expect_text (const QLineEdit &field, const char *expected)
{
  const QByteArray text = field.text ().toUtf8 ();

  g_assert_cmpstr (text.constData (), ==, expected);
}

static bool
send_key (QEvent::Type type, quint32 code, quint32 key, bool repeat)
{
  const QKeyEvent event (type, 0, Qt::NoModifier, code, key, 0, QString (), repeat);

  return context->filterEvent (&event);
}

static bool
press (char key)
{
  return send_key (QEvent::KeyPress, 0, key, false);
}

/* A window with a text field that has the focus */
class Program
{
public:
  Program () :
    server (test_server_start (TEST_SERVER_NORMAL)),
    app (argc, argv),
    field (&window)
  {
    g_assert_nonnull (context);
    field.installEventFilter (&recorder);
    field.setMaxLength (200000);
    /* Window managers leave this window alone. */
    window.setWindowFlag (Qt::X11BypassWindowManagerHint);
    window.move (100, 50);
    window.show ();
    window.activateWindow ();
    field.setFocus ();
    for (int i = 0; i < 5000 && !field.hasFocus (); i++)
    {
      QCoreApplication::processEvents ();
      g_usleep (1000);
    }
    g_assert_true (field.hasFocus ());
  }

  ~Program ()
  {
    test_server_stop (server);
  }

private:
  char  name[8] = "test";
  char *argv[2] = { name, nullptr };
  int   argc    = 1;

public:
  TestServer  *server;
  QApplication app;
  QWidget      window;
  QLineEdit    field;
  Recorder     recorder;
};

static void
test_auto_repeat (void)
{
  Program program;

  g_assert_true  (send_key (QEvent::KeyPress,   38, 'a', false));
  g_assert_false (send_key (QEvent::KeyPress,   60, '.', false));
  g_assert_false (send_key (QEvent::KeyRelease, 60, '.', true));
  g_assert_false (send_key (QEvent::KeyPress,   60, '.', true));
  g_assert_false (send_key (QEvent::KeyRelease, 60, '.', false));
  g_assert_true  (send_key (QEvent::KeyRelease, 38, 'a', true));
  g_assert_true  (send_key (QEvent::KeyPress,   38, 'a', true));
  program.recorder.expect ("preedit(a) preedit(aa) ");
  expect_requests (program.server, "hello A.create A.focus-in A.key(a) A.key(.) "
                                   "A.repeat(.) A.key(.) A.repeat(a)");

  /* A virtual keyboard can omit the scan codes of both keys. */
  g_assert_true  (send_key (QEvent::KeyPress,   0, 'b', false));
  g_assert_false (send_key (QEvent::KeyRelease, 0, '.', true));
  g_assert_false (send_key (QEvent::KeyPress,   0, '.', false));
  g_assert_true  (send_key (QEvent::KeyRelease, 0, 'b', true));
}

static void
test_typing (void)
{
  Program program;

  expect_requests (program.server, "hello A.create A.focus-in");

  g_assert_true (press ('a'));
  g_assert_true (press ('b'));
  program.recorder.expect ("preedit(a) preedit(ab) ");
  g_assert_true (press (' '));
  program.recorder.expect ("commit(ab) ");
  g_assert_false (press (' '));
  expect_text (program.field, "ab");
  expect_requests (program.server, "A.key(a) A.key(b) A.key( ) A.key( )");

  /* A click goes to another place in the text. */
  g_assert_true (press ('a'));
  program.recorder.expect ("preedit(a) ");
  QMouseEvent click (QEvent::MouseButtonPress, QPointF (5, 5), QPointF (105, 55),
                     Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QCoreApplication::sendEvent (&program.field, &click);
  program.recorder.expect ("commit(a) ");
  expect_requests (program.server, "A.key(a) A.reset");

  program.field.setEchoMode (QLineEdit::Password);
  expect_requests (program.server, "A.password(1)");
  program.field.setEchoMode (QLineEdit::Normal);
  expect_requests (program.server, "A.password(0)");

  g_assert_true (press ('a'));
  program.recorder.expect ("preedit(a) ");
  program.field.clearFocus ();
  program.recorder.expect ("commit(a) ");
  expect_requests (program.server, "A.key(a) A.reset A.focus-out");
}

/* A program can go on to another field when a text arrives. Here this happens while
 * a popup takes the focus. Before other focus changes, Qt asks for the text itself. */
static void
test_focus_moves_twice (void)
{
  Program   program;
  QLineEdit popup (&program.window);
  QLineEdit next  (&program.window);

  popup.show ();
  next.show ();
  QObject::connect (&program.field, &QLineEdit::textEdited, &next,
                    [&next] { next.setFocus (); });

  g_assert_true (press ('a'));
  popup.setFocus (Qt::PopupFocusReason);
  expect_text (program.field, "a");
  g_assert_true (QGuiApplication::focusObject () == &next);

  g_assert_true (press ('b'));
  g_assert_true (press (' '));
  expect_text (popup, "");
  expect_text (next, "b");
}

static NimfxStatus
delete_surrounding (G_GNUC_UNUSED guint32 key, GByteArray *reply)
{
  const guint start = nimfx_begin_action (reply, NIMFX_ACTION_DELETE_SURROUNDING);

  nimfx_put_uint32 (reply, -2);
  nimfx_put_uint32 (reply, 1);
  nimfx_end_action (reply, start);

  return NIMFX_STATUS_HANDLED;
}

static void
test_surrounding_text (void)
{
  Program program;

  /* The library sends only a part of a long line. */
  program.field.setText (QString (100000, QChar (0xac00)));
  g_assert_true (press ('?'));
  program.recorder.expect ("commit(1000,1000) ");

  /* Qt counts the emoji as two characters. */
  program.field.setText (QString::fromUtf8 ("가😀나"));
  program.field.setCursorPosition (3);
  g_assert_true (press ('?'));
  program.recorder.expect ("commit(3,2) ");

  test_server_answer_key = delete_surrounding;
  program.field.setText (QString::fromUtf8 ("가😀나"));
  g_assert_true (press ('<'));
  program.recorder.expect ("delete(-3,2) ");
  expect_text (program.field, "가나");
}

class MoveFocusOnQuery : public QObject
{
public:
  MoveFocusOnQuery (QWidget &from, QWidget &to, Qt::InputMethodQuery query)
    : target (to), trigger (query)
  {
    from.installEventFilter (this);
  }

protected:
  bool eventFilter (QObject *object, QEvent *event) override
  {
    if (event->type () == QEvent::InputMethodQuery &&
        static_cast<QInputMethodQueryEvent *> (event)->queries ().testFlag (trigger))
    {
      object->removeEventFilter (this);
      target.setFocus (Qt::PopupFocusReason);
    }
    return false;
  }

private:
  QWidget &target;
  Qt::InputMethodQuery trigger;
};

static void
test_focus_during_surrounding (void)
{
  Program program;
  QLineEdit next (&program.window);
  next.show ();
  next.setText (QString::fromUtf8 ("다"));
  program.field.setText (QString::fromUtf8 ("가😀나"));

  MoveFocusOnQuery move (program.field, next, Qt::ImSurroundingText);
  test_server_answer_key = delete_surrounding;
  g_assert_true (press ('<'));
  g_assert_true (next.hasFocus ());
  expect_text (program.field, "가😀나");
  expect_text (next, "다");

  program.field.setFocus ();
  MoveFocusOnQuery move_again (program.field, next, Qt::ImSurroundingText);
  g_assert_false (NimfxInputContext::on_retrieve_surrounding (nullptr, context));
  g_assert_true (next.hasFocus ());
}

static void
test_focus_during_hints (void)
{
  Program program;
  QLineEdit next (&program.window);
  next.setEchoMode (QLineEdit::Password);
  next.show ();
  expect_requests (program.server, "hello A.create A.focus-in");

  MoveFocusOnQuery move (program.field, next, Qt::ImHints);
  QGuiApplication::inputMethod ()->update (Qt::ImHints);
  g_assert_true (next.hasFocus ());
  expect_requests (program.server, "A.focus-out A.password(1) A.focus-in");
}

#if QT_VERSION >= QT_VERSION_CHECK (6, 2, 0)
static void
test_focus_during_readonly (void)
{
  Program program;
  QLineEdit next (&program.window);
  next.show ();

  MoveFocusOnQuery move (program.field, next, Qt::ImReadOnly);
  context->update (Qt::ImReadOnly);
  g_assert_true (next.hasFocus ());
  g_assert_true (press ('a'));
  g_assert_true (press (' '));
  expect_text (next, "a");
  expect_text (program.field, "");
}
#endif

static void
test_readonly_im_enabled (void)
{
  Program program;

  expect_requests (program.server, "hello A.create A.focus-in");
  g_assert_true (press ('a'));
  program.recorder.expect ("preedit(a) ");

  /* Switching a focused field to read-only must emit focus-out via ImEnabled. */
  program.field.setReadOnly (true);
  program.recorder.expect ("commit(a) ");
  expect_requests (program.server, "A.key(a) A.reset A.focus-out");
  g_assert_false (press ('b'));

  /* Re-enabling editing must restore focus-in without needing a focus change. */
  program.field.setReadOnly (false);
  expect_requests (program.server, "A.focus-in");
  g_assert_true (press ('b'));
  program.recorder.expect ("preedit(b) ");
  expect_requests (program.server, "A.key(b)");
}

static void
test_mouse_reset_dedup_and_unfocused (void)
{
  Program program;

  expect_requests (program.server, "hello A.create A.focus-in");

  /* Two propagated presses with the same non-zero timestamp reset only once. */
  QMouseEvent click1 (QEvent::MouseButtonPress, QPointF (5, 5), QPointF (105, 55),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  click1.setTimestamp (4242);
  QMouseEvent click2 (QEvent::MouseButtonPress, QPointF (5, 5), QPointF (105, 55),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  click2.setTimestamp (4242);
  QCoreApplication::sendEvent (&program.field, &click1);
  QCoreApplication::sendEvent (&program.window, &click2);
  expect_requests (program.server, "A.reset");

  /* Release clears dedup timestamp so a new press with the same timestamp resets again. */
  QMouseEvent release (QEvent::MouseButtonRelease, QPointF (5, 5), QPointF (105, 55),
                       Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QCoreApplication::sendEvent (&program.field, &release);
  QCoreApplication::sendEvent (&program.field, &click1);
  expect_requests (program.server, "A.reset");

  /* timestamp == 0 always resets. */
  QMouseEvent zero1 (QEvent::MouseButtonPress, QPointF (5, 5), QPointF (105, 55),
                     Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  zero1.setTimestamp (0);
  QMouseEvent zero2 (QEvent::MouseButtonPress, QPointF (5, 5), QPointF (105, 55),
                     Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  zero2.setTimestamp (0);
  QCoreApplication::sendEvent (&program.field, &zero1);
  QCoreApplication::sendEvent (&program.field, &zero2);
  expect_requests (program.server, "A.reset A.reset");

  /* Clicks while no input field has focus must not send IPC resets. */
  program.field.clearFocus ();
  expect_requests (program.server, "A.reset A.focus-out");
  QMouseEvent unfocused (QEvent::MouseButtonPress, QPointF (5, 5), QPointF (105, 55),
                         Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  unfocused.setTimestamp (5555);
  QCoreApplication::sendEvent (&program.window, &unfocused);
  expect_requests (program.server, "");
}

static void
test_mouse_reset_setting_toggle (void)
{
  Program program;
  g_autoptr(GSettings) settings = g_settings_new (NIMFX_QT_SCHEMA_ID);

  expect_requests (program.server, "hello A.create A.focus-in");
  g_settings_set_boolean (settings, "reset-on-mouse-button-press", FALSE);
  QMouseEvent click (QEvent::MouseButtonPress, QPointF (5, 5), QPointF (105, 55),
                     Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  click.setTimestamp (777);
  QCoreApplication::sendEvent (&program.field, &click);
  expect_requests (program.server, "");

  g_settings_set_boolean (settings, "reset-on-mouse-button-press", TRUE);
  click.setTimestamp (778);
  QCoreApplication::sendEvent (&program.field, &click);
  expect_requests (program.server, "A.reset");
  g_settings_reset (settings, "reset-on-mouse-button-press");
}

static void
test_im_enabled_and_reentrant_focus_reject (void)
{
  Program program;
  QLineEdit other (&program.window);
  other.show ();
  other.setReadOnly (true);

  expect_requests (program.server, "hello A.create A.focus-in");
  other.setFocus ();
  expect_requests (program.server, "A.reset A.focus-out");
  g_assert_false (press ('x'));
}

#if QT_VERSION >= QT_VERSION_CHECK (6, 2, 0)
/* Mimics Qt 6.4 QLineEdit, which reports Qt::ImEnabled = true even when read-only. */
class Qt64LikeEditor : public QWidget
{
public:
  bool read_only = false;

  explicit Qt64LikeEditor (QWidget *parent = nullptr) : QWidget (parent)
  {
    setAttribute (Qt::WA_InputMethodEnabled, true);
    setFocusPolicy (Qt::StrongFocus);
  }

  QVariant inputMethodQuery (Qt::InputMethodQuery query) const override
  {
    if (query == Qt::ImEnabled)
      return true;
    if (query == Qt::ImReadOnly)
      return read_only;
    return QWidget::inputMethodQuery (query);
  }
};
#endif

static void
test_qt6_im_readonly_when_im_enabled_true (void)
{
  Program program;

  /* Focusing an already read-only QLineEdit stays unfocused on every Qt version. */
  QLineEdit ro (&program.window);
  ro.setReadOnly (true);
  ro.show ();
  expect_requests (program.server, "hello A.create A.focus-in");
  ro.setFocus ();
  expect_requests (program.server, "A.reset A.focus-out");

#if QT_VERSION >= QT_VERSION_CHECK (6, 2, 0)
  Qt64LikeEditor ed (&program.window);
  ed.show ();
  ed.setFocus ();
  expect_requests (program.server, "A.focus-in");
  ed.read_only = true;
  QGuiApplication::inputMethod ()->update (Qt::ImReadOnly);
  expect_requests (program.server, "A.focus-out");
  ed.read_only = false;
  QGuiApplication::inputMethod ()->update (Qt::ImReadOnly);
  expect_requests (program.server, "A.focus-in");
#endif
}

static void
test_focus_during_cursor_query (void)
{
  Program program;
  QLineEdit next (&program.window);
  next.setText (QStringLiteral ("several letters"));
  next.show ();
  QCoreApplication::processEvents ();

  MoveFocusOnQuery move (program.field, next, Qt::ImCursorRectangle);
  context->update (Qt::ImCursorRectangle);
  g_assert_true (next.hasFocus ());

  /* The reply to the key follows all the cursor messages on the same connection. */
  g_assert_false (press ('.'));
  const QRect rect = next.inputMethodQuery (Qt::ImCursorRectangle).toRect ();
  const QPoint point = next.mapToGlobal (rect.topLeft ());
  const int expected = QHighDpi::toNativePixels (point, program.window.windowHandle ()).x ();
  const NimfxRectangle got = test_server_get_last_cursor (program.server);
  g_assert_cmpint (got.x, ==, expected);
}

static void
test_cursor_location_hidpi (void)
{
  Program program;
  program.window.move (100, 50);
  QGuiApplication::inputMethod ()->update (Qt::ImCursorRectangle);
  QCoreApplication::processEvents ();

  const QRect rect = program.field.inputMethodQuery (Qt::ImCursorRectangle).toRect ();
  const QPoint point = program.window.windowHandle ()->mapToGlobal (rect.topLeft ());
  const QRect native = QHighDpi::toNativePixels (QRect (point, rect.size ()),
                                                 program.window.windowHandle ());
  const NimfxRectangle got = test_server_get_last_cursor (program.server);
  g_assert_cmpint (got.x, ==, native.x ());
  g_assert_cmpint (got.y, ==, native.y ());
  g_assert_cmpint (got.width, ==, native.width ());
  g_assert_cmpint (got.height, ==, native.height ());
}

/* The popup of the server must follow the window. */
static void
test_cursor_location (void)
{
  Program program;

  for (const int x : { 100, 200 })
  {
    program.window.move (x, 50);
    QGuiApplication::inputMethod ()->update (Qt::ImCursorRectangle);
    QGuiApplication::inputMethod ()->update (Qt::ImCursorRectangle);

    const int cursor   = program.field.inputMethodQuery (Qt::ImCursorRectangle).toRect ().x ();
    const int expected = QHighDpi::toNativePixels (QPoint (x + cursor, 50),
                                                   program.window.windowHandle ()).x ();
    expect_requests (program.server, QByteArray (x == 100 ? "hello A.create A.focus-in " : "") +
                                     "A.cursor(" + QByteArray::number (expected) + ")");
  }
}

/* A Wayland program does not know where its windows are, and must not tell a wrong
 * place. The offscreen platform stands in for Wayland. */
static void
test_unknown_cursor_location (void)
{
  Program program;

  QGuiApplication::inputMethod ()->update (Qt::ImCursorRectangle);
  expect_requests (program.server, "hello A.create A.focus-in");
}

struct TestCase
{
  const char *platform;
  const char *scale_factor;
  void      (*run) (void);
};

/* A process can have only one QApplication and one platform. */
static void
run_in_subprocess (gconstpointer data)
{
  const TestCase *test_case = static_cast<const TestCase *> (data);

  if (g_test_subprocess ())
  {
    test_case->run ();
    return;
  }

  if (g_str_equal (test_case->platform, "xcb") && !g_getenv ("DISPLAY"))
  {
    g_test_skip ("There is no X server");
    return;
  }

  g_setenv ("QT_QPA_PLATFORM", test_case->platform, TRUE);
  if (test_case->scale_factor)
    g_setenv ("QT_SCALE_FACTOR", test_case->scale_factor, TRUE);
  else
    g_unsetenv ("QT_SCALE_FACTOR");
  g_setenv ("PATH", original_path, TRUE);
  g_test_trap_subprocess (nullptr, 0, G_TEST_SUBPROCESS_INHERIT_STDERR);
  g_test_trap_assert_passed ();
}

/* In Qt 5, the metadata of both plugins has the same name. */
#define qt_pluginMetaData qt_test_plugin_metadata
#include "test-qt-im.moc"

int
main (int argc, char **argv)
{
  original_path = g_strdup (g_getenv ("PATH"));

  gchar *schemas = nimfx_test_use_schemas (SCHEMA_SRCDIR);

  test_server_init ();
  /* The plugin of this test */
  g_setenv ("QT_IM_MODULE", "nimfx-test", TRUE);
  g_unsetenv ("QT_IM_MODULES");

  g_test_init (&argc, &argv, nullptr);

  static const TestCase typing       = { "offscreen", nullptr, test_typing };
  static const TestCase repeat       = { "offscreen", nullptr, test_auto_repeat };
  static const TestCase focus        = { "offscreen", nullptr, test_focus_moves_twice };
  static const TestCase surrounding  = { "offscreen", nullptr, test_surrounding_text };
  static const TestCase move_surrounding = { "offscreen", nullptr, test_focus_during_surrounding };
  static const TestCase move_hints       = { "offscreen", nullptr, test_focus_during_hints };
#if QT_VERSION >= QT_VERSION_CHECK (6, 2, 0)
  static const TestCase move_readonly = { "offscreen", nullptr, test_focus_during_readonly };
#endif
  static const TestCase readonly_im  = { "offscreen", nullptr, test_readonly_im_enabled };
  static const TestCase mouse_dedup  = { "offscreen", nullptr, test_mouse_reset_dedup_and_unfocused };
  static const TestCase mouse_toggle = { "offscreen", nullptr, test_mouse_reset_setting_toggle };
  static const TestCase im_reject    = { "offscreen", nullptr, test_im_enabled_and_reentrant_focus_reject };
  static const TestCase qt6_ro       = { "offscreen", nullptr, test_qt6_im_readonly_when_im_enabled_true };
  static const TestCase unknown      = { "offscreen", nullptr, test_unknown_cursor_location };
  static const TestCase cursor       = { "xcb",       nullptr, test_cursor_location };
  static const TestCase move_cursor  = { "xcb",       nullptr, test_focus_during_cursor_query };
  static const TestCase cursor_hidpi = { "xcb",       "2",     test_cursor_location_hidpi };

  g_test_add_data_func ("/qt/im/typing",                  &typing,       run_in_subprocess);
  g_test_add_data_func ("/qt/im/auto-repeat",             &repeat,       run_in_subprocess);
  g_test_add_data_func ("/qt/im/focus-moves-twice",       &focus,        run_in_subprocess);
  g_test_add_data_func ("/qt/im/surrounding-text",        &surrounding,  run_in_subprocess);
  g_test_add_data_func ("/qt/im/focus-during-surrounding", &move_surrounding, run_in_subprocess);
  g_test_add_data_func ("/qt/im/focus-during-hints",       &move_hints,       run_in_subprocess);
#if QT_VERSION >= QT_VERSION_CHECK (6, 2, 0)
  g_test_add_data_func ("/qt/im/focus-during-readonly",    &move_readonly,    run_in_subprocess);
#endif
  g_test_add_data_func ("/qt/im/readonly-im-enabled",     &readonly_im,  run_in_subprocess);
  g_test_add_data_func ("/qt/im/mouse-reset-dedup",       &mouse_dedup,  run_in_subprocess);
  g_test_add_data_func ("/qt/im/mouse-reset-toggle",      &mouse_toggle, run_in_subprocess);
  g_test_add_data_func ("/qt/im/im-enabled-focus-reject", &im_reject,    run_in_subprocess);
  g_test_add_data_func ("/qt/im/qt6-im-readonly",         &qt6_ro,       run_in_subprocess);
  g_test_add_data_func ("/qt/im/unknown-cursor-location", &unknown,      run_in_subprocess);
  g_test_add_data_func ("/qt/im/cursor-location",         &cursor,       run_in_subprocess);
  g_test_add_data_func ("/qt/im/focus-during-cursor-query", &move_cursor, run_in_subprocess);
  g_test_add_data_func ("/qt/im/cursor-location-hidpi",   &cursor_hidpi, run_in_subprocess);

  const gint status = g_test_run ();

  test_server_exit ();
  nimfx_test_remove_schemas (schemas);
  g_free (original_path);
  return status;
}

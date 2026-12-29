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

  /* Clicks while no input field has focus must not send IPC resets. */
  program.field.clearFocus ();
  expect_requests (program.server, "A.reset A.focus-out");
  QMouseEvent unfocused (QEvent::MouseButtonPress, QPointF (5, 5), QPointF (105, 55),
                         Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  unfocused.setTimestamp (5555);
  QCoreApplication::sendEvent (&program.window, &unfocused);
  expect_requests (program.server, "");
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

  static const TestCase typing      = { "offscreen", test_typing };
  static const TestCase repeat      = { "offscreen", test_auto_repeat };
  static const TestCase focus       = { "offscreen", test_focus_moves_twice };
  static const TestCase surrounding = { "offscreen", test_surrounding_text };
  static const TestCase readonly_im = { "offscreen", test_readonly_im_enabled };
  static const TestCase mouse_dedup = { "offscreen", test_mouse_reset_dedup_and_unfocused };
  static const TestCase unknown     = { "offscreen", test_unknown_cursor_location };
  static const TestCase cursor      = { "xcb",       test_cursor_location };

  g_test_add_data_func ("/qt/im/typing",                  &typing,      run_in_subprocess);
  g_test_add_data_func ("/qt/im/auto-repeat",             &repeat,      run_in_subprocess);
  g_test_add_data_func ("/qt/im/focus-moves-twice",       &focus,       run_in_subprocess);
  g_test_add_data_func ("/qt/im/surrounding-text",        &surrounding, run_in_subprocess);
  g_test_add_data_func ("/qt/im/readonly-im-enabled",     &readonly_im, run_in_subprocess);
  g_test_add_data_func ("/qt/im/mouse-reset-dedup",       &mouse_dedup, run_in_subprocess);
  g_test_add_data_func ("/qt/im/unknown-cursor-location", &unknown,     run_in_subprocess);
  g_test_add_data_func ("/qt/im/cursor-location",         &cursor,      run_in_subprocess);

  const gint status = g_test_run ();

  test_server_exit ();
  nimfx_test_remove_schemas (schemas);
  g_free (original_path);
  return status;
}

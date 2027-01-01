/* -*- Mode: C++; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * im-nimfx-qt.cpp
 * This file is part of Nimfx.
 *
 * Copyright (C) 2015-2019 Hodong Kim <hodong@nimfsoft.art>
 * Copyright (C) 2020-2024 Kevin Kim <chaeya@gmail.com>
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

#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QPointer>
#include <QSet>
#include <QTextFormat>
#include <QWindow>
#include <QtGui/private/qhighdpiscaling_p.h>
#include <QtGui/qpa/qplatforminputcontext.h>
#include <QtGui/qpa/qplatforminputcontextplugin_p.h>
#include <QtWidgets/QApplication>
#include "nimfx-im.h"
#include "nimfx-qt-text.h"
#include <gio/gio.h>

// Qt5 and Qt6 programs have separate settings.
#define NIMFX_QT_SCHEMA_ID "org.nimfx.clients.qt" QT_STRINGIFY (QT_VERSION_MAJOR)

class NimfxInputContext;

class NimfxEventHandler : public QObject
{
  Q_OBJECT

public:
  NimfxEventHandler (NimfxIM *im, NimfxInputContext *context);

  ~NimfxEventHandler ()
  {}

  void detach ()
  {
    m_im = NULL;
    m_context = nullptr;
  }

protected:
  bool eventFilter (QObject *obj, QEvent *event) override;

private:
  NimfxIM                     *m_im;
  QPointer<NimfxInputContext>  m_context;
  quint64                      m_last_press_timestamp;
};

class NimfxInputContext : public QPlatformInputContext
{
  Q_OBJECT
public:
   NimfxInputContext ();
  ~NimfxInputContext ();

  bool hasFocus () const { return m_has_focus; }

  virtual bool isValid () const;
  virtual void reset ();
  virtual void commit ();
  virtual void update (Qt::InputMethodQueries);
  virtual void invokeAction (QInputMethod::Action, int cursorPosition);
  virtual bool filterEvent (const QEvent *event);
  virtual QRectF keyboardRect () const;
  virtual bool isAnimating () const;
  virtual void showInputPanel ();
  virtual void hideInputPanel ();
  virtual bool isInputPanelVisible () const;
  virtual QLocale locale () const;
  virtual Qt::LayoutDirection inputDirection() const;
  virtual void setFocusObject (QObject *object);

  // nimfx signal callbacks
  static void     on_preedit_start        (NimfxIM     *im,
                                           gpointer     user_data);
  static void     on_preedit_end          (NimfxIM     *im,
                                           gpointer     user_data);
  static void     on_preedit_changed      (NimfxIM     *im,
                                           gpointer     user_data);
  static void     on_commit               (NimfxIM     *im,
                                           const gchar *text,
                                           gpointer     user_data);
  static gboolean on_retrieve_surrounding (NimfxIM     *im,
                                           gpointer     user_data);
  static gboolean on_delete_surrounding   (NimfxIM     *im,
                                           gint         offset,
                                           gint         n_chars,
                                           gpointer     user_data);
  static void     on_beep                 (NimfxIM     *im,
                                           gpointer     user_data);
  // settings
  static void on_changed_reset_on_mouse_button_press (GSettings *settings,
                                                      gchar     *key,
                                                      gpointer   user_data);
private:
  bool acceptsInput       (QObject *object) const;
  bool queryFocusObject   (QInputMethodQueryEvent &query) const;
  bool querySurrounding   (QString &text, int &cursor) const;
  void updatePasswordMode ();

  NimfxIM                     *m_im;
  GSettings                   *m_settings;
  QPointer<NimfxEventHandler>  m_handler;
  QPointer<QObject>            m_focus_object;
  QSet<quint64>                m_handled_keys;
  bool                         m_has_focus;
  quint64                      m_focus_generation;
};

NimfxEventHandler::NimfxEventHandler (NimfxIM *im, NimfxInputContext *context)
  : QObject (context),
    m_im (im),
    m_context (context),
    m_last_press_timestamp (0)
{
}

bool
NimfxEventHandler::eventFilter (QObject *obj, QEvent *event)
{
  if (event->type () == QEvent::MouseButtonRelease)
  {
    m_last_press_timestamp = 0;
  }
  else if (event->type () == QEvent::MouseButtonPress &&
           m_im && m_context && m_context->hasFocus ())
  {
    const QInputEvent *input_event = static_cast<const QInputEvent *> (event);
    const quint64      timestamp   = input_event->timestamp ();

    if (timestamp == 0 || timestamp != m_last_press_timestamp)
    {
      m_last_press_timestamp = timestamp;
      QPointer<NimfxEventHandler> self (this);
      nimfx_im_reset (m_im);
      if (!self)
        return false;
    }
  }

  return QObject::eventFilter (obj, event);
}

/* nimfx signal callbacks */
void
NimfxInputContext::on_preedit_start (G_GNUC_UNUSED NimfxIM *im, G_GNUC_UNUSED gpointer user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

void
NimfxInputContext::on_preedit_end (G_GNUC_UNUSED NimfxIM *im, G_GNUC_UNUSED gpointer user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

void
NimfxInputContext::on_preedit_changed (NimfxIM *im, gpointer user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxInputContext *context = static_cast<NimfxInputContext *> (user_data);

  if (!context || !im)
    return;

  QObject *object = context->m_focus_object.data ();

  if (!object)
    return;

  NimfxPreeditAttr **preedit_attrs = NULL;
  gchar             *str           = NULL;
  gint               cursor_pos    = 0;

  nimfx_im_get_preedit_string (im, &str, &preedit_attrs, &cursor_pos);

  QString preeditText = str ? QString::fromUtf8 (str) : QString ();
  g_free (str);

  QList<QInputMethodEvent::Attribute> attrs;
  const int    text_len  = nimfx_qt_clamped_length (preeditText);
  const QChar *data      = preeditText.constData ();
  int          utf16_pos = 0;
  int          cp_pos    = 0;

  while (utf16_pos < text_len)
  {
    const int       attr_len = nimfx_qt_is_surrogate_pair (data, text_len, utf16_pos) ? 2 : 1;
    QTextCharFormat format;

    if (preedit_attrs)
    {
      for (int j = 0; preedit_attrs[j]; j++)
      {
        const NimfxPreeditAttr *preedit_attr = preedit_attrs[j];

        if (preedit_attr->start_index <= static_cast<guint> (cp_pos) &&
            preedit_attr->end_index   >  static_cast<guint> (cp_pos))
        {
          switch (preedit_attr->type)
          {
            case NIMFX_PREEDIT_ATTR_HIGHLIGHT:
              format.setBackground (Qt::green);
              format.setForeground (Qt::black);
              break;
            case NIMFX_PREEDIT_ATTR_UNDERLINE:
              format.setUnderlineStyle (QTextCharFormat::DashUnderline);
              break;
            default:
              break;
          }
        }
      }
    }

    attrs << QInputMethodEvent::Attribute (QInputMethodEvent::TextFormat,
                                           utf16_pos, attr_len, format);
    utf16_pos += attr_len;
    cp_pos++;
  }

  nimfx_preedit_attr_freev (preedit_attrs);

  const int cursor_utf16 = nimfx_qt_codepoint_to_utf16_offset (preeditText, cursor_pos);
  attrs << QInputMethodEvent::Attribute (QInputMethodEvent::Cursor,
                                         cursor_utf16, true, 0);

  QInputMethodEvent event (preeditText, attrs);
  QCoreApplication::sendEvent (object, &event);
}

void
NimfxInputContext::on_commit (G_GNUC_UNUSED NimfxIM *im,
                              const gchar           *text,
                              gpointer               user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxInputContext *context = static_cast<NimfxInputContext *> (user_data);

  if (!context || !text)
    return;

  QObject *obj = context->m_focus_object.data ();

  if (!obj)
    return;

  QString str = QString::fromUtf8 (text);
  QInputMethodEvent event;
  event.setCommitString (str);
  QCoreApplication::sendEvent (obj, &event);
}

/* Editors can move focus while answering a synchronous query. */
bool
NimfxInputContext::queryFocusObject (QInputMethodQueryEvent &query) const
{
  if (!m_focus_object)
    return false;

  const quint64 generation = m_focus_generation;
  QCoreApplication::sendEvent (m_focus_object.data (), &query);
  return m_focus_object && m_focus_generation == generation;
}

bool
NimfxInputContext::querySurrounding (QString &text, int &cursor) const
{
  QInputMethodQueryEvent query (Qt::ImSurroundingText | Qt::ImCursorPosition);
  if (!queryFocusObject (query))
    return false;

  const QVariant value = query.value (Qt::ImSurroundingText);
  bool ok = false;
  cursor = query.value (Qt::ImCursorPosition).toInt (&ok);
  if (!value.isValid () || !ok)
    return false;

  text = value.toString ();
  return true;
}

gboolean
NimfxInputContext::on_retrieve_surrounding (G_GNUC_UNUSED NimfxIM *im, gpointer user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxInputContext *context = static_cast<NimfxInputContext *> (user_data);
  QString text;
  int cursor;

  if (!context || !context->m_im || !context->querySurrounding (text, cursor))
    return FALSE;

  const int        cursor_cp = nimfx_qt_utf16_to_codepoint_offset (text, cursor);
  const QByteArray utf8      = text.toUtf8 ();
  nimfx_im_set_surrounding (context->m_im, utf8.constData (), -1, cursor_cp);

  return TRUE;
}

gboolean
NimfxInputContext::on_delete_surrounding (G_GNUC_UNUSED NimfxIM *im,
                                          gint                   offset,
                                          gint                   n_chars,
                                          gpointer               user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxInputContext *context = static_cast<NimfxInputContext *> (user_data);
  QString text;
  int cursor;
  NimfxQtUtf16Range range = { 0, 0 };

  if (!context || n_chars <= 0 || !context->querySurrounding (text, cursor) ||
      !nimfx_qt_surrounding_delete_range (text, cursor, offset, n_chars, &range))
    return FALSE;

  QInputMethodEvent event;
  event.setCommitString (QString (), range.replace_from, range.replace_length);
  QCoreApplication::sendEvent (context->m_focus_object.data (), &event);

  return TRUE;
}

void
NimfxInputContext::on_beep (G_GNUC_UNUSED NimfxIM *im, G_GNUC_UNUSED gpointer user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (qobject_cast<QApplication *> (QCoreApplication::instance ()))
    QApplication::beep ();
}

void
NimfxInputContext::on_changed_reset_on_mouse_button_press (GSettings *settings,
                                                           gchar     *key,
                                                           gpointer   user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxInputContext *context = static_cast<NimfxInputContext *> (user_data);

  if (!settings || !key || !context)
    return;

  QCoreApplication *app = QCoreApplication::instance ();

  const gboolean enabled = g_settings_get_boolean (settings, key);

  if (enabled)
  {
    if (context->m_im && context->m_handler == NULL && app)
    {
      context->m_handler = new NimfxEventHandler (context->m_im, context);
      app->installEventFilter (context->m_handler);
    }
  }
  else
  {
    if (context->m_handler)
    {
      NimfxEventHandler *handler = context->m_handler.data ();
      context->m_handler = nullptr;
      if (app)
        app->removeEventFilter (handler);
      handler->detach ();
      handler->deleteLater ();
    }
  }
}

NimfxInputContext::NimfxInputContext ()
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  m_im               = NULL;
  m_settings         = NULL;
  m_handler          = NULL;
  m_has_focus        = false;
  m_focus_generation = 0;

  m_im = nimfx_im_new ();

  if (!m_im)
    return;

  g_signal_connect (m_im, "preedit-start",
                    G_CALLBACK (NimfxInputContext::on_preedit_start), this);
  g_signal_connect (m_im, "preedit-end",
                    G_CALLBACK (NimfxInputContext::on_preedit_end), this);
  g_signal_connect (m_im, "preedit-changed",
                    G_CALLBACK (NimfxInputContext::on_preedit_changed), this);
  g_signal_connect (m_im, "commit",
                    G_CALLBACK (NimfxInputContext::on_commit), this);
  g_signal_connect (m_im, "retrieve-surrounding",
                    G_CALLBACK (NimfxInputContext::on_retrieve_surrounding),
                    this);
  g_signal_connect (m_im, "delete-surrounding",
                    G_CALLBACK (NimfxInputContext::on_delete_surrounding),
                    this);
  g_signal_connect (m_im, "beep",
                    G_CALLBACK (NimfxInputContext::on_beep), this);

  GSettingsSchemaSource *source = g_settings_schema_source_get_default ();
  GSettingsSchema       *schema = source
      ? g_settings_schema_source_lookup (source, NIMFX_QT_SCHEMA_ID, TRUE)
      : NULL;

  if (schema)
  {
    m_settings = g_settings_new_full (schema, NULL, NULL);
    g_settings_schema_unref (schema);
  }
  else
  {
    qWarning (NIMFX_QT_SCHEMA_ID " schema is not found.");
  }

  if (m_settings)
  {
    g_signal_connect (m_settings, "changed::reset-on-mouse-button-press",
                      G_CALLBACK (NimfxInputContext::on_changed_reset_on_mouse_button_press), this);
    g_signal_emit_by_name (m_settings, "changed::reset-on-mouse-button-press",
                           "reset-on-mouse-button-press");
  }
}

NimfxInputContext::~NimfxInputContext ()
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (m_handler)
  {
    NimfxEventHandler *handler = m_handler.data ();
    m_handler = nullptr;
    if (QCoreApplication *app = QCoreApplication::instance ())
      app->removeEventFilter (handler);
    handler->detach ();
    delete handler;
  }

  if (m_im)
  {
    g_signal_handlers_disconnect_by_data (m_im, this);
    g_object_unref (m_im);
    m_im = NULL;
  }

  if (m_settings)
  {
    g_signal_handlers_disconnect_by_data (m_settings, this);
    g_object_unref (m_settings);
    m_settings = NULL;
  }

}

bool
NimfxInputContext::isValid () const
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  return m_im != NULL;
}

void
NimfxInputContext::reset ()
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (!m_im)
    return;

  nimfx_im_reset (m_im);
}

void
NimfxInputContext::commit ()
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (!m_im)
    return;

  nimfx_im_reset (m_im);
}

/* QLineEdit and the Qt Quick text fields set this hint in their password echo
 * modes. */
void
NimfxInputContext::updatePasswordMode ()
{
  QInputMethodQueryEvent query (Qt::ImHints);
  if (!m_im || !queryFocusObject (query))
    return;

  const Qt::InputMethodHints hints (query.value (Qt::ImHints).toInt ());
  const gboolean password_mode = hints.testFlag (Qt::ImhHiddenText);

  nimfx_im_set_password_mode (m_im, password_mode);
}

bool
NimfxInputContext::acceptsInput (QObject *object) const
{
  if (!object || !inputMethodAccepted ())
    return false;

#if QT_VERSION >= QT_VERSION_CHECK (6, 2, 0)
  /* Qt 6.4 reports Qt::ImEnabled as true for read-only QLineEdits, while
   * Qt::ImReadOnly still reports the read-only state accurately. */
  QInputMethodQueryEvent query (Qt::ImReadOnly);
  QCoreApplication::sendEvent (object, &query);
  return !query.value (Qt::ImReadOnly).toBool ();
#else
  return true;
#endif
}

void
NimfxInputContext::update (Qt::InputMethodQueries queries)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

#if QT_VERSION >= QT_VERSION_CHECK (6, 2, 0)
  if (queries & (Qt::ImEnabled | Qt::ImReadOnly))
#else
  if (queries & Qt::ImEnabled)
#endif
  {
    QPointer<QObject> focus_object (QGuiApplication::focusObject ());
    const quint64 generation = m_focus_generation;
    const bool accepted = acceptsInput (focus_object.data ());
    if (m_focus_generation != generation)
      return;

    if (accepted && focus_object)
    {
      if (!m_has_focus || m_focus_object.data () != focus_object)
        setFocusObject (focus_object);
    }
    else if (m_has_focus || m_focus_object)
    {
      setFocusObject (focus_object);
    }
  }

  if ((queries & Qt::ImHints) && m_has_focus)
    updatePasswordMode ();

  /* A Wayland program does not know where its windows are on the screen. */
  if (!(queries & Qt::ImCursorRectangle) || !m_im ||
      QGuiApplication::platformName () != QLatin1String ("xcb"))
    return;

  QPointer<QWindow> window (QGuiApplication::focusWindow ());

  if (!window)
    return;

  QInputMethod *input_method = QGuiApplication::inputMethod ();

  if (!input_method)
    return;

  /* The editor can move focus while Qt asks for the cursor rectangle. */
  const quint64 generation = m_focus_generation;
  const QRect rect = input_method->cursorRectangle ().toRect ();
  if (m_focus_generation != generation || !window || window != QGuiApplication::focusWindow ())
    return;

  /* Convert Qt logical coordinates to X11 device pixels so Qt5, Qt6, GTK3,
   * GTK4, and XIM report one coordinate space to the popup window. */
  const QPoint point       = window->mapToGlobal (rect.topLeft ());
  const QRect  native_rect = QHighDpi::toNativePixels (QRect (point, rect.size ()), window.data ());

  NimfxRectangle cursor_area;
  cursor_area.x      = native_rect.x ();
  cursor_area.y      = native_rect.y ();
  cursor_area.width  = native_rect.width ();
  cursor_area.height = native_rect.height ();

  nimfx_im_set_cursor_location (m_im, &cursor_area);
}

void
NimfxInputContext::invokeAction(QInputMethod::Action, G_GNUC_UNUSED int cursorPosition)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

bool
NimfxInputContext::filterEvent (const QEvent *event)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  const quint64 generation = m_focus_generation;
  if (G_UNLIKELY (!m_im || !acceptsInput (m_focus_object.data ()) ||
                  !m_focus_object || m_focus_generation != generation))
    return false;

#undef KeyPress
#undef KeyRelease
  if (event->type () != QEvent::KeyPress && event->type () != QEvent::KeyRelease)
    return false;

  const QKeyEvent *key        = static_cast<const QKeyEvent *> (event);
  const bool       release    = event->type () == QEvent::KeyRelease;
  const quint32    code       = key->nativeScanCode ();

  /* Virtual keyboards can omit the scan code. Keep their key values in a
   * separate range so they never match a physical scan code. */
  const quint64 key_id = code ? quint64 (code) << 32 : key->nativeVirtualKey ();

  /* Qt inserts a release before each repeat. Only the program that saw the
   * press should see this release. The key is still down on the server. */
  if (release && key->isAutoRepeat ())
    return m_handled_keys.contains (key_id);

  NimfxEvent nimfx_event;
  if (release)
    nimfx_event.key.type = NIMFX_EVENT_KEY_RELEASE;
  else
    nimfx_event.key.type = key->isAutoRepeat () ? NIMFX_EVENT_KEY_REPEAT : NIMFX_EVENT_KEY_PRESS;

  nimfx_event.key.state            = key->nativeModifiers ();
  nimfx_event.key.keyval           = key->nativeVirtualKey ();
  nimfx_event.key.hardware_keycode = code;

  const bool handled = nimfx_im_filter_event (m_im, &nimfx_event);

  if (key_id && m_focus_generation == generation)
  {
    if (handled && !release)
      m_handled_keys.insert (key_id);
    else
      m_handled_keys.remove (key_id);
  }

  return handled;
}

QRectF
NimfxInputContext::keyboardRect() const
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
  return QRectF ();
}

bool
NimfxInputContext::isAnimating() const
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
  return false;
}

void
NimfxInputContext::showInputPanel()
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

void
NimfxInputContext::hideInputPanel()
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
}

bool
NimfxInputContext::isInputPanelVisible() const
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
  return false;
}

QLocale
NimfxInputContext::locale() const
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
  return QLocale ();
}

Qt::LayoutDirection
NimfxInputContext::inputDirection() const
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);
  return Qt::LayoutDirection ();
}

void
NimfxInputContext::setFocusObject (QObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  /* A program can move the focus again when it gets a text in here. Then the inner
   * call has done everything for the new object. */
  const quint64     generation = ++m_focus_generation;
  QPointer<QObject> guarded_object (object);
  const bool        accepted   = acceptsInput (object);
  if (m_focus_generation != generation)
    return;

  QPointer<QObject> next_focus (accepted ? guarded_object.data () : nullptr);

  /* Keep m_focus_object pointing to the previous object during focus_out so
   * flushed preedit/commit/surrounding callbacks deliver to it. */
  if (m_has_focus && (!next_focus || m_focus_object != next_focus))
  {
    m_has_focus = false;
    m_handled_keys.clear ();

    if (m_im)
    {
      nimfx_im_focus_out (m_im);
    }

    if (m_focus_generation != generation)
      return;

    if (next_focus && !acceptsInput (next_focus.data ()))
      next_focus = nullptr;
    if (m_focus_generation != generation)
      return;
  }

  m_focus_object = next_focus;
  QPlatformInputContext::setFocusObject (guarded_object.data ());

  if (next_focus)
  {
    updatePasswordMode ();
    if (m_focus_generation != generation)
      return;

    const bool still_accepted = acceptsInput (next_focus.data ());
    if (m_focus_generation != generation)
      return;
    if (!still_accepted || !next_focus)
    {
      setFocusObject (nullptr);
      return;
    }
  }

  if (next_focus && !m_has_focus && m_im)
  {
    m_has_focus = true;
    nimfx_im_focus_in (m_im);
  }

  if (next_focus)
    update (Qt::ImCursorRectangle);
}

/*
 * class NimfxInputContextPlugin
 */
class NimfxInputContextPlugin : public QPlatformInputContextPlugin
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID QPlatformInputContextFactoryInterface_iid FILE "./nimfx.json")

public:
  NimfxInputContextPlugin ()
  {
    g_debug (G_STRLOC ": %s", G_STRFUNC);

  }

  ~NimfxInputContextPlugin ()
  {
    g_debug (G_STRLOC ": %s", G_STRFUNC);

  }

  virtual QStringList keys () const
  {
    g_debug (G_STRLOC ": %s", G_STRFUNC);

    return QStringList () <<  "nimfx";
  }

  virtual QPlatformInputContext *create (G_GNUC_UNUSED const QString     &key,
                                         G_GNUC_UNUSED const QStringList &paramList)
  {
    g_debug (G_STRLOC ": %s", G_STRFUNC);

    return new NimfxInputContext ();
  }

};

#include "im-nimfx-qt.moc"

/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-service-ic.c
 * This file is part of Nimfx.
 *
 * Copyright (C) 2015-2019 Hodong Kim <cogniti@gmail.com>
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

#include "nimfx-profile-private.h"
#include "nimfx-engine-private.h"
#include "nimfx-key-syms.h"
#include "nimfx-server-private.h"
#include "nimfx-service-ic-private.h"

G_DEFINE_AUTOPTR_CLEANUP_FUNC (NimfxEngine, g_object_unref)

/**
 * SECTION:nimfx-service-ic
 * @title: NimfxServiceIC
 * @section_id: nimfx-service-ic
 *
 * An input context is one place where a user can type, such as a text field of
 * a program. It knows the language that the user selected there, and it has its
 * own engines, so that programs do not see each other's compositions.
 */

typedef struct
{
  guint64            id;
  gint64             shift_time;
  NimfxEvent         event;
  gchar             *surrounding_text;
  gint               surrounding_cursor;
  NimfxEventCallback callback;
  gpointer           user_data;
} QueuedEvent;

struct _NimfxServiceICPrivate
{
  NimfxServer    *server;  /* Weak; the server owns the registry. */
  NimfxEngine    *engine;  /* What the user selected, also in password mode. */
  GPtrArray      *engines; /* One for each language that the user selected here. */
  gchar          *previous_engine_id;
  gboolean        focused;
  gboolean        use_preedit;
  gboolean        password_mode;
  GArray         *held_shortcuts;
  guint64         released_shortcut;
  NimfxKey        pending_shift;
  gint64          shift_pressed_at;
  gboolean        preedit_started;
  gboolean        emitting_preedit;
  gboolean        preedit_pending;
  NimfxRectangle  cursor_area;
  gchar          *surrounding_text;
  gint            surrounding_cursor;
  gboolean        has_active_surrounding;
  const gchar    *active_surrounding_text; /* Owned by head of events while active */
  gint            active_surrounding_cursor;
  /* Keys that nobody has answered yet. If is_pending, the engine works on the
   * first one. */
  GQueue          events;
  gboolean        is_pending;
  guint64         last_event_id;
  guint           popup_source;
  gboolean        popup_shown;
  guint           popup_page; /* Zero until this context has shown a popup. */
  guint           popup_rows; /* Rows still belonging to the displayed list. */
  gboolean        disposed;
};

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE (NimfxServiceIC, nimfx_service_ic, G_TYPE_OBJECT);

static NimfxPopup *
get_popup (NimfxServiceIC *ic)
{
  NimfxServiceICClass *class = NIMFX_SERVICE_IC_GET_CLASS (ic);
  NimfxPopup          *popup = class->get_popup ? class->get_popup (ic) : NULL;

  return popup ? popup : ic->priv->server ? ic->priv->server->priv->popup : NULL;
}

static void
hide_popup (NimfxServiceIC *ic)
{
  NimfxPopup *popup = get_popup (ic);

  if (popup && ic->priv->popup_shown)
    nimfx_popup_hide (popup, ic);

  ic->priv->popup_shown = FALSE;
}

/* Programs do not wait for each other, so another context can get the focus
 * before this one loses it. */
static gboolean
has_focus (NimfxServiceIC *ic)
{
  return ic->priv->focused && ic->priv->server &&
         ic->priv->server->priv->last_focused_ic == ic;
}

static gboolean
on_update_popup (gpointer user_data)
{
  NimfxServiceIC  *ic         = user_data;
  NimfxPopup      *popup      = get_popup (ic);
  NimfxCandidates *candidates = nimfx_service_ic_get_candidates (ic);
  gint             cursor_pos;

  ic->priv->popup_source = 0;

  if (popup && has_focus (ic) &&
      (nimfx_service_ic_get_popup_text (ic, &cursor_pos) ||
       (candidates && nimfx_candidates_get_length (candidates) > 0)))
  {
    ic->priv->popup_shown = TRUE;
    nimfx_popup_show (popup, ic);
  }
  else
  {
    hide_popup (ic);
  }

  return G_SOURCE_REMOVE;
}

/* The program must get its answer before the server spends time on drawing. This
 * also collects all changes that belong to one key. */
static void
queue_popup_update (NimfxServiceIC *ic)
{
  if (!ic->priv->disposed && ic->priv->popup_source == 0)
    ic->priv->popup_source = g_idle_add_full (G_PRIORITY_HIGH_IDLE, on_update_popup, ic, NULL);
}

void
nimfx_service_ic_popup_shown (NimfxServiceIC *ic)
{
  NimfxCandidates *list = nimfx_service_ic_get_candidates (ic);

  ic->priv->popup_page = list ? nimfx_candidates_get_page (list) : 0;
  ic->priv->popup_rows = list ? nimfx_candidates_get_length (list) : 0;
}

void
nimfx_service_ic_popup_changed (NimfxServiceIC *ic,
                                NimfxEngine    *engine)
{
  if (engine == ic->priv->engine)
  {
    /* Rows are appended or cleared. After a clear, no visible row still
     * refers to the same candidate, even if the new page has the same size. */
    if (nimfx_candidates_get_length (nimfx_engine_get_candidates (engine)) == 0)
      ic->priv->popup_rows = 0;
    queue_popup_update (ic);
  }
}

/* Shows the engine that gets the keys, for example in the tray. */
static void
announce_engine (NimfxServiceIC *ic)
{
  NimfxServer *server = ic->priv->server;

  if (server == NULL || server->priv->last_focused_ic != ic)
    return;

  if (ic->priv->password_mode)
    nimfx_server_engine_changed (server, NIMFX_SYSTEM_KEYBOARD_ID, NIMFX_SYSTEM_KEYBOARD_ID);
  else if (ic->priv->engine)
    nimfx_server_engine_changed (server, nimfx_engine_get_id (ic->priv->engine),
                                 nimfx_engine_get_icon_name (ic->priv->engine));
}

void
nimfx_service_ic_engine_status_changed (NimfxServiceIC *ic,
                                        NimfxEngine    *engine)
{
  if (engine == ic->priv->engine && has_focus (ic))
    announce_engine (ic);
}

static void
emit_preedit (NimfxServiceIC *ic)
{
  g_autoptr(NimfxEngine) engine = ic->priv->engine ? g_object_ref (ic->priv->engine) : NULL;
  NimfxServiceICClass   *class  = NIMFX_SERVICE_IC_GET_CLASS (ic);

  if (engine && ic->priv->use_preedit && *engine->priv->preedit_string)
  {
    if (!ic->priv->preedit_started)
    {
      ic->priv->preedit_started = TRUE;
      if (class->emit_preedit_start)
        class->emit_preedit_start (ic);
    }

    if (!ic->priv->disposed && !ic->priv->preedit_pending && class->emit_preedit_changed)
      class->emit_preedit_changed (ic, engine->priv->preedit_string,
                                   engine->priv->preedit_attrs,
                                   engine->priv->preedit_cursor_pos);
  }
  else if (ic->priv->preedit_started)
  {
    NimfxPreeditAttr *no_attrs[] = { NULL };

    ic->priv->preedit_started = FALSE;
    if (class->emit_preedit_changed)
      class->emit_preedit_changed (ic, "", no_attrs, 0);
    if (!ic->priv->disposed && class->emit_preedit_end)
      class->emit_preedit_end (ic);
  }
}

/* A service callback can reset the engine or change the input style. Finish
 * the current notification before reporting the resulting preedit. */
static void
update_preedit (NimfxServiceIC *ic)
{
  if (ic->priv->disposed)
    return;

  ic->priv->preedit_pending = TRUE;
  if (ic->priv->emitting_preedit)
    return;

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));

  ic->priv->emitting_preedit = TRUE;
  while (ic->priv->preedit_pending && !ic->priv->disposed)
  {
    ic->priv->preedit_pending = FALSE;
    emit_preedit (ic);
  }
  ic->priv->emitting_preedit = FALSE;

  queue_popup_update (ic);
}

void
nimfx_service_ic_preedit_changed (NimfxServiceIC *ic,
                                  NimfxEngine    *engine)
{
  if (engine == ic->priv->engine)
    update_preedit (ic);
}

void
nimfx_service_ic_commit (NimfxServiceIC *ic,
                         NimfxEngine    *engine,
                         const gchar    *text)
{
  NimfxServiceICClass *class = NIMFX_SERVICE_IC_GET_CLASS (ic);

  if (engine == ic->priv->engine && class->emit_commit && *text)
    class->emit_commit (ic, text);
}

void
nimfx_service_ic_delete_surrounding (NimfxServiceIC *ic,
                                     NimfxEngine    *engine,
                                     gint            offset,
                                     gint            n_chars)
{
  NimfxServiceICClass *class = NIMFX_SERVICE_IC_GET_CLASS (ic);

  if (engine == ic->priv->engine && class->emit_delete_surrounding)
    class->emit_delete_surrounding (ic, offset, n_chars);
}

void
nimfx_service_ic_beep (NimfxServiceIC *ic,
                       NimfxEngine    *engine)
{
  NimfxServiceICClass *class = NIMFX_SERVICE_IC_GET_CLASS (ic);

  if (engine == ic->priv->engine && class->emit_beep)
    class->emit_beep (ic);
}

static void
finish_first_event (NimfxServiceIC *ic,
                    gboolean        handled)
{
  QueuedEvent *queued = g_queue_pop_head (&ic->priv->events);

  ic->priv->is_pending                = FALSE;
  ic->priv->has_active_surrounding    = FALSE;
  ic->priv->active_surrounding_text   = NULL;
  ic->priv->active_surrounding_cursor = 0;
  queued->callback (ic, handled, queued->user_data);
  g_free (queued->surrounding_text);
  g_free (queued);
}

/* The program does not get these keys any more. They were typed for the text
 * that was being composed. */
static void
cancel_events (NimfxServiceIC *ic)
{
  ic->priv->pending_shift.keyval = 0;
  ic->priv->released_shortcut = 0;
  while (!g_queue_is_empty (&ic->priv->events))
    finish_first_event (ic, TRUE);
}

/**
 * nimfx_service_ic_reset:
 * @ic: a #NimfxServiceIC
 *
 * Ends the composition. The program gets the text before this function returns.
 */
void
nimfx_service_ic_reset (NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));

  cancel_events (ic);

  if (ic->priv->engine)
    nimfx_engine_reset (ic->priv->engine);
}

/**
 * nimfx_service_ic_focus_in:
 * @ic: a #NimfxServiceIC
 */
void
nimfx_service_ic_focus_in (NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));

  ic->priv->focused = TRUE;

  if (ic->priv->server == NULL)
    return;

  NimfxServiceIC *previous = ic->priv->server->priv->last_focused_ic;

  g_set_weak_pointer (&ic->priv->server->priv->last_focused_ic, ic);
  if (previous && previous != ic)
    queue_popup_update (previous);
  queue_popup_update (ic);
  announce_engine (ic);
}

/**
 * nimfx_service_ic_focus_out:
 * @ic: a #NimfxServiceIC
 *
 * Ends the composition, because the user goes on somewhere else.
 */
void
nimfx_service_ic_focus_out (NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));

  nimfx_service_ic_reset (ic);
  ic->priv->focused = FALSE;
  g_array_set_size (ic->priv->held_shortcuts, 0);
  ic->priv->released_shortcut = 0;
  queue_popup_update (ic);

  /* The tray can still change the language of this context. */
  if (ic->priv->server && ic->priv->server->priv->last_focused_ic == ic)
    nimfx_server_engine_changed (ic->priv->server, NULL, "input-keyboard");
}

/* Returns the engine of this context for a language, or NULL if the server has
 * not loaded that language. */
static NimfxEngine *
find_engine (NimfxServiceIC *ic,
             const gchar    *engine_id)
{
  for (guint i = 0; i < ic->priv->engines->len; i++)
  {
    NimfxEngine *engine = g_ptr_array_index (ic->priv->engines, i);

    if (g_strcmp0 (nimfx_engine_get_id (engine), engine_id) == 0)
      return engine;
  }

  NimfxEngine *engine = ic->priv->server ?
    nimfx_server_create_engine (ic->priv->server, engine_id, ic) : NULL;

  if (engine)
    g_ptr_array_add (ic->priv->engines, engine);

  return engine;
}

static void
select_engine (NimfxServiceIC *ic,
               const gchar    *engine_id,
               gboolean        from_tray)
{
  if (ic->priv->server == NULL)
    return;

  NimfxEngine *engine = find_engine (ic, engine_id);

  if (engine == NULL)
  {
    g_warning ("The engine %s is not loaded", engine_id);
    return;
  }

  if (engine != ic->priv->engine)
  {
    g_autoptr(NimfxEngine) target = g_object_ref (engine);

    if (ic->priv->engine)
    {
      /* A shortcut already has its place in the queue. Keep the keys after it. */
      if (from_tray)
        cancel_events (ic);
      if (ic->priv->engine)
      {
        g_autofree gchar *previous_id = g_strdup (nimfx_engine_get_id (ic->priv->engine));

        nimfx_engine_reset (ic->priv->engine);
        g_free (ic->priv->previous_engine_id);
        ic->priv->previous_engine_id = g_steal_pointer (&previous_id);
      }
    }

    /* A callback during reset or cancel_events can dispose this context. */
    if (ic->priv->server == NULL || !g_ptr_array_find (ic->priv->engines, target, NULL))
      return;

    ic->priv->popup_rows = 0;
    ic->priv->engine = target;
    update_preedit (ic);
    if (ic->priv->server)
      nimfx_server_remember_engine (ic->priv->server, nimfx_engine_get_id (target));
  }

  announce_engine (ic);
}

/* The user selects a language, and also one of its input methods if method_id is
 * not NULL. */
void
nimfx_service_ic_change_engine (NimfxServiceIC *ic,
                                const gchar    *engine_id,
                                const gchar    *method_id)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));

  select_engine (ic, engine_id, TRUE);

  NimfxEngine *engine = ic->priv->engine;

  if (method_id == NULL || engine == NULL || !NIMFX_ENGINE_GET_CLASS (engine)->set_method ||
      g_strcmp0 (nimfx_engine_get_id (engine), engine_id) != 0)
    return;

  /* The old method must cancel its pending reply before the next key. */
  if (ic->priv->is_pending)
    nimfx_service_ic_reset (ic);

  if (ic->priv->engine == engine)
    nimfx_engine_set_method (engine, method_id);
}

/* The server unloads a language. */
void
nimfx_service_ic_remove_engine (NimfxServiceIC *ic,
                                const gchar    *engine_id)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));

  for (guint i = 0; i < ic->priv->engines->len; i++)
  {
    NimfxEngine *engine = g_ptr_array_index (ic->priv->engines, i);

    if (g_strcmp0 (nimfx_engine_get_id (engine), engine_id) != 0)
      continue;

    g_autoptr(NimfxEngine) removed = g_object_ref (engine);

    if (engine == ic->priv->engine)
    {
      nimfx_service_ic_reset (ic);
      if (ic->priv->server == NULL)
        return;
      ic->priv->popup_rows = 0;
      ic->priv->engine = find_engine (ic, nimfx_server_get_default_engine (ic->priv->server));
      update_preedit (ic);
      announce_engine (ic);
    }

    g_ptr_array_remove (ic->priv->engines, removed);
    break;
  }
}

static gboolean
is_shift (guint keyval)
{
  return keyval == NIMFX_KEY_Shift_L || keyval == NIMFX_KEY_Shift_R;
}

/* The keys that switch the language work before the engine gets them. In password
 * mode they do nothing. They still do not reach the program, where Shift+Space
 * would add an invisible space. */
static gboolean
filter_shortcut (NimfxServiceIC   *ic,
                 const NimfxEvent *event,
                 gint64            shift_time)
{
  /* A repeat can arrive while the press still waits in the queue. The user
   * can also release a modifier while holding the key. Only use the key value
   * for virtual keyboards that report no hardware code. */
  guint64 code = event->key.hardware_keycode ?
    (guint64) event->key.hardware_keycode << 32 : event->key.keyval;

  /* Any intervening key, including a repeat, cancels a tap. */
  NimfxKey pending = ic->priv->pending_shift;
  ic->priv->pending_shift.keyval = 0;

  GArray *held = ic->priv->held_shortcuts;

  /* Core X11 reports a release before each repeat. The client can identify
   * the pair only when the press arrives, after we have handled the release. */
  guint64 released = ic->priv->released_shortcut;
  ic->priv->released_shortcut = 0;
  if (released && code == released && event->key.type == NIMFX_EVENT_KEY_REPEAT)
  {
    g_array_append_val (held, code);
    return TRUE;
  }

  for (guint i = 0; i < held->len; i++)
  {
    if (g_array_index (held, guint64, i) != code)
      continue;

    if (event->key.type != NIMFX_EVENT_KEY_REPEAT)
      g_array_remove_index_fast (held, i);
    if (event->key.type == NIMFX_EVENT_KEY_RELEASE)
      ic->priv->released_shortcut = code;
    if (event->key.type != NIMFX_EVENT_KEY_PRESS)
      return TRUE;
    break; /* A new press replaces a lost release. */
  }

  /* A modifier pressed later cannot turn an ordinary key into a shortcut. */
  if (event->key.type == NIMFX_EVENT_KEY_REPEAT ||
      (event->key.type == NIMFX_EVENT_KEY_RELEASE && !is_shift (event->key.keyval)))
    return FALSE;

  /* Only the press tells us whether the other Shift was already down. */
  NimfxEvent shortcut = *event;
  if (is_shift (event->key.keyval) && event->key.type == NIMFX_EVENT_KEY_RELEASE)
  {
    shortcut.key.state &= ~NIMFX_SHIFT_MASK;
    if (pending.keyval == event->key.keyval)
      shortcut.key.state |= pending.state & NIMFX_SHIFT_MASK;
  }

  NimfxServer *server  = ic->priv->server;
  const gchar *next_id = server ?
    nimfx_server_match_shortcut (server, &shortcut, nimfx_engine_get_id (ic->priv->engine),
                                 ic->priv->previous_engine_id, ic->priv->password_mode) : NULL;

  if (next_id == NULL)
    return FALSE;

  if (is_shift (event->key.keyval))
  {
    const guint buttons = NIMFX_BUTTON1_MASK | NIMFX_BUTTON2_MASK | NIMFX_BUTTON3_MASK |
                          NIMFX_BUTTON4_MASK | NIMFX_BUTTON5_MASK;

    if (ic->priv->password_mode || (event->key.state & buttons))
      return TRUE;

    if (event->key.type == NIMFX_EVENT_KEY_PRESS)
    {
      ic->priv->pending_shift = (NimfxKey) { event->key.state, event->key.keyval };
      ic->priv->shift_pressed_at = shift_time;
    }
    /* Clients do not always report what the mouse did while Shift was held. */
    else if (event->key.type == NIMFX_EVENT_KEY_RELEASE && pending.keyval == event->key.keyval &&
             shift_time - ic->priv->shift_pressed_at <= 500 * G_TIME_SPAN_MILLISECOND)
      select_engine (ic, next_id, FALSE);
  }
  else if (event->key.type == NIMFX_EVENT_KEY_PRESS)
  {
    g_array_append_val (held, code);
    if (!ic->priv->password_mode)
      select_engine (ic, next_id, FALSE);
  }

  return TRUE;
}

static NimfxEventResult
process_event (NimfxServiceIC *ic,
               NimfxEvent     *event,
               gint64          shift_time)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_SERVER_FILTER, event->key.type);

  if (ic->priv->engine == NULL)
    return NIMFX_EVENT_NOT_HANDLED;

  /* Programs need both Shift events for shortcuts and text selection. */
  if (filter_shortcut (ic, event, shift_time))
    return is_shift (event->key.keyval) || event->key.keyval == NIMFX_KEY_Escape ?
      NIMFX_EVENT_NOT_HANDLED : NIMFX_EVENT_HANDLED;

  if (ic->priv->password_mode)
    return NIMFX_EVENT_NOT_HANDLED;

  if (event->key.type == NIMFX_EVENT_KEY_REPEAT)
    event->key.type = NIMFX_EVENT_KEY_PRESS;

  return nimfx_engine_filter_event (ic->priv->engine, event);
}

static void
process_events (NimfxServiceIC *ic)
{
  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));
  QueuedEvent       *queued;

  while (!ic->priv->is_pending && (queued = g_queue_peek_head (&ic->priv->events)))
  {
    guint64          id    = queued->id;
    NimfxEvent       event = queued->event;
    NimfxEventResult result;

    ic->priv->has_active_surrounding    = TRUE;
    ic->priv->active_surrounding_text   = queued->surrounding_text;
    ic->priv->active_surrounding_cursor = queued->surrounding_cursor;

    /* The engine can also finish the event before this returns. */
    ic->priv->is_pending = TRUE;
    result = process_event (ic, &event, queued->shift_time);

    /* A reset or the engine has already answered this one. */
    queued = g_queue_peek_head (&ic->priv->events);
    if (queued == NULL || queued->id != id)
      continue;

    if (result == NIMFX_EVENT_PENDING)
      return;

    finish_first_event (ic, result == NIMFX_EVENT_HANDLED);
  }
}

void
nimfx_service_ic_finish_event (NimfxServiceIC *ic,
                               NimfxEngine    *engine,
                               gboolean        handled)
{
  if (engine != ic->priv->engine || !ic->priv->is_pending)
  {
    g_debug ("No event is pending");
    return;
  }

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));

  finish_first_event (ic, handled);
  process_events (ic);
}

/**
 * nimfx_service_ic_filter_event:
 * @ic: a #NimfxServiceIC
 * @event: a #NimfxEvent
 * @callback: called exactly once, when it is known who uses the key
 * @user_data: data for @callback
 *
 * Gives a key to the input method. Most keys are answered before this function
 * returns. An engine that asks another process needs longer, and then the
 * callback comes later. The callbacks come in the order of the keys.
 */
void
nimfx_service_ic_filter_event (NimfxServiceIC     *ic,
                               const NimfxEvent   *event,
                               NimfxEventCallback  callback,
                               gpointer            user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));

  QueuedEvent *queued = g_new0 (QueuedEvent, 1);

  queued->id        = ++ic->priv->last_event_id;
  /* A slow engine can delay either half of a tap. */
  if (is_shift (event->key.keyval))
    queued->shift_time = g_get_monotonic_time ();
  queued->event     = *event;
  /* Always snapshot surrounding text per event so later updates neither clobber
   * an in-flight event nor get rolled back when a queued event runs. */
  queued->surrounding_text   = g_strdup (ic->priv->surrounding_text);
  queued->surrounding_cursor = ic->priv->surrounding_cursor;
  queued->callback  = callback;
  queued->user_data = user_data;
  g_queue_push_tail (&ic->priv->events, queued);

  process_events (ic);
}

/**
 * nimfx_service_ic_needs_surrounding:
 * @ic: a #NimfxServiceIC
 * @event: a #NimfxEvent
 *
 * Tells a service whether to call nimfx_service_ic_set_surrounding() before it
 * passes @event to nimfx_service_ic_filter_event().
 *
 * Returns: %TRUE if the engine needs the text around the cursor for @event
 */
gboolean
nimfx_service_ic_needs_surrounding (NimfxServiceIC   *ic,
                                    const NimfxEvent *event)
{
  g_return_val_if_fail (NIMFX_IS_SERVICE_IC (ic), FALSE);

  return ic->priv->engine && !ic->priv->password_mode &&
         nimfx_engine_needs_surrounding (ic->priv->engine, event);
}

/**
 * nimfx_service_ic_set_surrounding:
 * @ic: a #NimfxServiceIC
 * @text: (nullable): the text around the cursor, or %NULL if the program does
 *   not give it
 * @len: the byte length of @text, or -1 if @text is nul-terminated
 * @cursor_index: the character index of the cursor within @text
 */
void
nimfx_service_ic_set_surrounding (NimfxServiceIC *ic,
                                  const char     *text,
                                  gint            len,
                                  gint            cursor_index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));
  g_return_if_fail (len >= -1);

  gchar *copy   = NULL;
  gint   cursor = 0;

  if (text != NULL && g_utf8_validate (text, len, NULL))
  {
    copy   = len < 0 ? g_strdup (text) : g_strndup (text, len);
    cursor = CLAMP (cursor_index, 0, g_utf8_strlen (copy, -1));
  }

  g_free (ic->priv->surrounding_text);
  ic->priv->surrounding_text   = copy;
  ic->priv->surrounding_cursor = cursor;
}

const gchar *
nimfx_service_ic_get_surrounding (NimfxServiceIC *ic,
                                  gint           *cursor_index)
{
  const gchar *text   = ic->priv->has_active_surrounding
                          ? ic->priv->active_surrounding_text
                          : ic->priv->surrounding_text;
  gint         cursor = ic->priv->has_active_surrounding
                          ? ic->priv->active_surrounding_cursor
                          : ic->priv->surrounding_cursor;

  if (text)
    *cursor_index = cursor;

  return text;
}

/**
 * nimfx_service_ic_set_use_preedit:
 * @ic: a #NimfxServiceIC
 * @use_preedit: whether the input method should use an on-the-spot input style
 *
 * If @use_preedit is %FALSE (default is %TRUE), the program does not show the
 * text that is being composed. The popup shows it then.
 */
void
nimfx_service_ic_set_use_preedit (NimfxServiceIC *ic,
                                  gboolean        use_preedit)
{
  g_debug (G_STRLOC ": %s: %d", G_STRFUNC, use_preedit);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));

  use_preedit = !!use_preedit;
  if (ic->priv->use_preedit == use_preedit)
    return;

  ic->priv->use_preedit = use_preedit;
  update_preedit (ic);
}

/**
 * nimfx_service_ic_get_use_preedit:
 * @ic: a #NimfxServiceIC
 *
 * Returns: %TRUE if an on-the-spot input style is used
 */
gboolean
nimfx_service_ic_get_use_preedit (NimfxServiceIC *ic)
{
  g_return_val_if_fail (NIMFX_IS_SERVICE_IC (ic), FALSE);

  return ic->priv->use_preedit;
}

/**
 * nimfx_service_ic_set_password_mode:
 * @ic: a #NimfxServiceIC
 * @password_mode: whether the focused field takes a password
 *
 * While @password_mode is %TRUE (default is %FALSE), keys bypass the engine. The
 * engine itself stays selected and gets the keys again afterwards.
 */
void
nimfx_service_ic_set_password_mode (NimfxServiceIC *ic,
                                    gboolean        password_mode)
{
  g_debug (G_STRLOC ": %s: %d", G_STRFUNC, password_mode);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));

  password_mode = !!password_mode;
  if (ic->priv->password_mode == password_mode)
    return;

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));

  if (password_mode)
    nimfx_service_ic_reset (ic);

  ic->priv->password_mode = password_mode;

  if (has_focus (ic))
    announce_engine (ic);
}

/**
 * nimfx_service_ic_set_cursor_location:
 * @ic: a #NimfxServiceIC
 * @area: a #NimfxRectangle
 *
 * Notifies the service @ic that a change in cursor position has been made. The
 * location is the position of a window position in root window coordinates.
 */
void
nimfx_service_ic_set_cursor_location (NimfxServiceIC       *ic,
                                      const NimfxRectangle *area)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));
  g_return_if_fail (area != NULL);

  ic->priv->cursor_area = *area;

  if (ic->priv->popup_shown)
    queue_popup_update (ic);
}

/**
 * nimfx_service_ic_get_cursor_location:
 * @ic: a #NimfxServiceIC
 *
 * Returns: (transfer none): the location of the cursor. All its fields are 0 if
 *   the program did not tell the location.
 */
const NimfxRectangle *
nimfx_service_ic_get_cursor_location (NimfxServiceIC *ic)
{
  g_return_val_if_fail (NIMFX_IS_SERVICE_IC (ic), NULL);

  return &ic->priv->cursor_area;
}

/**
 * nimfx_service_ic_get_engine_id:
 * @ic: a #NimfxServiceIC
 *
 * Returns: (transfer none) (nullable): the id of the engine that gets the keys,
 *   or %NULL if there is none
 */
const gchar *
nimfx_service_ic_get_engine_id (NimfxServiceIC *ic)
{
  g_return_val_if_fail (NIMFX_IS_SERVICE_IC (ic), NULL);

  return ic->priv->engine ? nimfx_engine_get_id (ic->priv->engine) : NULL;
}

/**
 * nimfx_service_ic_get_popup_text:
 * @ic: a #NimfxServiceIC
 * @cursor_pos: (out): location to store the position of the cursor in the text,
 *   in characters
 *
 * Returns: (transfer none) (nullable): the text that the popup has to show
 *   because the program does not, or %NULL
 */
const gchar *
nimfx_service_ic_get_popup_text (NimfxServiceIC *ic,
                                 gint           *cursor_pos)
{
  g_return_val_if_fail (NIMFX_IS_SERVICE_IC (ic), NULL);

  *cursor_pos = 0;

  if (ic->priv->use_preedit || ic->priv->engine == NULL)
    return NULL;

  NimfxEnginePrivate *engine = ic->priv->engine->priv;

  if (engine->auxiliary_text && *engine->auxiliary_text)
  {
    *cursor_pos = engine->auxiliary_cursor_pos;
    return engine->auxiliary_text;
  }

  *cursor_pos = engine->preedit_cursor_pos;
  return *engine->preedit_string ? engine->preedit_string : NULL;
}

/**
 * nimfx_service_ic_update_popup:
 * @ic: a #NimfxServiceIC
 *
 * Shows the popup again if it has something to show. A service calls this when
 * the @get_popup function of its #NimfxServiceICClass returns another popup than
 * before.
 */
void
nimfx_service_ic_update_popup (NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));

  queue_popup_update (ic);
}

/**
 * nimfx_service_ic_get_candidates:
 * @ic: a #NimfxServiceIC
 *
 * Returns: (transfer none) (nullable): the candidates that the user can choose
 *   from
 */
NimfxCandidates *
nimfx_service_ic_get_candidates (NimfxServiceIC *ic)
{
  g_return_val_if_fail (NIMFX_IS_SERVICE_IC (ic), NULL);

  return ic->priv->engine ? nimfx_engine_get_candidates (ic->priv->engine) : NULL;
}

/**
 * nimfx_service_ic_select_candidate:
 * @ic: a #NimfxServiceIC
 * @index: the position of the candidate on the current page, from 0
 *
 * The user clicked a candidate.
 */
void
nimfx_service_ic_select_candidate (NimfxServiceIC *ic,
                                   guint           index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));

  if (ic->priv->engine == NULL)
    return;

  /* The engine can change the list before the idle callback redraws it. */
  if (ic->priv->popup_page &&
      (index >= ic->priv->popup_rows ||
       ic->priv->popup_page != nimfx_candidates_get_page (nimfx_service_ic_get_candidates (ic))))
    return;

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));

  nimfx_engine_select_candidate (ic->priv->engine, index);
}

/**
 * nimfx_service_ic_go_to_page:
 * @ic: a #NimfxServiceIC
 * @page: the number of the page, from 1
 *
 * The user wants to see another page of candidates.
 */
void
nimfx_service_ic_go_to_page (NimfxServiceIC *ic,
                             guint           page)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_return_if_fail (NIMFX_IS_SERVICE_IC (ic));

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (ic));

  if (ic->priv->engine)
    nimfx_engine_go_to_page (ic->priv->engine, page);
}

/* Takes ownership of the engine and selects it. */
void
nimfx_service_ic_add_engine (NimfxServiceIC *ic,
                             NimfxEngine    *engine)
{
  g_ptr_array_add (ic->priv->engines, engine);
  ic->priv->engine = engine;
}

NimfxEngine *
nimfx_service_ic_get_engine (NimfxServiceIC *ic)
{
  return ic->priv->engine;
}

static void
nimfx_service_ic_init (NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  ic->priv = nimfx_service_ic_get_instance_private (ic);
  ic->priv->use_preedit = TRUE;
  ic->priv->held_shortcuts = g_array_new (FALSE, FALSE, sizeof (guint64));
  ic->priv->engines     = g_ptr_array_new_with_free_func ((GDestroyNotify) nimfx_engine_detach);
  g_queue_init (&ic->priv->events);
}

static void
nimfx_service_ic_constructed (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxServiceIC *ic     = NIMFX_SERVICE_IC (object);
  NimfxServer    *server = nimfx_server_get_default ();

  G_OBJECT_CLASS (nimfx_service_ic_parent_class)->constructed (object);

  if (server == NULL)
    return;

  g_set_weak_pointer (&ic->priv->server, server);
  g_ptr_array_add (server->priv->ics, ic);
  ic->priv->engine = find_engine (ic, nimfx_server_get_default_engine (server));
}

static void
nimfx_service_ic_dispose (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxServiceIC *ic = NIMFX_SERVICE_IC (object);

  ic->priv->disposed = TRUE;
  cancel_events (ic);
  hide_popup (ic);
  g_clear_handle_id (&ic->priv->popup_source, g_source_remove);
  ic->priv->preedit_started = FALSE;

  if (ic->priv->server)
  {
    if (has_focus (ic))
      nimfx_server_engine_changed (ic->priv->server, NULL, "input-keyboard");
    g_ptr_array_remove_fast (ic->priv->server->priv->ics, ic);
  }
  g_clear_weak_pointer (&ic->priv->server);

  ic->priv->engine = NULL;
  g_ptr_array_set_size (ic->priv->engines, 0);

  G_OBJECT_CLASS (nimfx_service_ic_parent_class)->dispose (object);
}

static void
nimfx_service_ic_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxServiceIC *ic = NIMFX_SERVICE_IC (object);

  g_ptr_array_unref (ic->priv->engines);
  g_array_unref (ic->priv->held_shortcuts);
  g_free (ic->priv->previous_engine_id);
  g_free (ic->priv->surrounding_text);

  G_OBJECT_CLASS (nimfx_service_ic_parent_class)->finalize (object);
}

static void
nimfx_service_ic_class_init (NimfxServiceICClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GObjectClass *object_class = G_OBJECT_CLASS (class);

  object_class->constructed = nimfx_service_ic_constructed;
  object_class->dispose     = nimfx_service_ic_dispose;
  object_class->finalize    = nimfx_service_ic_finalize;
}

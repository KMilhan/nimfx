/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-engine.c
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
#include "nimfx-candidates-private.h"
#include "nimfx-engine-private.h"
#include "nimfx-service-ic-private.h"

/**
 * SECTION:nimfx-engine
 * @title: NimfxEngine
 * @section_id: nimfx-engine
 *
 * An engine composes the text of one language in one input context. Each
 * context has its own engine objects, so an engine keeps what the user is
 * composing there and does not have to know about other contexts.
 */

enum
{
  PROP_0,
  PROP_ID,
  PROP_CONTEXT,
  N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES] = { NULL };

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE (NimfxEngine, nimfx_engine, G_TYPE_OBJECT);

NimfxEventResult
nimfx_engine_filter_event (NimfxEngine      *engine,
                           const NimfxEvent *event)
{
  NIMFX_PROFILE_SCOPE (NIMFX_PROFILE_ENGINE_FILTER, event->key.type);
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (engine));
  NimfxEngineClass  *class    = NIMFX_ENGINE_GET_CLASS (engine);

  return class->filter_event ? class->filter_event (engine, event) : NIMFX_EVENT_NOT_HANDLED;
}

gboolean
nimfx_engine_needs_surrounding (NimfxEngine      *engine,
                                const NimfxEvent *event)
{
  NimfxEngineClass *class = NIMFX_ENGINE_GET_CLASS (engine);

  return class->needs_surrounding && class->needs_surrounding (engine, event);
}

void
nimfx_engine_reset (NimfxEngine *engine)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (engine));
  NimfxEngineClass  *class    = NIMFX_ENGINE_GET_CLASS (engine);

  if (class->reset)
    class->reset (engine);
}

void
nimfx_engine_set_method (NimfxEngine *engine,
                         const gchar *method_id)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (engine));
  NimfxEngineClass  *class    = NIMFX_ENGINE_GET_CLASS (engine);

  if (class->set_method)
    class->set_method (engine, method_id);
}

void
nimfx_engine_select_candidate (NimfxEngine *engine,
                               guint        index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (engine));
  NimfxEngineClass  *class    = NIMFX_ENGINE_GET_CLASS (engine);

  if (class->select_candidate)
    class->select_candidate (engine, index);
}

void
nimfx_engine_go_to_page (NimfxEngine *engine,
                         guint        page)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  g_autoptr(GObject) retained = g_object_ref (G_OBJECT (engine));
  NimfxEngineClass  *class    = NIMFX_ENGINE_GET_CLASS (engine);

  if (class->go_to_page)
    class->go_to_page (engine, page);
}

/* The context drops the engine. */
void
nimfx_engine_detach (NimfxEngine *engine)
{
  engine->priv->ic = NULL;
  g_object_unref (engine);
}

/**
 * nimfx_engine_get_id:
 * @engine: a #NimfxEngine
 *
 * Returns: (transfer none): engine id
 */
const gchar *
nimfx_engine_get_id (NimfxEngine *engine)
{
  return engine->priv->id;
}

/**
 * nimfx_engine_get_icon_name:
 * @engine: a #NimfxEngine
 *
 * Returns: (transfer none): icon name
 */
const gchar *
nimfx_engine_get_icon_name (NimfxEngine *engine)
{
  NimfxEngineClass *class = NIMFX_ENGINE_GET_CLASS (engine);

  return class->get_icon_name ? class->get_icon_name (engine) : engine->priv->id;
}

/**
 * nimfx_engine_status_changed:
 * @engine: a #NimfxEngine
 *
 * Call this when nimfx_engine_get_icon_name() has another result.
 */
void
nimfx_engine_status_changed (NimfxEngine *engine)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (engine->priv->ic)
    nimfx_service_ic_engine_status_changed (engine->priv->ic, engine);
}

static gboolean
attrs_equal (NimfxPreeditAttr **a,
             NimfxPreeditAttr **b)
{
  while (*a && *b && (*a)->type == (*b)->type &&
         (*a)->start_index == (*b)->start_index && (*a)->end_index == (*b)->end_index)
  {
    a++;
    b++;
  }

  return *a == NULL && *b == NULL;
}

/**
 * nimfx_engine_set_preedit:
 * @engine: a #NimfxEngine
 * @text: the text that is being composed, or an empty text
 * @attrs: (nullable): a %NULL-terminated array of #NimfxPreeditAttr. Without
 *   it, the whole text is underlined.
 * @cursor_pos: the position of the cursor in @text, in characters
 *
 * Shows the text that is being composed. If you also commit a text, call
 * nimfx_engine_commit() first.
 */
void
nimfx_engine_set_preedit (NimfxEngine       *engine,
                          const gchar       *text,
                          NimfxPreeditAttr **attrs,
                          gint               cursor_pos)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxEnginePrivate *priv      = engine->priv;
  NimfxPreeditAttr  **new_attrs = attrs ? nimfx_preedit_attrs_copy (attrs)
                                        : g_new0 (NimfxPreeditAttr *, 2);

  if (attrs == NULL && *text)
    new_attrs[0] = nimfx_preedit_attr_new (NIMFX_PREEDIT_ATTR_UNDERLINE,
                                           0, g_utf8_strlen (text, -1));

  if (!priv->preedit_committed && g_str_equal (priv->preedit_string, text) &&
      priv->preedit_cursor_pos == cursor_pos && attrs_equal (priv->preedit_attrs, new_attrs))
  {
    nimfx_preedit_attr_freev (new_attrs);
    return;
  }

  gchar *new_text = g_strdup (text);

  g_free (priv->preedit_string);
  nimfx_preedit_attr_freev (priv->preedit_attrs);
  priv->preedit_string     = new_text;
  priv->preedit_attrs      = new_attrs;
  priv->preedit_cursor_pos = cursor_pos;
  priv->preedit_committed  = FALSE;

  if (priv->ic)
    nimfx_service_ic_preedit_changed (priv->ic, engine);
}

/**
 * nimfx_engine_get_preedit:
 * @engine: a #NimfxEngine
 *
 * Returns: (transfer none): the text that is being composed
 */
const gchar *
nimfx_engine_get_preedit (NimfxEngine *engine)
{
  return engine->priv->preedit_string;
}

/**
 * nimfx_engine_set_auxiliary_text:
 * @engine: a #NimfxEngine
 * @text: (nullable): the text, or %NULL to use the preedit
 * @cursor_pos: the position of the cursor in @text, in characters
 *
 * If the program does not show the preedit, the popup shows it. Set another
 * text here if it helps the user more, for example the keys as they were typed.
 */
void
nimfx_engine_set_auxiliary_text (NimfxEngine *engine,
                                 const gchar *text,
                                 gint         cursor_pos)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (g_strcmp0 (engine->priv->auxiliary_text, text) == 0 &&
      engine->priv->auxiliary_cursor_pos == cursor_pos)
    return;

  gchar *copy = g_strdup (text);

  g_free (engine->priv->auxiliary_text);
  engine->priv->auxiliary_text       = copy;
  engine->priv->auxiliary_cursor_pos = cursor_pos;

  if (engine->priv->ic)
    nimfx_service_ic_popup_changed (engine->priv->ic, engine);
}

/**
 * nimfx_engine_get_candidates:
 * @engine: a #NimfxEngine
 *
 * Returns: (transfer none): the candidates that the user can choose from
 */
NimfxCandidates *
nimfx_engine_get_candidates (NimfxEngine *engine)
{
  return engine->priv->candidates;
}

/**
 * nimfx_engine_commit:
 * @engine: a #NimfxEngine
 * @text: text to commit
 *
 * Enters a text into the program.
 */
void
nimfx_engine_commit (NimfxEngine *engine,
                     const gchar *text)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (engine->priv->ic && *text)
  {
    /* Some clients clear the preedit as soon as they receive a commit. */
    engine->priv->preedit_committed = *engine->priv->preedit_string != '\0';
    nimfx_service_ic_commit (engine->priv->ic, engine, text);
  }
}

/**
 * nimfx_engine_get_surrounding:
 * @engine: a #NimfxEngine
 * @cursor_index: (out): location to store the position of the cursor in the
 *   text, in characters
 *
 * Gets the text around the cursor. It belongs to the event that the engine is
 * filtering, and is only there if the engine class asked for it with
 * needs_surrounding().
 *
 * Returns: (transfer none) (nullable): the text, or %NULL if the program does
 *   not give it
 */
const gchar *
nimfx_engine_get_surrounding (NimfxEngine *engine,
                              gint        *cursor_index)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  *cursor_index = 0;

  return engine->priv->ic ?
         nimfx_service_ic_get_surrounding (engine->priv->ic, cursor_index) : NULL;
}

/**
 * nimfx_engine_delete_surrounding:
 * @engine: a #NimfxEngine
 * @offset:  the character offset from the cursor position of the text to be
 *           deleted. A negative value indicates a position before the cursor.
 * @n_chars: the number of characters to be deleted
 *
 * Deletes text around the cursor in the program.
 */
void
nimfx_engine_delete_surrounding (NimfxEngine *engine,
                                 gint         offset,
                                 gint         n_chars)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (engine->priv->ic)
    nimfx_service_ic_delete_surrounding (engine->priv->ic, engine, offset, n_chars);
}

/**
 * nimfx_engine_beep:
 * @engine: a #NimfxEngine
 *
 * Lets the program beep.
 */
void
nimfx_engine_beep (NimfxEngine *engine)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (engine->priv->ic)
    nimfx_service_ic_beep (engine->priv->ic, engine);
}

/**
 * nimfx_engine_finish_event:
 * @engine: a #NimfxEngine
 * @handled: %TRUE if the engine used the key, %FALSE if the program gets it
 *
 * Ends an event for which filter_event() returned %NIMFX_EVENT_PENDING.
 */
void
nimfx_engine_finish_event (NimfxEngine *engine,
                           gboolean     handled)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (engine->priv->ic)
    nimfx_service_ic_finish_event (engine->priv->ic, engine, handled);
}

static void
on_candidates_changed (gpointer user_data)
{
  NimfxEngine *engine = user_data;

  if (engine->priv->ic)
    nimfx_service_ic_popup_changed (engine->priv->ic, engine);
}

static void
nimfx_engine_init (NimfxEngine *engine)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  engine->priv = nimfx_engine_get_instance_private (engine);
  engine->priv->preedit_string = g_strdup ("");
  engine->priv->preedit_attrs  = g_new0 (NimfxPreeditAttr *, 1);
  engine->priv->candidates     = nimfx_candidates_new (on_candidates_changed, engine);
}

static void
nimfx_engine_set_property (GObject      *object,
                           guint         property_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
  NimfxEngine *engine = NIMFX_ENGINE (object);

  switch (property_id)
  {
    case PROP_ID:
      engine->priv->id = g_value_dup_string (value);
      break;
    case PROP_CONTEXT:
      engine->priv->ic = g_value_get_object (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
      break;
  }
}

static void
nimfx_engine_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxEnginePrivate *priv = NIMFX_ENGINE (object)->priv;

  g_free (priv->id);
  g_free (priv->preedit_string);
  nimfx_preedit_attr_freev (priv->preedit_attrs);
  g_free (priv->auxiliary_text);
  nimfx_candidates_free (priv->candidates);

  G_OBJECT_CLASS (nimfx_engine_parent_class)->finalize (object);
}

static void
nimfx_engine_class_init (NimfxEngineClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  GObjectClass *object_class = G_OBJECT_CLASS (class);

  object_class->set_property = nimfx_engine_set_property;
  object_class->finalize     = nimfx_engine_finalize;

  /**
   * NimfxEngine:id:
   *
   * The name of the module and the last part of the settings schema.
   */
  properties[PROP_ID] =
    g_param_spec_string ("id", NULL, NULL, NULL,
                         G_PARAM_WRITABLE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
  /**
   * NimfxEngine:context:
   *
   * The context that this engine composes text for. It owns the engine.
   */
  properties[PROP_CONTEXT] =
    g_param_spec_object ("context", NULL, NULL, NIMFX_TYPE_SERVICE_IC,
                         G_PARAM_WRITABLE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, N_PROPERTIES, properties);
}

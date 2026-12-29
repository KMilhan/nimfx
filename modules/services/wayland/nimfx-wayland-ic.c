/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*-  */
/*
 * nimfx-wayland-ic.c
 * This file is part of Nimfx.
 *
 * Copyright (C) 2017-2019 Hodong Kim <cogniti@gmail.com>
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

#include "nimfx-wayland-helpers.h"
#include "nimfx-wayland-ic.h"
#include "nimfx-wayland.h"
#include "text-input-unstable-v1-client-protocol.h"

G_DEFINE_TYPE (NimfxWaylandIC, nimfx_wayland_ic, NIMFX_TYPE_SERVICE_IC);

NimfxWaylandIC *
nimfx_wayland_ic_new (NimfxWayland *wayland)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxWaylandIC *wic = g_object_new (NIMFX_TYPE_WAYLAND_IC, NULL);

  wic->wayland = wayland;

  return wic;
}

/* The text is NULL if the program does not tell it. */
void
nimfx_wayland_ic_set_surrounding (NimfxWaylandIC *wic,
                                  const gchar    *text,
                                  guint           cursor)
{
  gchar *new_text = nimfx_wayland_surrounding_is_valid (text, cursor) ? g_strdup (text) : NULL;

  g_free (wic->surrounding_text);
  wic->surrounding_text   = new_text;
  wic->surrounding_cursor = new_text ? cursor : 0;
}

/* Wayland input-method strings are limited to 4000 bytes (including NUL). */
#define MAX_WAYLAND_STRING_BYTES 3999
/* zwp_input_method_context_v1.preedit_string sends both text and commit strings
 * in one 4096-byte Wayland message, so each copy must fit within half. */
#define MAX_WAYLAND_V1_PREEDIT_BYTES 1999

static gsize
wayland_chunk_length (const gchar *text,
                      gsize        remaining,
                      gsize        max_bytes)
{
  if (remaining <= max_bytes)
    return remaining;

  const gchar *end = g_utf8_find_prev_char (text, text + max_bytes + 1);

  return end && end > text ? (gsize) (end - text) : 0;
}

static gchar *
truncate_wayland_string (const gchar *text,
                         gsize        max_bytes)
{
  gsize len = strlen (text);

  if (len <= max_bytes)
    return NULL;

  g_warning ("Wayland preedit exceeded %" G_GSIZE_FORMAT " bytes; truncating", max_bytes);

  return g_strndup (text, wayland_chunk_length (text, len, max_bytes));
}

/* With this protocol, a commit applies all requests before it at once. */
static void
send_v2 (NimfxWaylandIC *wic)
{
  struct zwp_input_method_v2 *input_method = wic->wayland->input_method_v2;

  if (wic->delete_before > 0 || wic->delete_after > 0)
    zwp_input_method_v2_delete_surrounding_text (input_method, wic->delete_before,
                                                 wic->delete_after);

  if (wic->commit_text->len > 0)
  {
    const gchar *p         = wic->commit_text->str;
    gsize        remaining = wic->commit_text->len;

    while (remaining > MAX_WAYLAND_STRING_BYTES)
    {
      gsize chunk_len = wayland_chunk_length (p, remaining, MAX_WAYLAND_STRING_BYTES);
      if (chunk_len == 0)
        break;
      g_autofree gchar *chunk = g_strndup (p, chunk_len);
      zwp_input_method_v2_commit_string (input_method, chunk);
      zwp_input_method_v2_commit (input_method, wic->wayland->serial);
      p         += chunk_len;
      remaining -= chunk_len;
    }

    if (remaining > 0 && remaining <= MAX_WAYLAND_STRING_BYTES)
      zwp_input_method_v2_commit_string (input_method, p);
  }

  if (*wic->preedit_string)
  {
    g_autofree gchar *cut     = truncate_wayland_string (wic->preedit_string,
                                                         MAX_WAYLAND_STRING_BYTES);
    const gchar      *preedit = cut ? cut : wic->preedit_string;
    glong             n_chars = g_utf8_strlen (preedit, -1);
    int32_t           cursor  = byte_offset_int (preedit, n_chars, wic->preedit_cursor);

    zwp_input_method_v2_set_preedit_string (input_method, preedit, cursor, cursor);
  }

  zwp_input_method_v2_commit (input_method, wic->wayland->serial);
}

static void
send_preedit_v1 (NimfxWaylandIC *wic)
{
  struct zwp_input_method_context_v1 *context = wic->wayland->context;
  g_autofree gchar *cut     = truncate_wayland_string (wic->preedit_string,
                                                       MAX_WAYLAND_V1_PREEDIT_BYTES);
  const gchar      *text    = cut ? cut : wic->preedit_string;
  glong             n_chars = g_utf8_strlen (text, -1);

  for (gint i = 0; wic->preedit_attrs && wic->preedit_attrs[i]; i++)
  {
    NimfxPreeditAttr *attr  = wic->preedit_attrs[i];
    guint             start = byte_offset_uint (text, n_chars, attr->start_index);
    guint             end   = byte_offset_uint (text, n_chars, attr->end_index);

    if (end > start)
      zwp_input_method_context_v1_preedit_styling (context, start, end - start,
        attr->type == NIMFX_PREEDIT_ATTR_HIGHLIGHT ? ZWP_TEXT_INPUT_V1_PREEDIT_STYLE_HIGHLIGHT
                                                   : ZWP_TEXT_INPUT_V1_PREEDIT_STYLE_UNDERLINE);
  }

  zwp_input_method_context_v1_preedit_cursor (context, byte_offset_int (text, n_chars,
                                                                        wic->preedit_cursor));
  zwp_input_method_context_v1_preedit_string (context, wic->wayland->serial, text, text);
}

static void
send_v1 (NimfxWaylandIC *wic)
{
  struct zwp_input_method_context_v1 *context = wic->wayland->context;
  guint32  delete_length = wic->delete_before + wic->delete_after;
  gboolean has_commit    = delete_length > 0 || wic->commit_text->len > 0;

  if (delete_length > 0)
    zwp_input_method_context_v1_delete_surrounding_text (context, -(int32_t) wic->delete_before,
                                                         delete_length);

  /* The program also deletes the text with this. */
  if (has_commit)
  {
    if (wic->commit_text->len <= MAX_WAYLAND_STRING_BYTES)
    {
      zwp_input_method_context_v1_commit_string (context, wic->wayland->serial,
                                                 wic->commit_text->str);
    }
    else
    {
      const gchar *p         = wic->commit_text->str;
      gsize        remaining = wic->commit_text->len;

      while (remaining > 0)
      {
        gsize chunk_len = wayland_chunk_length (p, remaining, MAX_WAYLAND_STRING_BYTES);
        if (chunk_len == 0)
          break;
        g_autofree gchar *chunk = g_strndup (p, chunk_len);
        zwp_input_method_context_v1_commit_string (context, wic->wayland->serial, chunk);
        p         += chunk_len;
        remaining -= chunk_len;
      }
    }
  }

  if (!has_commit || *wic->preedit_string)
    send_preedit_v1 (wic);

  wic->has_sent_preedit = *wic->preedit_string != '\0';
}

/* Sends all changes together, so that the program never shows a state between
 * them. */
void
nimfx_wayland_ic_flush (NimfxWaylandIC *wic)
{
  if (!wic->is_changed)
    return;

  g_debug (G_STRLOC ": %s", G_STRFUNC);

  if (wic->wayland->context)
    send_v1 (wic);
  else if (wic->wayland->v2_active)
    send_v2 (wic);

  nimfx_wayland_ic_discard (wic);
}

void
nimfx_wayland_ic_discard (NimfxWaylandIC *wic)
{
  wic->is_changed    = FALSE;
  wic->delete_before = 0;
  wic->delete_after  = 0;
  g_string_truncate (wic->commit_text, 0);
}

/* The program has ended the composition, for input-method-v1. It has already
 * replaced the preedit with its text, so what the engine enters now would come a
 * second time. The text of the keys before the reset still goes to the program. */
void
nimfx_wayland_ic_follow_reset (NimfxWaylandIC *wic)
{
  nimfx_wayland_ic_flush (wic);
  nimfx_service_ic_reset (NIMFX_SERVICE_IC (wic));
  nimfx_wayland_ic_discard (wic);

  /* The program can have received the last preedit after its reset. The next flush
   * sends an empty one. */
  wic->is_changed = wic->has_sent_preedit;
}

static void
nimfx_wayland_ic_emit_commit (NimfxServiceIC *ic,
                              const gchar    *text)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxWaylandIC *wic = NIMFX_WAYLAND_IC (ic);

  g_string_append (wic->commit_text, text);
  wic->is_changed = TRUE;
  /* It is outdated until the program sends the new text. */
  nimfx_wayland_ic_set_surrounding (wic, NULL, 0);
}

static void
nimfx_wayland_ic_emit_preedit_changed (NimfxServiceIC    *ic,
                                       const gchar       *preedit_string,
                                       NimfxPreeditAttr **attrs,
                                       gint               cursor_pos)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxWaylandIC *wic = NIMFX_WAYLAND_IC (ic);

  g_free (wic->preedit_string);
  nimfx_preedit_attr_freev (wic->preedit_attrs);
  wic->preedit_string = g_strdup (preedit_string);
  wic->preedit_attrs  = nimfx_preedit_attrs_copy (attrs);
  wic->preedit_cursor = cursor_pos;
  wic->is_changed     = TRUE;
}

static void
nimfx_wayland_ic_emit_delete_surrounding (NimfxServiceIC *ic,
                                          gint            offset,
                                          gint            n_chars)
{
  g_debug (G_STRLOC ": %s: %d, %d", G_STRFUNC, offset, n_chars);

  NimfxWaylandIC *wic = NIMFX_WAYLAND_IC (ic);
  guint32         before, after;

  if (!nimfx_wayland_get_delete_lengths (wic->surrounding_text, wic->surrounding_cursor,
                                         offset, n_chars, &before, &after))
  {
    g_debug ("The text to delete is unknown");
    return;
  }

  wic->delete_before = before;
  wic->delete_after  = after;
  wic->is_changed    = TRUE;
  nimfx_wayland_ic_set_surrounding (wic, NULL, 0);
}

static NimfxPopup *
nimfx_wayland_ic_get_popup (NimfxServiceIC *ic)
{
  NimfxWaylandPopup *popup = NIMFX_WAYLAND_IC (ic)->wayland->popup;

  return popup && nimfx_wayland_popup_is_supported (popup) ? NIMFX_POPUP (popup) : NULL;
}

static void
nimfx_wayland_ic_init (NimfxWaylandIC *wic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  wic->commit_text    = g_string_new (NULL);
  wic->preedit_string = g_strdup ("");
}

static void
nimfx_wayland_ic_finalize (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxWaylandIC *wic = NIMFX_WAYLAND_IC (object);

  g_free (wic->surrounding_text);
  g_string_free (wic->commit_text, TRUE);
  g_free (wic->preedit_string);
  nimfx_preedit_attr_freev (wic->preedit_attrs);

  G_OBJECT_CLASS (nimfx_wayland_ic_parent_class)->finalize (object);
}

static void
nimfx_wayland_ic_class_init (NimfxWaylandICClass *class)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxServiceICClass *ic_class = NIMFX_SERVICE_IC_CLASS (class);

  ic_class->emit_commit             = nimfx_wayland_ic_emit_commit;
  ic_class->emit_preedit_changed    = nimfx_wayland_ic_emit_preedit_changed;
  ic_class->emit_delete_surrounding = nimfx_wayland_ic_emit_delete_surrounding;
  ic_class->get_popup               = nimfx_wayland_ic_get_popup;

  G_OBJECT_CLASS (class)->finalize = nimfx_wayland_ic_finalize;
}

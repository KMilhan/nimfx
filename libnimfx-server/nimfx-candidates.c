/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-candidates.c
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

#include "nimfx-candidates-private.h"

/**
 * SECTION:nimfx-candidates
 * @title: NimfxCandidates
 * @section_id: nimfx-candidates
 *
 * The words that a user can choose from. The list has only the candidates of
 * the current page. An engine clears it and appends the new candidates to show
 * another page. While the list has candidates, the user sees it in a popup.
 */

struct _NimfxCandidates
{
  GPtrArray             *texts;
  GPtrArray             *comments;
  gint                   selected;
  guint                  page;
  guint                  n_pages;
  guint                  page_size;
  NimfxCandidatesChanged changed;
  gpointer               user_data;
};

NimfxCandidates *
nimfx_candidates_new (NimfxCandidatesChanged changed,
                      gpointer               user_data)
{
  NimfxCandidates *candidates = g_new0 (NimfxCandidates, 1);

  candidates->texts     = g_ptr_array_new_with_free_func (g_free);
  candidates->comments  = g_ptr_array_new_with_free_func (g_free);
  candidates->selected  = -1;
  candidates->page      = 1;
  candidates->n_pages   = 1;
  candidates->changed   = changed;
  candidates->user_data = user_data;

  return candidates;
}

void
nimfx_candidates_free (NimfxCandidates *candidates)
{
  g_ptr_array_unref (candidates->texts);
  g_ptr_array_unref (candidates->comments);
  g_free (candidates);
}

/**
 * nimfx_candidates_clear:
 * @candidates: a #NimfxCandidates
 *
 * Removes all candidates. This closes the list for the user.
 */
void
nimfx_candidates_clear (NimfxCandidates *candidates)
{
  if (candidates->texts->len == 0 && candidates->n_pages == 1 &&
      candidates->page_size == 0)
    return;

  g_ptr_array_set_size (candidates->texts, 0);
  g_ptr_array_set_size (candidates->comments, 0);
  candidates->selected  = -1;
  candidates->page      = 1;
  candidates->n_pages   = 1;
  candidates->page_size = 0;
  candidates->changed (candidates->user_data);
}

/**
 * nimfx_candidates_append:
 * @candidates: a #NimfxCandidates
 * @text: the candidate
 * @comment: (nullable): a text that explains the candidate
 */
void
nimfx_candidates_append (NimfxCandidates *candidates,
                         const gchar     *text,
                         const gchar     *comment)
{
  g_ptr_array_add (candidates->texts, g_strdup (text ? text : ""));
  g_ptr_array_add (candidates->comments, g_strdup (comment ? comment : ""));
  candidates->changed (candidates->user_data);
}

/**
 * nimfx_candidates_get_length:
 * @candidates: a #NimfxCandidates
 *
 * Returns: the number of candidates, or 0 if the user sees no list
 */
guint
nimfx_candidates_get_length (NimfxCandidates *candidates)
{
  return candidates->texts->len;
}

/**
 * nimfx_candidates_get_text:
 * @candidates: a #NimfxCandidates
 * @index: the position in the list, from 0
 *
 * Returns: (transfer none) (nullable): the candidate
 */
const gchar *
nimfx_candidates_get_text (NimfxCandidates *candidates,
                           guint            index)
{
  return index < candidates->texts->len ? g_ptr_array_index (candidates->texts, index) : NULL;
}

/**
 * nimfx_candidates_get_comment:
 * @candidates: a #NimfxCandidates
 * @index: the position in the list, from 0
 *
 * Returns: (transfer none) (nullable): the comment, which can be empty
 */
const gchar *
nimfx_candidates_get_comment (NimfxCandidates *candidates,
                              guint            index)
{
  return index < candidates->comments->len ?
         g_ptr_array_index (candidates->comments, index) : NULL;
}

/**
 * nimfx_candidates_select:
 * @candidates: a #NimfxCandidates
 * @index: the position in the list, from 0. No candidate is selected if the
 *   list does not have it.
 */
void
nimfx_candidates_select (NimfxCandidates *candidates,
                         gint             index)
{
  if (index < 0 || (guint) index >= candidates->texts->len)
    index = -1;

  if (candidates->selected == index)
    return;

  candidates->selected = index;
  candidates->changed (candidates->user_data);
}

/**
 * nimfx_candidates_get_selected:
 * @candidates: a #NimfxCandidates
 *
 * Returns: the position of the selected candidate, or -1
 */
gint
nimfx_candidates_get_selected (NimfxCandidates *candidates)
{
  return candidates->selected;
}

/**
 * nimfx_candidates_set_page:
 * @candidates: a #NimfxCandidates
 * @page: the number of the page that the list has, from 1
 * @n_pages: the number of pages
 * @page_size: the number of candidates on a full page
 */
void
nimfx_candidates_set_page (NimfxCandidates *candidates,
                           guint            page,
                           guint            n_pages,
                           guint            page_size)
{
  candidates->n_pages   = MAX (n_pages, 1);
  candidates->page      = CLAMP (page, 1, candidates->n_pages);
  candidates->page_size = page_size;
  candidates->changed (candidates->user_data);
}

/**
 * nimfx_candidates_get_page:
 * @candidates: a #NimfxCandidates
 *
 * Returns: the number of the current page, from 1
 */
guint
nimfx_candidates_get_page (NimfxCandidates *candidates)
{
  return candidates->page;
}

/**
 * nimfx_candidates_get_n_pages:
 * @candidates: a #NimfxCandidates
 *
 * Returns: the number of pages
 */
guint
nimfx_candidates_get_n_pages (NimfxCandidates *candidates)
{
  return candidates->n_pages;
}

/**
 * nimfx_candidates_get_page_size:
 * @candidates: a #NimfxCandidates
 *
 * The last page can be shorter. A popup that keeps the size of a full page does
 * not jump when the user turns the pages.
 *
 * Returns: the number of candidates on a full page
 */
guint
nimfx_candidates_get_page_size (NimfxCandidates *candidates)
{
  return MAX (candidates->page_size, candidates->texts->len);
}

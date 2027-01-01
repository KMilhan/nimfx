/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-wayland-popup.c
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

#define _GNU_SOURCE /* For memfd_create () */
#include "config.h"
#include "nimfx-wayland-popup.h"
#include <errno.h>
#include <linux/input-event-codes.h>
#include <pango/pangocairo.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-cursor.h>

/* The popup on X11 looks the same. */
#define FONT            "Sans 14"
#define BORDER          1
#define PADDING         6
#define SPACING         8
#define ROW_HEIGHT      32
#define FOOTER_HEIGHT   26
#define MIN_WIDTH       200
#define MAX_TEXT_WIDTH  480

#define COLOR_BACKGROUND     0xffffff
#define COLOR_BORDER         0xb6b6b3
#define COLOR_TEXT           0x2e3436
#define COLOR_DIM_TEXT       0x7a7f82
#define COLOR_SELECTED       0x3584e4
#define COLOR_SELECTED_TEXT  0xffffff

/* Touchpads send many small steps, and a mouse wheel one large one. */
#define SCROLL_STEP 10.0

/* How long the compositor can take to draw the first popup, in milliseconds */
#define DRAW_TIMEOUT 1000

typedef struct
{
  uint32_t          name;
  struct wl_output *output;
  gint              scale;
} Output;

/* The texts of one candidate */
typedef struct
{
  PangoLayout *number;
  PangoLayout *text;
  PangoLayout *comment; /* Or NULL */
} Row;

struct _NimfxWaylandPopup
{
  GObject parent_instance;

  NimfxServiceIC *ic; /* Weak */

  struct wl_compositor       *compositor;
  struct wl_shm              *shm;
  struct zwp_input_panel_v1  *input_panel;  /* For input-method-v1 */
  struct zwp_input_method_v2 *input_method; /* Not owned. NULL with input-method-v1 */
  GPtrArray                  *outputs;

  /* NULL while the popup is hidden */
  struct wl_surface                 *surface;
  struct zwp_input_popup_surface_v2 *popup_surface;
  struct zwp_input_panel_surface_v1 *panel_surface;

  /* Sway before 1.10 accepts the popup and never draws it. A compositor calls back
   * for each picture that it draws, so the first popup shows which kind it is. */
  struct wl_callback *drawn;
  guint               draw_timer;
  gboolean            is_drawn;
  gboolean            is_ignored;

  PangoContext *pango;
  GPtrArray    *buffers; /* The compositor still reads them. */
  gint          width;
  gint          n_rows;

  struct wl_seat         *seat;
  struct wl_pointer      *pointer;
  struct wl_surface      *pointer_image;
  struct wl_cursor_theme *pointer_theme;
  gdouble                 pointer_x;
  gdouble                 pointer_y;
  gdouble                 scrolled;
};

static void nimfx_wayland_popup_iface_init (NimfxPopupInterface *iface);

G_DEFINE_TYPE_WITH_CODE (NimfxWaylandPopup,
                         nimfx_wayland_popup,
                         G_TYPE_OBJECT,
                         G_IMPLEMENT_INTERFACE (NIMFX_TYPE_POPUP, nimfx_wayland_popup_iface_init))

NimfxWaylandPopup *
nimfx_wayland_popup_new (void)
{
  return g_object_new (NIMFX_TYPE_WAYLAND_POPUP, NULL);
}

/* The compositor shrinks the picture on monitors with fewer pixels. That is simpler
 * than to follow the popup from monitor to monitor, and it also does for scales
 * such as 1.5. */
static gint
get_scale (NimfxWaylandPopup *popup)
{
  gint scale = 1;

  if (wl_surface_get_version (popup->surface) < WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION)
    return 1;

  for (guint i = 0; i < popup->outputs->len; i++)
    scale = MAX (scale, ((Output *) g_ptr_array_index (popup->outputs, i))->scale);

  return scale;
}

static PangoLayout *
create_layout (NimfxWaylandPopup *popup,
               const gchar       *text)
{
  PangoLayout *layout = pango_layout_new (popup->pango);

  pango_layout_set_text (layout, text, -1);
  pango_layout_set_single_paragraph_mode (layout, TRUE);
  pango_layout_set_ellipsize (layout, PANGO_ELLIPSIZE_END);

  gint width;

  pango_layout_get_pixel_size (layout, &width, NULL);
  if (width > MAX_TEXT_WIDTH)
    pango_layout_set_width (layout, MAX_TEXT_WIDTH * PANGO_SCALE);

  return layout;
}

static gint
get_width (PangoLayout *layout)
{
  gint width = 0;

  if (layout)
    pango_layout_get_pixel_size (layout, &width, NULL);

  return width;
}

static void
row_clear (Row *row)
{
  g_clear_object (&row->number);
  g_clear_object (&row->text);
  g_clear_object (&row->comment);
}

static GArray *
create_rows (NimfxWaylandPopup *popup,
             NimfxCandidates   *candidates)
{
  GArray *rows = g_array_new (FALSE, TRUE, sizeof (Row));

  g_array_set_clear_func (rows, (GDestroyNotify) row_clear);

  for (guint i = 0; i < nimfx_candidates_get_length (candidates); i++)
  {
    const gchar      *comment = nimfx_candidates_get_comment (candidates, i);
    g_autofree gchar *number  = g_strdup_printf ("%u", (i + 1) % 10);
    Row               row     = { create_layout (popup, number),
                                  create_layout (popup, nimfx_candidates_get_text (candidates, i)),
                                  comment && *comment ? create_layout (popup, comment) : NULL };

    g_array_append_val (rows, row);
  }

  return rows;
}

static void
set_color (cairo_t *cr,
           guint32  color)
{
  cairo_set_source_rgb (cr, (color >> 16 & 0xff) / 255.0, (color >> 8 & 0xff) / 255.0,
                        (color & 0xff) / 255.0);
}

static void
draw_box (cairo_t *cr,
          gint     x,
          gint     y,
          gint     width,
          gint     height,
          guint32  color)
{
  set_color (cr, color);
  cairo_rectangle (cr, x, y, width, height);
  cairo_fill (cr);
}

/* All texts of a line share the baseline, even if their fonts differ. */
static void
draw_text (cairo_t     *cr,
           PangoLayout *layout,
           gint         x,
           gint         y,
           gint         line_height,
           guint32      color)
{
  PangoFontMetrics *metrics  = pango_context_get_metrics (pango_layout_get_context (layout),
                                                          NULL, NULL);
  gdouble           ascent   = pango_units_to_double (pango_font_metrics_get_ascent (metrics));
  gdouble           descent  = pango_units_to_double (pango_font_metrics_get_descent (metrics));
  gdouble           baseline = pango_units_to_double (pango_layout_get_baseline (layout));

  set_color (cr, color);
  cairo_move_to (cr, x, y + (line_height + ascent - descent) / 2 - baseline);
  pango_cairo_show_layout (cr, layout);
  pango_font_metrics_unref (metrics);
}

static void
draw_row (NimfxWaylandPopup *popup,
          cairo_t           *cr,
          const Row         *row,
          gint               y,
          gint               text_x,
          gboolean           is_selected)
{
  guint32 color     = is_selected ? COLOR_SELECTED_TEXT : COLOR_TEXT;
  guint32 dim_color = is_selected ? COLOR_SELECTED_TEXT : COLOR_DIM_TEXT;

  if (is_selected)
    draw_box (cr, BORDER, y, popup->width - 2 * BORDER, ROW_HEIGHT, COLOR_SELECTED);

  draw_text (cr, row->number, BORDER + PADDING, y, ROW_HEIGHT, dim_color);
  draw_text (cr, row->text, text_x, y, ROW_HEIGHT, color);
  if (row->comment)
    draw_text (cr, row->comment, popup->width - BORDER - PADDING - get_width (row->comment),
               y, ROW_HEIGHT, dim_color);
}

/* For example "<  2 / 5  >". Each half of the line works as a button. */
static void
draw_footer (NimfxWaylandPopup *popup,
             cairo_t           *cr,
             gint               y,
             guint              page,
             guint              n_pages)
{
  g_autofree gchar       *text     = g_strdup_printf ("%u / %u", page, n_pages);
  g_autoptr(PangoLayout)  pages    = create_layout (popup, text);
  g_autoptr(PangoLayout)  previous = create_layout (popup, "\342\200\271"); /* U+2039 */
  g_autoptr(PangoLayout)  next     = create_layout (popup, "\342\200\272"); /* U+203A */

  draw_box (cr, BORDER, y, popup->width - 2 * BORDER, BORDER, COLOR_BORDER);
  draw_text (cr, pages, (popup->width - get_width (pages)) / 2, y, FOOTER_HEIGHT, COLOR_DIM_TEXT);
  if (page > 1)
    draw_text (cr, previous, BORDER + 2 * PADDING, y, FOOTER_HEIGHT, COLOR_TEXT);
  if (page < n_pages)
    draw_text (cr, next, popup->width - BORDER - 2 * PADDING - get_width (next), y,
               FOOTER_HEIGHT, COLOR_TEXT);
}

static void
on_buffer_release (void             *data,
                   struct wl_buffer *buffer)
{
  g_ptr_array_remove_fast (((NimfxWaylandPopup *) data)->buffers, buffer);
}

static const struct wl_buffer_listener buffer_listener = {
  .release = on_buffer_release,
};

static void destroy_surface (NimfxWaylandPopup *popup);

/* Returns memory that the compositor can read too, or NULL. */
static void *
create_buffer (NimfxWaylandPopup  *popup,
               gint                width,
               gint                height,
               gint                stride,
               struct wl_buffer  **buffer)
{
  *buffer = NULL;
  /* wl_shm.create_pool takes a signed 32-bit byte count. */
  if (stride <= 0 || height <= 0 || width <= 0 || height > G_MAXINT32 / stride ||
      popup->shm == NULL)
    return NULL;

  gsize  size   = (gsize) stride * height;
  gint   fd     = memfd_create ("nimfx-popup", MFD_CLOEXEC);
  void  *pixels = MAP_FAILED;

  if (fd >= 0 && ftruncate (fd, size) == 0)
    pixels = mmap (NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

  if (pixels == MAP_FAILED)
  {
    g_warning ("Cannot show the candidates: %s", g_strerror (errno));
  }
  else
  {
    struct wl_shm_pool *pool = wl_shm_create_pool (popup->shm, fd, size);

    *buffer = pool ? wl_shm_pool_create_buffer (pool, 0, width, height, stride,
                                                WL_SHM_FORMAT_ARGB8888) : NULL;
    if (pool)
      wl_shm_pool_destroy (pool);

    if (*buffer == NULL)
    {
      munmap (pixels, size);
      pixels = MAP_FAILED;
    }
    else
    {
      wl_buffer_add_listener (*buffer, &buffer_listener, popup);
      g_ptr_array_add (popup->buffers, *buffer);
    }
  }

  if (fd >= 0)
    close (fd);

  return pixels == MAP_FAILED ? NULL : pixels;
}

static void
draw (NimfxWaylandPopup *popup,
      NimfxCandidates   *candidates)
{
  g_autoptr(GArray) rows          = create_rows (popup, candidates);
  guint             n_pages       = nimfx_candidates_get_n_pages (candidates);
  gint              scale         = get_scale (popup);
  gint              number_width  = 0;
  gint              text_width    = 0;
  gint              comment_width = 0;

  for (guint i = 0; i < rows->len; i++)
  {
    Row *row = &g_array_index (rows, Row, i);

    number_width  = MAX (number_width, get_width (row->number));
    text_width    = MAX (text_width, get_width (row->text));
    comment_width = MAX (comment_width, get_width (row->comment));
  }

  gint text_x = BORDER + PADDING + number_width + SPACING;

  popup->width  = MAX (MIN_WIDTH, text_x + text_width + PADDING + BORDER +
                                  (comment_width ? 2 * SPACING + comment_width : 0));

  /* The engine can reserve more rows than the current page contains. */
  guint  n_rows   = nimfx_candidates_get_page_size (candidates);
  gint64 rows_end = BORDER + (gint64) n_rows * ROW_HEIGHT;
  gint64 height   = rows_end + (n_pages > 1 ? FOOTER_HEIGHT : 0) + BORDER;

  if (height > G_MAXINT32 / scale || popup->width > G_MAXINT32 / scale)
  {
    destroy_surface (popup);
    return;
  }

  popup->n_rows = n_rows;

  gint              width_px  = popup->width * scale;
  gint              height_px = height * scale;
  gint              stride    = cairo_format_stride_for_width (CAIRO_FORMAT_ARGB32, width_px);
  struct wl_buffer *buffer    = NULL;
  void             *pixels    = create_buffer (popup, width_px, height_px, stride, &buffer);

  if (pixels == NULL)
  {
    /* Avoid leaving an uncommitted surface whose draw timer would permanently
     * disable Wayland popups after a transient buffer allocation failure. */
    destroy_surface (popup);
    return;
  }

  cairo_surface_t *picture = cairo_image_surface_create_for_data (pixels, CAIRO_FORMAT_ARGB32,
                                                                  width_px, height_px, stride);
  cairo_t         *cr      = cairo_create (picture);

  cairo_scale (cr, scale, scale);
  draw_box (cr, 0, 0, popup->width, height, COLOR_BORDER);
  draw_box (cr, BORDER, BORDER, popup->width - 2 * BORDER, height - 2 * BORDER, COLOR_BACKGROUND);

  for (guint i = 0; i < rows->len; i++)
    draw_row (popup, cr, &g_array_index (rows, Row, i), BORDER + i * ROW_HEIGHT, text_x,
              (gint) i == nimfx_candidates_get_selected (candidates));

  if (n_pages > 1)
    draw_footer (popup, cr, rows_end, nimfx_candidates_get_page (candidates), n_pages);

  cairo_destroy (cr);
  cairo_surface_destroy (picture);
  munmap (pixels, (gsize) stride * height_px);

  if (wl_surface_get_version (popup->surface) >= WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION)
    wl_surface_set_buffer_scale (popup->surface, scale);
  wl_surface_attach (popup->surface, buffer, 0, 0);
  wl_surface_damage (popup->surface, 0, 0, popup->width, height);
  wl_surface_commit (popup->surface);
}

static void
stop_waiting (NimfxWaylandPopup *popup)
{
  g_clear_pointer (&popup->drawn, wl_callback_destroy);
  g_clear_handle_id (&popup->draw_timer, g_source_remove);
}

static void
on_drawn (void     *data,
          G_GNUC_UNUSED struct wl_callback *callback,
          G_GNUC_UNUSED uint32_t            time)
{
  NimfxWaylandPopup *popup = data;

  popup->is_drawn = TRUE;
  stop_waiting (popup);
}

static const struct wl_callback_listener drawn_listener = {
  .done = on_drawn,
};

static void
destroy_surface (NimfxWaylandPopup *popup)
{
  stop_waiting (popup);
  g_clear_pointer (&popup->popup_surface, zwp_input_popup_surface_v2_destroy);
  g_clear_pointer (&popup->panel_surface, zwp_input_panel_surface_v1_destroy);
  g_clear_pointer (&popup->surface, wl_surface_destroy);
}

static gboolean
on_draw_timeout (gpointer user_data)
{
  NimfxWaylandPopup *popup = user_data;
  NimfxServiceIC    *ic    = popup->ic;

  g_message ("The compositor does not show the candidates, so an X11 window shows them");
  popup->draw_timer = 0;
  popup->is_ignored = TRUE;
  g_clear_weak_pointer (&popup->ic);
  destroy_surface (popup);

  if (ic)
    nimfx_service_ic_update_popup (ic);

  return G_SOURCE_REMOVE;
}

/* Compositors disagree about what happens to a surface without a picture, so the
 * popup gets a new surface every time. */
static void
create_surface (NimfxWaylandPopup *popup)
{
  popup->surface = wl_compositor_create_surface (popup->compositor);

  if (popup->input_method)
  {
    popup->popup_surface = zwp_input_method_v2_get_input_popup_surface (popup->input_method,
                                                                        popup->surface);
  }
  else
  {
    popup->panel_surface = zwp_input_panel_v1_get_input_panel_surface (popup->input_panel,
                                                                       popup->surface);
    zwp_input_panel_surface_v1_set_overlay_panel (popup->panel_surface);
  }

  if (!popup->is_drawn)
  {
    popup->drawn      = wl_surface_frame (popup->surface);
    popup->draw_timer = g_timeout_add (DRAW_TIMEOUT, on_draw_timeout, popup);
    wl_callback_add_listener (popup->drawn, &drawn_listener, popup);
  }
}

static void
nimfx_wayland_popup_show (NimfxPopup     *base,
                          NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxWaylandPopup *popup      = NIMFX_WAYLAND_POPUP (base);
  NimfxCandidates   *candidates = nimfx_service_ic_get_candidates (ic);

  /* There is no text to show, because the programs on Wayland show it. */
  if (candidates == NULL || !nimfx_wayland_popup_is_supported (popup))
    return;

  g_set_weak_pointer (&popup->ic, ic);

  if (popup->surface == NULL)
    create_surface (popup);

  draw (popup, candidates);
}

static void
nimfx_wayland_popup_hide (NimfxPopup     *base,
                          NimfxServiceIC *ic)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxWaylandPopup *popup = NIMFX_WAYLAND_POPUP (base);

  if (popup->ic != ic)
    return;

  g_clear_weak_pointer (&popup->ic);
  destroy_surface (popup);
}

static void
nimfx_wayland_popup_iface_init (NimfxPopupInterface *iface)
{
  iface->show = nimfx_wayland_popup_show;
  iface->hide = nimfx_wayland_popup_hide;
}

/* Without this, the pointer keeps the shape that it had over the program, or
 * becomes invisible. */
static void
set_pointer_image (NimfxWaylandPopup *popup,
                   uint32_t           serial)
{
  if (popup->pointer_theme == NULL)
  {
    const gchar *size = g_getenv ("XCURSOR_SIZE");

    popup->pointer_theme = wl_cursor_theme_load (g_getenv ("XCURSOR_THEME"),
                                                 size && atoi (size) > 0 ? atoi (size) : 24,
                                                 popup->shm);
  }

  if (popup->pointer_theme == NULL)
    return;

  if (popup->pointer_image == NULL)
    popup->pointer_image = wl_compositor_create_surface (popup->compositor);

  struct wl_cursor *cursor = wl_cursor_theme_get_cursor (popup->pointer_theme, "left_ptr");

  if (cursor == NULL || cursor->image_count == 0 || popup->pointer_image == NULL)
    return;

  struct wl_cursor_image *image  = cursor->images[0];
  struct wl_buffer       *buffer = wl_cursor_image_get_buffer (image);

  if (buffer == NULL)
    return;

  wl_surface_attach (popup->pointer_image, buffer, 0, 0);
  wl_surface_damage (popup->pointer_image, 0, 0, image->width, image->height);
  wl_surface_commit (popup->pointer_image);
  wl_pointer_set_cursor (popup->pointer, serial, popup->pointer_image,
                         image->hotspot_x, image->hotspot_y);
}

static void
set_pointer_position (NimfxWaylandPopup *popup,
                      wl_fixed_t         x,
                      wl_fixed_t         y)
{
  popup->pointer_x = wl_fixed_to_double (x);
  popup->pointer_y = wl_fixed_to_double (y);
}

static void
go_to_page (NimfxWaylandPopup *popup,
            gint               step)
{
  NimfxCandidates *candidates = popup->ic ? nimfx_service_ic_get_candidates (popup->ic) : NULL;

  if (candidates == NULL)
    return;

  gint page = (gint) nimfx_candidates_get_page (candidates) + step;

  if (page >= 1 && page <= (gint) nimfx_candidates_get_n_pages (candidates))
    nimfx_service_ic_go_to_page (popup->ic, page);
}

static void
on_pointer_enter (void              *data,
                  G_GNUC_UNUSED struct wl_pointer *pointer,
                  uint32_t           serial,
                  G_GNUC_UNUSED struct wl_surface *surface,
                  wl_fixed_t         x,
                  wl_fixed_t         y)
{
  NimfxWaylandPopup *popup = data;

  popup->scrolled = 0;
  set_pointer_position (popup, x, y);
  set_pointer_image (popup, serial);
}

static void
on_pointer_leave (G_GNUC_UNUSED void              *data,
                  G_GNUC_UNUSED struct wl_pointer *pointer,
                  G_GNUC_UNUSED uint32_t           serial,
                  G_GNUC_UNUSED struct wl_surface *surface)
{
}

static void
on_pointer_motion (void       *data,
                   G_GNUC_UNUSED struct wl_pointer *pointer,
                   G_GNUC_UNUSED uint32_t           time,
                   wl_fixed_t  x,
                   wl_fixed_t  y)
{
  set_pointer_position (data, x, y);
}

static void
on_pointer_button (void     *data,
                   G_GNUC_UNUSED struct wl_pointer *pointer,
                   G_GNUC_UNUSED uint32_t           serial,
                   G_GNUC_UNUSED uint32_t           time,
                   uint32_t  button,
                   uint32_t  state)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxWaylandPopup *popup = data;

  if (popup->ic == NULL || button != BTN_LEFT || state != WL_POINTER_BUTTON_STATE_PRESSED)
    return;

  NimfxCandidates *candidates = nimfx_service_ic_get_candidates (popup->ic);
  gint             row        = MAX (popup->pointer_y - BORDER, 0) / ROW_HEIGHT;

  if (row >= popup->n_rows)
    go_to_page (popup, popup->pointer_x < popup->width / 2.0 ? -1 : 1);
  else if (candidates && row < (gint) nimfx_candidates_get_length (candidates))
    nimfx_service_ic_select_candidate (popup->ic, row);
}

static void
on_pointer_axis (void       *data,
                 G_GNUC_UNUSED struct wl_pointer *pointer,
                 G_GNUC_UNUSED uint32_t           time,
                 uint32_t    axis,
                 wl_fixed_t  value)
{
  NimfxWaylandPopup *popup = data;

  if (axis != WL_POINTER_AXIS_VERTICAL_SCROLL)
    return;

  popup->scrolled += wl_fixed_to_double (value);

  if (ABS (popup->scrolled) >= SCROLL_STEP)
  {
    go_to_page (popup, popup->scrolled < 0 ? -1 : 1);
    popup->scrolled = 0;
  }
}

/* These are all events of version 1. */
static const struct wl_pointer_listener pointer_listener = {
  .enter  = on_pointer_enter,
  .leave  = on_pointer_leave,
  .motion = on_pointer_motion,
  .button = on_pointer_button,
  .axis   = on_pointer_axis,
};

static void
on_seat_capabilities (void           *data,
                      struct wl_seat *seat,
                      uint32_t        capabilities)
{
  NimfxWaylandPopup *popup = data;

  if ((capabilities & WL_SEAT_CAPABILITY_POINTER) == 0)
  {
    g_clear_pointer (&popup->pointer, wl_pointer_destroy);
  }
  else if (popup->pointer == NULL)
  {
    popup->pointer = wl_seat_get_pointer (seat);
    wl_pointer_add_listener (popup->pointer, &pointer_listener, popup);
  }
}

static const struct wl_seat_listener seat_listener = {
  .capabilities = on_seat_capabilities,
};

static void
on_output_geometry (G_GNUC_UNUSED void             *data,
                    G_GNUC_UNUSED struct wl_output *output,
                    G_GNUC_UNUSED int32_t           x,
                    G_GNUC_UNUSED int32_t           y,
                    G_GNUC_UNUSED int32_t           physical_width,
                    G_GNUC_UNUSED int32_t           physical_height,
                    G_GNUC_UNUSED int32_t           subpixel,
                    G_GNUC_UNUSED const char       *make,
                    G_GNUC_UNUSED const char       *model,
                    G_GNUC_UNUSED int32_t           transform)
{
}

static void
on_output_mode (G_GNUC_UNUSED void             *data,
                G_GNUC_UNUSED struct wl_output *output,
                G_GNUC_UNUSED uint32_t          flags,
                G_GNUC_UNUSED int32_t           width,
                G_GNUC_UNUSED int32_t           height,
                G_GNUC_UNUSED int32_t           refresh)
{
}

static void
on_output_done (G_GNUC_UNUSED void             *data,
                G_GNUC_UNUSED struct wl_output *output)
{
}

static void
on_output_scale (void    *data,
                 G_GNUC_UNUSED struct wl_output *output,
                 int32_t  scale)
{
  ((Output *) data)->scale = MAX (scale, 1);
}

/* These are all events of version 2. */
static const struct wl_output_listener output_listener = {
  .geometry = on_output_geometry,
  .mode     = on_output_mode,
  .done     = on_output_done,
  .scale    = on_output_scale,
};

static void
output_free (Output *output)
{
  wl_output_destroy (output->output);
  g_free (output);
}

/* The service passes on everything that the compositor offers. */
void
nimfx_wayland_popup_add_global (NimfxWaylandPopup  *popup,
                                struct wl_registry *registry,
                                uint32_t            name,
                                const gchar        *interface,
                                uint32_t            version)
{
  if (g_str_equal (interface, wl_compositor_interface.name) && popup->compositor == NULL)
  {
    popup->compositor = wl_registry_bind (registry, name, &wl_compositor_interface,
                                          MIN (version, 3));
  }
  else if (g_str_equal (interface, wl_shm_interface.name) && popup->shm == NULL)
  {
    popup->shm = wl_registry_bind (registry, name, &wl_shm_interface, 1);
  }
  else if (g_str_equal (interface, zwp_input_panel_v1_interface.name) &&
           popup->input_panel == NULL)
  {
    popup->input_panel = wl_registry_bind (registry, name, &zwp_input_panel_v1_interface, 1);
  }
  else if (g_str_equal (interface, wl_seat_interface.name) && popup->seat == NULL)
  {
    popup->seat = wl_registry_bind (registry, name, &wl_seat_interface, 1);
    wl_seat_add_listener (popup->seat, &seat_listener, popup);
  }
  else if (g_str_equal (interface, wl_output_interface.name))
  {
    Output *output = g_new0 (Output, 1);

    output->name   = name;
    output->scale  = 1;
    output->output = wl_registry_bind (registry, name, &wl_output_interface, MIN (version, 2));
    wl_output_add_listener (output->output, &output_listener, output);
    g_ptr_array_add (popup->outputs, output);
  }
}

void
nimfx_wayland_popup_remove_global (NimfxWaylandPopup *popup,
                                   uint32_t           name)
{
  for (guint i = 0; i < popup->outputs->len; i++)
  {
    if (((Output *) g_ptr_array_index (popup->outputs, i))->name == name)
    {
      g_ptr_array_remove_index_fast (popup->outputs, i);
      break;
    }
  }
}

/* Without an input method, the popup is for input-method-v1. */
void
nimfx_wayland_popup_set_input_method (NimfxWaylandPopup          *popup,
                                      struct zwp_input_method_v2 *input_method)
{
  destroy_surface (popup);
  popup->input_method = input_method;
}

gboolean
nimfx_wayland_popup_is_supported (NimfxWaylandPopup *popup)
{
  return popup->compositor && popup->shm && (popup->input_method || popup->input_panel) &&
         !popup->is_ignored;
}

static void
nimfx_wayland_popup_init (NimfxWaylandPopup *popup)
{
  PangoFontDescription *font = pango_font_description_from_string (FONT);

  popup->outputs = g_ptr_array_new_with_free_func ((GDestroyNotify) output_free);
  popup->buffers = g_ptr_array_new_with_free_func ((GDestroyNotify) wl_buffer_destroy);
  popup->pango   = pango_font_map_create_context (pango_cairo_font_map_get_default ());
  pango_context_set_font_description (popup->pango, font);
  pango_font_description_free (font);
}

/* The connection to the compositor must still exist. */
static void
nimfx_wayland_popup_dispose (GObject *object)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  NimfxWaylandPopup *popup = NIMFX_WAYLAND_POPUP (object);

  g_clear_weak_pointer (&popup->ic);
  destroy_surface (popup);
  g_clear_pointer (&popup->buffers, g_ptr_array_unref);
  g_clear_pointer (&popup->pointer, wl_pointer_destroy);
  g_clear_pointer (&popup->pointer_image, wl_surface_destroy);
  g_clear_pointer (&popup->pointer_theme, wl_cursor_theme_destroy);
  g_clear_pointer (&popup->seat, wl_seat_destroy);
  g_clear_pointer (&popup->outputs, g_ptr_array_unref);
  g_clear_pointer (&popup->input_panel, zwp_input_panel_v1_destroy);
  g_clear_pointer (&popup->shm, wl_shm_destroy);
  g_clear_pointer (&popup->compositor, wl_compositor_destroy);
  g_clear_object (&popup->pango);

  G_OBJECT_CLASS (nimfx_wayland_popup_parent_class)->dispose (object);
}

static void
nimfx_wayland_popup_class_init (NimfxWaylandPopupClass *class)
{
  G_OBJECT_CLASS (class)->dispose = nimfx_wayland_popup_dispose;
}

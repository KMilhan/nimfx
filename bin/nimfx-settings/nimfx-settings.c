/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-settings.c
 * This file is part of Nimfx.
 *
 * Copyright (C) 2016-2019 Hodong Kim <cogniti@gmail.com>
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

#include <gtk/gtk.h>
#include <glib/gi18n.h>
#include <xkbcommon/xkbregistry.h>
#include "config.h"
#include "nimfx.h"
#include "nimfx-gnome-private.h"
#include "nimfx-shortcuts-private.h"
#include "nimfx-xkb-private.h"
#include "nimfx-login.h"
#include "nimfx-settings-helpers.h"
#include "nimfx-settings-status.h"
#include <glib.h>
#include <string.h>

/* Minimum width to prevent sidebar from collapsing on some GTK themes */
#define SIDEBAR_MIN_WIDTH  180

#define NIMFX_TYPE_SETTINGS             (nimfx_settings_get_type ())
#define NIMFX_SETTINGS(obj)             (G_TYPE_CHECK_INSTANCE_CAST ((obj), NIMFX_TYPE_SETTINGS, NimfxSettings))
#define NIMFX_SETTINGS_CLASS(klass)     (G_TYPE_CHECK_CLASS_CAST ((klass), NIMFX_TYPE_SETTINGS, NimfxSettingsClass))
#define NIMFX_IS_SETTINGS(obj)          (G_TYPE_CHECK_INSTANCE_TYPE ((obj), NIMFX_TYPE_SETTINGS))
#define NIMFX_IS_SETTINGS_CLASS(klass)  (G_TYPE_CHECK_CLASS_TYPE ((klass), NIMFX_TYPE_SETTINGS))
#define NIMFX_SETTINGS_GET_CLASS(obj)   (G_TYPE_INSTANCE_GET_CLASS ((obj), NIMFX_TYPE_SETTINGS, NimfxSettingsClass))

static inline void
nimfx_box_append_expand (GtkBox    *box,
                         GtkWidget *child,
                         gboolean   expand)
{
  if (expand)
  {
    if (gtk_orientable_get_orientation (GTK_ORIENTABLE (box)) == GTK_ORIENTATION_HORIZONTAL)
      gtk_widget_set_hexpand (child, TRUE);
    else
      gtk_widget_set_vexpand (child, TRUE);
  }
  gtk_box_append (box, child);
}

static void
nimfx_settings_launch_help (GtkWindow *window)
{
  const gchar *url = "https://github.com/KMilhan/nimfx#setup";

#if GTK_CHECK_VERSION (4, 10, 0)
  GtkUriLauncher *launcher = gtk_uri_launcher_new (url);
  gtk_uri_launcher_launch (launcher, window, NULL, NULL, NULL);
  g_object_unref (launcher);
#else
  gtk_show_uri (window, url, GDK_CURRENT_TIME);
#endif
}

typedef struct _NimfxXkb
{
  GSettings *settings;    /* It has the key "xkb-options". */
  gboolean   is_updating; /* The buttons follow the settings. */
  GSList    *buttons;     /* Their names are the options. */
  GSList    *expanders;
} NimfxXkb;

typedef struct _NimfxSettings      NimfxSettings;
typedef struct _NimfxSettingsClass NimfxSettingsClass;

struct _NimfxSettings
{
  GObject parent_instance;

  GApplication *app;
  gboolean      show_about_on_activate;
};

struct _NimfxSettingsClass
{
  GObjectClass parent_class;
};

GType nimfx_settings_get_type (void) G_GNUC_CONST;

typedef struct _NimfxSettingsPage
{
  GSettings *gsettings;
  GtkWidget *box;
  GPtrArray *page_keys;
} NimfxSettingsPage;

typedef struct _NimfxSettingsPageKey
{
  GSettings *gsettings;
  gchar     *key;
  GtkWidget *label;
  GtkWidget *listbox;
} NimfxSettingsPageKey;

static GtkWidget *nimfx_settings_window = NULL;
static GtkWidget *nimfx_about_window = NULL;

G_DEFINE_TYPE (NimfxSettings, nimfx_settings, G_TYPE_OBJECT);

static void
on_dropdown_selected (GtkDropDown              *dropdown,
                      G_GNUC_UNUSED GParamSpec *pspec,
                      NimfxSettingsPageKey     *page_key)
{
  GPtrArray        *ids      = g_object_get_data (G_OBJECT (dropdown), "item-ids");
  guint             position = gtk_drop_down_get_selected (dropdown);
  g_autofree gchar *id       = g_settings_get_string (page_key->gsettings, page_key->key);

  if (position < ids->len && !g_str_equal (g_ptr_array_index (ids, position), id))
    g_settings_set_string (page_key->gsettings, page_key->key, g_ptr_array_index (ids, position));
}

/* A value that is not in the list becomes a new item. The user sees what is stored. */
static void
select_id (GtkDropDown *dropdown,
           const gchar *id)
{
  GPtrArray *ids = g_object_get_data (G_OBJECT (dropdown), "item-ids");
  guint      position;

  if (!g_ptr_array_find_with_equal_func (ids, id, g_str_equal, &position))
  {
    position = ids->len;
    g_ptr_array_add (ids, g_strdup (id));
    gtk_string_list_append (GTK_STRING_LIST (gtk_drop_down_get_model (dropdown)), id);
  }

  gtk_drop_down_set_selected (dropdown, position);
}

/* Fills the list. ids has the value of each label, and this function takes it. */
static void
set_items (GtkDropDown   *dropdown,
           GtkStringList *labels,
           GPtrArray     *ids)
{
  NimfxSettingsPageKey *page_key = g_object_get_data (G_OBJECT (dropdown), "page-key");
  g_autofree gchar     *id       = g_settings_get_string (page_key->gsettings, page_key->key);

  /* GTK selects the first item of a new list, but the user did not. */
  g_signal_handlers_block_by_func (dropdown, on_dropdown_selected, page_key);
  g_object_set_data_full (G_OBJECT (dropdown), "item-ids", ids,
                          (GDestroyNotify) g_ptr_array_unref);
  gtk_drop_down_set_model (dropdown, G_LIST_MODEL (labels));
  select_id (dropdown, id);
  g_signal_handlers_unblock_by_func (dropdown, on_dropdown_selected, page_key);
}

static void
add_hotkey_row (GtkListBox  *listbox,
                const gchar *value)
{
  g_autofree gchar *text = nimfx_settings_get_key_label (value);
  GtkWidget        *row = gtk_list_box_row_new ();
  GtkWidget        *label = gtk_label_new (text);

  gtk_widget_set_halign (label, GTK_ALIGN_START);
  gtk_widget_set_margin_start (label, 6);
  gtk_widget_set_margin_end (label, 6);
  gtk_widget_set_margin_top (label, 4);
  gtk_widget_set_margin_bottom (label, 4);
  g_object_set_data_full (G_OBJECT (row), "hotkey-value", g_strdup (value), g_free);
  gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), label);
  gtk_list_box_append (listbox, row);
}

static void
nimfx_listbox_replace_strv (GtkListBox *listbox, gchar **vals)
{
  GtkWidget *child;

  while ((child = gtk_widget_get_first_child (GTK_WIDGET (listbox))) != NULL)
    gtk_list_box_remove (listbox, child);

  for (gint i = 0; vals != NULL && vals[i] != NULL; i++)
    add_hotkey_row (listbox, vals[i]);
}

/* A control does not write a value that is already stored. */
static void
on_gsettings_changed (GSettings *settings,
                      gchar     *key,
                      GtkWidget *widget)
{
  if (GTK_IS_SWITCH (widget))
  {
    gtk_switch_set_active (GTK_SWITCH (widget), g_settings_get_boolean (settings, key));
  }
  else if (GTK_IS_DROP_DOWN (widget))
  {
    g_autofree gchar *id = g_settings_get_string (settings, key);

    select_id (GTK_DROP_DOWN (widget), id);
  }
  else if (GTK_IS_LIST_BOX (widget))
  {
    g_auto(GStrv) values = g_settings_get_strv (settings, key);

    nimfx_listbox_replace_strv (GTK_LIST_BOX (widget), values);
  }
}

static void
on_notify_active (GtkSwitch                *widget,
                  G_GNUC_UNUSED GParamSpec *pspec,
                  NimfxSettingsPageKey     *page_key)
{
  gboolean active1 = gtk_switch_get_active (widget);
  gboolean active2 = g_settings_get_boolean (page_key->gsettings, page_key->key);

  if (active1 != active2)
    g_settings_set_boolean (page_key->gsettings, page_key->key, active1);
}

/* The name of the switch is the id of the engine. */
static void
on_notify_engine_active (GtkSwitch *widget)
{
  nimfx_settings_set_engine_active (gtk_widget_get_name (GTK_WIDGET (widget)),
                                    gtk_switch_get_active (widget));
}

/* Screen readers need this to name the control. */
static void
set_label_of (GtkWidget *control,
              GtkWidget *label)
{
  gtk_accessible_update_relation (GTK_ACCESSIBLE (control),
                                  GTK_ACCESSIBLE_RELATION_LABELLED_BY, label, NULL, -1);
}

static NimfxSettingsPageKey *
nimfx_settings_page_key_new (GSettings   *gsettings,
                             const gchar *key,
                             const gchar *summary,
                             const gchar *desc)
{
  NimfxSettingsPageKey *page_key;

  page_key            = g_new0 (NimfxSettingsPageKey, 1);
  page_key->gsettings = gsettings;
  page_key->key       = g_strdup (key);
  page_key->label     = gtk_label_new (summary);
  gtk_widget_set_halign (page_key->label, GTK_ALIGN_START);
  gtk_widget_set_tooltip_text (page_key->label, desc);

  return page_key;
}

static void
nimfx_settings_page_key_free (NimfxSettingsPageKey *page_key)
{
  g_free (page_key->key);
  g_free (page_key);
}

static GtkWidget *
nimfx_settings_page_key_build_boolean (NimfxSettingsPageKey *page_key,
                                       const gchar          *schema_id)
{
  GtkWidget *gswitch;
  GtkWidget *hbox;
  gchar     *detailed_signal;
  gboolean   is_active;

  gswitch = gtk_switch_new ();
  is_active = g_settings_get_boolean (page_key->gsettings, page_key->key);
  gtk_switch_set_active (GTK_SWITCH (gswitch), is_active);
  gtk_widget_set_halign (gswitch, GTK_ALIGN_END);
  detailed_signal = g_strdup_printf ("changed::%s", page_key->key);

  if (g_str_equal (page_key->key, "active-engine"))
  {
    gtk_widget_set_name (gswitch, schema_id + strlen (NIMFX_SETTINGS_ENGINE_SCHEMA_PREFIX));
    g_signal_connect (gswitch, "notify::active", G_CALLBACK (on_notify_engine_active), NULL);
  }
  else
  {
    g_signal_connect (gswitch, "notify::active", G_CALLBACK (on_notify_active), page_key);
  }
  g_signal_connect_object (page_key->gsettings, detailed_signal,
                           G_CALLBACK (on_gsettings_changed), gswitch, 0);

  g_free (detailed_signal);

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 15);
  gtk_widget_set_hexpand (page_key->label, TRUE);
  gtk_box_append (GTK_BOX (hbox), page_key->label);
  gtk_box_append (GTK_BOX (hbox), gswitch);
  set_label_of (gswitch, page_key->label);

  return hbox;
}

/* Only a language that is on can be the default. */
static void
update_engine_items (GtkDropDown *dropdown)
{
  GPtrArray                *engines = g_object_get_data (G_OBJECT (dropdown), "engines");
  GPtrArray                *ids     = g_ptr_array_new_with_free_func (g_free);
  g_autoptr(GtkStringList)  labels  = gtk_string_list_new (NULL);

  for (guint i = 0; i < engines->len; i++)
  {
    NimfxSettingsEngine *engine = g_ptr_array_index (engines, i);

    if (!nimfx_settings_engine_is_active (engine))
      continue;

    gtk_string_list_append (labels, engine->name);
    g_ptr_array_add (ids, g_strdup (engine->id));
  }

  set_items (dropdown, labels, ids);
}

static void
build_engine_items (GtkDropDown *dropdown)
{
  GPtrArray *engines = nimfx_settings_list_engines ();

  g_object_set_data_full (G_OBJECT (dropdown), "engines", engines,
                          (GDestroyNotify) g_ptr_array_unref);

  for (guint i = 0; i < engines->len; i++)
  {
    NimfxSettingsEngine *engine = g_ptr_array_index (engines, i);

    if (nimfx_settings_engine_has_switch (engine))
      g_signal_connect_object (engine->settings, "changed::active-engine",
                               G_CALLBACK (update_engine_items), dropdown, G_CONNECT_SWAPPED);
  }

  update_engine_items (dropdown);
}

/* The module of the engine knows the values, for example the keyboard layouts. */
static void
build_method_items (GtkDropDown *dropdown,
                    const gchar *schema_id,
                    const gchar *key)
{
  const gchar               *engine_id   = strrchr (schema_id, '.') + 1;
  GPtrArray                 *ids         = g_ptr_array_new_with_free_func (g_free);
  g_autoptr(GtkStringList)   labels      = gtk_string_list_new (NULL);
  g_autofree gchar          *file        = g_strdup_printf ("lib%s.%s", engine_id, G_MODULE_SUFFIX);
  g_autofree gchar          *path        = g_build_filename (NIMFX_MODULE_DIR, file, NULL);
  g_autofree gchar          *symbol_name = g_strdup_printf ("%s_%s", engine_id, key);
  GModule                   *module      = g_module_open (path, G_MODULE_BIND_LAZY |
                                                                G_MODULE_BIND_LOCAL);
  NimfxMethodInfo         **(*get_methods) (void);

  g_strdelimit (symbol_name, "-", '_');

  if (module != NULL && g_module_symbol (module, symbol_name, (gpointer *) &get_methods))
  {
    NimfxMethodInfo **infos = get_methods ();

    for (gint i = 0; infos != NULL && infos[i] != NULL; i++)
    {
      g_autofree gchar *label = infos[i]->group != NULL && *infos[i]->group != '\0' ?
        g_strdup_printf ("%s: %s", infos[i]->group, infos[i]->label) : g_strdup (infos[i]->label);

      gtk_string_list_append (labels, label);
      g_ptr_array_add (ids, g_strdup (infos[i]->method_id));
    }

    if (infos != NULL)
      nimfx_method_info_freev (infos);
  }
  else
  {
    g_warning (G_STRLOC ": %s", g_module_error ());
  }

  if (module != NULL)
    g_module_close (module);

  set_items (dropdown, labels, ids);
}

static GtkWidget *
nimfx_settings_page_key_build_string (NimfxSettingsPageKey *page_key,
                                      const gchar          *schema_id)
{
  GtkWidget        *dropdown        = gtk_drop_down_new (NULL, NULL);
  GtkWidget        *hbox            = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 15);
  g_autofree gchar *detailed_signal = g_strdup_printf ("changed::%s", page_key->key);

  g_object_set_data (G_OBJECT (dropdown), "page-key", page_key);
  g_signal_connect (dropdown, "notify::selected", G_CALLBACK (on_dropdown_selected), page_key);

  if (g_str_equal (page_key->key, "default-engine"))
    build_engine_items (GTK_DROP_DOWN (dropdown));
  else
    build_method_items (GTK_DROP_DOWN (dropdown), schema_id, page_key->key);

  g_signal_connect_object (page_key->gsettings, detailed_signal,
                           G_CALLBACK (on_gsettings_changed), dropdown, 0);

  gtk_widget_set_hexpand (page_key->label, TRUE);
  gtk_box_append (GTK_BOX (hbox), page_key->label);
  gtk_box_append (GTK_BOX (hbox), dropdown);
  set_label_of (dropdown, page_key->label);

  return hbox;
}

typedef struct
{
  NimfxSettingsPageKey *page_key;
  GtkWidget            *window;
  GtkWidget            *entry;
  GtkWidget            *ok_button;
} AddHotkeyDialogData;

static void
nimfx_settings_apply_key_event (AddHotkeyDialogData *data,
                                guint                keyval,
                                guint                state)
{
  state &= ~(NIMFX_LOCK_MASK | NIMFX_MOD2_MASK);

  NimfxKey          key   = { state & NIMFX_MODIFIER_MASK, keyval };
  gchar            *value = nimfx_key_to_string (&key);
  g_autofree gchar *text  = NULL;

  if (value != NULL)
    text = nimfx_settings_get_key_label (value);
  else
    text = g_strdup_printf (_("Please report a bug. (keyval: %d)"), keyval);

  gtk_editable_set_text (GTK_EDITABLE (data->entry), text);
  gtk_editable_set_position (GTK_EDITABLE (data->entry), -1);
  gtk_widget_set_sensitive (data->ok_button, value != NULL);
  g_object_set_data_full (G_OBJECT (data->entry), "hotkey-value", value, g_free);
}

static gboolean
on_key_pressed_gtk4 (G_GNUC_UNUSED GtkEventControllerKey *controller,
                     guint                                keyval,
                     G_GNUC_UNUSED guint                  keycode,
                     GdkModifierType                      state,
                     gpointer                             user_data)
{
  nimfx_settings_apply_key_event ((AddHotkeyDialogData *) user_data, keyval, state);

  return TRUE;
}

static void
nimfx_settings_page_key_update_gsettings_strv (NimfxSettingsPageKey *page_key,
                                               GtkListBox           *listbox)
{
  GPtrArray *vals = g_ptr_array_new_with_free_func (g_free);

  for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (listbox));
       child != NULL;
       child = gtk_widget_get_next_sibling (child))
  {
    const gchar *val = g_object_get_data (G_OBJECT (child), "hotkey-value");
    if (val != NULL && *val != '\0')
      g_ptr_array_add (vals, g_strdup (val));
  }

  g_ptr_array_add (vals, NULL);
  g_settings_set_strv (page_key->gsettings, page_key->key,
                       (const gchar *const *) vals->pdata);
  g_ptr_array_unref (vals);
}

static gboolean
has_hotkey (GtkWidget   *listbox,
            const gchar *value)
{
  for (GtkWidget *row = gtk_widget_get_first_child (listbox); row != NULL;
       row = gtk_widget_get_next_sibling (row))
  {
    if (g_strcmp0 (g_object_get_data (G_OBJECT (row), "hotkey-value"), value) == 0)
      return TRUE;
  }

  return FALSE;
}

static void
on_add_hotkey_ok (G_GNUC_UNUSED GtkButton *button, gpointer user_data)
{
  AddHotkeyDialogData *data = (AddHotkeyDialogData *) user_data;
  const gchar         *value = g_object_get_data (G_OBJECT (data->entry), "hotkey-value");

  if (value != NULL && !has_hotkey (data->page_key->listbox, value))
  {
    add_hotkey_row (GTK_LIST_BOX (data->page_key->listbox), value);
    nimfx_settings_page_key_update_gsettings_strv (data->page_key,
                                                   GTK_LIST_BOX (data->page_key->listbox));
  }

  gtk_window_destroy (GTK_WINDOW (data->window));
}

static void
on_window_close_clicked (G_GNUC_UNUSED GtkButton *button, gpointer user_data)
{
  gtk_window_destroy (GTK_WINDOW (user_data));
}

static void
on_button_clicked_add (GtkButton            *button,
                       NimfxSettingsPageKey *page_key)
{
  GtkWidget           *dialog;
  GtkWidget           *header;
  GtkWidget           *cancel_btn;
  GtkWidget           *ok_btn;
  GtkWidget           *box;
  GtkWidget           *entry;
  GtkWidget           *parent_widget;
  GtkWindow           *parent = NULL;
  AddHotkeyDialogData *data;

  parent_widget = GTK_WIDGET (gtk_widget_get_root (GTK_WIDGET (button)));
  if (parent_widget != NULL && GTK_IS_WINDOW (parent_widget))
    parent = GTK_WINDOW (parent_widget);
  else if (nimfx_settings_window != NULL && GTK_IS_WINDOW (nimfx_settings_window))
    parent = GTK_WINDOW (nimfx_settings_window);

  dialog = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (dialog), _("Press key combination"));
  if (parent != NULL)
    gtk_window_set_transient_for (GTK_WINDOW (dialog), parent);
  gtk_window_set_modal (GTK_WINDOW (dialog), TRUE);
  gtk_window_set_destroy_with_parent (GTK_WINDOW (dialog), TRUE);
  gtk_window_set_resizable (GTK_WINDOW (dialog), FALSE);
  gtk_widget_set_size_request (dialog, 400, -1);

  header = gtk_header_bar_new ();
  gtk_header_bar_set_show_title_buttons (GTK_HEADER_BAR (header), FALSE);
  cancel_btn = gtk_button_new_with_mnemonic (_("_Cancel"));
  ok_btn = gtk_button_new_with_mnemonic (_("_OK"));
  gtk_widget_set_sensitive (ok_btn, FALSE);
  gtk_header_bar_pack_start (GTK_HEADER_BAR (header), cancel_btn);
  gtk_header_bar_pack_end (GTK_HEADER_BAR (header), ok_btn);
  gtk_window_set_titlebar (GTK_WINDOW (dialog), header);

  box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_set_margin_start (box, 12);
  gtk_widget_set_margin_end (box, 12);
  gtk_widget_set_margin_top (box, 12);
  gtk_widget_set_margin_bottom (box, 12);

  /* An input method would take some of the keys. */
  entry = g_object_new (GTK_TYPE_ENTRY, "im-module", "gtk-im-context-simple", NULL);
  gtk_entry_set_placeholder_text (GTK_ENTRY (entry),
                                  _("Click here and then press key combination"));
  gtk_box_append (GTK_BOX (box), entry);
  gtk_window_set_child (GTK_WINDOW (dialog), box);

  data = g_new0 (AddHotkeyDialogData, 1);
  data->page_key = page_key;
  data->window = dialog;
  data->entry = entry;
  data->ok_button = ok_btn;
  g_object_set_data_full (G_OBJECT (dialog), "add-hotkey-data", data, g_free);

  GtkEventController *key_controller = gtk_event_controller_key_new ();
  /* Capture before GtkEntry's internal GtkText consumes Space/Tab/Return/shortcuts. */
  gtk_event_controller_set_propagation_phase (key_controller, GTK_PHASE_CAPTURE);
  g_signal_connect (key_controller, "key-pressed",
                    G_CALLBACK (on_key_pressed_gtk4), data);
  gtk_widget_add_controller (entry, key_controller);

  g_signal_connect (cancel_btn, "clicked",
                    G_CALLBACK (on_window_close_clicked), dialog);
  g_signal_connect (ok_btn, "clicked",
                    G_CALLBACK (on_add_hotkey_ok), data);

  gtk_window_present (GTK_WINDOW (dialog));
}

static void
on_button_clicked_remove (G_GNUC_UNUSED GtkButton *button,
                          NimfxSettingsPageKey    *page_key)
{
  GtkListBox    *listbox = GTK_LIST_BOX (page_key->listbox);
  GtkListBoxRow *row = gtk_list_box_get_selected_row (listbox);

  if (row != NULL)
  {
    gtk_list_box_remove (listbox, GTK_WIDGET (row));
    nimfx_settings_page_key_update_gsettings_strv (page_key, listbox);
  }
}

static GtkWidget *
nimfx_settings_page_key_build_string_array (NimfxSettingsPageKey *page_key)
{
  GtkWidget  *listbox;
  GtkWidget  *hbox;
  GtkWidget  *vbox;
  GtkWidget  *button1;
  GtkWidget  *button2;
  gchar     **strv;
  gchar      *detailed_signal;

  /* GTK uses the tooltip of a button without a label as its name. */
  button1 = gtk_button_new_from_icon_name ("list-add");
  gtk_widget_set_tooltip_text (button1, _("Add"));
  button2 = gtk_button_new_from_icon_name ("list-remove");
  gtk_widget_set_tooltip_text (button2, _("Remove"));

  hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_set_margin_end (page_key->label, 15);
  gtk_widget_set_hexpand (page_key->label, TRUE);
  gtk_box_append (GTK_BOX (hbox), page_key->label);
  gtk_box_append (GTK_BOX (hbox), button1);
  gtk_box_append (GTK_BOX (hbox), button2);

  listbox = gtk_list_box_new ();
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (listbox), GTK_SELECTION_SINGLE);
  set_label_of (listbox, page_key->label);
  strv = g_settings_get_strv (page_key->gsettings, page_key->key);
  nimfx_listbox_replace_strv (GTK_LIST_BOX (listbox), strv);
  g_strfreev (strv);

  /* An empty list must still be visible. */
  gtk_widget_set_size_request (listbox, -1, 32);

  vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_box_append (GTK_BOX (vbox), hbox);
  gtk_box_append (GTK_BOX (vbox), listbox);

  page_key->listbox = listbox;
  detailed_signal = g_strdup_printf ("changed::%s", page_key->key);

  g_signal_connect (button1, "clicked", G_CALLBACK (on_button_clicked_add), page_key);
  g_signal_connect (button2, "clicked", G_CALLBACK (on_button_clicked_remove), page_key);
  g_signal_connect_object (page_key->gsettings, detailed_signal,
                           G_CALLBACK (on_gsettings_changed), page_key->listbox, 0);
  g_free (detailed_signal);

  return vbox;
}

static void
on_setup_environment (GSettings              *settings,
                      gchar                  *key,
                      G_GNUC_UNUSED gpointer  user_data)
{
  g_debug (G_STRLOC ": %s", G_STRFUNC);

  gboolean is_wanted = g_settings_get_boolean (settings, key);

  if (is_wanted == nimfx_login_is_selected (""))
    return;

  if (!is_wanted)
    nimfx_login_deselect ("");
  else if (!nimfx_login_select (""))
    g_settings_set_boolean (settings, key, FALSE);
}

/* The page "Status" and nimfx-doctor can change this too. */
static void
sync_setup_environment (GSettings *settings)
{
  g_settings_set_boolean (settings, "setup-environment-variables", nimfx_login_is_selected (""));
}

static void
nimfx_settings_page_free (NimfxSettingsPage *page)
{
  g_object_unref (page->gsettings);
  g_ptr_array_free (page->page_keys, TRUE);
  g_free (page);
}

static NimfxSettingsPage *
nimfx_settings_page_new (const gchar *schema_id)
{
  NimfxSettingsPage *page;
  g_autoptr(GSettingsSchema) schema = NULL;
  GList            *key_list = NULL;
  gchar           **keys;

  GSettings *gsettings = nimfx_settings_open (schema_id);

  if (gsettings == NULL)
  {
    g_warning ("Schema '%s' is not installed, cannot create settings page", schema_id);
    return NULL;
  }

  g_object_get (gsettings, "settings-schema", &schema, NULL);
  page = g_new0 (NimfxSettingsPage, 1);
  page->gsettings = gsettings;
  page->box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 15);
  page->page_keys = g_ptr_array_new_with_free_func ((GDestroyNotify) nimfx_settings_page_key_free);
  g_object_set_data_full (G_OBJECT (page->box), "free", page,
                          (GDestroyNotify) nimfx_settings_page_free);

  gtk_widget_set_margin_start  (page->box, 15);
  gtk_widget_set_margin_end    (page->box, 15);
  gtk_widget_set_margin_top    (page->box, 15);
  gtk_widget_set_margin_bottom (page->box, 15);

  keys = g_settings_schema_list_keys (schema);

  for (gint i = 0; keys[i] != NULL; i++)
    key_list = g_list_prepend (key_list, keys[i]);

  key_list = g_list_sort (key_list, (GCompareFunc) g_strcmp0);

  for (GList *l = key_list; l != NULL; l = l->next)
  {
    GSettingsSchemaKey   *schema_key;
    NimfxSettingsPageKey *page_key;
    const GVariantType   *type;
    const gchar          *key = l->data;
    const gchar          *summary;
    const gchar          *desc;

    if (g_str_has_prefix (key, "hidden-"))
      continue;

    schema_key = g_settings_schema_get_key (schema, key);
    type    = g_settings_schema_key_get_value_type (schema_key);
    summary = g_settings_schema_key_get_summary (schema_key);
    desc    = g_settings_schema_key_get_description (schema_key);

    page_key = nimfx_settings_page_key_new (page->gsettings, key, summary, desc);
    g_ptr_array_add (page->page_keys, page_key);

    if (g_variant_type_equal (type, G_VARIANT_TYPE_BOOLEAN))
    {
      GtkWidget *item = nimfx_settings_page_key_build_boolean (page_key, schema_id);
      nimfx_box_append_expand (GTK_BOX (page->box), item, FALSE);
    }
    else if (g_variant_type_equal (type, G_VARIANT_TYPE_STRING))
    {
      GtkWidget *item = nimfx_settings_page_key_build_string (page_key, schema_id);
      nimfx_box_append_expand (GTK_BOX (page->box), item, FALSE);
    }
    else if (g_variant_type_equal (type, G_VARIANT_TYPE_STRING_ARRAY))
    {
      GtkWidget *item = nimfx_settings_page_key_build_string_array (page_key);
      nimfx_box_append_expand (GTK_BOX (page->box), item, FALSE);
    }
    else
    {
      gchar *type_str = g_variant_type_dup_string (type);
      g_error (G_STRLOC ": %s: not supported variant type: \"%s\"",
               G_STRFUNC, type_str);
      g_free (type_str);
    }

    g_settings_schema_key_unref (schema_key);
  }

  if (!g_strcmp0 (schema_id, "org.nimfx"))
  {
    g_signal_connect (page->gsettings, "changed::setup-environment-variables",
                      G_CALLBACK (on_setup_environment), NULL);
    g_signal_connect_object (page->box, "map", G_CALLBACK (sync_setup_environment),
                             page->gsettings, G_CONNECT_SWAPPED);
  }

  g_strfreev (keys);
  g_list_free (key_list);

  return page;
}

static void
on_destroy (GtkWidget *widget, GApplication *app)
{
  if (nimfx_settings_window == widget)
  {
    g_object_remove_weak_pointer (G_OBJECT (widget),
                                  (gpointer *) &nimfx_settings_window);
    nimfx_settings_window = NULL;
  }

  if (nimfx_about_window == widget)
  {
    g_object_remove_weak_pointer (G_OBJECT (widget),
                                  (gpointer *) &nimfx_about_window);
    nimfx_about_window = NULL;
  }

  g_application_release (app);
}

static gboolean
is_gnome (void)
{
  return gnome_xkb_is_available () && gnome_is_running ();
}

/* In a group that allows only one option, GTK also switches the old button off. The button
 * that is on then sets the options. */
static gboolean
xkb_button_is_radio (GtkWidget *button)
{
  return GPOINTER_TO_INT (g_object_get_data (G_OBJECT (button), "is-radio"));
}

/* Sets the options of the group. Other options can come from another program, and they
 * can be unknown here. */
static void
on_xkb_button_toggled (GtkWidget *button,
                       NimfxXkb  *xkb)
{
  if (xkb->is_updating ||
      (xkb_button_is_radio (button) && !gtk_check_button_get_active (GTK_CHECK_BUTTON (button))))
    return;

  g_auto(GStrv) options = g_settings_get_strv (xkb->settings, "xkb-options");

  for (GtkWidget *child = gtk_widget_get_first_child (gtk_widget_get_parent (button));
       child != NULL; child = gtk_widget_get_next_sibling (child))
  {
    g_auto(GStrv) old_options = options;

    options = nimfx_settings_strv_set ((const gchar *const *) old_options,
                                       gtk_widget_get_name (child),
                                       gtk_check_button_get_active (GTK_CHECK_BUTTON (child)));
  }

  /* GNOME applies its settings by itself. */
  if (!is_gnome ())
    nimfx_xkb_activate_options_x11 ((const gchar *const *) options);

  g_settings_set_strv (xkb->settings, "xkb-options", (const gchar *const *) options);
}

static void
update_xkb_buttons (NimfxXkb *xkb)
{
  g_auto(GStrv) options = g_settings_get_strv (xkb->settings, "xkb-options");

  xkb->is_updating = TRUE;

  /* The button for no option is the first one of its group. The others switch it off. */
  for (GSList *l = xkb->buttons; l != NULL; l = l->next)
  {
    const gchar *option = gtk_widget_get_name (l->data);

    gtk_check_button_set_active (l->data, *option == '\0' ||
                                 g_strv_contains ((const gchar *const *) options, option));
  }

  xkb->is_updating = FALSE;
}

/* option is "" for the button that sets no option. */
static GtkWidget *
add_xkb_button (NimfxXkb    *xkb,
                GtkWidget   *box,
                const gchar *label,
                const gchar *option)
{
  GtkWidget *button = gtk_check_button_new_with_label (label);

  gtk_widget_set_name (button, option);
  g_signal_connect (button, "toggled", G_CALLBACK (on_xkb_button_toggled), xkb);
  gtk_box_append (GTK_BOX (box), button);
  xkb->buttons = g_slist_append (xkb->buttons, button);

  return button;
}

static void
on_xkb_expander_notify_expanded (GtkExpander              *expander,
                                 G_GNUC_UNUSED GParamSpec *pspec,
                                 gpointer                  user_data)
{
  NimfxXkb *xkb = (NimfxXkb *) user_data;

  if (!gtk_expander_get_expanded (expander))
    return;

  for (GSList *l = xkb->expanders; l != NULL; l = l->next)
  {
    if (l->data != expander)
      gtk_expander_set_expanded (GTK_EXPANDER (l->data), FALSE);
  }
}

static void
nimfx_xkb_free (NimfxXkb *xkb)
{
  g_signal_handlers_disconnect_by_data (xkb->settings, xkb);
  g_object_unref (xkb->settings);
  g_slist_free (xkb->buttons);
  g_slist_free (xkb->expanders);
  g_free (xkb);
}

static GtkWidget *
nimfx_settings_build_xkb_options_ui (void)
{
  struct rxkb_context *ctx;
  GSettings           *settings = NULL;
  GtkWidget           *options_box;
  NimfxXkb            *xkb;

  if (is_gnome ())
    settings = g_settings_new ("org.gnome.desktop.input-sources");
  else if (g_strcmp0 (g_getenv ("XDG_SESSION_TYPE"), "x11") == 0)
    settings = nimfx_settings_open ("org.nimfx.settings");

  if (settings == NULL)
    return NULL;

  ctx = rxkb_context_new (RXKB_CONTEXT_LOAD_EXOTIC_RULES);
  if (ctx == NULL || !rxkb_context_parse_default_ruleset (ctx))
  {
    g_clear_pointer (&ctx, rxkb_context_unref);
    g_object_unref (settings);
    return NULL;
  }

  xkb = g_new0 (NimfxXkb, 1);
  xkb->settings = settings;

  options_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  g_object_set_data_full (G_OBJECT (options_box), "xkb", xkb, (GDestroyNotify) nimfx_xkb_free);
  gtk_widget_set_margin_start  (options_box, 15);
  gtk_widget_set_margin_end    (options_box, 15);
  gtk_widget_set_margin_top    (options_box, 15);
  gtk_widget_set_margin_bottom (options_box, 15);

  for (struct rxkb_option_group *group = rxkb_option_group_first (ctx);
       group != NULL;
       group = rxkb_option_group_next (group))
  {
    GtkCheckButton *radio_group = NULL;
    GtkWidget      *expander;
    GtkWidget      *box;

    if (rxkb_option_first (group) == NULL)
      continue;

    expander = gtk_expander_new (nimfx_settings_xkb_label (rxkb_option_group_get_description (group),
                                                           rxkb_option_group_get_name (group)));
    box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_start (box, 15);
    gtk_expander_set_child (GTK_EXPANDER (expander), box);
    gtk_box_append (GTK_BOX (options_box), expander);

    xkb->expanders = g_slist_append (xkb->expanders, expander);
    g_signal_connect (expander, "notify::expanded",
                      G_CALLBACK (on_xkb_expander_notify_expanded), xkb);

    if (!rxkb_option_group_allows_multiple (group))
    {
      radio_group = GTK_CHECK_BUTTON (add_xkb_button (xkb, box, _("Default"), ""));
      g_object_set_data (G_OBJECT (radio_group), "is-radio", GINT_TO_POINTER (TRUE));
    }

    for (struct rxkb_option *option = rxkb_option_first (group);
         option != NULL;
         option = rxkb_option_next (option))
    {
      const gchar *name = rxkb_option_get_name (option);
      GtkWidget   *button;

      if (name == NULL)
        continue;

      button = add_xkb_button (xkb, box,
                               nimfx_settings_xkb_label (rxkb_option_get_description (option), name),
                               name);

      if (radio_group != NULL)
      {
        g_object_set_data (G_OBJECT (button), "is-radio", GINT_TO_POINTER (TRUE));
        gtk_check_button_set_group (GTK_CHECK_BUTTON (button), radio_group);
      }
    }
  }

  rxkb_context_unref (ctx);
  update_xkb_buttons (xkb);
  g_signal_connect_swapped (settings, "changed::xkb-options",
                            G_CALLBACK (update_xkb_buttons), xkb);

  return options_box;
}

static GtkWidget *
build_group_title (const gchar *title)
{
  GtkWidget *label = gtk_label_new (NULL);
  gchar     *markup = nimfx_settings_format_group_title_markup (title);

  gtk_label_set_markup (GTK_LABEL (label), markup);
  gtk_widget_set_halign (label, GTK_ALIGN_START);
  gtk_widget_set_margin_top (label, 10);
  gtk_widget_set_margin_bottom (label, 6);
  g_free (markup);
  return label;
}

/* The window must fit on a small screen. */
static GtkWidget *
make_scrollable (GtkWidget *page)
{
  GtkWidget *scrolled = gtk_scrolled_window_new ();

  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), page);

  return scrolled;
}

static GtkWidget *build_language_shortcuts (void);

static GtkWidget *
nimfx_settings_build_keyboard_page (void)
{
  GtkWidget *page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 15);
  GtkWidget *section;

  gtk_widget_set_margin_start  (page, 15);
  gtk_widget_set_margin_end    (page, 15);
  gtk_widget_set_margin_top    (page, 15);
  gtk_widget_set_margin_bottom (page, 15);

  gtk_box_append (GTK_BOX (page), build_group_title (_("Language shortcuts")));
  gtk_box_append (GTK_BOX (page), build_language_shortcuts ());

  section = build_group_title (_("General Settings"));
  nimfx_box_append_expand (GTK_BOX (page), section, FALSE);
  {
    NimfxSettingsPage *general = nimfx_settings_page_new ("org.nimfx");
    if (general && general->box)
      nimfx_box_append_expand (GTK_BOX (page), general->box, FALSE);
  }

  section = build_group_title (_("Default Engine"));
  nimfx_box_append_expand (GTK_BOX (page), section, FALSE);
  {
    NimfxSettingsPage *engines_root = nimfx_settings_page_new ("org.nimfx.engines");
    if (engines_root && engines_root->box)
      nimfx_box_append_expand (GTK_BOX (page), engines_root->box, FALSE);
  }

  {
    GtkWidget *xkb = nimfx_settings_build_xkb_options_ui ();
    if (xkb != NULL)
    {
      section = build_group_title (_("XKB Options"));
      nimfx_box_append_expand (GTK_BOX (page), section, FALSE);
      nimfx_box_append_expand (GTK_BOX (page), xkb, FALSE);
    }
  }

  return make_scrollable (page);
}

static void
on_engine_settings_clicked (GtkButton *button, const gchar *schema_id)
{
  NimfxSettingsPage *page;
  GtkWidget         *dialog;
  GtkWidget         *header;
  GtkWidget         *close_btn;
  GtkRoot           *parent = gtk_widget_get_root (GTK_WIDGET (button));

  g_return_if_fail (GTK_IS_WINDOW (parent));

  page = nimfx_settings_page_new (schema_id);
  if (!page || !page->box)
  {
    if (page)
      nimfx_settings_page_free (page);
    g_warning ("Cannot open settings dialog for schema '%s'", schema_id);
    return;
  }

  dialog = gtk_window_new ();
  gtk_window_set_title (GTK_WINDOW (dialog), _("Engine Settings"));
  gtk_window_set_transient_for (GTK_WINDOW (dialog), GTK_WINDOW (parent));
  gtk_window_set_modal (GTK_WINDOW (dialog), TRUE);
  gtk_window_set_destroy_with_parent (GTK_WINDOW (dialog), TRUE);
  gtk_widget_set_size_request (dialog, 560, 420);

  header = gtk_header_bar_new ();
  gtk_header_bar_set_show_title_buttons (GTK_HEADER_BAR (header), FALSE);
  close_btn = gtk_button_new_with_mnemonic (_("_Close"));
  gtk_header_bar_pack_end (GTK_HEADER_BAR (header), close_btn);
  gtk_window_set_titlebar (GTK_WINDOW (dialog), header);

  GtkWidget *scrolled = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled),
                                  GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), page->box);
  gtk_window_set_child (GTK_WINDOW (dialog), scrolled);

  g_signal_connect (close_btn, "clicked",
                    G_CALLBACK (on_window_close_clicked), dialog);

  gtk_window_present (GTK_WINDOW (dialog));
}

static GtkWidget *
engine_settings_button (NimfxSettingsEngine *engine)
{
  GtkWidget *button    = gtk_button_new_with_label (_("Settings..."));
  gchar     *schema_id = g_strconcat (NIMFX_SETTINGS_ENGINE_SCHEMA_PREFIX, engine->id, NULL);

  gtk_widget_set_valign (button, GTK_ALIGN_CENTER);
  gtk_accessible_update_property (GTK_ACCESSIBLE (button), GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,
                                  engine->name, -1);
  g_signal_connect_data (button, "clicked", G_CALLBACK (on_engine_settings_clicked),
                         schema_id, (GClosureNotify) (GCallback) g_free, 0);
  return button;
}

static GtkWidget *
shortcut_label (const gchar *text)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_label_set_wrap (GTK_LABEL (label), TRUE);
  gtk_label_set_wrap_mode (GTK_LABEL (label), PANGO_WRAP_WORD_CHAR);
  return label;
}

static gchar *
shortcut_list (NimfxSettingsEngine *engine,
               const gchar         *key,
               NimfxKey           **last_two,
               NimfxKey           **next,
               GPtrArray           *overlaps)
{
  if (!nimfx_settings_engine_has_key (engine, key))
    return g_strdup ("−");

  g_auto(GStrv) values = g_settings_get_strv (engine->settings, key);
  NimfxKey    **keys   = nimfx_key_newv ((const gchar **) values);

  for (guint i = 0; keys[i]; i++)
  {
    NimfxEvent event = { .key = { NIMFX_EVENT_KEY_PRESS, keys[i]->state, keys[i]->keyval, 0 } };
    gchar *label = nimfx_settings_key_label (keys[i], values[i]);

    g_free (values[i]);
    values[i] = label;
    if (nimfx_shortcut_action (&event, FALSE, last_two, next) != NIMFX_SHORTCUT_NONE)
    {
      NimfxShortcut action = nimfx_shortcut_action (&event, TRUE, last_two, next);
      g_autofree gchar *note = g_strdup_printf ("%s → %s", label,
        action == NIMFX_SHORTCUT_LAST_TWO ? _("Last two languages") : _("Language shortcut"));

      if (!g_ptr_array_find_with_equal_func (overlaps, note, g_str_equal, NULL))
        g_ptr_array_add (overlaps, g_steal_pointer (&note));
    }
  }
  nimfx_key_freev (keys);
  return values[0] ? g_strjoinv (", ", values) : g_strdup (_("None"));
}

static void
update_language_shortcuts (GtkGrid *grid)
{
  GPtrArray *engines = g_object_get_data (G_OBJECT (grid), "engines");
  GSettings *general = g_object_get_data (G_OBJECT (grid), "general");
  g_auto(GStrv) hotkeys = g_settings_get_strv (general, "hotkeys");
  g_auto(GStrv) next_keys = g_settings_get_strv (general, "hotkeys-next");
  NimfxKey **last_two = nimfx_key_newv ((const gchar **) hotkeys);
  NimfxKey **next = nimfx_key_newv ((const gchar **) next_keys);
  g_autoptr(GPtrArray) overlaps = g_ptr_array_new_with_free_func (g_free);

  for (guint i = 0; i < engines->len; i++)
  {
    NimfxSettingsEngine *engine = g_ptr_array_index (engines, i);
    gboolean active = nimfx_settings_engine_is_active (engine);

    for (gint column = 0; column < 4; column++)
      gtk_widget_set_visible (gtk_grid_get_child_at (grid, column, i + 1), active);

    if (!active)
      continue;

    const gchar *keys[] = { "shortcuts-to-lang", "shortcuts-to-sys" };
    for (guint j = 0; j < G_N_ELEMENTS (keys); j++)
    {
      GtkWidget *label = gtk_grid_get_child_at (grid, j + 1, i + 1);
      g_autofree gchar *text = shortcut_list (engine, keys[j], last_two, next, overlaps);
      gtk_label_set_text (GTK_LABEL (label), text);
    }
  }

  nimfx_key_freev (last_two);
  nimfx_key_freev (next);

  GtkWidget *note = gtk_grid_get_child_at (grid, 0, engines->len + 1);
  gtk_widget_set_visible (note, overlaps->len > 0);
  g_ptr_array_add (overlaps, NULL);
  g_autofree gchar *text = g_strjoinv ("     ", (gchar **) overlaps->pdata);
  gtk_label_set_text (GTK_LABEL (note), text);
}

static GtkWidget *
build_language_shortcuts (void)
{
  GtkGrid   *grid = GTK_GRID (gtk_grid_new ());
  GPtrArray *engines = nimfx_settings_list_engines ();
  GSettings *general = g_settings_new ("org.nimfx");
  const gchar *headers[] = { _("Language"), _("Switch to language"), _("Return to system keyboard") };

  g_object_set_data_full (G_OBJECT (grid), "engines", engines, (GDestroyNotify) g_ptr_array_unref);
  g_object_set_data_full (G_OBJECT (grid), "general", general, g_object_unref);
  gtk_grid_set_column_spacing (grid, 16);
  gtk_grid_set_row_spacing (grid, 8);
  for (guint i = 0; i < G_N_ELEMENTS (headers); i++)
  {
    GtkWidget *header = shortcut_label (headers[i]);
    gtk_widget_add_css_class (header, "dim-label");
    gtk_widget_set_hexpand (header, i > 0);
    gtk_grid_attach (grid, header, i, 0, 1, 1);
  }

  for (guint i = 0; i < engines->len; i++)
  {
    NimfxSettingsEngine *engine = g_ptr_array_index (engines, i);

    gtk_grid_attach (grid, shortcut_label (engine->name), 0, i + 1, 1, 1);
    gtk_grid_attach (grid, shortcut_label (NULL), 1, i + 1, 1, 1);
    gtk_grid_attach (grid, shortcut_label (NULL), 2, i + 1, 1, 1);
    gtk_grid_attach (grid, engine_settings_button (engine), 3, i + 1, 1, 1);
    g_signal_connect_object (engine->settings, "changed::active-engine",
                             G_CALLBACK (update_language_shortcuts), grid, G_CONNECT_SWAPPED);
    g_signal_connect_object (engine->settings, "changed::shortcuts-to-lang",
                             G_CALLBACK (update_language_shortcuts), grid, G_CONNECT_SWAPPED);
    g_signal_connect_object (engine->settings, "changed::shortcuts-to-sys",
                             G_CALLBACK (update_language_shortcuts), grid, G_CONNECT_SWAPPED);
  }
  gtk_grid_attach (grid, shortcut_label (NULL), 0, engines->len + 1, 4, 1);
  g_signal_connect_object (general, "changed::hotkeys",
                           G_CALLBACK (update_language_shortcuts), grid, G_CONNECT_SWAPPED);
  g_signal_connect_object (general, "changed::hotkeys-next",
                           G_CALLBACK (update_language_shortcuts), grid, G_CONNECT_SWAPPED);
  update_language_shortcuts (grid);
  return GTK_WIDGET (grid);
}

static GtkWidget *
nimfx_settings_build_engines_page (void)
{
  GtkWidget *outer = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);

  gtk_widget_set_margin_start  (outer, 15);
  gtk_widget_set_margin_end    (outer, 15);
  gtk_widget_set_margin_top    (outer, 15);
  gtk_widget_set_margin_bottom (outer, 15);

  GtkWidget *title = build_group_title (_("Language Engines"));
  nimfx_box_append_expand (GTK_BOX (outer), title, FALSE);

  GtkWidget *scrolled = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled),
                                  GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
  GtkWidget *list = gtk_list_box_new ();
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), list);
  nimfx_box_append_expand (GTK_BOX (outer), scrolled, TRUE);

  g_autoptr(GPtrArray) engines = nimfx_settings_list_engines ();

  for (guint i = 0; i < engines->len; i++)
  {
    NimfxSettingsEngine *engine    = g_ptr_array_index (engines, i);

    GtkWidget *row = gtk_list_box_row_new ();
    GtkWidget *hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *label = gtk_label_new (engine->name);
    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_widget_set_hexpand (label, TRUE);
    gtk_box_append (GTK_BOX (hbox), label);

    if (nimfx_settings_engine_has_switch (engine))
    {
      GtkWidget *active_sw = gtk_switch_new ();

      gtk_widget_set_name (active_sw, engine->id);
      gtk_switch_set_active (GTK_SWITCH (active_sw),
                             g_settings_get_boolean (engine->settings, "active-engine"));
      g_signal_connect (active_sw, "notify::active", G_CALLBACK (on_notify_engine_active), NULL);
      g_object_set_data_full (G_OBJECT (active_sw), "gsettings",
                              g_object_ref (engine->settings), g_object_unref);
      g_signal_connect_object (engine->settings, "changed::active-engine",
                               G_CALLBACK (on_gsettings_changed), active_sw, 0);
      gtk_box_append (GTK_BOX (hbox), active_sw);
      set_label_of (active_sw, label);
    }

    gtk_box_append (GTK_BOX (hbox), engine_settings_button (engine));

    gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), hbox);
    set_label_of (row, label);
    gtk_list_box_insert (GTK_LIST_BOX (list), row, -1);
  }

  return outer;
}

static GtkWidget *
nimfx_settings_build_clients_page (void)
{
  GtkWidget *page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 15);

  gtk_widget_set_margin_start  (page, 15);
  gtk_widget_set_margin_end    (page, 15);
  gtk_widget_set_margin_top    (page, 15);
  gtk_widget_set_margin_bottom (page, 15);

  struct { const gchar *schema; const gchar *title; } sections[] = {
    { "org.nimfx.clients.gtk", _("GTK+") },
    { "org.nimfx.clients.qt5", _("Qt5") },
    { "org.nimfx.clients.qt6", _("Qt6") },
  };

  for (guint i = 0; i < G_N_ELEMENTS (sections); i++)
  {
    NimfxSettingsPage *sec = nimfx_settings_page_new (sections[i].schema);
    if (sec == NULL || sec->box == NULL)
    {
      if (sec != NULL)
        nimfx_settings_page_free (sec);
      continue;
    }
    GtkWidget *title = build_group_title (sections[i].title);
    nimfx_box_append_expand (GTK_BOX (page), title, FALSE);
    nimfx_box_append_expand (GTK_BOX (page), sec->box, FALSE);
  }

  return make_scrollable (page);
}

static void
nimfx_settings_show_about (NimfxSettings *nsettings)
{
  g_application_hold (nsettings->app);

  if (nimfx_about_window != NULL)
  {
    gtk_window_present (GTK_WINDOW (nimfx_about_window));
    g_application_release (nsettings->app);
    return;
  }

  const gchar *artists[]     = { _("Hodong Kim <cogniti@gmail.com>"), NULL };
  const gchar *authors[]     = { _("Hodong Kim <cogniti@gmail.com>"), NULL };
  const gchar *documenters[] = { _("Hodong Kim <cogniti@gmail.com>"),
                                 _("Bumsik Kim <k.bumsik@gmail.com>"), NULL };

  nimfx_about_window = gtk_about_dialog_new ();
  g_object_add_weak_pointer (G_OBJECT (nimfx_about_window),
                             (gpointer *) &nimfx_about_window);
  if (nimfx_settings_window != NULL)
    gtk_window_set_transient_for (GTK_WINDOW (nimfx_about_window),
                                  GTK_WINDOW (nimfx_settings_window));

  g_object_set (nimfx_about_window,
    "artists",            artists,
    "authors",            authors,
    "comments",           _("Nimfx is an input method framework"),
    "copyright",          _("Copyright (c) 2015-2019 Hodong Kim\n2019-2026 HamoniKR"),
    "documenters",        documenters,
    "license-type",       GTK_LICENSE_LGPL_3_0,
    "logo-icon-name",     "nimfx-logo",
    "program-name",       _("Nimfx"),
    "translator-credits", _("Hodong Kim, Max Neupert"),
    "version",            VERSION,
    "website",            "https://github.com/KMilhan/nimfx",
    "website-label",      _("Website"),
    NULL);

  g_signal_connect (nimfx_about_window, "destroy",
                    G_CALLBACK (on_destroy), nsettings->app);
  gtk_window_present (GTK_WINDOW (nimfx_about_window));
}

static GtkWidget *
nimfx_settings_build_main_window (NimfxSettings *nsettings)
{
  GtkWidget *window = gtk_window_new ();
  GtkWidget *sidebar;
  GtkWidget *stack;
  GtkWidget *container;

  gtk_window_set_default_size (GTK_WINDOW (window), 880, 520);
  gtk_window_set_title        (GTK_WINDOW (window), _("Nimfx Settings"));

  stack = gtk_stack_new ();
  gtk_stack_set_transition_type (GTK_STACK (stack),
                                 GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT_RIGHT);
  GtkWidget *sidebar_widget = gtk_stack_sidebar_new ();
  gtk_stack_sidebar_set_stack (GTK_STACK_SIDEBAR (sidebar_widget), GTK_STACK (stack));

  GtkWidget *page_status   = nimfx_settings_status_new (nimfx_doctor_run);
  GtkWidget *page_keyboard = nimfx_settings_build_keyboard_page ();
  GtkWidget *page_clients  = nimfx_settings_build_clients_page ();
  GtkWidget *page_engines  = nimfx_settings_build_engines_page ();

  gtk_stack_add_titled (GTK_STACK (stack), page_status,   "status",   _("Status"));
  gtk_stack_add_titled (GTK_STACK (stack), page_keyboard, "keyboard", _("Keyboard"));
  gtk_stack_add_titled (GTK_STACK (stack), page_clients,  "clients",  _("Clients"));
  gtk_stack_add_titled (GTK_STACK (stack), page_engines,  "engines",  _("Language Engines"));

  sidebar = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (sidebar),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (sidebar), sidebar_widget);

  container = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_set_size_request (sidebar, SIDEBAR_MIN_WIDTH, -1);
  nimfx_box_append_expand (GTK_BOX (container), sidebar, FALSE);
  nimfx_box_append_expand (GTK_BOX (container), stack, TRUE);
  gtk_widget_set_vexpand (stack, TRUE);
  gtk_window_set_child (GTK_WINDOW (window), container);

  g_signal_connect (window, "destroy", G_CALLBACK (on_destroy), nsettings->app);

  return window;
}

static gboolean
nimfx_settings_open_help_gtk4 (G_GNUC_UNUSED GtkWidget *widget,
                               G_GNUC_UNUSED GVariant  *args,
                               gpointer                 user_data)
{
  nimfx_settings_launch_help (GTK_WINDOW (user_data));
  return TRUE;
}

static void
nimfx_settings_accel_init (G_GNUC_UNUSED NimfxSettings *nsettings)
{
  GtkWindow          *window = GTK_WINDOW (nimfx_settings_window);
  GtkEventController *controller = gtk_shortcut_controller_new ();
  GtkShortcutTrigger *trigger = gtk_keyval_trigger_new (GDK_KEY_F1, 0);
  GtkShortcutAction  *action = gtk_callback_action_new (nimfx_settings_open_help_gtk4,
                                                        window, NULL);
  GtkShortcut        *shortcut = gtk_shortcut_new (trigger, action);

  gtk_shortcut_controller_add_shortcut (GTK_SHORTCUT_CONTROLLER (controller), shortcut);
  gtk_widget_add_controller (GTK_WIDGET (window), controller);
}

static void
on_action_about (G_GNUC_UNUSED GSimpleAction *action,
                 G_GNUC_UNUSED GVariant      *parameter,
                 gpointer                     user_data)
{
  nimfx_settings_show_about (NIMFX_SETTINGS (user_data));
}

static gint
on_handle_local_options (GApplication *app,
                         GVariantDict *options,
                         gpointer      user_data)
{
  NimfxSettings *nsettings = NIMFX_SETTINGS (user_data);

  if (g_variant_dict_contains (options, "about"))
  {
    g_autoptr(GError) error = NULL;
    if (!g_application_register (app, NULL, &error))
    {
      g_warning ("Failed to register application: %s",
                 error ? error->message : "unknown");
      return 1;
    }

    if (g_application_get_is_remote (app))
    {
      g_action_group_activate_action (G_ACTION_GROUP (app), "about", NULL);
      return 0;
    }

    nsettings->show_about_on_activate = TRUE;
  }

  return -1;
}

static void
on_activate (GApplication *app, NimfxSettings *nsettings)
{
  if (nsettings->show_about_on_activate)
  {
    nsettings->show_about_on_activate = FALSE;
    nimfx_settings_show_about (nsettings);
    return;
  }

  g_application_hold (app);

  if (nimfx_settings_window != NULL)
  {
    gtk_window_present (GTK_WINDOW (nimfx_settings_window));
    g_application_release (app);
    return;
  }

  nimfx_settings_window = nimfx_settings_build_main_window (nsettings);
  g_object_add_weak_pointer (G_OBJECT (nimfx_settings_window),
                             (gpointer *) &nimfx_settings_window);
  nimfx_settings_accel_init (nsettings);
  gtk_window_present (GTK_WINDOW (nimfx_settings_window));
}

static int
nimfx_settings_run (NimfxSettings  *nsettings,
                    int             argc,
                    char          **argv)
{
  return g_application_run (G_APPLICATION (nsettings->app), argc, argv);
}

static NimfxSettings *
nimfx_settings_new (void)
{
  return g_object_new (NIMFX_TYPE_SETTINGS, NULL);
}

static void
nimfx_settings_init (NimfxSettings *nsettings)
{
  static const GOptionEntry cli_options[] = {
    { "about", 0, 0, G_OPTION_ARG_NONE, NULL, N_("Show about dialog"), NULL },
    { NULL }
  };
  static const GActionEntry app_actions[] = {
    { "about", on_action_about, NULL, NULL, NULL, { 0 } }
  };

  nsettings->app = g_application_new ("org.nimfx.settings", G_APPLICATION_FLAGS_NONE);
  g_application_add_main_option_entries (nsettings->app, cli_options);
  g_action_map_add_action_entries (G_ACTION_MAP (nsettings->app),
                                   app_actions, G_N_ELEMENTS (app_actions),
                                   nsettings);
  g_signal_connect (nsettings->app, "handle-local-options",
                    G_CALLBACK (on_handle_local_options), nsettings);
  g_signal_connect (nsettings->app, "activate",
                    G_CALLBACK (on_activate), nsettings);
}

static void
nimfx_settings_finalize (GObject *object)
{
  g_object_unref (NIMFX_SETTINGS (object)->app);

  G_OBJECT_CLASS (nimfx_settings_parent_class)->finalize (object);
}

static void
nimfx_settings_class_init (NimfxSettingsClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->finalize = nimfx_settings_finalize;
}

/**
 * SECTION:nimfx-settings
 * @title: nimfx-settings
 * @section_id: nimfx-settings
 */

/**
 * PROGRAM:nimfx-settings
 * @short_description: Tool for setting up Nimfx
 * @synopsis: nimfx-settings [*OPTIONS*...]
 * @see_also: nimfx(1)
 * @-h, --help: Show help messages
 * @--about: Show about dialog
 * @--help-all: Show all options
 * @--help-gapplication: Show GApplication options
 * @--gapplication-service: Enter GApplication service mode. Currently this
 *                          option is used to trigger the nimfx indicator.
 *
 * nimfx-settings is a GUI tool for configuring nimfx.
 *
 * Returns: 0 on success, non-zero on failure
 */
int
main (int argc, char **argv)
{
  NimfxSettings *nsettings;
  int            status;

  const gchar *display_name = g_getenv ("DISPLAY");
  const gchar *wayland_display = g_getenv ("WAYLAND_DISPLAY");

  if (display_name && !wayland_display)
    g_setenv ("GDK_BACKEND", "x11", TRUE);

  /* Ensure GLib can find compiled schemas even when XDG_DATA_DIRS is misconfigured,
   * without overriding /usr/local or user schema directories when org.nimfx is already found. */
  if (g_getenv ("GSETTINGS_SCHEMA_DIR") == NULL &&
      !nimfx_settings_default_dirs_have_schema ("org.nimfx"))
  {
    const gchar *system_schema_dir = "/usr/share/glib-2.0/schemas";
    gchar       *compiled = g_build_filename (system_schema_dir,
                                              "gschemas.compiled",
                                              NULL);
    if (g_file_test (compiled, G_FILE_TEST_EXISTS))
      g_setenv ("GSETTINGS_SCHEMA_DIR", system_schema_dir, TRUE);
    g_free (compiled);
  }

#ifdef ENABLE_NLS
  bindtextdomain (GETTEXT_PACKAGE, NIMFX_LOCALE_DIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);
  bind_textdomain_codeset (NIMFX_SETTINGS_XKB_DOMAIN, "UTF-8");
#endif

  gtk_init ();

  nsettings = nimfx_settings_new ();
  status = nimfx_settings_run (nsettings, argc, argv);

  g_object_unref (nsettings);

  return status;
}

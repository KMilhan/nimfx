/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

#include "config.h"
#include "nimfx-settings-status.h"
#include <glib/gi18n.h>

struct _NimfxSettingsStatus
{
  GtkBox parent_instance;

  NimfxSettingsStatusRun run;
  GCancellable          *cancellable;
  gboolean               is_running;
  NimfxDoctorChanges     fixable; /* What the button "Fix All" changes */

  GtkWidget *headline;
  GtkWidget *session;
  GtkWidget *spinner;
  GtkWidget *check_button;
  GtkWidget *fix_button;
  GtkWidget *scrolled;
  GtkWidget *list;
};

G_DEFINE_FINAL_TYPE (NimfxSettingsStatus, nimfx_settings_status, GTK_TYPE_BOX)

static void start_run (NimfxSettingsStatus *status,
                       NimfxDoctorChanges   changes);

static GtkWidget *
new_text (const gchar *text,
          const gchar *css_class)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_wrap (GTK_LABEL (label), TRUE);
  /* The text can have long paths. */
  gtk_label_set_wrap_mode (GTK_LABEL (label), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_xalign (GTK_LABEL (label), 0);
  if (css_class != NULL)
    gtk_widget_add_css_class (label, css_class);

  return label;
}

static GtkWidget *
new_icon (NimfxDoctorState state)
{
  /* GTK itself has these icons, so they do not depend on the theme. */
  static const gchar *const icons[][2] = {
    [NIMFX_DOCTOR_OK]      = { "object-select-symbolic",      "success" },
    [NIMFX_DOCTOR_NOTE]    = { "dialog-information-symbolic", "note"    },
    [NIMFX_DOCTOR_FIXED]   = { "object-select-symbolic",      "success" },
    [NIMFX_DOCTOR_LOGIN]   = { "dialog-warning-symbolic",     "warning" },
    [NIMFX_DOCTOR_PROBLEM] = { "dialog-error-symbolic",       "error"   }
  };
  const gchar *name = nimfx_doctor_state_get_name (state);
  GtkWidget   *icon = gtk_image_new_from_icon_name (icons[state][0]);

  gtk_widget_add_css_class (icon, icons[state][1]);
  gtk_widget_set_tooltip_text (icon, name);
  gtk_accessible_update_property (GTK_ACCESSIBLE (icon), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);

  return icon;
}

static void
on_fix_clicked (GtkButton           *button,
                NimfxSettingsStatus *status)
{
  start_run (status, GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (button), "changes")));
}

static void
on_fix_all_clicked (NimfxSettingsStatus *status)
{
  start_run (status, status->fixable);
}

static void
on_check_clicked (NimfxSettingsStatus *status)
{
  start_run (status, 0);
}

/* Opens the text editor and not the program for the type of the file, because a login
 * file is a script. */
static void
on_open_clicked (GtkButton   *button,
                 const gchar *path)
{
  g_autoptr(GAppInfo)          editor  = g_app_info_get_default_for_type ("text/plain", FALSE);
  g_autoptr(GFile)             file    = g_file_new_for_path (path);
  g_autoptr(GList)             files   = g_list_append (NULL, file);
  GdkDisplay                  *display = gtk_widget_get_display (GTK_WIDGET (button));
  g_autoptr(GdkAppLaunchContext) context = gdk_display_get_app_launch_context (display);
  g_autoptr(GError)            error   = NULL;

  if (editor != NULL &&
      !g_app_info_launch (editor, files, G_APP_LAUNCH_CONTEXT (context), &error))
    g_warning ("Failed to open %s: %s", path, error->message);
}

static gboolean
has_text_editor (void)
{
  g_autoptr(GAppInfo) editor = g_app_info_get_default_for_type ("text/plain", FALSE);

  return editor != NULL;
}

/* Returns NULL if only the user can do something. */
static GtkWidget *
new_button (NimfxSettingsStatus     *status,
            const NimfxDoctorResult *result)
{
  GtkWidget *button;

  if (result->change != 0)
  {
    button = gtk_button_new_with_label (result->action);
    g_object_set_data (G_OBJECT (button), "changes", GUINT_TO_POINTER (result->change));
    g_signal_connect (button, "clicked", G_CALLBACK (on_fix_clicked), status);
  }
  else if (result->file != NULL && has_text_editor ())
  {
    button = gtk_button_new_with_label (_("Open File"));
    g_signal_connect_data (button, "clicked", G_CALLBACK (on_open_clicked),
                           g_strdup (result->file), (GClosureNotify) (GCallback) g_free, 0);
  }
  else
  {
    return NULL;
  }

  gtk_widget_set_valign (button, GTK_ALIGN_CENTER);

  return button;
}

static GtkWidget *
new_row (NimfxSettingsStatus     *status,
         const NimfxDoctorResult *result)
{
  GtkWidget *row    = gtk_list_box_row_new ();
  GtkWidget *box    = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *icon   = new_icon (result->state);
  GtkWidget *texts  = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  GtkWidget *title  = new_text (result->title, NULL);
  GtkWidget *button = new_button (status, result);

  gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (row), FALSE);
  gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), box);
  gtk_widget_set_valign (icon, result->advice != NULL ? GTK_ALIGN_START : GTK_ALIGN_CENTER);
  gtk_widget_set_valign (texts, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand (texts, TRUE);
  gtk_box_append (GTK_BOX (box), icon);
  gtk_box_append (GTK_BOX (box), texts);
  gtk_box_append (GTK_BOX (texts), title);
  gtk_accessible_update_relation (GTK_ACCESSIBLE (row), GTK_ACCESSIBLE_RELATION_LABELLED_BY,
                                  title, NULL, -1);

  if (result->advice != NULL)
  {
    GtkWidget *advice = new_text (result->advice, "dim-label");

    /* It can have a line that the user must add to a file. */
    gtk_label_set_selectable (GTK_LABEL (advice), TRUE);
    gtk_box_append (GTK_BOX (texts), advice);
    gtk_accessible_update_relation (GTK_ACCESSIBLE (row), GTK_ACCESSIBLE_RELATION_DESCRIBED_BY,
                                    advice, NULL, -1);
  }

  if (button != NULL)
  {
    gtk_box_append (GTK_BOX (box), button);
    gtk_accessible_update_relation (GTK_ACCESSIBLE (button), GTK_ACCESSIBLE_RELATION_DESCRIBED_BY,
                                    title, NULL, -1);
    if (result->change != 0)
      g_object_set_data (G_OBJECT (row), "fix-button", button);
  }

  return row;
}

static void
set_running (NimfxSettingsStatus *status,
             gboolean             is_running)
{
  status->is_running = is_running;
  gtk_spinner_set_spinning (GTK_SPINNER (status->spinner), is_running);
  gtk_widget_set_visible (status->spinner, is_running);
  gtk_widget_set_sensitive (status->check_button, !is_running);
  gtk_widget_set_sensitive (status->fix_button, !is_running);
  gtk_widget_set_sensitive (status->list, !is_running);
}

static void
show_report (NimfxSettingsStatus     *status,
             const NimfxDoctorReport *report)
{
  g_autofree gchar *n_problems = NULL;
  const gchar      *headline;
  GtkWidget        *row;

  while ((row = gtk_widget_get_first_child (status->list)) != NULL)
    gtk_list_box_remove (GTK_LIST_BOX (status->list), row);

  status->fixable = 0;
  for (guint i = 0; i < report->results->len; i++)
  {
    const NimfxDoctorResult *result = report->results->pdata[i];

    status->fixable |= result->change;
    gtk_list_box_append (GTK_LIST_BOX (status->list), new_row (status, result));
  }

  if (report->n_problems > 0)
    headline = n_problems = g_strdup_printf (ngettext ("%u problem", "%u problems", report->n_problems),
                                             report->n_problems);
  else if (report->needs_login)
    headline = _("Log out and log in again.");
  else
    headline = _("Nimfx is ready.");

  gtk_label_set_text (GTK_LABEL (status->headline), headline);
  gtk_label_set_text (GTK_LABEL (status->session), report->session);
  gtk_widget_set_visible (status->fix_button, report->n_fixable > 1);
  gtk_widget_set_visible (status->scrolled, TRUE);
}

/* The button that had the focus is gone after a change. */
static void
move_focus (NimfxSettingsStatus *status)
{
  GtkWidget *target = status->check_button;

  for (GtkWidget *row = gtk_widget_get_first_child (status->list); row != NULL;
       row = gtk_widget_get_next_sibling (row))
  {
    GtkWidget *button = g_object_get_data (G_OBJECT (row), "fix-button");

    if (button != NULL)
    {
      target = button;
      break;
    }
  }

  gtk_widget_grab_focus (target);
}

static void
run_in_thread (GTask                      *task,
               gpointer                    source,
               gpointer                    changes,
               G_GNUC_UNUSED GCancellable *cancellable)
{
  /* The settings that the checks open here must not send their signals to the main
   * thread. */
  g_autoptr(GMainContext) context = g_main_context_new ();

  g_main_context_push_thread_default (context);
  g_task_return_pointer (task, NIMFX_SETTINGS_STATUS (source)->run ("", GPOINTER_TO_UINT (changes)),
                         (GDestroyNotify) nimfx_doctor_report_free);
  g_main_context_pop_thread_default (context);
}

static void
on_run_finished (GObject               *object,
                 GAsyncResult          *result,
                 G_GNUC_UNUSED gpointer user_data)
{
  NimfxSettingsStatus         *status  = NIMFX_SETTINGS_STATUS (object);
  NimfxDoctorChanges           changes = GPOINTER_TO_UINT (g_task_get_task_data (G_TASK (result)));
  g_autoptr(NimfxDoctorReport) report  = g_task_propagate_pointer (G_TASK (result), NULL);
  GApplication                *app     = g_application_get_default ();

  /* It is NULL if the window was closed in the meantime. */
  if (report != NULL)
  {
    show_report (status, report);
    set_running (status, FALSE);
    if (changes != 0)
      move_focus (status);
  }

  if (app != NULL)
    g_application_release (app);
}

/* Checks the setup, and changes only what the caller names. */
static void
start_run (NimfxSettingsStatus *status,
           NimfxDoctorChanges   changes)
{
  GApplication *app = g_application_get_default ();

  if (status->is_running)
    return;

  g_autoptr(GTask) task = g_task_new (status, status->cancellable, on_run_finished, NULL);

  /* If the window closes, the program must still finish the change. */
  if (app != NULL)
    g_application_hold (app);

  set_running (status, TRUE);
  gtk_label_set_text (GTK_LABEL (status->headline), changes != 0 ? _("Fixing…") : _("Checking…"));
  g_task_set_task_data (task, GUINT_TO_POINTER (changes), NULL);
  g_task_run_in_thread (task, run_in_thread);
}

static void
nimfx_settings_status_dispose (GObject *object)
{
  NimfxSettingsStatus *status = NIMFX_SETTINGS_STATUS (object);

  g_cancellable_cancel (status->cancellable);

  G_OBJECT_CLASS (nimfx_settings_status_parent_class)->dispose (object);
}

static void
nimfx_settings_status_finalize (GObject *object)
{
  g_object_unref (NIMFX_SETTINGS_STATUS (object)->cancellable);

  G_OBJECT_CLASS (nimfx_settings_status_parent_class)->finalize (object);
}

static void
nimfx_settings_status_class_init (NimfxSettingsStatusClass *klass)
{
  /* The themes have these colors, but use them only for text fields. */
  static const gchar *const css =
    "image.success { color: @success_color; }"
    "image.warning { color: @warning_color; }"
    "image.error { color: @error_color; }";
  GObjectClass             *object_class = G_OBJECT_CLASS (klass);
  g_autoptr(GtkCssProvider) provider     = gtk_css_provider_new ();

  object_class->dispose  = nimfx_settings_status_dispose;
  object_class->finalize = nimfx_settings_status_finalize;

#if GTK_CHECK_VERSION (4, 12, 0)
  gtk_css_provider_load_from_string (provider, css);
#else
  gtk_css_provider_load_from_data (provider, css, -1);
#endif
  gtk_style_context_add_provider_for_display (gdk_display_get_default (),
                                              GTK_STYLE_PROVIDER (provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

static void
nimfx_settings_status_init (NimfxSettingsStatus *status)
{
  GtkWidget *header = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *texts  = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);

  status->cancellable  = g_cancellable_new ();
  status->headline     = new_text (NULL, "title-2");
  status->session      = new_text (NULL, "dim-label");
  status->spinner      = gtk_spinner_new ();
  status->check_button = gtk_button_new_with_mnemonic (_("_Check Again"));
  status->fix_button   = gtk_button_new_with_mnemonic (_("_Fix All"));
  status->scrolled     = gtk_scrolled_window_new ();
  status->list         = gtk_list_box_new ();

  gtk_widget_set_hexpand (texts, TRUE);
  gtk_box_append (GTK_BOX (texts), status->headline);
  gtk_box_append (GTK_BOX (texts), status->session);

  gtk_widget_set_valign (status->check_button, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (status->fix_button, GTK_ALIGN_CENTER);
  gtk_widget_add_css_class (status->fix_button, "suggested-action");
  gtk_widget_set_visible (status->fix_button, FALSE);

  gtk_box_append (GTK_BOX (header), texts);
  gtk_box_append (GTK_BOX (header), status->spinner);
  gtk_box_append (GTK_BOX (header), status->check_button);
  gtk_box_append (GTK_BOX (header), status->fix_button);

  gtk_list_box_set_selection_mode (GTK_LIST_BOX (status->list), GTK_SELECTION_NONE);
  gtk_list_box_set_show_separators (GTK_LIST_BOX (status->list), TRUE);
  gtk_widget_add_css_class (status->list, "rich-list");
  gtk_accessible_update_relation (GTK_ACCESSIBLE (status->list), GTK_ACCESSIBLE_RELATION_LABELLED_BY,
                                  status->headline, NULL, -1);

  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (status->scrolled),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_has_frame (GTK_SCROLLED_WINDOW (status->scrolled), TRUE);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (status->scrolled), status->list);
  gtk_widget_set_vexpand (status->scrolled, TRUE);
  gtk_widget_set_visible (status->scrolled, FALSE);

  gtk_orientable_set_orientation (GTK_ORIENTABLE (status), GTK_ORIENTATION_VERTICAL);
  gtk_box_set_spacing (GTK_BOX (status), 15);
  gtk_widget_set_margin_start (GTK_WIDGET (status), 15);
  gtk_widget_set_margin_end (GTK_WIDGET (status), 15);
  gtk_widget_set_margin_top (GTK_WIDGET (status), 15);
  gtk_widget_set_margin_bottom (GTK_WIDGET (status), 15);
  gtk_box_append (GTK_BOX (status), header);
  gtk_box_append (GTK_BOX (status), status->scrolled);

  g_signal_connect_swapped (status->check_button, "clicked", G_CALLBACK (on_check_clicked), status);
  g_signal_connect_swapped (status->fix_button, "clicked", G_CALLBACK (on_fix_all_clicked), status);
  /* Another page of the window can change the setup too. */
  g_signal_connect (status, "map", G_CALLBACK (on_check_clicked), NULL);
}

GtkWidget *
nimfx_settings_status_new (NimfxSettingsStatusRun run)
{
  NimfxSettingsStatus *status = g_object_new (NIMFX_TYPE_SETTINGS_STATUS, NULL);

  status->run = run;

  return GTK_WIDGET (status);
}

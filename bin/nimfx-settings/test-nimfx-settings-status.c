/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

/* The page "Status" with reports that the tests make. This needs a display. */

#include "nimfx-settings-status.h"
#include <glib/gstdio.h>

static struct
{
  GMutex             mutex; /* The checks end when they get it. */
  GCond              cond;
  gboolean           is_blocked;
  gint               n_runs;
  NimfxDoctorChanges changes;
  NimfxDoctorReport *report;
} test;

static void
result_free (gpointer data)
{
  NimfxDoctorResult *result = data;

  g_free (result->title);
  g_free (result->advice);
  g_free (result->file);
  g_free (result);
}

static NimfxDoctorReport *
report_new (void)
{
  NimfxDoctorReport *report = g_new0 (NimfxDoctorReport, 1);

  report->session = g_strdup ("Nimfx 1.0, Test on X11");
  report->results = g_ptr_array_new_with_free_func (result_free);

  return report;
}

static void
add_result (NimfxDoctorState   state,
            const gchar       *title,
            const gchar       *advice,
            NimfxDoctorChanges change,
            const gchar       *action,
            const gchar       *file)
{
  NimfxDoctorResult *result = g_new0 (NimfxDoctorResult, 1);

  *result = (NimfxDoctorResult) {
    state, g_strdup (title), g_strdup (advice), change, action, g_strdup (file)
  };
  g_ptr_array_add (test.report->results, result);
  test.report->n_problems  += state == NIMFX_DOCTOR_PROBLEM;
  test.report->n_fixable   += change != 0;
  test.report->needs_login |= state == NIMFX_DOCTOR_LOGIN;
}

/* This is in another thread. */
static NimfxDoctorReport *
run (const gchar       *system_root,
     NimfxDoctorChanges changes)
{
  NimfxDoctorReport *report;

  g_assert_cmpstr (system_root, ==, "");
  g_mutex_lock (&test.mutex);
  test.changes = changes;
  while (test.is_blocked)
    g_cond_wait (&test.cond, &test.mutex);
  report = g_steal_pointer (&test.report);
  g_mutex_unlock (&test.mutex);
  g_atomic_int_inc (&test.n_runs);

  return report != NULL ? report : report_new ();
}

static void
set_blocked (gboolean is_blocked)
{
  g_mutex_lock (&test.mutex);
  test.is_blocked = is_blocked;
  g_cond_signal (&test.cond);
  g_mutex_unlock (&test.mutex);
}

/* Finds what the user sees, by its text. */
static GtkWidget *
find (GtkWidget   *widget,
      GType        type,
      const gchar *text)
{
  if (!gtk_widget_get_visible (widget))
    return NULL;

  if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type) &&
      g_strcmp0 (GTK_IS_BUTTON (widget) ? gtk_button_get_label (GTK_BUTTON (widget))
                                        : gtk_label_get_text (GTK_LABEL (widget)), text) == 0)
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child != NULL;
       child = gtk_widget_get_next_sibling (child))
  {
    GtkWidget *found = find (child, type, text);

    if (found != NULL)
      return found;
  }

  return NULL;
}

static void
wait_for_label (GtkWidget   *window,
                const gchar *text)
{
  gint64 end = g_get_monotonic_time () + 10 * G_TIME_SPAN_SECOND;

  while (find (window, GTK_TYPE_LABEL, text) == NULL)
  {
    if (g_get_monotonic_time () > end)
      g_error ("There is no \"%s\"", text);
    g_main_context_iteration (NULL, FALSE);
    g_usleep (1000);
  }
}

static void
click (GtkWidget   *window,
       const gchar *label)
{
  GtkWidget *button = find (window, GTK_TYPE_BUTTON, label);

  g_assert_nonnull (button);
  g_assert_true (gtk_widget_is_sensitive (button));
  g_signal_emit_by_name (button, "clicked");
}

static GtkWidget *
open_window (void)
{
  GtkWidget *window = gtk_window_new ();

  gtk_window_set_child (GTK_WINDOW (window), nimfx_settings_status_new (run));
  gtk_window_present (GTK_WINDOW (window));

  return window;
}

static void
close_window (GtkWidget *window)
{
  gtk_window_destroy (GTK_WINDOW (window));
  while (g_main_context_iteration (NULL, FALSE))
    ;
}

static void
test_problems (void)
{
  GtkWidget *window;

  test.report = report_new ();
  add_result (NIMFX_DOCTOR_PROBLEM, "Server", NULL, NIMFX_DOCTOR_START_SERVER, "Start", NULL);
  add_result (NIMFX_DOCTOR_PROBLEM, "Session", "GTK_IM_MODULE is not set",
              NIMFX_DOCTOR_SELECT_FOR_LOGIN, "Select", NULL);
  add_result (NIMFX_DOCTOR_PROBLEM, "File", "Line 1: x", 0, NULL, NULL);
  window = open_window ();

  /* Opening the window changes nothing. */
  wait_for_label (window, "3 problems");
  g_assert_cmpint (test.changes, ==, 0);
  g_assert_nonnull (find (window, GTK_TYPE_LABEL, "Nimfx 1.0, Test on X11"));
  g_assert_nonnull (find (window, GTK_TYPE_LABEL, "Session"));
  g_assert_nonnull (find (window, GTK_TYPE_LABEL, "GTK_IM_MODULE is not set"));
  g_assert_nonnull (find (window, GTK_TYPE_BUTTON, "_Fix All"));

  /* One button makes one change. */
  test.report = report_new ();
  add_result (NIMFX_DOCTOR_PROBLEM, "Server", NULL, NIMFX_DOCTOR_START_SERVER, "Start", NULL);
  add_result (NIMFX_DOCTOR_FIXED, "Session", NULL, 0, NULL, NULL);
  set_blocked (TRUE);
  click (window, "Select");
  wait_for_label (window, "Fixing…");
  g_assert_false (gtk_widget_is_sensitive (find (window, GTK_TYPE_BUTTON, "Start")));
  g_assert_false (gtk_widget_is_sensitive (find (window, GTK_TYPE_BUTTON, "_Check Again")));
  g_assert_false (gtk_widget_is_sensitive (find (window, GTK_TYPE_BUTTON, "_Fix All")));
  set_blocked (FALSE);
  wait_for_label (window, "1 problem");
  g_assert_cmpint (test.changes, ==, NIMFX_DOCTOR_SELECT_FOR_LOGIN);
  g_assert_null (find (window, GTK_TYPE_LABEL, "GTK_IM_MODULE is not set"));
  g_assert_null (find (window, GTK_TYPE_BUTTON, "_Fix All"));
  /* The next button gets the focus, so that the keyboard is enough. */
  g_assert_true (gtk_window_get_focus (GTK_WINDOW (window)) ==
                 find (window, GTK_TYPE_BUTTON, "Start"));

  test.report = report_new ();
  add_result (NIMFX_DOCTOR_LOGIN, "Session", "Log out", 0, NULL, NULL);
  click (window, "Start");
  wait_for_label (window, "Log out and log in again.");
  g_assert_cmpint (test.changes, ==, NIMFX_DOCTOR_START_SERVER);
  g_assert_true (gtk_window_get_focus (GTK_WINDOW (window)) ==
                 find (window, GTK_TYPE_BUTTON, "_Check Again"));

  click (window, "_Check Again");
  wait_for_label (window, "Nimfx is ready.");
  g_assert_cmpint (test.changes, ==, 0);

  close_window (window);
}

static void
test_fix_all (void)
{
  GtkWidget *window;

  test.report = report_new ();
  add_result (NIMFX_DOCTOR_PROBLEM, "Server", NULL, NIMFX_DOCTOR_START_SERVER, "Start", NULL);
  add_result (NIMFX_DOCTOR_PROBLEM, "KWin", NULL, NIMFX_DOCTOR_SELECT_IN_DESKTOP, "Select", NULL);
  window = open_window ();
  wait_for_label (window, "2 problems");
  click (window, "_Fix All");
  wait_for_label (window, "Nimfx is ready.");
  /* Only what the window has shown */
  g_assert_cmpint (test.changes, ==, NIMFX_DOCTOR_START_SERVER | NIMFX_DOCTOR_SELECT_IN_DESKTOP);

  close_window (window);
}

/* Another page can have changed the setup. */
static void
test_page_is_shown_again (void)
{
  GtkWidget *window = gtk_window_new ();
  GtkWidget *stack  = gtk_stack_new ();

  gtk_stack_add_named (GTK_STACK (stack), nimfx_settings_status_new (run), "status");
  gtk_stack_add_named (GTK_STACK (stack), gtk_label_new ("Other page"), "other");
  gtk_window_set_child (GTK_WINDOW (window), stack);
  gtk_window_present (GTK_WINDOW (window));
  wait_for_label (window, "Nimfx is ready.");

  gtk_stack_set_visible_child_name (GTK_STACK (stack), "other");
  test.report = report_new ();
  add_result (NIMFX_DOCTOR_PROBLEM, "File", NULL, 0, NULL, NULL);
  gtk_stack_set_visible_child_name (GTK_STACK (stack), "status");
  wait_for_label (window, "1 problem");

  close_window (window);
}

static void
on_activate (GApplication *app)
{
  test.n_runs = 0;
  set_blocked (TRUE);
  close_window (open_window ());
  /* From here on, only the change that still runs can hold the program. */
  g_application_release (app);
}

static gboolean
on_timeout (G_GNUC_UNUSED gpointer data)
{
  set_blocked (FALSE);

  return G_SOURCE_REMOVE;
}

/* The program must not end in the middle of a change. */
static void
test_window_is_closed (void)
{
  GApplication *app = g_application_new ("org.nimfx.test", G_APPLICATION_NON_UNIQUE);

  g_signal_connect (app, "activate", G_CALLBACK (on_activate), NULL);
  g_application_hold (app);
  g_timeout_add (200, on_timeout, NULL);
  g_application_run (app, 0, NULL);
  g_assert_cmpint (g_atomic_int_get (&test.n_runs), ==, 1);

  g_object_unref (app);
}

/* The button opens the text editor of the user, with the file. */
static void
test_open_file (void)
{
  const gchar      *config = g_get_user_config_dir ();
  g_autofree gchar *data   = g_build_filename (g_get_user_data_dir (), "applications", NULL);
  g_autofree gchar *entry  = g_build_filename (data, "test-editor.desktop", NULL);
  g_autofree gchar *apps   = g_build_filename (config, "mimeapps.list", NULL);
  g_autofree gchar *file   = g_build_filename (config, "profile", NULL);
  g_autofree gchar *copy   = g_build_filename (config, "copy", NULL);
  g_autofree gchar *text   = g_strdup_printf ("[Desktop Entry]\nType=Application\nName=Editor\n"
                                              "Exec=cp %%f %s\nMimeType=text/plain;\n", copy);
  g_autofree gchar *found  = NULL;
  GtkWidget        *window;
  gint64            end;

  g_assert_cmpint (g_mkdir_with_parents (data, 0700), ==, 0);
  g_assert_cmpint (g_mkdir_with_parents (config, 0700), ==, 0);
  g_assert_true (g_file_set_contents (entry, text, -1, NULL));
  g_assert_true (g_file_set_contents (apps, "[Default Applications]\n"
                                            "text/plain=test-editor.desktop\n", -1, NULL));
  g_assert_true (g_file_set_contents (file, "export GTK_IM_MODULE=ibus\n", -1, NULL));

  test.report = report_new ();
  add_result (NIMFX_DOCTOR_PROBLEM, "~/.profile", "Line 1: x", 0, NULL, file);
  window = open_window ();
  wait_for_label (window, "1 problem");
  click (window, "Open File");

  end = g_get_monotonic_time () + 10 * G_TIME_SPAN_SECOND;
  while ((!g_file_get_contents (copy, &found, NULL, NULL) || *found == '\0') &&
         g_get_monotonic_time () < end)
  {
    g_clear_pointer (&found, g_free);
    g_main_context_iteration (NULL, FALSE);
    g_usleep (1000);
  }
  g_assert_cmpstr (found, ==, "export GTK_IM_MODULE=ibus\n");

  close_window (window);
}

static void
test_report_cleanup (void)
{
  NimfxDoctorReport *report = report_new ();
  NimfxDoctorResult *result = g_new0 (NimfxDoctorResult, 1);

  *result = (NimfxDoctorResult) {
    NIMFX_DOCTOR_PROBLEM, g_strdup ("Title"), g_strdup ("Advice"), 0, NULL, g_strdup ("/tmp/f")
  };
  g_ptr_array_add (report->results, result);
  g_free (report->session);
  g_ptr_array_unref (report->results);
  g_free (report);
}

int
main (int argc, char **argv)
{
  g_setenv ("GSK_RENDERER", "cairo", TRUE);
  g_setenv ("GTK_A11Y", "none", FALSE);
  g_setenv ("LC_ALL", "C.UTF-8", TRUE);

  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
  g_test_add_func ("/settings/status/report_cleanup", test_report_cleanup);
  if (!gtk_init_check ())
  {
    g_test_message ("There is no display");
    return g_test_run () == 0 ? 77 : 1;
  }

  g_test_add_func ("/settings/status/problems", test_problems);
  g_test_add_func ("/settings/status/fix_all", test_fix_all);
  g_test_add_func ("/settings/status/page_is_shown_again", test_page_is_shown_again);
  g_test_add_func ("/settings/status/window_is_closed", test_window_is_closed);
  g_test_add_func ("/settings/status/open_file", test_open_file);

  return g_test_run ();
}

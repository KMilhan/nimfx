/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */

/* Tests what the pages do when a setting changes outside of the window. */

#define main nimfx_settings_main
#include "nimfx-settings.c"
#undef main
#include "nimfx-test-schemas.h"

#define ENGINE(id, name) \
  "<schema id='org.nimfx.engines." id "' path='/org/nimfx/engines/" id "/'>" \
  "<key type='s' name='hidden-schema-name'><default>'" name "'</default></key>" \
  "<key type='as' name='shortcuts-to-lang'><default>[]</default></key>" \
  "<key type='as' name='shortcuts-to-sys'><default>[]</default></key>" \
  "<key type='b' name='active-engine'><default>false</default></key></schema>"

/* The settings of GNOME, so that the test does not change the keyboard of the X server */
static const gchar schemas[] =
  "<schemalist>"
  "<schema id='org.nimfx' path='/org/nimfx/'>"
  "<key type='as' name='hidden-active-engines'><default>[]</default></key>"
  "<key type='as' name='hotkeys-next'><default>[]</default></key>"
  "<key type='as' name='hotkeys'><default>['Hangul']</default></key></schema>"
  "<schema id='org.nimfx.engines' path='/org/nimfx/engines/'>"
  "<key type='s' name='default-engine'><default>'nimfx-system-keyboard'</default></key></schema>"
  "<schema id='org.nimfx.engines.nimfx-system-keyboard' path='/org/nimfx/engines/nimfx-system-keyboard/'>"
  "<key type='s' name='hidden-schema-name'><default>'System keyboard'</default></key></schema>"
  ENGINE ("korean", "Korean")
  ENGINE ("japanese", "Japanese")
  "<schema id='org.gnome.desktop.input-sources' path='/org/gnome/desktop/input-sources/'>"
  "<key type='as' name='xkb-options'><default>[]</default></key></schema>"
  "</schemalist>";

/* Returns the first widget of a type, or the one that has the name. */
static gpointer
find (GtkWidget   *widget,
      GType        type,
      const gchar *name)
{
  if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type) &&
      (name == NULL || g_strcmp0 (gtk_widget_get_name (widget), name) == 0))
    return widget;

  /* The child is not in the tree while the expander is closed. */
  if (GTK_IS_EXPANDER (widget))
    return find (gtk_expander_get_child (GTK_EXPANDER (widget)), type, name);

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child != NULL;
       child = gtk_widget_get_next_sibling (child))
  {
    gpointer found = find (child, type, name);

    if (found != NULL)
      return found;
  }

  return NULL;
}

/* Returns the items of the list, with the selected one in brackets. */
static gchar *
describe (GtkDropDown *dropdown)
{
  GListModel *model = gtk_drop_down_get_model (dropdown);
  GString    *text  = g_string_new (NULL);

  for (guint i = 0; i < g_list_model_get_n_items (model); i++)
    g_string_append_printf (text, i == gtk_drop_down_get_selected (dropdown) ? "[%s]" : " %s ",
                            gtk_string_list_get_string (GTK_STRING_LIST (model), i));

  return g_string_free (text, FALSE);
}

static void
expect (GtkDropDown *dropdown,
        GSettings   *settings,
        const gchar *items,
        const gchar *value)
{
  g_autofree gchar *found  = describe (dropdown);
  g_autofree gchar *stored = g_settings_get_string (settings, "default-engine");

  g_assert_cmpstr (found, ==, items);
  g_assert_cmpstr (stored, ==, value);
}

static void
test_default_engine (void)
{
  GtkWidget            *window   = g_object_ref_sink (gtk_window_new ());
  g_autoptr(GSettings)  engines  = g_settings_new ("org.nimfx.engines");
  g_autoptr(GSettings)  korean   = g_settings_new ("org.nimfx.engines.korean");
  g_autoptr(GSettings)  japanese = g_settings_new ("org.nimfx.engines.japanese");
  GtkDropDown          *dropdown;

  g_settings_set_boolean (korean, "active-engine", TRUE);
  g_settings_set_string (engines, "default-engine", "korean");
  gtk_window_set_child (GTK_WINDOW (window), nimfx_settings_page_new ("org.nimfx.engines")->box);
  dropdown = find (window, GTK_TYPE_DROP_DOWN, NULL);
  expect (dropdown, engines, "[Korean] System keyboard ", "korean");

  /* The user turns on another language, and another program selects it. */
  g_settings_set_boolean (japanese, "active-engine", TRUE);
  expect (dropdown, engines, " Japanese [Korean] System keyboard ", "korean");
  g_settings_set_string (engines, "default-engine", "japanese");
  expect (dropdown, engines, "[Japanese] Korean  System keyboard ", "japanese");
  gtk_drop_down_set_selected (dropdown, 1);
  expect (dropdown, engines, " Japanese [Korean] System keyboard ", "korean");

  /* A language that is off cannot be the default. */
  nimfx_settings_set_engine_active ("japanese", FALSE);
  expect (dropdown, engines, "[Korean] System keyboard ", "korean");
  nimfx_settings_set_engine_active ("korean", FALSE);
  expect (dropdown, engines, "[System keyboard]", "nimfx-system-keyboard");

  gtk_window_destroy (GTK_WINDOW (window));
  g_object_unref (window);
}

static GtkWidget *
find_button (GtkWidget   *widget,
             const gchar *name)
{
  if (GTK_IS_BUTTON (widget) &&
      (g_strcmp0 (gtk_widget_get_tooltip_text (widget), name) == 0 ||
       g_strcmp0 (gtk_button_get_label (GTK_BUTTON (widget)), name) == 0))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child != NULL;
       child = gtk_widget_get_next_sibling (child))
  {
    GtkWidget *found = find_button (child, name);

    if (found != NULL)
      return found;
  }

  return NULL;
}

/* Returns a new reference to the window that belongs to another one. */
static GtkWidget *
find_dialog (GtkRoot *parent)
{
  GListModel *windows = gtk_window_get_toplevels ();

  for (guint i = 0; i < g_list_model_get_n_items (windows); i++)
  {
    g_autoptr(GtkWindow) window = g_list_model_get_item (windows, i);

    if (gtk_window_get_transient_for (window) == GTK_WINDOW (parent))
      return GTK_WIDGET (g_steal_pointer (&window));
  }

  g_assert_not_reached ();
}

/* Opens the dialog, presses a key in it and closes it with a button. */
static void
record_hotkey (GtkWidget      *page,
               guint           keyval,
               GdkModifierType state,
               const gchar    *text,
               const gchar    *button)
{
  g_signal_emit_by_name (find_button (page, "Add"), "clicked");

  g_autoptr(GtkWidget)  dialog      = find_dialog (gtk_widget_get_root (page));
  GtkWidget            *entry       = find (dialog, GTK_TYPE_ENTRY, NULL);
  g_autoptr(GListModel) controllers = gtk_widget_observe_controllers (entry);
  gboolean              handled     = FALSE;

  g_assert_false (gtk_widget_get_sensitive (find_button (dialog, "_OK")));

  for (guint i = 0; i < g_list_model_get_n_items (controllers) && !handled; i++)
  {
    g_autoptr(GtkEventController) controller = g_list_model_get_item (controllers, i);

    if (GTK_IS_EVENT_CONTROLLER_KEY (controller))
      g_signal_emit_by_name (controller, "key-pressed", keyval, 0, state, &handled);
  }

  /* The field must not get the key as text. */
  g_assert_true (handled);
  g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (entry)), ==, text);
  g_signal_emit_by_name (find_button (dialog, button), "clicked");
}

static void
expect_hotkeys (GtkWidget   *page,
                GSettings   *settings,
                const gchar *expected)
{
  g_auto(GStrv)     stored = g_settings_get_strv (settings, "hotkeys");
  g_autofree gchar *joined = g_strjoinv (", ", stored);
  GtkWidget        *list   = find (page, GTK_TYPE_LIST_BOX, NULL);
  guint             n_rows = 0;

  for (GtkWidget *row = gtk_widget_get_first_child (list); row != NULL;
       row = gtk_widget_get_next_sibling (row))
    n_rows++;

  g_assert_cmpstr (joined, ==, expected);
  g_assert_cmpuint (n_rows, ==, g_strv_length (stored));
}

static void
test_hotkeys (void)
{
  GtkWidget            *window   = g_object_ref_sink (gtk_window_new ());
  g_autoptr(GSettings)  settings = g_settings_new ("org.nimfx");
  GtkListBox           *list;

  gtk_window_set_child (GTK_WINDOW (window), nimfx_settings_page_new ("org.nimfx")->box);
  expect_hotkeys (window, settings, "Hangul");

  record_hotkey (window, GDK_KEY_k, GDK_SUPER_MASK, "Super+K", "_OK");
  expect_hotkeys (window, settings, "Hangul, <Super> k");
  record_hotkey (window, GDK_KEY_space, GDK_CONTROL_MASK, "Ctrl+Space", "_Cancel");
  expect_hotkeys (window, settings, "Hangul, <Super> k");
  /* The list has each combination once. */
  record_hotkey (window, GDK_KEY_Hangul, 0, "Hangul", "_OK");
  expect_hotkeys (window, settings, "Hangul, <Super> k");

  /* Without a selected row, the button does nothing. */
  g_signal_emit_by_name (find_button (window, "Remove"), "clicked");
  expect_hotkeys (window, settings, "Hangul, <Super> k");
  list = find (window, GTK_TYPE_LIST_BOX, NULL);
  gtk_list_box_select_row (list, gtk_list_box_get_row_at_index (list, 0));
  g_signal_emit_by_name (find_button (window, "Remove"), "clicked");
  expect_hotkeys (window, settings, "<Super> k");

  /* Mouse buttons, lock keys, and release mask must not pollute stored hotkeys. */
  record_hotkey (window, GDK_KEY_space,
                 (GdkModifierType) (GDK_CONTROL_MASK | GDK_BUTTON1_MASK | GDK_BUTTON3_MASK |
                                    GDK_LOCK_MASK | NIMFX_MOD2_MASK | NIMFX_RELEASE_MASK),
                 "Ctrl+Space", "_OK");
  expect_hotkeys (window, settings, "<Super> k, <Control> space");

  /* Canonical duplicates (<Mod4> k vs <Super> k, <Lock> vs none) are rejected. */
  const gchar *legacy_hotkeys[] = { "<Mod4> k", "<Control> <Lock> space", NULL };
  g_settings_set_strv (settings, "hotkeys", legacy_hotkeys);
  record_hotkey (window, GDK_KEY_k, GDK_SUPER_MASK, "Super+K", "_OK");
  record_hotkey (window, GDK_KEY_space, GDK_CONTROL_MASK, "Ctrl+Space", "_OK");
  expect_hotkeys (window, settings, "<Mod4> k, <Control> <Lock> space");

  gtk_window_destroy (GTK_WINDOW (window));
  g_object_unref (window);
}

static void
test_hotkeys_caps_lock (void)
{
  GtkWidget            *window   = g_object_ref_sink (gtk_window_new ());
  g_autoptr(GSettings)  settings = g_settings_new ("org.nimfx");

  g_settings_reset (settings, "hotkeys");
  gtk_window_set_child (GTK_WINDOW (window), nimfx_settings_page_new ("org.nimfx")->box);
  record_hotkey (window, GDK_KEY_K, GDK_CONTROL_MASK | GDK_LOCK_MASK, "Ctrl+K", "_OK");
  expect_hotkeys (window, settings, "Hangul, <Control> k");
  record_hotkey (window, GDK_KEY_k, GDK_CONTROL_MASK, "Ctrl+K", "_OK");
  expect_hotkeys (window, settings, "Hangul, <Control> k");

  record_hotkey (window, GDK_KEY_k, GDK_SHIFT_MASK | GDK_LOCK_MASK, "Shift+K", "_OK");
  expect_hotkeys (window, settings, "Hangul, <Control> k, <Shift> K");
  record_hotkey (window, GDK_KEY_K, GDK_SHIFT_MASK, "Shift+K", "_OK");
  expect_hotkeys (window, settings, "Hangul, <Control> k, <Shift> K");

  gtk_window_destroy (GTK_WINDOW (window));
  g_object_unref (window);
  g_settings_reset (settings, "hotkeys");
}

static void
test_hotkey_strings_equal (void)
{
  g_assert_true (hotkey_strings_equal ("<Mod4> k", "<Super> k"));
  g_assert_true (hotkey_strings_equal ("<Hyper> k", "<Mod4> k"));
  g_assert_true (hotkey_strings_equal ("<Meta> j", "<Mod1> j"));
  g_assert_true (hotkey_strings_equal ("<Control> <Lock> space", "<Control> space"));
  g_assert_true (hotkey_strings_equal ("<Control> <Mod2> space", "<Control> space"));
  g_assert_true (hotkey_strings_equal (NULL, NULL));
  g_assert_false (hotkey_strings_equal ("<Super> k", "<Super> j"));
  g_assert_false (hotkey_strings_equal ("<Control> k", "<Shift> k"));
  g_assert_false (hotkey_strings_equal (NULL, "Hangul"));

  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*NotAKey1*");
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*NotAKey2*");
  g_assert_false (hotkey_strings_equal ("NotAKey1", "NotAKey2"));
  g_test_assert_expected_messages ();
}

static void
test_language_shortcuts (void)
{
  GtkWidget            *window   = g_object_ref_sink (gtk_window_new ());
  GtkGrid              *grid     = GTK_GRID (build_language_shortcuts ());
  g_autoptr(GSettings)  general  = g_settings_new ("org.nimfx");
  g_autoptr(GSettings)  japanese = g_settings_new ("org.nimfx.engines.japanese");
  const gchar *global[] = { "<Shift> space", NULL };
  const gchar *back[] = { "<Shift> <Lock> space", NULL };

  gtk_window_set_child (GTK_WINDOW (window), GTK_WIDGET (grid));
  GtkWidget *name = gtk_grid_get_child_at (grid, 0, 1);
  GtkWidget *open = gtk_grid_get_child_at (grid, 3, 1);
  GtkLabel *to_lang = GTK_LABEL (gtk_grid_get_child_at (grid, 1, 1));
  GtkLabel *to_sys = GTK_LABEL (gtk_grid_get_child_at (grid, 2, 1));
  GtkLabel *note = GTK_LABEL (gtk_grid_get_child_at (grid, 0, 4));

  g_assert_cmpstr (gtk_label_get_text (GTK_LABEL (name)), ==, "Japanese");
  g_assert_false (gtk_widget_get_visible (name));
  g_settings_set_boolean (japanese, "active-engine", TRUE);
  g_assert_true (gtk_widget_get_visible (open));
  g_assert_cmpstr (gtk_label_get_text (to_lang), ==, "None");
  g_signal_emit_by_name (open, "clicked");
  g_autoptr(GtkWidget) dialog = find_dialog (GTK_ROOT (window));
  record_hotkey (dialog, GDK_KEY_Zenkaku_Hankaku, GDK_LOCK_MASK, "半角/全角", "_OK");
  record_hotkey (dialog, GDK_KEY_Shift_L, 0, "Left Shift", "_OK");
  g_assert_cmpstr (gtk_label_get_text (to_lang), ==, "半角/全角, Left Shift");
  record_hotkey (dialog, GDK_KEY_Shift_R, GDK_SHIFT_MASK, "Shift+Shift R", "_OK");
  g_auto(GStrv) saved = g_settings_get_strv (japanese, "shortcuts-to-lang");
  g_assert_cmpstr (saved[2], ==, "<Shift> Shift_R");
  g_assert_cmpstr (gtk_label_get_text (to_sys), ==, "None");
  GtkWidget *dialog_weak = dialog;
  g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog_weak);
  gtk_window_destroy (GTK_WINDOW (dialog));
  g_clear_object (&dialog);
  while (g_main_context_iteration (NULL, FALSE))
    ;
  g_assert_null (dialog_weak);

  /* Invalid and empty shortcut entries are skipped without shifting labels. */
  const gchar *mixed[] = { "", "<Control> space", "NotAValidKey", NULL };
  const gchar *all_bad[] = { "", "NotAValidKey", NULL };
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*NotAValidKey*");
  g_settings_set_strv (japanese, "shortcuts-to-lang", mixed);
  g_test_assert_expected_messages ();
  g_assert_cmpstr (gtk_label_get_text (to_lang), ==, "Ctrl+Space");
  g_settings_reset (japanese, "shortcuts-to-lang");
  g_test_expect_message ("nimfx", G_LOG_LEVEL_WARNING, "*NotAValidKey*");
  g_settings_set_strv (japanese, "shortcuts-to-sys", all_bad);
  g_test_assert_expected_messages ();
  g_assert_cmpstr (gtk_label_get_text (to_sys), ==, "None");

  g_settings_set_strv (japanese, "shortcuts-to-sys", back);
  g_assert_cmpstr (gtk_label_get_text (to_sys), ==, "Shift+Space");
  g_assert_false (gtk_widget_get_visible (GTK_WIDGET (note)));
  g_settings_set_strv (general, "hotkeys", global);
  g_assert_cmpstr (gtk_label_get_text (note), ==, "Shift+Space → Last two languages");
  g_settings_set_boolean (japanese, "active-engine", FALSE);
  g_assert_false (gtk_widget_get_visible (open));
  g_assert_false (gtk_widget_get_visible (GTK_WIDGET (note)));

  gtk_window_destroy (GTK_WINDOW (window));
  g_object_unref (window);
  g_settings_reset (general, "hotkeys");
  g_settings_reset (japanese, "shortcuts-to-lang");
  g_settings_reset (japanese, "shortcuts-to-sys");
}

/* The window shows the value and keeps it until the user selects another one. */
static void
test_unknown_value (void)
{
  GtkWidget            *window  = g_object_ref_sink (gtk_window_new ());
  g_autoptr(GSettings)  engines = g_settings_new ("org.nimfx.engines");
  GtkDropDown          *dropdown;

  g_settings_set_string (engines, "default-engine", "unknown");
  gtk_window_set_child (GTK_WINDOW (window), nimfx_settings_page_new ("org.nimfx.engines")->box);
  dropdown = find (window, GTK_TYPE_DROP_DOWN, NULL);
  expect (dropdown, engines, " System keyboard [unknown]", "unknown");

  gtk_drop_down_set_selected (dropdown, 0);
  expect (dropdown, engines, "[System keyboard] unknown ", "nimfx-system-keyboard");
  g_settings_set_string (engines, "default-engine", "other");
  expect (dropdown, engines, " System keyboard  unknown [other]", "other");

  gtk_window_destroy (GTK_WINDOW (window));
  g_object_unref (window);
  g_settings_reset (engines, "default-engine");
}

static void
set_options (GSettings   *settings,
             const gchar *options)
{
  g_auto(GStrv) values = g_strsplit (options, " ", -1);

  g_settings_set_strv (settings, "xkb-options", (const gchar *const *) values);
}

static void
expect_options (GSettings   *settings,
                const gchar *options)
{
  g_auto(GStrv)     values = g_settings_get_strv (settings, "xkb-options");
  g_autofree gchar *found  = g_strjoinv (" ", values);

  g_assert_cmpstr (found, ==, options);
}

static void
test_xkb_options (void)
{
  g_autoptr(GSettings)  settings = g_settings_new ("org.gnome.desktop.input-sources");
  GtkWidget            *window   = g_object_ref_sink (gtk_window_new ());
  GtkWidget            *options;
  GtkCheckButton       *right_alt, *menu, *escape, *backspace, *normal;

  set_options (settings, "lv3:ralt_switch");
  options = nimfx_settings_build_xkb_options_ui ();
  g_assert_nonnull (options);
  gtk_window_set_child (GTK_WINDOW (window), options);
  /* These can be on together. */
  right_alt = find (options, GTK_TYPE_CHECK_BUTTON, "lv3:ralt_switch");
  menu      = find (options, GTK_TYPE_CHECK_BUTTON, "lv3:menu_switch");
  /* Of these, only one can be on. */
  escape    = find (options, GTK_TYPE_CHECK_BUTTON, "caps:escape");
  backspace = find (options, GTK_TYPE_CHECK_BUTTON, "caps:backspace");
  normal    = GTK_CHECK_BUTTON (gtk_widget_get_first_child (gtk_widget_get_parent (GTK_WIDGET (escape))));
  g_assert_true (gtk_check_button_get_active (right_alt));
  g_assert_false (gtk_check_button_get_active (menu));
  g_assert_true (gtk_check_button_get_active (normal));

  /* Another program changes the options. One of them has no button here. */
  set_options (settings, "custom:mine caps:escape lv3:menu_switch");
  g_assert_false (gtk_check_button_get_active (right_alt));
  g_assert_true (gtk_check_button_get_active (menu));
  g_assert_true (gtk_check_button_get_active (escape));
  g_assert_false (gtk_check_button_get_active (normal));
  expect_options (settings, "custom:mine caps:escape lv3:menu_switch");

  gtk_check_button_set_active (right_alt, TRUE);
  expect_options (settings, "custom:mine caps:escape lv3:menu_switch lv3:ralt_switch");
  gtk_check_button_set_active (menu, FALSE);
  expect_options (settings, "custom:mine caps:escape lv3:ralt_switch");
  gtk_check_button_set_active (backspace, TRUE);
  expect_options (settings, "custom:mine lv3:ralt_switch caps:backspace");
  gtk_check_button_set_active (normal, TRUE);
  expect_options (settings, "custom:mine lv3:ralt_switch");

  set_options (settings, "caps:backspace");
  g_assert_false (gtk_check_button_get_active (right_alt));
  g_assert_true (gtk_check_button_get_active (backspace));
  set_options (settings, "");
  g_assert_false (gtk_check_button_get_active (backspace));
  g_assert_true (gtk_check_button_get_active (normal));

  gtk_window_destroy (GTK_WINDOW (window));
  g_object_unref (window);
}

static void
test_language_shortcuts_without_general_schema (void)
{
  if (g_test_subprocess ())
  {
    GtkWidget            *window   = g_object_ref_sink (gtk_window_new ());
    GtkGrid              *grid     = GTK_GRID (build_language_shortcuts ());
    g_autoptr(GSettings)  japanese = g_settings_new ("org.nimfx.engines.japanese");
    const gchar          *keys[]   = { "Zenkaku_Hankaku", NULL };
    GtkLabel             *to_lang  = GTK_LABEL (gtk_grid_get_child_at (grid, 1, 1));
    GtkWidget            *note     = gtk_grid_get_child_at (grid, 0, 2);

    gtk_window_set_child (GTK_WINDOW (window), GTK_WIDGET (grid));
    g_assert_null (g_object_get_data (G_OBJECT (grid), "general"));
    g_assert_cmpstr (gtk_label_get_text (to_lang), ==, "半角/全角");
    g_assert_false (gtk_widget_get_visible (note));

    g_settings_set_strv (japanese, "shortcuts-to-lang", keys);
    g_assert_cmpstr (gtk_label_get_text (to_lang), ==, "半角/全角");
    g_assert_false (gtk_widget_get_visible (note));

    gtk_window_destroy (GTK_WINDOW (window));
    g_object_unref (window);
    return;
  }

  g_setenv ("NIMFX_TEST_NO_GENERAL_SCHEMA", "1", TRUE);
  g_test_trap_subprocess (NULL, 0, 0);
  g_unsetenv ("NIMFX_TEST_NO_GENERAL_SCHEMA");
  g_test_trap_assert_passed ();
}

int
main (int argc, char **argv)
{
  g_autofree gchar *source = NULL;
  g_autofree gchar *file   = NULL;
  g_autofree gchar *empty  = NULL;
  gchar            *compiled;
  gboolean          no_general;
  gint              status;

  g_setenv ("GSK_RENDERER", "cairo", TRUE);
  g_setenv ("GTK_A11Y", "none", FALSE);
  /* The drop-down lists have a text field, which would load an installed input method. */
  g_setenv ("GTK_IM_MODULE", "gtk-im-context-simple", TRUE);
  g_setenv ("LC_ALL", "C.UTF-8", TRUE);
  g_setenv ("XDG_CURRENT_DESKTOP", "GNOME", TRUE);

  no_general = g_getenv ("NIMFX_TEST_NO_GENERAL_SCHEMA") != NULL;
  if (no_general)
  {
    empty = g_dir_make_tmp ("nimfx-empty-data-XXXXXX", NULL);
    g_setenv ("XDG_DATA_DIRS", empty, TRUE);
    g_setenv ("XDG_DATA_HOME", empty, TRUE);
  }

  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
  source = g_dir_make_tmp ("nimfx-test-XXXXXX", NULL);
  file   = g_build_filename (source, "test.gschema.xml", NULL);
  if (no_general)
  {
    const gchar *only_japanese =
      "<schemalist>"
      "<schema id='org.nimfx.engines.japanese' path='/org/nimfx/engines/japanese/'>"
      "<key type='s' name='hidden-schema-name'><default>'Japanese'</default></key>"
      "<key type='as' name='shortcuts-to-lang'><default>['Zenkaku_Hankaku']</default></key>"
      "<key type='as' name='shortcuts-to-sys'><default>[]</default></key>"
      "<key type='b' name='active-engine'><default>true</default></key></schema>"
      "</schemalist>";
    g_assert_true (g_file_set_contents (file, only_japanese, -1, NULL));
  }
  else
  {
    g_assert_true (g_file_set_contents (file, schemas, -1, NULL));
  }
  compiled = nimfx_test_use_schemas (source);
  g_unlink (file);
  g_rmdir (source);

  if (!gtk_init_check ())
  {
    g_test_message ("There is no display");
    nimfx_test_remove_schemas (compiled);
    if (empty)
      g_rmdir (empty);
    return 77;
  }

  g_test_add_func ("/settings/window/default_engine", test_default_engine);
  g_test_add_func ("/settings/window/unknown_value", test_unknown_value);
  g_test_add_func ("/settings/window/language_shortcuts", test_language_shortcuts);
  g_test_add_func ("/settings/window/language_shortcuts_no_general", test_language_shortcuts_without_general_schema);
  g_test_add_func ("/settings/window/xkb_options", test_xkb_options);
  g_test_add_func ("/settings/window/hotkeys", test_hotkeys);
  g_test_add_func ("/settings/window/hotkeys_caps_lock", test_hotkeys_caps_lock);
  g_test_add_func ("/settings/window/hotkey_strings_equal", test_hotkey_strings_equal);

  status = g_test_run ();
  nimfx_test_remove_schemas (compiled);
  if (empty)
    g_rmdir (empty);

  return status;
}

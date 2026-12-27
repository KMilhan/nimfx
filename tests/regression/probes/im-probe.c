/* A program with one Nimfx input context and no toolkit. It runs one command
 * per line of stdin and logs what the program sees to stdout:
 *
 *   focus | unfocus | reset     the calls of the same name
 *   key NAME...                 presses and releases keys: g k s, space, Hangul,
 *                               and with modifiers Shift+space
 *   on-commit ACTION            what the commit handler does: nothing, reset,
 *                               unfocus, or a number of milliseconds to sleep
 *   surrounding TEXT            the text before the cursor
 *   text                        logs the text that the program holds
 *   quit | crash                exits with or without cleanup
 *
 * Each command ends with "done COMMAND MILLISECONDS". */
#include <nimfx.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static NimfxIM *im;
static GString *text;
static gchar   *on_commit_action;
static gchar   *surrounding;

static void
commit (G_GNUC_UNUSED NimfxIM *object, const gchar *committed, G_GNUC_UNUSED gpointer data)
{
  g_string_append (text, committed);
  printf ("commit %s\n", committed);

  if (g_strcmp0 (on_commit_action, "reset") == 0)
    nimfx_im_reset (im);
  else if (g_strcmp0 (on_commit_action, "unfocus") == 0)
    nimfx_im_focus_out (im);
  else if (on_commit_action != NULL)
    g_usleep (atoi (on_commit_action) * 1000);
}

static void
preedit_changed (G_GNUC_UNUSED NimfxIM *object, G_GNUC_UNUSED gpointer data)
{
  g_autofree gchar *preedit = NULL;

  nimfx_im_get_preedit_string (im, &preedit, NULL, NULL);
  printf ("preedit %s\n", preedit);
}

static gboolean
retrieve_surrounding (G_GNUC_UNUSED NimfxIM *object, G_GNUC_UNUSED gpointer data)
{
  if (surrounding == NULL)
    return FALSE;

  nimfx_im_set_surrounding (im, surrounding, -1, g_utf8_strlen (surrounding, -1));
  return TRUE;
}

static gboolean
delete_surrounding (G_GNUC_UNUSED NimfxIM *object, gint offset, gint n_chars,
                    G_GNUC_UNUSED gpointer data)
{
  printf ("delete %d %d\n", offset, n_chars);
  return TRUE;
}

static gboolean
send_key (NimfxEventType type, guint keyval, guint keycode, guint32 state)
{
  if (type == NIMFX_EVENT_KEY_RELEASE)
    state |= NIMFX_RELEASE_MASK;
  NimfxEvent event = { .key = { type, state, keyval, keycode } };

  return nimfx_im_filter_event (im, &event);
}

static void
press_key (const gchar *name)
{
  static const struct { const gchar *name; guint keyval, keycode; } keys[] = {
    { "g", 'g', 42 }, { "k", 'k', 45 }, { "s", 's', 39 }, { "a", 'a', 38 },
    { "i", 'i', 31 }, { "space", ' ', 65 }, { "Return", NIMFX_KEY_Return, 36 },
    { "Hangul", NIMFX_KEY_Hangul, 130 }, { "Hanja", NIMFX_KEY_Hangul_Hanja, 131 },
    { "Zenkaku_Hankaku", NIMFX_KEY_Zenkaku_Hankaku, 49 },
    { "Shift_L", NIMFX_KEY_Shift_L, 50 }, { "Shift_R", NIMFX_KEY_Shift_R, 62 },
  };
  guint32  state = 0;
  gboolean handled = FALSE;

  for (;;)
  {
    if (g_str_has_prefix (name, "Shift+"))
      state |= NIMFX_SHIFT_MASK;
    else if (g_str_has_prefix (name, "Control+"))
      state |= NIMFX_CONTROL_MASK;
    else if (g_str_has_prefix (name, "Alt+"))
      state |= NIMFX_MOD1_MASK;
    else
      break;
    name = strchr (name, '+') + 1;
  }

  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
  {
    if (strcmp (keys[i].name, name) != 0)
      continue;

    if (state & NIMFX_SHIFT_MASK)
      send_key (NIMFX_EVENT_KEY_PRESS, NIMFX_KEY_Shift_L, 50, state & ~NIMFX_SHIFT_MASK);

    guint32 release_state = state;
    if (keys[i].keyval == NIMFX_KEY_Shift_L || keys[i].keyval == NIMFX_KEY_Shift_R)
      release_state |= NIMFX_SHIFT_MASK;
    handled = send_key (NIMFX_EVENT_KEY_PRESS, keys[i].keyval, keys[i].keycode, state);
    send_key (NIMFX_EVENT_KEY_RELEASE, keys[i].keyval, keys[i].keycode, release_state);

    if (state & NIMFX_SHIFT_MASK)
      send_key (NIMFX_EVENT_KEY_RELEASE, NIMFX_KEY_Shift_L, 50, state);

    if (!handled && keys[i].keyval < 0x80 && !(state & ~NIMFX_SHIFT_MASK))
      g_string_append_c (text, keys[i].keyval);
    printf ("key %s %s\n", name, handled ? "handled" : "unhandled");
    return;
  }

  g_error ("unknown key: %s", name);
}

static gboolean
stop_loop (gpointer loop)
{
  g_main_loop_quit (loop);
  return G_SOURCE_REMOVE;
}

/* Toolkits return to their main loop after each event. */
static void
run_main_loop (guint milliseconds)
{
  g_autoptr(GMainLoop) loop = g_main_loop_new (NULL, FALSE);

  g_timeout_add (milliseconds, stop_loop, loop);
  g_main_loop_run (loop);
}

static gboolean
run_command (const gchar *command, const gchar *argument)
{
  if (strcmp (command, "focus") == 0)
    nimfx_im_focus_in (im);
  else if (strcmp (command, "unfocus") == 0)
    nimfx_im_focus_out (im);
  else if (strcmp (command, "reset") == 0)
    nimfx_im_reset (im);
  else if (strcmp (command, "key") == 0)
  {
    g_auto(GStrv) names = g_strsplit (argument, " ", -1);
    for (guint i = 0; names[i] != NULL; i++)
      press_key (names[i]);
  }
  else if (strcmp (command, "on-commit") == 0)
  {
    g_free (on_commit_action);
    on_commit_action = strcmp (argument, "nothing") == 0 ? NULL : g_strdup (argument);
  }
  else if (strcmp (command, "surrounding") == 0)
  {
    g_free (surrounding);
    surrounding = g_strdup (argument);
  }
  else if (strcmp (command, "text") == 0)
    printf ("text %s\n", text->str);
  else if (strcmp (command, "crash") == 0)
    _exit (0);
  else if (strcmp (command, "quit") == 0)
    return FALSE;
  else
    g_error ("unknown command: %s", command);

  return TRUE;
}

static void
finish_command (const gchar *command, gint64 start)
{
  printf ("done %s %" G_GINT64_FORMAT "\n", command, (g_get_monotonic_time () - start) / 1000);
}

static gboolean
on_input (GIOChannel *channel, G_GNUC_UNUSED GIOCondition condition, gpointer loop)
{
  g_autofree gchar *line = NULL;

  if (g_io_channel_read_line (channel, &line, NULL, NULL, NULL) != G_IO_STATUS_NORMAL)
  {
    g_main_loop_quit (loop);
    return G_SOURCE_REMOVE;
  }

  g_strchomp (line);
  gchar *argument = strchr (line, ' ');
  if (argument != NULL)
    *argument++ = '\0';

  gint64 start = g_get_monotonic_time ();
  if (!run_command (line, argument != NULL ? argument : ""))
  {
    g_main_loop_quit (loop);
    return G_SOURCE_REMOVE;
  }

  finish_command (line, start);
  return G_SOURCE_CONTINUE;
}

int
main (void)
{
  gint64 start = g_get_monotonic_time ();

  setvbuf (stdout, NULL, _IOLBF, 0);
  text = g_string_new (NULL);
  im   = nimfx_im_new ();
  g_signal_connect (im, "commit",               G_CALLBACK (commit),               NULL);
  g_signal_connect (im, "preedit-changed",      G_CALLBACK (preedit_changed),      NULL);
  g_signal_connect (im, "retrieve-surrounding", G_CALLBACK (retrieve_surrounding), NULL);
  g_signal_connect (im, "delete-surrounding",   G_CALLBACK (delete_surrounding),   NULL);
  finish_command ("start", start);
  run_main_loop (50);

  g_autoptr(GMainLoop)  loop    = g_main_loop_new (NULL, FALSE);
  g_autoptr(GIOChannel) channel = g_io_channel_unix_new (STDIN_FILENO);
  g_io_add_watch (channel, G_IO_IN | G_IO_HUP, on_input, loop);
  g_main_loop_run (loop);

  g_object_unref (im);
  printf ("done quit 0\n");
  return 0;
}

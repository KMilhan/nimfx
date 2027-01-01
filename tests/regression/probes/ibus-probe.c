/* An IBus client that selects an engine as GNOME Shell does, and types into it.
 *
 * Commands come from standard input, one per line. Each one gets the reply "ok"
 * or "failed" on standard output:
 *   engine NAME MILLISECONDS   select the global engine within a time limit
 *   focus                      create an input context and focus it
 *   purpose NUMBER             set the IBusInputPurpose of the focused field
 *   surrounding TEXT           tell the text before the cursor, which fails if
 *                              the engine did not ask for it
 *   reset                      end the composition, as after a click
 *   tap CODE...                press and release keys by their evdev codes
 *   hold-switch                repeat Space on both sides of the Shift release
 *
 * Standard error logs the text, the preedit and whether each key was handled. */
#include <ibus.h>
#include <stdio.h>
#include <string.h>

typedef struct
{
  guint        code;
  guint        keyval;
  const gchar *name;
} Key;

static const Key keys[] = {
  {  2, IBUS_KEY_1, "1" },
  { 31, IBUS_KEY_s, "s" },
  { 34, IBUS_KEY_g, "g" },
  { 37, IBUS_KEY_k, "k" },
  { 57, IBUS_KEY_space, "space" },
  { 123, IBUS_KEY_Hangul_Hanja, "Hanja" },
};

static IBusBus          *bus;
static IBusInputContext *context;
static GString          *text;

typedef struct
{
  GMainLoop *loop;
  gboolean   result;
} Call;

static void
on_engine_set (GObject *object, GAsyncResult *result, gpointer data)
{
  Call   *call = data;
  GError *error = NULL;

  (void) object;
  call->result = ibus_bus_set_global_engine_async_finish (bus, result, &error);
  if (error != NULL)
    fprintf (stderr, "engine error: %s\n", error->message);
  g_clear_error (&error);
  g_main_loop_quit (call->loop);
}

static void
on_key_processed (GObject *object, GAsyncResult *result, gpointer data)
{
  Call *call = data;

  (void) object;
  call->result = ibus_input_context_process_key_event_async_finish (context, result,
                                                                    NULL);
  g_main_loop_quit (call->loop);
}

static gboolean
set_engine (const gchar *name, gint milliseconds)
{
  Call   call = { g_main_loop_new (NULL, FALSE), FALSE };
  gint64 start = g_get_monotonic_time ();

  ibus_bus_set_global_engine_async (bus, name, milliseconds, NULL, on_engine_set, &call);
  g_main_loop_run (call.loop);
  g_main_loop_unref (call.loop);
  fprintf (stderr, "engine %s: %s after %d ms\n", name, call.result ? "ok" : "failed",
           (gint) ((g_get_monotonic_time () - start) / 1000));
  return call.result;
}

static gboolean
send_key (const Key *key, guint state)
{
  Call call = { g_main_loop_new (NULL, FALSE), FALSE };

  ibus_input_context_process_key_event_async (context, key->keyval, key->code, state,
                                              5000, NULL, on_key_processed, &call);
  g_main_loop_run (call.loop);
  g_main_loop_unref (call.loop);
  return call.result;
}

static gboolean
hold_switch (void)
{
  const Key shift = { 42, IBUS_KEY_Shift_L, "Shift" };
  const Key space = { 57, IBUS_KEY_space, "space" };

  send_key (&shift, 0);
  gboolean press = send_key (&space, IBUS_SHIFT_MASK);
  gboolean repeat = send_key (&space, IBUS_SHIFT_MASK);
  send_key (&shift, IBUS_SHIFT_MASK | IBUS_RELEASE_MASK);
  gboolean after = send_key (&space, 0);
  send_key (&space, IBUS_RELEASE_MASK);
  fprintf (stderr, "held Shift+Space: press %d, repeat %d, after Shift %d\n",
           press, repeat, after);
  return press && repeat && after;
}

static gboolean
tap (const gchar *code_text)
{
  guint code = (guint) g_ascii_strtoull (code_text, NULL, 10);

  for (gsize i = 0; i < G_N_ELEMENTS (keys); i++)
  {
    if (keys[i].code != code)
      continue;
    gboolean handled = send_key (&keys[i], 0);
    fprintf (stderr, "key %s %s\n", keys[i].name, handled ? "handled" : "unhandled");
    send_key (&keys[i], IBUS_RELEASE_MASK);
    return TRUE;
  }
  return FALSE;
}

static void
on_commit_text (IBusInputContext *source, IBusText *committed, gpointer data)
{
  (void) source;
  (void) data;
  g_string_append (text, ibus_text_get_text (committed));
  fprintf (stderr, "text %s\n", text->str);
}

static void
on_update_preedit_text (IBusInputContext *source, IBusText *preedit, guint cursor,
                        gboolean visible, gpointer data)
{
  (void) source;
  (void) cursor;
  (void) data;
  fprintf (stderr, "preedit %s\n", visible ? ibus_text_get_text (preedit) : "");
}

static void
on_delete_surrounding_text (IBusInputContext *source, gint offset, guint count, gpointer data)
{
  (void) source;
  (void) data;
  fprintf (stderr, "delete %d %u\n", offset, count);
}

static gboolean
focus (void)
{
  context = ibus_bus_create_input_context (bus, "nimfx-ibus-probe");
  if (context == NULL)
    return FALSE;

  g_signal_connect (context, "commit-text", G_CALLBACK (on_commit_text), NULL);
  g_signal_connect (context, "update-preedit-text",
                    G_CALLBACK (on_update_preedit_text), NULL);
  g_signal_connect (context, "delete-surrounding-text",
                    G_CALLBACK (on_delete_surrounding_text), NULL);
  ibus_input_context_set_capabilities (context, IBUS_CAP_PREEDIT_TEXT | IBUS_CAP_FOCUS |
                                                IBUS_CAP_SURROUNDING_TEXT);
  ibus_input_context_focus_in (context);
  return TRUE;
}

static gboolean
set_surrounding_text (const gchar *before_cursor)
{
  guint cursor = (guint) g_utf8_strlen (before_cursor, -1);

  if (!ibus_input_context_needs_surrounding_text (context))
    return FALSE;

  ibus_input_context_set_surrounding_text (context, ibus_text_new_from_string (before_cursor),
                                           cursor, cursor);
  return TRUE;
}

static gboolean
run_command (gchar **words)
{
  guint count = g_strv_length (words);

  if (count == 3 && strcmp (words[0], "engine") == 0)
    return set_engine (words[1], (gint) g_ascii_strtoll (words[2], NULL, 10));
  if (count == 1 && strcmp (words[0], "focus") == 0)
    return focus ();
  if (context == NULL)
    return FALSE;
  if (count == 1 && strcmp (words[0], "hold-switch") == 0)
    return hold_switch ();
  if (count == 1 && strcmp (words[0], "reset") == 0)
  {
    ibus_input_context_reset (context);
    return TRUE;
  }
  if (count < 2)
    return FALSE;
  if (count == 2 && strcmp (words[0], "surrounding") == 0)
    return set_surrounding_text (words[1]);
  if (count == 2 && strcmp (words[0], "purpose") == 0)
  {
    ibus_input_context_set_content_type (context,
                                         (guint) g_ascii_strtoull (words[1], NULL, 10),
                                         IBUS_INPUT_HINT_NONE);
    return TRUE;
  }
  if (strcmp (words[0], "tap") != 0)
    return FALSE;
  for (guint i = 1; i < count; i++)
    if (!tap (words[i]))
      return FALSE;
  return TRUE;
}

static gboolean
on_input (GIOChannel *channel, GIOCondition condition, gpointer data)
{
  gchar *line = NULL;

  (void) condition;
  if (g_io_channel_read_line (channel, &line, NULL, NULL, NULL) != G_IO_STATUS_NORMAL)
  {
    g_main_loop_quit (data);
    return G_SOURCE_REMOVE;
  }
  gchar **words = g_strsplit (g_strstrip (line), " ", -1);
  puts (run_command (words) ? "ok" : "failed");
  g_strfreev (words);
  g_free (line);
  return G_SOURCE_CONTINUE;
}

int
main (void)
{
  setvbuf (stdout, NULL, _IOLBF, 0);
  setvbuf (stderr, NULL, _IOLBF, 0);
  ibus_init ();
  bus = ibus_bus_new ();
  text = g_string_new (NULL);

  /* The daemon writes its address to a file, which the bus object watches. */
  gint64 deadline = g_get_monotonic_time () + 10 * G_TIME_SPAN_SECOND;
  while (!ibus_bus_is_connected (bus))
  {
    if (g_get_monotonic_time () > deadline)
    {
      puts ("failed");
      return 1;
    }
    g_main_context_iteration (NULL, FALSE);
    g_usleep (10 * G_TIME_SPAN_MILLISECOND);
  }
  puts ("ok");

  GMainLoop  *loop = g_main_loop_new (NULL, FALSE);
  GIOChannel *input = g_io_channel_unix_new (0);
  g_io_add_watch (input, G_IO_IN | G_IO_HUP, on_input, loop);
  g_main_loop_run (loop);
  return 0;
}

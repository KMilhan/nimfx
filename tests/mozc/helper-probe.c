/* Types Japanese into the real helper, without the engine around it. */
#include "nimfx-mozc-helper.h"
#include "nimfx-mozc-protocol.h"

typedef void (* CheckFunc) (const NimfxMozcSexp *output);

static GMainLoop *loop;

static void
on_reply (const NimfxMozcSexp *reply, const GError *error, gpointer user_data)
{
  CheckFunc *check = user_data;

  g_assert_no_error (error);
  g_assert_nonnull (reply);
  if (*check)
    (*check) (nimfx_mozc_sexp_lookup (reply, "output"));
  g_main_loop_quit (loop);
}

static void
send_key (NimfxMozcSession *session, const char *key, CheckFunc check)
{
  g_autoptr(GError) error = NULL;

  nimfx_mozc_session_send_key (session, key, on_reply, &check, &error);
  g_assert_no_error (error);
  g_main_loop_run (loop);
}

static void
check_preedit (const NimfxMozcSexp *output)
{
  const NimfxMozcSexp *preedit = nimfx_mozc_sexp_lookup (output, "preedit");
  const NimfxMozcSexp *segments = nimfx_mozc_sexp_lookup (preedit, "segment");
  g_autoptr(GString) text = g_string_new (NULL);

  for (guint i = 1; i < nimfx_mozc_sexp_length (segments); i++)
    g_string_append (text, nimfx_mozc_sexp_get_text (nimfx_mozc_sexp_item (segments, i), "value"));
  g_assert_cmpstr (text->str, ==, "にほんご");
}

static void
check_words (const NimfxMozcSexp *output)
{
  g_assert_nonnull (nimfx_mozc_sexp_lookup (output, "all-candidate-words"));
}

static void
check_candidate_window (const NimfxMozcSexp *output)
{
  const NimfxMozcSexp *candidates = nimfx_mozc_get_candidate_window (output);

  g_assert_cmpint (nimfx_mozc_sexp_get_int (candidates, "size", 0), >, 0);
}

static void
check_result (const NimfxMozcSexp *output)
{
  const NimfxMozcSexp *result = nimfx_mozc_sexp_lookup (output, "result");

  g_assert_cmpstr (nimfx_mozc_sexp_get_text (result, "value"), ==, "日本語");
}

int
main (void)
{
  /* The first key also waits until Mozc has started. */
  NimfxMozcHelper *helper = nimfx_mozc_helper_new ("mozc_emacs_helper", 30000, 30000, 30000);
  NimfxMozcSession *session = nimfx_mozc_session_new (helper);
  const char *input = "nihongo";

  loop = g_main_loop_new (NULL, FALSE);
  for (const char *key = input; *key; key++)
  {
    char code[4];

    g_snprintf (code, sizeof code, "%u", (unsigned char) *key);
    send_key (session, code, key[1] == '\0' ? check_preedit : NULL);
  }
  send_key (session, "space", check_words);
  send_key (session, "space", check_candidate_window);
  send_key (session, "up", NULL);
  send_key (session, "enter", check_result);

  nimfx_mozc_session_free (session);
  nimfx_mozc_helper_free (helper);
  g_main_loop_unref (loop);
  g_print ("PASS real helper preedit and commit\n");
  return 0;
}

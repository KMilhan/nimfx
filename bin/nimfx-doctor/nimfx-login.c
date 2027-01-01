/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-login.c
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

#include "nimfx-login.h"
#include "nimfx-doctor-helpers.h"
#include <errno.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

#define EXPORT_ENVIRONMENT        NIMFX_EXPORT_ENVIRONMENT
#define LEGACY_EXPORT_ENVIRONMENT "export $(/usr/lib/systemd/user-environment-generators/30-systemd-environment-d-generator)"
/* The X11 login script of im-config understands this line. */
#define RUN_NIMFX "run_im nimfx"

typedef struct
{
  /* systemd reads this directory, for Wayland sessions. */
  gchar *environment_link;
  gchar *environment_target;
  /* Most display managers read this file in X11 sessions. */
  gchar *xprofile;
  /* The X11 login script of openSUSE reads this file instead. NULL on other
   * systems. */
  gchar *xim;
  /* The X11 login script of Fedora clears the variables, and then sets those of
   * the input method behind this link. NULL on other systems. */
  gchar *imsettings_link;
  gchar *imsettings_target;
  /* The X11 login script of Debian and Ubuntu reads this file. im-config writes it.
   * NULL on other systems. */
  gchar *xinputrc;
} LoginFiles;

static LoginFiles *
login_files_new (const gchar *system_root)
{
  LoginFiles  *files = g_new0 (LoginFiles, 1);
  const gchar *home = g_get_home_dir ();
  const gchar *config = g_get_user_config_dir ();

  g_autofree gchar *suse_script = g_strconcat (system_root, "/etc/X11/xinit/xinitrc.common", NULL);
  g_autofree gchar *suse_usr_script = g_strconcat (system_root, "/usr/etc/X11/xinit/xinitrc.common", NULL);
  g_autofree gchar *fedora_script = g_strconcat (system_root, "/etc/X11/xinit/xinitrc.d/50-xinput.sh", NULL);
  g_autofree gchar *fedora_config = g_strconcat (system_root, "/etc/X11/xinit/xinput.d/nimfx.conf", NULL);

  files->environment_link = g_build_filename (config, "environment.d", "50-input.conf", NULL);
  files->environment_target = g_strconcat (system_root, NIMFX_ENVIRONMENT_FILE, NULL);
  files->xprofile = g_build_filename (home, ".xprofile", NULL);

  if (g_file_test (suse_script, G_FILE_TEST_EXISTS) ||
      g_file_test (suse_usr_script, G_FILE_TEST_EXISTS))
    files->xim = g_build_filename (home, ".xim", NULL);

  /* A build without --with-imsettings-data has no file for imsettings. */
  if (g_file_test (fedora_script, G_FILE_TEST_EXISTS) &&
      g_file_test (fedora_config, G_FILE_TEST_EXISTS))
  {
    files->imsettings_link = g_build_filename (config, "imsettings", "xinputrc", NULL);
    files->imsettings_target = g_steal_pointer (&fedora_config);
  }

  if (nimfx_login_uses_im_config (system_root))
    files->xinputrc = g_build_filename (home, ".xinputrc", NULL);

  return files;
}

static void
login_files_free (LoginFiles *files)
{
  g_free (files->environment_link);
  g_free (files->environment_target);
  g_free (files->xprofile);
  g_free (files->xim);
  g_free (files->imsettings_link);
  g_free (files->imsettings_target);
  g_free (files->xinputrc);
  g_free (files);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LoginFiles, login_files_free)

static gboolean
is_link_to (const gchar *path,
            const gchar *target)
{
  g_autofree gchar *current = g_file_read_link (path, NULL);

  return g_strcmp0 (current, target) == 0;
}

typedef struct
{
  const gchar *path;
  const gchar *target;
  gchar       *backup;
} LinkChange;

static gboolean
back_up_choice (const gchar  *path,
                gchar       **backup)
{
  if (!g_file_test (path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK))
    return TRUE;
  if (!g_file_test (path, G_FILE_TEST_IS_REGULAR | G_FILE_TEST_IS_SYMLINK))
    return FALSE;

  *backup = back_up_file (path);
  return *backup != NULL;
}

static gboolean
make_link (const gchar *path,
           const gchar *target,
           LinkChange  *change)
{
  g_autofree gchar *dir = g_path_get_dirname (path);

  if (is_link_to (path, target))
    return TRUE;

  if (g_mkdir_with_parents (dir, 0700) != 0)
    return FALSE;

  /* Keep the old link until im-config accepts the new choice. */
  if (!back_up_choice (path, &change->backup))
    return FALSE;

  if (symlink (target, path) != 0)
  {
    if (change->backup != NULL && !g_file_test (path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK))
      g_rename (change->backup, path);
    g_clear_pointer (&change->backup, g_free);
    return FALSE;
  }

  change->path = path;
  change->target = target;
  return TRUE;
}

static void
finish_link (LinkChange *change,
             gboolean    success)
{
  if (change->path == NULL)
    return;

  if (!success && is_link_to (change->path, change->target))
  {
    if (change->backup != NULL)
      g_rename (change->backup, change->path);
    else
      g_unlink (change->path);
  }
  else if (success && change->backup != NULL && g_file_test (change->backup, G_FILE_TEST_IS_SYMLINK))
    g_unlink (change->backup);

  g_free (change->backup);
}

static void
remove_link (const gchar *path,
             const gchar *target)
{
  if (is_link_to (path, target))
    g_unlink (path);
}

static gboolean
is_line (const gchar *line,
         const gchar *expected)
{
  g_autofree gchar *text = g_strstrip (g_strdup (line));

  return strcmp (text, expected) == 0;
}

static gboolean
contents_has_line (const gchar *contents,
                   const gchar *expected)
{
  if (contents == NULL)
    return FALSE;

  g_auto(GStrv) lines = g_strsplit (contents, "\n", -1);

  for (gint i = 0; lines[i] != NULL; i++)
    if (is_line (lines[i], expected))
      return TRUE;

  return FALSE;
}

static gboolean
has_line (const gchar *path,
          const gchar *expected)
{
  g_autofree gchar *contents = NULL;

  return g_file_get_contents (path, &contents, NULL, NULL) &&
         contents_has_line (contents, expected);
}

static gboolean
has_current_export (const gchar *path)
{
  g_autofree gchar *contents = NULL;

  return g_file_get_contents (path, &contents, NULL, NULL) &&
         contents_has_line (contents, EXPORT_ENVIRONMENT) &&
         !contents_has_line (contents, LEGACY_EXPORT_ENVIRONMENT);
}

static gboolean
is_export_line (const gchar *line)
{
  return is_line (line, EXPORT_ENVIRONMENT) || is_line (line, LEGACY_EXPORT_ENVIRONMENT);
}

typedef struct
{
  const gchar *path;
  gboolean     created;
  gboolean     replaced;
  gsize        length;
  gchar       *original;
  GString     *expected;
} ProfileChange;

static gboolean
add_export_line (const gchar   *path,
                 ProfileChange *change)
{
  g_autofree gchar             *contents = NULL;
  g_autofree gchar             *text = NULL;
  g_autoptr(GFile)              file = g_file_new_for_path (path);
  g_autoptr(GFileOutputStream)  stream = NULL;
  gboolean                      ends_in_line;
  gboolean                      success;
  gsize                         written = 0;

  if (!g_file_get_contents (path, &contents, &change->length, NULL) &&
      g_file_test (path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK))
    return FALSE;

  gboolean has_export = contents_has_line (contents, EXPORT_ENVIRONMENT);

  if (contents_has_line (contents, LEGACY_EXPORT_ENVIRONMENT))
  {
    g_auto(GStrv)      lines = g_strsplit (contents, "\n", -1);
    g_autoptr(GString) updated = g_string_new (NULL);

    for (gint i = 0; lines[i] != NULL; i++)
    {
      if (is_line (lines[i], LEGACY_EXPORT_ENVIRONMENT))
      {
        /* Keep an existing export in place relative to the user's commands. */
        if (has_export)
          continue;
        g_string_append (updated, EXPORT_ENVIRONMENT);
        has_export = TRUE;
      }
      else
      {
        g_string_append (updated, lines[i]);
      }

      if (lines[i + 1] != NULL)
        g_string_append_c (updated, '\n');
    }

    if (!g_file_replace_contents (file, updated->str, updated->len, NULL, FALSE,
                                  G_FILE_CREATE_NONE, NULL, NULL, NULL))
      return FALSE;

    change->path     = path;
    change->replaced = TRUE;
    change->original = g_steal_pointer (&contents);
    change->expected = g_steal_pointer (&updated);
    return TRUE;
  }

  if (has_export)
    return TRUE;

  ends_in_line = contents != NULL && *contents != '\0' && !g_str_has_suffix (contents, "\n");
  text = g_strconcat (ends_in_line ? "\n" : "", EXPORT_ENVIRONMENT, "\n", NULL);
  stream = g_file_append_to (file, G_FILE_CREATE_NONE, NULL, NULL);
  if (stream == NULL)
    return FALSE;

  change->path = path;
  change->created = contents == NULL;
  success = g_output_stream_write_all (G_OUTPUT_STREAM (stream), text, strlen (text), &written, NULL, NULL) &&
            g_output_stream_close (G_OUTPUT_STREAM (stream), NULL, NULL);
  change->expected = g_string_new_len (contents, change->length);
  g_string_append_len (change->expected, text, written);
  return success;
}

static void
finish_profile (ProfileChange *change,
                gboolean       success)
{
  g_autoptr(GString) expected = change->expected;
  g_autofree gchar  *original = change->original;
  g_autofree gchar  *current = NULL;
  gsize              length;

  /* Another program may have edited this file while im-config was running. */
  if (success || change->path == NULL ||
      !g_file_get_contents (change->path, &current, &length, NULL) ||
      length != expected->len || memcmp (current, expected->str, length) != 0)
    return;

  if (change->created)
    g_unlink (change->path);
  else if (change->replaced)
  {
    g_autoptr(GFile)  file = g_file_new_for_path (change->path);
    g_autoptr(GError) error = NULL;

    if (!g_file_replace_contents (file, original, change->length, NULL, FALSE,
                                  G_FILE_CREATE_NONE, NULL, NULL, &error))
      g_warning ("Failed to restore %s: %s", change->path, error->message);
  }
  else if (truncate (change->path, change->length) != 0)
    g_warning ("Failed to restore %s: %s", change->path, g_strerror (errno));
}

/* Deletes the file if nothing else is left in it. */
static void
remove_export_line (const gchar *path)
{
  g_autofree gchar  *contents = NULL;
  g_auto(GStrv)      lines = NULL;
  g_autoptr(GString) rest = g_string_new (NULL);
  g_autoptr(GFile)   file = g_file_new_for_path (path);
  g_autoptr(GError)  error = NULL;

  if (!g_file_get_contents (path, &contents, NULL, NULL) ||
      (!contents_has_line (contents, EXPORT_ENVIRONMENT) &&
       !contents_has_line (contents, LEGACY_EXPORT_ENVIRONMENT)))
    return;

  lines = g_strsplit (contents, "\n", -1);

  for (gint i = 0; lines[i] != NULL; i++)
  {
    if (is_export_line (lines[i]))
      continue;

    g_string_append (rest, lines[i]);

    if (lines[i + 1] != NULL)
      g_string_append_c (rest, '\n');
  }

  /* Unlike g_file_set_contents(), this writes through a symbolic link. */
  if (!g_file_replace_contents (file, rest->str, rest->len, NULL, FALSE,
                                G_FILE_CREATE_NONE, NULL, NULL, &error))
    g_warning ("Failed to change %s: %s", path, error->message);
  else if (rest->len == 0)
    g_unlink (path);
}

static gboolean
run_im_config (const gchar *path)
{
  const gchar *const argv[] = { "im-config", "-n", "nimfx", NULL };
  g_autofree gchar  *output = run_program (argv);

  return output != NULL && has_line (path, RUN_NIMFX);
}

static gboolean
select_in_im_config (const gchar *path)
{
  g_autofree gchar  *backup = NULL;

  if (has_line (path, RUN_NIMFX))
    return TRUE;

  if (!back_up_choice (path, &backup))
    return FALSE;

  /* im-config may fail after truncating its file. Let it check the signature
   * on a copy and keep the original if it was a custom file. */
  if (backup != NULL && !g_file_test (backup, G_FILE_TEST_IS_SYMLINK))
  {
    g_autoptr(GFile) original = g_file_new_for_path (backup);
    g_autoptr(GFile) copy = g_file_new_for_path (path);

    if (!g_file_copy (original, copy, G_FILE_COPY_NONE, NULL, NULL, NULL, NULL))
    {
      g_rename (backup, path);
      return FALSE;
    }

    if (run_im_config (path))
    {
      g_unlink (backup);
      return TRUE;
    }

    g_unlink (path);
  }

  if (run_im_config (path))
    return TRUE;

  if (backup != NULL)
    g_rename (backup, path);
  else
    g_unlink (path);
  return FALSE;
}

/* "REMOVE" deletes the file, even if the user wrote it. The second line of "-m" is the
 * choice in this file, and "custom" for a file of the user. */
static void
deselect_in_im_config (void)
{
  const gchar *const show[] = { "im-config", "-m", NULL };
  const gchar *const remove[] = { "im-config", "-n", "REMOVE", NULL };
  g_autofree gchar  *output = run_program (show);
  g_auto(GStrv)      lines = g_strsplit (output ? output : "", "\n", 3);

  if (g_strv_length (lines) > 1 && strcmp (lines[1], "nimfx") == 0)
    g_free (run_program (remove));
}

/* A build without --with-im-config-data does not tell im-config about Nimfx. */
gboolean
nimfx_login_uses_im_config (const gchar *system_root)
{
  g_autofree gchar *data = g_strconcat (system_root, "/usr/share/im-config/data/23_nimfx.conf", NULL);

  return g_file_test (data, G_FILE_TEST_EXISTS) && has_program ("im-config");
}

gboolean
nimfx_login_is_selected (const gchar *system_root)
{
  g_autoptr(LoginFiles) files = login_files_new (system_root);

  return is_link_to (files->environment_link, files->environment_target) &&
         has_current_export (files->xprofile) &&
         (files->xim == NULL || has_current_export (files->xim)) &&
         (files->imsettings_link == NULL ||
          is_link_to (files->imsettings_link, files->imsettings_target)) &&
         (files->xinputrc == NULL || has_line (files->xinputrc, RUN_NIMFX));
}

gboolean
nimfx_login_select (const gchar *system_root)
{
  g_autoptr(LoginFiles) files = login_files_new (system_root);
  ProfileChange         xprofile = { 0 }, xim = { 0 };
  LinkChange            imsettings = { 0 }, environment = { 0 };
  gboolean              success;

  /* A link to a missing file would leave the session without variables. */
  if (!g_file_test (files->environment_target, G_FILE_TEST_EXISTS))
    return FALSE;

  success = add_export_line (files->xprofile, &xprofile) &&
            (files->xim == NULL || add_export_line (files->xim, &xim)) &&
            (files->imsettings_link == NULL ||
             make_link (files->imsettings_link, files->imsettings_target, &imsettings)) &&
            make_link (files->environment_link, files->environment_target, &environment) &&
            (files->xinputrc == NULL || select_in_im_config (files->xinputrc));

  finish_link (&environment, success);
  finish_link (&imsettings, success);
  finish_profile (&xim, success);
  finish_profile (&xprofile, success);

  return success;
}

void
nimfx_login_deselect (const gchar *system_root)
{
  g_autoptr(LoginFiles) files = login_files_new (system_root);

  /* The line stays in .xprofile, because it also loads the other files in
   * environment.d. In .xim it would hide the input method of the system. */
  remove_link (files->environment_link, files->environment_target);

  if (files->xim != NULL)
    remove_export_line (files->xim);

  if (files->imsettings_link != NULL)
    remove_link (files->imsettings_link, files->imsettings_target);

  if (files->xinputrc != NULL)
    deselect_in_im_config ();
}

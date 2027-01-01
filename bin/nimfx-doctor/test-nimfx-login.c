/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * test-nimfx-login.c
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
#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <unistd.h>

#define EXPORT_LINE NIMFX_EXPORT_ENVIRONMENT "\n"
#define LEGACY_LINE "export $(/usr/lib/systemd/user-environment-generators/30-systemd-environment-d-generator)\n"

static gboolean disk_is_full;

/* Replaces the function of the C library in this program. */
int
symlink (const char *target,
         const char *path)
{
  if (disk_is_full)
  {
    errno = ENOSPC;
    return -1;
  }

  return symlinkat (target, AT_FDCWD, path);
}

static void
remove_tree (const gchar *path)
{
  g_autoptr(GDir) dir = g_dir_open (path, 0, NULL);
  const gchar    *name;

  while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
  {
    g_autofree gchar *child = g_build_filename (path, name, NULL);

    if (g_file_test (child, G_FILE_TEST_IS_DIR) && !g_file_test (child, G_FILE_TEST_IS_SYMLINK))
      remove_tree (child);
    else
      g_unlink (child);
  }

  g_rmdir (path);
}

static void
write_file (const gchar *dir,
            const gchar *name,
            const gchar *contents)
{
  g_autofree gchar *path = g_build_filename (dir, name, NULL);
  g_autofree gchar *parent = g_path_get_dirname (path);
  GError           *error = NULL;

  g_assert_cmpint (g_mkdir_with_parents (parent, 0700), ==, 0);
  g_file_set_contents (path, contents, -1, &error);
  g_assert_no_error (error);
}

static void
assert_file (const gchar *dir,
             const gchar *name,
             const gchar *expected)
{
  g_autofree gchar *path = g_build_filename (dir, name, NULL);
  g_autofree gchar *contents = NULL;

  g_file_get_contents (path, &contents, NULL, NULL);
  g_assert_cmpstr (contents, ==, expected);
}

/* expected is a path below root, or NULL if there must be no link. */
static void
assert_link (const gchar *root,
             const gchar *dir,
             const gchar *name,
             const gchar *expected)
{
  g_autofree gchar *path = g_build_filename (dir, name, NULL);
  g_autofree gchar *target = g_file_read_link (path, NULL);
  g_autofree gchar *expected_path = expected ? g_strconcat (root, expected, NULL) : NULL;

  g_assert_cmpstr (target, ==, expected_path);
}

/* The test runs with empty home and configuration directories, and finds only the
 * programs below root. */
static gchar *
make_system_root (void)
{
  GError           *error = NULL;
  gchar            *root = g_dir_make_tmp ("nimfx-login-test-XXXXXX", &error);
  g_autofree gchar *programs = g_build_filename (root, "bin", NULL);

  g_assert_no_error (error);
  g_assert_cmpint (g_mkdir_with_parents (g_get_home_dir (), 0700), ==, 0);
  g_setenv ("HOME", g_get_home_dir (), TRUE);
  g_setenv ("PATH", programs, TRUE);
  write_file (root, "etc/input.d/nimfx.conf", "GTK_IM_MODULE=nimfx\n");
  return root;
}

static void
test_login_common (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *home = g_get_home_dir ();
  const gchar      *config = g_get_user_config_dir ();

  write_file (home, ".xprofile", "export FOO=1\n");
  g_assert_false (nimfx_login_is_selected (root));

  /* The second call must not add the line again. */
  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_is_selected (root));
  assert_link (root, config, "environment.d/50-input.conf", "/etc/input.d/nimfx.conf");
  assert_file (home, ".xprofile", "export FOO=1\n" EXPORT_LINE);

  /* Other systems do not read these files. */
  assert_file (home, ".xim", NULL);
  assert_link (root, config, "imsettings/xinputrc", NULL);

  nimfx_login_deselect (root);
  g_assert_false (nimfx_login_is_selected (root));
  assert_link (root, config, "environment.d/50-input.conf", NULL);
  assert_file (home, ".xprofile", "export FOO=1\n" EXPORT_LINE);

  remove_tree (root);
}

static void
test_login_last_line (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *home = g_get_home_dir ();

  write_file (home, ".xprofile", "export FOO=1");
  g_assert_true (nimfx_login_select (root));
  assert_file (home, ".xprofile", "export FOO=1\n" EXPORT_LINE);

  write_file (home, ".xprofile", "");
  g_assert_true (nimfx_login_select (root));
  assert_file (home, ".xprofile", EXPORT_LINE);

  remove_tree (root);
}

static void
test_login_replaces_nimf (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *config = g_get_user_config_dir ();
  g_autofree gchar *link = g_build_filename (config, "environment.d", "50-input.conf", NULL);
  g_autofree gchar *nimf = g_strconcat (root, "/etc/input.d/nimf.conf", NULL);

  /* The file of nimf can stay after nimf is removed. */
  write_file (root, "etc/input.d/nimf.conf", "GTK_IM_MODULE=nimf\n");
  write_file (g_get_home_dir (), ".xprofile", EXPORT_LINE);
  write_file (config, "environment.d/other.conf", "FOO=1\n");
  g_assert_cmpint (symlink (nimf, link), ==, 0);
  g_assert_false (nimfx_login_is_selected (root));

  /* This keeps what other programs selected. */
  nimfx_login_deselect (root);
  assert_link (root, config, "environment.d/50-input.conf", "/etc/input.d/nimf.conf");

  g_assert_true (nimfx_login_select (root));
  assert_link (root, config, "environment.d/50-input.conf", "/etc/input.d/nimfx.conf");
  assert_file (config, "environment.d/other.conf", "FOO=1\n");

  /* When the file of nimf goes, its link stays. */
  g_assert_cmpint (g_unlink (link), ==, 0);
  g_assert_cmpint (g_unlink (nimf), ==, 0);
  g_assert_cmpint (symlink (nimf, link), ==, 0);
  g_assert_true (nimfx_login_select (root));
  assert_link (root, config, "environment.d/50-input.conf", "/etc/input.d/nimfx.conf");

  remove_tree (root);
}

static void
test_login_fedora (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *config = g_get_user_config_dir ();

  /* Without its configuration for imsettings, Nimfx ignores imsettings. */
  write_file (root, "etc/X11/xinit/xinitrc.d/50-xinput.sh", "");
  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_is_selected (root));

  write_file (root, "etc/X11/xinit/xinput.d/nimfx.conf", "GTK_IM_MODULE=nimfx\n");
  g_assert_false (nimfx_login_is_selected (root));

  write_file (config, "imsettings/xinputrc", "GTK_IM_MODULE=mine\n");
  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_is_selected (root));
  assert_link (root, config, "imsettings/xinputrc", "/etc/X11/xinit/xinput.d/nimfx.conf");
  assert_file (config, "imsettings/xinputrc.bak", "GTK_IM_MODULE=mine\n");

  nimfx_login_deselect (root);
  assert_link (root, config, "imsettings/xinputrc", NULL);

  /* An earlier backup stays. */
  write_file (config, "imsettings/xinputrc", "GTK_IM_MODULE=other\n");
  g_assert_true (nimfx_login_select (root));
  assert_file (config, "imsettings/xinputrc.bak", "GTK_IM_MODULE=mine\n");
  assert_file (config, "imsettings/xinputrc.bak.1", "GTK_IM_MODULE=other\n");

  remove_tree (root);
}

static void
test_login_opensuse (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *home = g_get_home_dir ();
  g_autofree gchar *xim = g_build_filename (home, ".xim", NULL);

  write_file (root, "usr/etc/X11/xinit/xinitrc.common", "");
  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_is_selected (root));
  assert_file (home, ".xim", EXPORT_LINE);

  /* An empty .xim would still hide the input method of the system. */
  nimfx_login_deselect (root);
  assert_file (home, ".xim", NULL);

  write_file (home, ".xim", "export FOO=1\n");
  g_assert_true (nimfx_login_select (root));
  assert_file (home, ".xim", "export FOO=1\n" EXPORT_LINE);
  nimfx_login_deselect (root);
  assert_file (home, ".xim", "export FOO=1\n");

  /* A dotfile manager keeps the file itself somewhere else. */
  g_assert_cmpint (g_unlink (xim), ==, 0);
  g_assert_cmpint (symlink ("dotfiles/xim", xim), ==, 0);
  write_file (home, "dotfiles/xim", "export FOO=1\n");
  g_assert_true (nimfx_login_select (root));
  nimfx_login_deselect (root);
  g_assert_true (g_file_test (xim, G_FILE_TEST_IS_SYMLINK));
  assert_file (home, "dotfiles/xim", "export FOO=1\n");

  write_file (home, "dotfiles/xim", "");
  g_assert_true (nimfx_login_select (root));
  nimfx_login_deselect (root);
  assert_file (home, "dotfiles/xim", "");
  assert_file (home, ".xim", NULL);

  remove_tree (root);
}

#define SIGNATURE "# im-config signature: 07721f553dfa7608403dc584e365b7d8  -"

/* This behaves like im-config 0.62. A file without its signature is "custom". */
#define IM_CONFIG \
  "#!/bin/sh\n" \
  "PATH=/usr/bin:/bin\n" \
  "file=$HOME/.xinputrc\n" \
  "data=${0%/bin/im-config}/usr/share/im-config/data\n" \
  "choice=missing\n" \
  "if [ -e \"$file\" ]; then\n" \
  "  choice=$(sed -n 's/^run_im //p' \"$file\")\n" \
  "  grep -q '^# im-config signature' \"$file\" || choice=custom\n" \
  "fi\n" \
  "case $1 in\n" \
  "-m) printf '%s\\n' default \"$choice\" nimfx '' nimfx ;;\n" \
  "-n)\n" \
  "  if [ \"$2\" = REMOVE ]; then rm \"$file\"; exit; fi\n" \
  "  if [ \"$choice\" = custom ] || [ ! -e \"$data/23_$2.conf\" ]; then exit 1; fi\n" \
  "  printf 'run_im %s\\n%s\\n' \"$2\" '" SIGNATURE "' > \"$file\"\n" \
  "  ;;\n" \
  "esac\n"

static void
test_login_debian (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *home = g_get_home_dir ();
  g_autofree gchar *program = g_build_filename (root, "bin", "im-config", NULL);

  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_is_selected (root));

  /* A build without --with-im-config-data does not tell im-config about Nimfx. */
  write_file (root, "bin/im-config", IM_CONFIG);
  g_assert_cmpint (g_chmod (program, 0755), ==, 0);
  g_assert_true (nimfx_login_is_selected (root));
  g_assert_true (nimfx_login_select (root));
  assert_file (home, ".xinputrc", NULL);

  write_file (root, "usr/share/im-config/data/23_nimfx.conf", "");
  g_assert_false (nimfx_login_is_selected (root));

  write_file (home, ".xinputrc", "run_im nimf\n" SIGNATURE "\n");
  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_is_selected (root));
  assert_file (home, ".xinputrc", "run_im nimfx\n" SIGNATURE "\n");

  nimfx_login_deselect (root);
  g_assert_false (nimfx_login_is_selected (root));
  assert_file (home, ".xinputrc", NULL);

  /* What other programs selected stays. */
  write_file (home, ".xinputrc", "run_im ibus\n" SIGNATURE "\n");
  nimfx_login_deselect (root);
  assert_file (home, ".xinputrc", "run_im ibus\n" SIGNATURE "\n");

  /* The user can also write this file. */
  write_file (home, ".xinputrc", "export FOO=1\nrun_im nimfx\n");
  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_is_selected (root));
  assert_file (home, ".xinputrc", "export FOO=1\nrun_im nimfx\n");
  nimfx_login_deselect (root);
  assert_file (home, ".xinputrc", "export FOO=1\nrun_im nimfx\n");
  assert_file (home, ".xinputrc.bak", NULL);

  write_file (home, ".xinputrc", "export GTK_IM_MODULE=mine\n");
  nimfx_login_deselect (root);
  assert_file (home, ".xinputrc", "export GTK_IM_MODULE=mine\n");
  g_assert_true (nimfx_login_select (root));
  assert_file (home, ".xinputrc", "run_im nimfx\n" SIGNATURE "\n");
  assert_file (home, ".xinputrc.bak", "export GTK_IM_MODULE=mine\n");

  remove_tree (root);
}

/* .xprofile is a directory here, because root can write to a read-only file. */
static void
test_login_failure (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *config = g_get_user_config_dir ();

  write_file (g_get_home_dir (), ".xprofile/file", "");
  write_file (config, "environment.d/50-input.conf", "GTK_IM_MODULE=mine\n");
  g_assert_false (nimfx_login_select (root));
  nimfx_login_deselect (root);
  assert_file (config, "environment.d/50-input.conf", "GTK_IM_MODULE=mine\n");

  remove_tree (root);
}

static void
test_login_im_config_failure (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *home = g_get_home_dir ();
  const gchar      *config = g_get_user_config_dir ();
  g_autofree gchar *program = g_build_filename (root, "bin", "im-config", NULL);
  g_autofree gchar *link = g_build_filename (config, "environment.d", "50-input.conf", NULL);
  g_autofree gchar *old = g_strconcat (root, "/etc/input.d/fcitx5.conf", NULL);

  write_file (root, "usr/share/im-config/data/23_nimfx.conf", "");
  write_file (root, "bin/im-config", "#!/bin/sh\nexit 1\n");
  g_assert_cmpint (g_chmod (program, 0755), ==, 0);
  write_file (home, ".xinputrc", "run_im fcitx5\n");
  write_file (root, "etc/input.d/fcitx5.conf", "GTK_IM_MODULE=fcitx\n");
  write_file (config, "environment.d/50-input.conf.bak", "EDITOR=vim\n");
  g_assert_cmpint (symlink (old, link), ==, 0);

  g_assert_false (nimfx_login_select (root));
  assert_link (root, config, "environment.d/50-input.conf", "/etc/input.d/fcitx5.conf");
  assert_file (home, ".xprofile", NULL);
  assert_file (home, ".xinputrc", "run_im fcitx5\n");

  g_assert_cmpint (g_unlink (link), ==, 0);
  write_file (config, "environment.d/50-input.conf", "PATH=/opt/tools/bin:$PATH\n");
  write_file (home, ".xprofile", "export FOO=1");
  g_assert_false (nimfx_login_select (root));
  assert_file (config, "environment.d/50-input.conf", "PATH=/opt/tools/bin:$PATH\n");
  assert_file (config, "environment.d/50-input.conf.bak", "EDITOR=vim\n");
  assert_file (config, "environment.d/50-input.conf.bak.1", NULL);
  assert_file (home, ".xprofile", "export FOO=1");
  assert_file (home, ".xinputrc", "run_im fcitx5\n");

  g_assert_cmpint (g_unlink (link), ==, 0);
  g_assert_cmpint (g_unlink (old), ==, 0);
  g_assert_cmpint (symlink (old, link), ==, 0);
  write_file (home, ".xinputrc.bak", "run_im ibus\n");
  write_file (root, "bin/im-config",
              "#!/bin/sh\n"
              "echo 'run_im nimfx' > \"$HOME/.xinputrc\"\n"
              "echo 'export NEW=1' > \"$HOME/.xprofile\"\n"
              "exit 1\n");
  g_assert_cmpint (g_chmod (program, 0755), ==, 0);
  g_assert_false (nimfx_login_select (root));
  assert_link (root, config, "environment.d/50-input.conf", "/etc/input.d/fcitx5.conf");
  assert_file (home, ".xprofile", "export NEW=1\n");
  assert_file (home, ".xinputrc", "run_im fcitx5\n");
  assert_file (home, ".xinputrc.bak", "run_im ibus\n");
  assert_file (home, ".xinputrc.bak.1", NULL);

  remove_tree (root);
}

/* The file of the user must not stay behind under another name. */
static void
test_login_full_disk (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *config = g_get_user_config_dir ();

  write_file (config, "environment.d/50-input.conf", "GTK_IM_MODULE=mine\n");
  disk_is_full = TRUE;
  g_assert_false (nimfx_login_select (root));
  disk_is_full = FALSE;
  assert_file (config, "environment.d/50-input.conf", "GTK_IM_MODULE=mine\n");
  assert_file (config, "environment.d/50-input.conf.bak", NULL);
  assert_file (g_get_home_dir (), ".xprofile", NULL);

  remove_tree (root);
}

static void
test_login_not_installed (void)
{
  g_autofree gchar *root = make_system_root ();
  g_autofree gchar *conf = g_build_filename (root, "etc", "input.d", "nimfx.conf", NULL);

  g_assert_cmpint (g_unlink (conf), ==, 0);
  g_assert_false (nimfx_login_select (root));
  assert_link (root, g_get_user_config_dir (), "environment.d/50-input.conf", NULL);

  remove_tree (root);
}

static void
test_login_legacy_upgrade (void)
{
  g_autofree gchar *root    = make_system_root ();
  const gchar      *home    = g_get_home_dir ();
  const gchar      *initial = "export FOO=1\n" LEGACY_LINE;

  write_file (home, ".xprofile", initial);

  /* Legacy unquoted export line is upgraded cleanly without duplication. */
  g_assert_false (nimfx_login_is_selected (root));
  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_is_selected (root));
  assert_file (home, ".xprofile", "export FOO=1\n" EXPORT_LINE);

  /* Deselect on openSUSE removes legacy export line too. */
  write_file (root, "usr/etc/X11/xinit/xinitrc.common", "");
  write_file (home, ".xim", initial);
  nimfx_login_deselect (root);
  assert_file (home, ".xim", "export FOO=1\n");

  remove_tree (root);
}

static void
test_login_mixed_exports (void)
{
  g_autofree gchar *root = make_system_root ();
  const gchar      *home = g_get_home_dir ();

  write_file (root, "usr/etc/X11/xinit/xinitrc.common", "");
  g_assert_true (nimfx_login_select (root));
  write_file (home, ".xprofile", LEGACY_LINE "export FOO=1\n" EXPORT_LINE);
  g_assert_false (nimfx_login_is_selected (root));
  g_assert_true (nimfx_login_select (root));
  assert_file (home, ".xprofile", "export FOO=1\n" EXPORT_LINE);

  write_file (home, ".xim", EXPORT_LINE "export BAR=2\n" LEGACY_LINE);
  g_assert_false (nimfx_login_is_selected (root));
  g_assert_true (nimfx_login_select (root));
  g_assert_true (nimfx_login_is_selected (root));
  assert_file (home, ".xim", EXPORT_LINE "export BAR=2\n");

  remove_tree (root);
}

static gchar *original_path;

static void
test_export_environment_snippet (void)
{
  const gchar *const orig_gen =
    "/usr/lib/systemd/user-environment-generators/30-systemd-environment-d-generator";
  g_autofree gchar *saved_path = g_strdup (g_getenv ("PATH"));
  g_autofree gchar *tmpdir   = g_dir_make_tmp ("nimfx-export-env-XXXXXX", NULL);
  g_autofree gchar *gen      = g_build_filename (tmpdir, "gen", NULL);
  g_autofree gchar *marker   = g_build_filename (tmpdir, "ran", NULL);
  g_autofree gchar *globfile = g_build_filename (tmpdir, "globmatch.txt", NULL);
  g_auto(GStrv)     parts    = g_strsplit (NIMFX_EXPORT_ENVIRONMENT, orig_gen, -1);
  g_autofree gchar *snippet  = g_strjoinv (gen, parts);
  g_autofree gchar *script   = NULL;
  g_autofree gchar *out      = NULL;
  g_autofree gchar *err      = NULL;
  gint              status   = 0;
  g_autoptr(GError) error    = NULL;

  g_assert_true (g_file_set_contents (globfile, "x", -1, &error));
  g_assert_no_error (error);
  g_assert_true (g_file_set_contents (
    gen,
    "#!/bin/sh\n"
    "printf 'GTK_IM_MODULE=\"nimfx\"\\nSPACED=\"a b\"\\nGLOB=\"*\"\\n'\n",
    -1, &error));
  g_assert_no_error (error);
  g_assert_cmpint (g_chmod (gen, 0755), ==, 0);

  g_setenv ("PATH", original_path, TRUE);
  /* Case 1: set -a initially OFF stays OFF; values are preserved without splitting or globbing. */
  script = g_strdup_printf (
    "set +a; cd '%s'; %s; "
    "case $- in *a*) echo ALLEXPORT=ON;; *) echo ALLEXPORT=OFF;; esac; "
    "sh -c 'printf \"%%s|%%s|%%s\\n\" \"$GTK_IM_MODULE\" \"$SPACED\" \"$GLOB\"'",
    tmpdir, snippet);
  g_assert_true (g_spawn_sync (NULL, (gchar *[]) { "/bin/sh", "-c", script, NULL },
                               NULL, 0, NULL, NULL, &out, &err, &status, &error));
  g_assert_no_error (error);
  g_assert_true (g_spawn_check_wait_status (status, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (err, ==, "");
  g_assert_cmpstr (out, ==, "ALLEXPORT=OFF\nnimfx|a b|*\n");
  g_clear_pointer (&out, g_free);
  g_clear_pointer (&err, g_free);
  g_clear_pointer (&script, g_free);

  /* Case 2: set -a initially ON stays ON. */
  script = g_strdup_printf (
    "set -a; cd '%s'; %s; "
    "case $- in *a*) echo ALLEXPORT=ON;; *) echo ALLEXPORT=OFF;; esac; "
    "sh -c 'printf \"%%s|%%s|%%s\\n\" \"$GTK_IM_MODULE\" \"$SPACED\" \"$GLOB\"'",
    tmpdir, snippet);
  g_assert_true (g_spawn_sync (NULL, (gchar *[]) { "/bin/sh", "-c", script, NULL },
                               NULL, 0, NULL, NULL, &out, &err, &status, &error));
  g_assert_no_error (error);
  g_assert_true (g_spawn_check_wait_status (status, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (out, ==, "ALLEXPORT=ON\nnimfx|a b|*\n");
  g_clear_pointer (&out, g_free);
  g_clear_pointer (&err, g_free);
  g_clear_pointer (&script, g_free);

  /* Case 3: non-executable generator is skipped cleanly. */
  g_autofree gchar *noexec_body = g_strdup_printf ("#!/bin/sh\ntouch '%s'\n", marker);
  g_assert_true (g_file_set_contents (gen, noexec_body, -1, &error));
  g_assert_no_error (error);
  g_assert_cmpint (g_chmod (gen, 0644), ==, 0);
  g_assert_true (g_spawn_sync (NULL, (gchar *[]) { "/bin/sh", "-c", snippet, NULL },
                               NULL, 0, NULL, NULL, &out, &err, &status, &error));
  g_assert_no_error (error);
  g_assert_true (g_spawn_check_wait_status (status, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (err, ==, "");
  g_assert_false (g_file_test (marker, G_FILE_TEST_EXISTS));
  g_setenv ("PATH", saved_path, TRUE);
  g_clear_pointer (&out, g_free);
  g_clear_pointer (&err, g_free);

  /* Case 4: missing generator exits 0 with empty stderr. */
  g_assert_cmpint (g_unlink (gen), ==, 0);
  g_assert_true (g_spawn_sync (NULL, (gchar *[]) { "/bin/sh", "-c", snippet, NULL },
                               NULL, 0, NULL, NULL, &out, &err, &status, &error));
  g_assert_no_error (error);
  g_assert_true (g_spawn_check_wait_status (status, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (err, ==, "");

  remove_tree (tmpdir);
}

static void
test_login_legacy_dedup_rollback_and_xim (void)
{
  g_autofree gchar *root    = make_system_root ();
  const gchar      *home    = g_get_home_dir ();
  const gchar      *duped   = "export FOO=1\n" LEGACY_LINE "export BAR=2\n" LEGACY_LINE;
  const gchar      *single  = "export FOO=1\n" LEGACY_LINE;
  g_autofree gchar *program = g_build_filename (root, "bin", "im-config", NULL);

  /* Duplicate legacy lines are upgraded and deduplicated to one EXPORT_LINE. */
  write_file (home, ".xprofile", duped);
  g_assert_true (nimfx_login_select (root));
  assert_file (home, ".xprofile", "export FOO=1\n" EXPORT_LINE "export BAR=2\n");

  /* Rollback on failure restores the legacy line byte-for-byte. */
  nimfx_login_deselect (root);
  write_file (home, ".xprofile", single);
  disk_is_full = TRUE;
  g_assert_false (nimfx_login_select (root));
  disk_is_full = FALSE;
  assert_file (home, ".xprofile", single);

  /* Concurrent edit during a failing im-config call is preserved. */
  write_file (root, "usr/share/im-config/data/23_nimfx.conf", "");
  write_file (root, "bin/im-config",
              "#!/bin/sh\n"
              "echo 'export EDITED=1' > \"$HOME/.xprofile\"\n"
              "exit 1\n");
  g_assert_cmpint (g_chmod (program, 0755), ==, 0);
  g_assert_false (nimfx_login_select (root));
  assert_file (home, ".xprofile", "export EDITED=1\n");

  /* openSUSE .xim containing only the legacy line is removed on deselect. */
  write_file (root, "usr/etc/X11/xinit/xinitrc.common", "");
  write_file (home, ".xim", LEGACY_LINE);
  nimfx_login_deselect (root);
  assert_file (home, ".xim", NULL);

  remove_tree (root);
}

int
main (int argc, char **argv)
{
  original_path = g_strdup (g_getenv ("PATH"));
  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

  g_test_add_func ("/login/common", test_login_common);
  g_test_add_func ("/login/last_line", test_login_last_line);
  g_test_add_func ("/login/replaces_nimf", test_login_replaces_nimf);
  g_test_add_func ("/login/debian", test_login_debian);
  g_test_add_func ("/login/im_config_failure", test_login_im_config_failure);
  g_test_add_func ("/login/fedora", test_login_fedora);
  g_test_add_func ("/login/opensuse", test_login_opensuse);
  g_test_add_func ("/login/failure", test_login_failure);
  g_test_add_func ("/login/full_disk", test_login_full_disk);
  g_test_add_func ("/login/not_installed", test_login_not_installed);
  g_test_add_func ("/login/legacy_upgrade", test_login_legacy_upgrade);
  g_test_add_func ("/login/mixed_exports", test_login_mixed_exports);
  g_test_add_func ("/login/export_environment_snippet", test_export_environment_snippet);
  g_test_add_func ("/login/legacy_dedup_rollback_and_xim", test_login_legacy_dedup_rollback_and_xim);

  gint status = g_test_run ();
  g_free (original_path);
  return status;
}

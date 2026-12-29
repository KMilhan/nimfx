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
  g_autofree gchar *root = make_system_root ();
  const gchar      *home = g_get_home_dir ();
  const gchar      *legacy =
    "export $(/usr/lib/systemd/user-environment-generators/30-systemd-environment-d-generator)\n";

  g_autofree gchar *initial = g_strconcat ("export FOO=1\n", legacy, NULL);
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

int
main (int argc, char **argv)
{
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

  return g_test_run ();
}

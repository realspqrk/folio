#pragma once

#include <QStringList>

class QGuiApplication;
class QTextStream;

// `folio bookmarks …`: the bookmarks bar from a terminal. Lists, shows and
// finds bookmarks, adds them and folders of them, renames, repoints, moves
// and removes them, through the same model the bar uses, so every change is
// made under its lock and open windows follow it at once. `args` are what
// follows "bookmarks". Returns the exit code: 0 done, 1 refused or not
// found, 2 not understood. `home` and `cwd` are for tests.
int bookmarksCommand(const QStringList &args, QTextStream &out, QTextStream &err,
                     const QString &home = {}, const QString &cwd = {});

// `folio bookmarks …` from main(): the app made headless, with `setUp`'s
// names (which decide where the bookmarks are kept), on stdout and stderr.
int bookmarksCommand(int argc, char **argv, void (*setUp)(QGuiApplication &));

# Known traps

## TOC
- [Qt Quick drag and drop](#qt-quick-drag-and-drop)
- [Qt Quick menus and popups](#qt-quick-menus-and-popups)
- [Offscreen e2e harness](#offscreen-e2e-harness)
- [Misc](#misc)

## Qt Quick drag and drop
- `MouseArea.drag.smoothed` (default true) makes the target lag the pointer by the distance moved
  before the drag started: drops land one chip off. Use `drag.smoothed: false`.
- Set `Drag.hotSpot` to the press point (`onPressed`), not the item centre, or drop zones are
  computed off-pointer.
- A dragged child of a `Row` draws under later siblings: raise the chip's `z` while dragging.
- A drop marker inside the target chip draws under the dragged copy (raised `z`): the bar's
  insertion mark lives on `Overlay.overlay`, above it. The copy is opaque, or the chips under it
  show through and the names run together.
- Never declare `property … position` on a `DropArea` (or any type with a `positionChanged(arg)` signal):
  the property's own `positionChanged()` hides it and handlers get no event ("Cannot read property 'y'").

## Qt Quick menus and popups
- A child that assigns a property its parent binds (`picker.folderId = …`) breaks the binding;
  emit a signal (`chosen(id)`) instead.
- `Menu.popup()` without a position uses `QCursor::pos()`; pass `popup(anchor, x, y)` from the
  mouse event (also needed offscreen, where the cursor never moves).
- Shortcuts outside the topmost popup that closes on Escape are blocked (`isBlockedByPopup`). Inside
  a Menu the keys are on the focused MenuItem: use `Keys.onPressed` on the entries, not a Shortcut.
- `FolioMenu` wraps Up/Down (upstream #325; Up with nothing highlighted goes to the last entry): e2e
  steps reach the bottom with one Up, not a run of Downs.
- Opening any top-level `Menu` closes every other open `Menu` (`QQuickMenu::setVisible`, on purpose).
  A context menu over an open drop-down must be a plain `Popup` (the bar's `contextMenu`, with its
  own Up/Down/Return), not a `Menu`.
- A popup parented to a delegate dies when the `Repeater` rebuilds (every `bookmarks.items`
  change): hang drop-downs from the bar, not the chip.
- A right-click landing on a folder row in the same instant the pointer arrives races Qt's submenu
  hover timer: the submenu opens after the context menu and takes the keys. Hovering first (as hands
  do) is fine; e2e steps move, then right-click.
- After a drop-down is rebuilt under a resting pointer, Qt may open (and focus) the submenu now under
  it: one Escape closes that submenu first. That's menu behaviour, not lost focus.
- Dynamic menus: create with `createObject`, `menu.closed.connect(() => menu.destroy())`; map a
  right-click point to a lasting item *before* `menu.dismiss()` (the entry dies with the menu).

## Offscreen e2e harness
- `QQmlExpression` context properties: make a child `QQmlContext`, set properties, then build the
  expression; setting them on the window's own context afterwards isn't seen.
- The e2e gate ignores upstream's `QQuickImage: No thumbnail` (a file no thumbnailer takes, e.g.
  Ruby files without a text preview): an expected state, not a QML error.
- Offscreen (software rendering) doesn't clip `Shape` glyphs: the columns view's folder icons, scrolled
  left, paint over the sidebar and linger. Promo/e2e shots switch to grid first (Ctrl+3; upstream #148/2b1f4f5 moved the views).
- e2e has its own CMake build dir (`build/e2e`, target `folio-e2e`).
- `FOLIO_E2E` inline steps split on `;`: put JS with `;` in a steps file.
- `QTest::keyClicks` has no `QWindow*` overload: loop `keyClick`.
- System drags (`Drag.Automatic`, files from a pane onto the bar) can't be simulated offscreen:
  check by hand.

## Misc
- Merge drivers come from attributes in the worktree *at that moment*: a driver or `.gitattributes`
  in the fork commit is missing while the feature commit replays. The en.json driver is set per
  clone (`.git/info/attributes`) and runs from `~/.local/share/folio-sync/json-union-merge`.
- `set -e` + `[ cond ] && cmd` as a block's last command aborts the script when cond is false: use `if`.
- Upstream (#56) made FolioDialog take Tab as a Shortcut: a field that needs Tab (path completion)
  claims it with `Keys.onShortcutOverride`, only when it has something to do.
- Upstream moved packaging to omarchy-pkgs (`pkgbuild/` gone, assets in `share/`) and hardcodes
  `/usr/share/folio/plugins`: the fork packages from `fork/pkg/` and installs plugins under
  `/usr/share/folio-spqrk/`. Since #107 that folder is CMake's `FOLIO_PACKAGED_PLUGINS`: the fork
  sets it there and leaves `src/plugins.cpp` stock. Upstream's `install()` rules (stock names) go
  unused: `fork/pkg/PKGBUILD` installs by hand.
- Upstream's Glyph lost fills (icons became SVG pictures): the filled star is `BookmarkStar.qml`.
- Upstream builds with CMake: `omarchy pkg add cmake` (needs sudo; from a prompt without a terminal there's no
  terminal, so `pkexec pacman -S --needed cmake`). No shims.
- `git checkout <rev> --` with nothing after `--` switches HEAD to <rev>; to take files use
  `git show <rev>:<path> > <path>` or `git checkout <rev> -- <paths>`.
- Never `open(p,'w').write(open(p).read())`: `'w'` truncates before the read runs, emptying the
  file. Fork files are untracked until the first commit; tar them to the scratchpad before scripted
  edits. (A lost QML file was recovered from a built binary: its qrc resources are zstd frames,
  `zstd -d` each and grep.)
- Don't run `tests/fork/e2e/run.sh` while a reviewer runs it too: both rebuild `build/e2e/folio-e2e`
  and steps fail at random (looks like flakiness).
- A `Repeater` on a JS array rebuilds every delegate on each change, dropping a click or drag in
  progress: the bar's chips sit on a `ListModel` synced by id (`syncChips`).
- `QFileSystemWatcher` can't watch a directory that doesn't exist yet: `mkpath` first.
- `git mv -k` silently does nothing for untracked paths.
- bash reads a running script from disk as it goes: editing `fork/bin/folio-sync` while a
  `check` runs can make it execute fragments after the edit. Wait for the check to end.
- Upstream (#85) made `bin/build`/`bin/test` the shared Omarchy scripts (build every target, run
  ctest): keep them byte for byte, register fork tests with `add_test` (+ the offscreen env), mark
  `folio-e2e` `EXCLUDE_FROM_ALL` (it builds in `build/e2e`), append the e2e run to `bin/test`.
- Upstream's file chooser (#132, `ChooserBar.qml`) waits on `pane.asking` and lies over the whole
  window: the bar's dialogs count in `FolderPane.asking` (`bookmarksLayer.asking`), and
  `BookmarksLayer` sits *before* the chooser Loader in `Main.qml`, or Ctrl+Return answers from under a
  bookmark dialog and the chips stay clickable over its Replace prompt.
- Upstream's `FolderPane.onAskingChanged` (#319/#322) focuses the pane when `asking` falls. The bar's
  window-wide dialogs count in *both* panes' `asking` (so neither takes clicks behind them), and the fork
  makes that line `if (!asking && active)`, or closing one in a split window focuses both panes and the
  active pane flips. Scoping the bar's term to the active pane instead lets right-clicks into the
  other pane through the dialog (FolioDialog's scrim takes left clicks only). e2e `assert-split-*`.
- The fork inherits upstream's `Sync translations` workflow, which runs on pushes to `main`, needs
  upstream's `MUSE_API_KEY` and would commit to the mirror: keep it disabled in the fork
  (`gh workflow disable "Sync translations" -R realspqrk/folio`).
- Upstream (#219) precompiles every `src/*.qml`/`*.js` into the `FolioUI` module by glob: a new QML
  file needs no `resources.qrc` line (the qrc holds only the catalogs and pictures), and windows load
  from `qrc:/FolioUI/…`.
- Upstream (#216) loads `FileMenu` and the pane's dialogs lazily through `Loader`s: the bar's hooks go
  in the `Connections` on `fileMenuLoader.item`, and `host` reaches the menu by `onLoaded`.
- Upstream builds the app's state in a lazily made `Session` (`main.cpp`, for the chooser's quick
  start): `Bookmarks` is a member there, its context property set in the constructor.
- The command line (`folio-spqrk bookmarks`, `src/bookmarkscli.*`) hangs off `main()`'s first lines:
  `bookmarksCommand(argc, argv, setUp)`. It builds its own headless `QGuiApplication` (argc 1, so Qt
  never parses names like `-reverse`; minimal platform, generic theme) and borrows `setUp` for the
  app's names, which decide where the bookmarks are kept. If upstream changes `setUp`'s signature,
  follow it there. Placement and removal are worked out by the model under its lock
  (`Bookmarks::Place`, `addAt`/`moveTo`/`removeAll`): the CLI only turns names into ids.
  Top-level `--help`/`-h` is upstream's (#276, `checkHeadlessHelp`/`printUsage`, headless); its usage
  has one bar line pointing to `bookmarks help`, and the fork commit renames the usage text to
  `folio-spqrk`. The `bookmarks` hook must stay *before* `checkHeadlessHelp`, or
  `folio-spqrk bookmarks --help` prints the app's usage. `bookmarks help` is the command's whole manual,
  for agents too: keep it true when a command changes (the test checks it covers every command, under
  80 columns).
- Upstream tests that start the app (`cliHelpAndFlags`, #276/#293) build the path
  `applicationDirPath() + "/folio"` and match `usage: folio …`: the fork commit points them at
  `/folio-spqrk`. A new upstream test that launches the binary needs the same, or it fails with
  "missing binary" in a fresh build (or tests a stale `folio` in an old one).
- Upstream (#223) follows Omarchy's display text size: the app font is no longer a fixed 13px
  monospace. Bar text is `FolioText { size: N }` and fixed sizes are `Math.round(N * theme.textScale)`;
  `Glyph` scales itself. Names are `textFormat: Text.PlainText` (#177).
- Upstream's tests (split into `tests/test_*.cpp` by #318; no more `folio_tests.cpp`) build windows and
  bare `PathBar`s without a `bookmarks` context property: the star hides itself then
  (`PathBar.hasBookmarks`), so their layout and warning checks see stock upstream.
  Upstream's resources live in `folio_core` now (no `src/resources.qrc`): `folio-e2e` links it.
- Upstream's Qt tests have timing flakes under load (seen 2026-11-30: `listRowsFollowTheSizeStep`
  losing a Ctrl+scroll in the folio-sync clone; `pluginCommandsRunInTheirFolderAndEndWhole` past its
  5 s). Before treating such a red as the fork's: run it alone ~10× (`build/test_ui <name>`, also
  in parallel), check nothing of the bar is on its path, then rerun the check.
- Judge tests only from a fresh build. On 2026-11-30 an incremental `build/` passed
  `listRowsFollowTheSizeStep` while every fresh build (and folio-sync's clone) failed it: `rm -rf
  build` before trusting a green `bin/test` after a big sync.
- A pointer handler whose `parent:` binding is null (e.g. `parent: view.item` before a Loader has
  its item) has no QObject owner: the QML garbage collector may delete it mid-construction, and the
  handler is silently gone (upstream's Ctrl+scroll zoom, c306f24). The bar's extra allocations moved
  the GC onto that window. The fork carries `parent: view.item || view` in `FolderPane.qml` (fork
  commit) until upstream fixes it (omacom/folio#259); drop it when upstream's line changes.

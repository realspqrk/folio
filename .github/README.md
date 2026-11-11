# Files, with a bookmarks bar

> **This is a fork.** `realspqrk/folio` is Omarchy's file manager, [Files](https://github.com/omacom/folio)
> (`omacom/folio`), with one feature added: a **bookmarks bar**, as in a browser. Everything else is
> upstream's Files, rebased onto `omacom/folio` main every week. It installs beside Omarchy's own Files
> as `folio-spqrk` and isn't affiliated with Omarchy or omacom.

![Ctrl+B bookmarks a folder at once. Name it your way.](/fork/promo/cards/hero-16x9.png)

Files (`folio`) is Omarchy's file manager. It's one quiet window that follows your Omarchy theme and language, works from the keyboard, and never crawls your home folder in the background: folders are read when you open them, and thumbnails are made when a tile needs one, shared with every other app through `~/.cache/thumbnails`.

- **Three views**: Finder-style columns, a list that opens folders in place as a tree, and a grid with real previews. Ctrl+1/2/3 switches.
- **Space previews** pictures, video, audio, PDFs, text and Markdown at full size, and the names inside archives, in their own window.
- **The sidebar** holds everything in your home folder, pinned folders (shared with GTK file dialogs), Recents, Trash with restore, your drives, and the machines on your tailnet, which open over SFTP.
- **The bookmarks bar** (this fork) sits under the path: the folders you go to all day, named your way and grouped in folders of their own, and scriptable from a terminal. [More below](#bookmarks-bar).
- **Right-click** (or Alt+Enter) to open with another app, rename, duplicate, compress, share by Dropbox link, Taildrop or LocalSend, and delete. Copy and paste work with other apps, and nothing is ever overwritten.
- **Split** the window in two with Ctrl+Alt+N to move things between folders.
- **Plugins** add sidebar sections, Share entries and views; Tailscale, Dropbox and LocalSend are plugins too. [docs/plugins.md](/docs/plugins.md) shows how to write one.

| Columns | Preview |
| --- | --- |
| ![The column view, four folders deep](/docs/columns.png) | ![A photo in the preview window](/docs/preview.png) |

## Bookmarks bar

The dozen folders you go to all day deserve what the dozen sites do: one click, named the way you think of them, grouped the way you work. Pins are a flat list of folder names, and two folders called `assets` (one per client) look the same. A bookmark has the name you give it, sits in folders of its own, and its path works like a browser bookmark's URL.

- **Ctrl+B or the ☆ in the path bar** bookmarks the folder at once; the bubble names it and picks its folder. On a bookmarked folder the ★ edits it.
- **The bar under the path**: a click goes there, middle-click opens a new window, folders of bookmarks drop down (with folders inside), and » holds what doesn't fit.
- **Drag** chips and menu entries to reorder them or put them in folders; drag files and folders in from the panes to bookmark them.
- **A short name for a deep path**: Edit… has Name, Path (Tab completes) and Folder. Files open in their app; a drive that isn't plugged in stays, dimmed.
- **Right-click** a bookmark, on the bar or in a drop-down, to open it (or its folder in a new window), show it in its folder, copy its path, edit or delete it; a folder of bookmarks to rename or delete it. The same menus, and the bar's empty space, add a bookmark or a folder there; the empty space also hides the bar.
- **Keyboard**: F6 puts the keys on the bar (arrows, ⏎, Shift+F10); Ctrl+Shift+B hides it, and the files' right-click menu brings it back.
- **Safe**: kept in `~/.config/folio-spqrk/bookmarks.json`, locked, re-read and written atomically, so two windows never lose each other's changes, and a damaged file is never written over.

| Every project in one drop-down | Drag to reorder or into folders | A short name for a deep path |
| --- | --- | --- |
| ![Projects drop-down](/fork/promo/cards/dropdown-1x1.png) | ![Dragging a bookmark](/fork/promo/cards/move-invoices-1x1.png) | ![Edit Bookmark](/fork/promo/cards/editor-1x1.png) |

Pins and the sidebar stay as they are (Ctrl+P), beside the bar.

### From a terminal

`folio-spqrk bookmarks` works the same bar without a window, over SSH too. Open windows follow every change at once.

```sh
folio-spqrk bookmarks                                 # the bar as a tree, with ids
folio-spqrk bookmarks add . --name Folio --in Work    # bookmark the folder you're in
folio-spqrk bookmarks mkdir Clients --at 1            # a folder of bookmarks, first on the bar
folio-spqrk bookmarks move Folio --after Clients/ACME # or --in FOLDER, --at N, --before ITEM
folio-spqrk bookmarks rename Clients Customers
folio-spqrk bookmarks edit Folio --path ~/Work/folio-next
folio-spqrk bookmarks find ~/Work/folio               # like grep: exits 1 when none
folio-spqrk bookmarks remove Customers -r             # -r for a folder with things in it
folio-spqrk bookmarks list --json | jq                # list, show, find, add and mkdir speak JSON
```

An item is its id, its names from the bar down (`Clients/ACME`), or the path it goes to (`~/Work`, `.`). When a name could be more than one, it says which and asks for an id. `folio-spqrk bookmarks help` is the whole manual: every command, the exit codes and the JSON, with examples, written so a script or an AI agent can use the bar from it alone; `help COMMAND` goes into one.

## Keys

| Key | Does |
| --- | --- |
| Arrows, ⏎ | Move, open |
| Space | Preview |
| Backspace, Alt+← / Alt+→ | Up, back, forward |
| Ctrl+L | Type a path |
| / | Search here and below |
| Ctrl+C / X / V | Copy, cut, paste |
| F2, Delete | Rename, move to the trash |
| Ctrl+Shift+N | New folder |
| Ctrl+P | Pin the folder |
| Ctrl+B | Bookmark the folder |
| Ctrl+Shift+B, F6 | Show or hide the bookmarks bar, keys to it |
| Ctrl+N, Ctrl+Alt+N | New window, split |
| Tab, Shift+Tab | Sidebar, panes and details |
| ? | Every other shortcut |

## Install on Omarchy

The fork installs **beside** Omarchy's own Files, as `folio-spqrk`, with its own binary, desktop entry, settings and plugin folder, so the two never share a file and `omarchy update` never touches it.

```sh
git clone -b spqrk https://github.com/realspqrk/folio.git ~/Work/folio
cd ~/Work/folio/fork/pkg && makepkg -f && pkexec pacman -U folio-spqrk-*.pkg.tar.zst
```

To make it the default file manager (folders, Super+Shift+F, "Show in folder"), see [fork/README.md](/fork/README.md#as-the-default-file-manager).

Other apps' Open and Save dialogs (`folio chooser`, see [upstream's README](/README.md#open-and-save-dialogs)) stay with Omarchy's own Files: the fork doesn't register a portal of its own.

## How it stays close to upstream

The `spqrk` branch is `omacom/folio` main plus two commits: the bar, and this fork's packaging and tooling. Every week it's rebased, built and tested (upstream's tests, the bar's model tests, and an end-to-end run of the real app), and `main` mirrors upstream. `folio-sync` does it in one command: see [the playbook](/fork/playbooks/upstream-sync.md).

Files is C++ and Qt Quick. `bin/build` compiles it into `build/folio-spqrk`, and `bin/test` runs the tests.

## License

Files is by [omacom](https://github.com/omacom/folio) and released under the [MIT License](/LICENSE); so is this fork. The bar was proposed upstream in [omacom/folio#44](https://github.com/omacom/folio/pull/44).

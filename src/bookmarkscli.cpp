#include "bookmarkscli.h"
#include "bookmarks.h"

#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QTextStream>
#include <cstdio>
#include <functional>
#include <optional>

namespace {

QString commandNamed(const QString &word);

// The environment the command was started in, before it went headless.
QProcessEnvironment s_environment;

// An item on the bar and where it is: its folder, its place among what's
// in that folder, and its names from the bar down ("Clients/ACME").
struct Entry {
    QVariantMap item;
    QString parentId;
    int index = 0;
    int depth = 0;
    QString namePath;
    bool folder() const { return item.value("type") == "folder"; }
    QString id() const { return item.value("id").toString(); }
};

// What the command line asked for: the words, and the options with theirs.
struct Line {
    QStringList words;
    QHash<QString, QString> options;
    QSet<QString> flags;
    bool has(const QString &option) const { return options.contains(option); }
};

const QSet<QString> valued{"file", "name", "path", "in", "at", "before", "after"};
const QSet<QString> switches{"json", "recursive", "help"};

class Command {
public:
    Command(Bookmarks &bookmarks, const Line &line, QTextStream &out, QTextStream &err, const QString &cwd)
        : m_bookmarks(bookmarks), m_line(line), m_out(out), m_err(err), m_cwd(cwd) { reindex(); }

    int run(const QString &name);

private:
    int list();
    int show();
    int find();
    int add();
    int mkdir();
    int rename();
    int edit();
    int move();
    int remove();
    int open();

    void reindex();
    const Entry *item(const QString &ref);
    bool folderOf(const QString &ref, QString *id);
    bool placeFor(Bookmarks::Place *place);
    QString pathOf(const QString &typed) const;
    QString where(const QString &parentId) const;
    void printLine(const Entry &entry, int depth, int width);
    void printJson(const QJsonValue &value);
    void printItem(const Entry &entry);
    int fail(const QString &why);
    int usage(const QString &why);
    bool takes(int least, int most, const QSet<QString> &options);

    Bookmarks &m_bookmarks;
    const Line &m_line;
    QTextStream &m_out;
    QTextStream &m_err;
    QString m_cwd;
    QList<Entry> m_entries;
    QHash<QString, int> m_ids;
    // What the last refusal exits with: 1, or 2 for a command not understood.
    int m_status = 1;
};

void Command::reindex() {
    m_entries.clear();
    m_ids.clear();
    std::function<void(const QVariantList &, const QString &, const QString &, int)> walk =
        [&](const QVariantList &items, const QString &parentId, const QString &prefix, int depth) {
            for (int i = 0; i < items.size(); ++i) {
                Entry entry;
                entry.item = items[i].toMap();
                entry.parentId = parentId;
                entry.index = i;
                entry.depth = depth;
                entry.namePath = prefix + entry.item.value("name").toString();
                m_ids.insert(entry.id(), m_entries.size());
                m_entries << entry;
                if (entry.folder())
                    walk(entry.item.value("children").toList(), entry.id(), entry.namePath + "/", depth + 1);
            }
        };
    walk(m_bookmarks.items(), {}, {}, 0);
}

int Command::fail(const QString &why) {
    m_err << QCoreApplication::applicationName() << " bookmarks: " << why << Qt::endl;
    return m_status = 1;
}

int Command::usage(const QString &why) {
    if (!why.startsWith("Usage: "))
        m_err << QCoreApplication::applicationName() << " bookmarks: ";
    // Straight to the help on the command that wasn't understood.
    const QString name = commandNamed(m_line.words.value(0));
    m_err << why << Qt::endl << "Try '" << QCoreApplication::applicationName() << " bookmarks help"
          << (name.isEmpty() ? QString() : " " + name) << "'." << Qt::endl;
    return m_status = 2;
}

// Each command's own line of help, shown when it's used wrongly.
const QHash<QString, QString> synopsis{
    {"list", "list [FOLDER] [--json]"},
    {"show", "show ITEM [--json]"},
    {"find", "find PATH [--json]"},
    {"add", "add PATH [--name NAME] [--in FOLDER] [--at N | --before ITEM | --after ITEM] [--json]"},
    {"mkdir", "mkdir NAME [--in FOLDER] [--at N | --before ITEM | --after ITEM] [--json]"},
    {"rename", "rename ITEM NAME"},
    {"edit", "edit ITEM [--name NAME] [--path PATH]"},
    {"move", "move ITEM [--in FOLDER] [--at N] | [--before ITEM | --after ITEM]"},
    {"remove", "remove ITEM... [-r]"},
    {"open", "open ITEM"},
};

// Whether the command got from `least` to `most` words after its name (-1:
// any number) and no option it doesn't take; says what's wrong when not.
bool Command::takes(int least, int most, const QSet<QString> &options) {
    const QString name = m_line.words[0];
    const int got = m_line.words.size() - 1;
    QString wrong;
    if (got < least || (most >= 0 && got > most))
        wrong = "Usage: " + QCoreApplication::applicationName() + " bookmarks " + synopsis.value(name);
    for (auto it = m_line.options.cbegin(); wrong.isEmpty() && it != m_line.options.cend(); ++it)
        if (it.key() != "file" && !options.contains(it.key()))
            wrong = QString("'%1' doesn't take --%2.").arg(name, it.key());
    for (const QString &flag : m_line.flags)
        if (wrong.isEmpty() && !options.contains(flag))
            wrong = QString("'%1' doesn't take --%2.").arg(name, flag);
    if (wrong.isEmpty())
        return true;
    usage(wrong);
    return false;
}

// An item by its id, its names from the bar down, or the path it goes to.
// Null, said why, when there's none or more than one.
const Entry *Command::item(const QString &ref) {
    if (m_ids.contains(ref))
        return &m_entries[m_ids.value(ref)];
    const auto named = [&](const QString &names, Qt::CaseSensitivity cs) {
        QList<const Entry *> found;
        for (const Entry &entry : m_entries)
            if (entry.namePath.compare(names, cs) == 0)
                found << &entry;
        return found;
    };
    // As written, then in any case; then without a trailing slash (as list
    // shows a folder), the same two ways; then the path it goes to.
    QList<const Entry *> found = named(ref, Qt::CaseSensitive);
    if (found.isEmpty())
        found = named(ref, Qt::CaseInsensitive);
    if (found.isEmpty() && ref.size() > 1 && ref.endsWith('/'))
        found = named(ref.chopped(1), Qt::CaseSensitive);
    if (found.isEmpty() && ref.size() > 1 && ref.endsWith('/'))
        found = named(ref.chopped(1), Qt::CaseInsensitive);
    if (found.isEmpty()) {
        const QString path = pathOf(ref);
        for (const Entry &entry : m_entries)
            if (!entry.folder() && !path.isEmpty() && entry.item.value("path").toString() == path)
                found << &entry;
    }
    if (found.size() == 1)
        return found[0];
    if (found.isEmpty()) {
        fail(QString("There's no bookmark or folder '%1'.").arg(ref));
        return nullptr;
    }
    fail(QString("'%1' could be any of these; name one by its id:").arg(ref));
    for (const Entry *entry : found)
        m_err << "  " << entry->id() << "  " << entry->namePath
              << (entry->folder() ? "/" : "  " + entry->item.value("path").toString()) << Qt::endl;
    return nullptr;
}

// A folder of bookmarks, or the bar itself ("/" or nothing), as an id.
bool Command::folderOf(const QString &ref, QString *id) {
    if (ref.isEmpty() || ref == "/") {
        *id = QString();
        return true;
    }
    const Entry *entry = item(ref);
    if (!entry)
        return false;
    if (!entry->folder()) {
        fail(QString("'%1' is a bookmark, not a folder.").arg(ref));
        return false;
    }
    *id = entry->id();
    return true;
}

QString Command::where(const QString &parentId) const {
    return parentId.isEmpty() ? QString("the bar") : m_entries[m_ids.value(parentId)].namePath;
}

// A path as given on the command line: relative ones from where the command
// runs, and exactly as given, spaces and all.
QString Command::pathOf(const QString &typed) const {
    if (typed.isEmpty())
        return {};
    const QString stored = m_bookmarks.normalize(typed);
    const bool relative = !typed.startsWith('/') && !typed.startsWith('~') && !typed.startsWith("file://")
                       && stored != typed;
    return relative ? m_bookmarks.normalize(m_cwd + "/" + typed) : stored;
}

// What --in, --at, --before and --after say, with the items they name as
// ids; the model works out the place from them when it makes the change.
bool Command::placeFor(Bookmarks::Place *place) {
    const bool beside = m_line.has("before") || m_line.has("after");
    if (beside && (m_line.has("in") || m_line.has("at") || (m_line.has("before") && m_line.has("after")))) {
        usage("--before and --after each say where on their own.");
        return false;
    }
    if (beside) {
        place->after = m_line.has("after");
        const Entry *next = item(m_line.options.value(place->after ? "after" : "before"));
        if (!next)
            return false;
        place->anchor = next->id();
        return true;
    }
    if (m_line.has("in")) {
        QString folder;
        if (!folderOf(m_line.options.value("in"), &folder))
            return false;
        place->parentId = folder;
    }
    if (!m_line.has("at"))
        return true;
    bool number = false;
    const int at = m_line.options.value("at").toInt(&number);
    if (!number || at < 1) {
        usage("--at takes a place counted from 1.");
        return false;
    }
    place->at = at - 1;
    return true;
}

void Command::printLine(const Entry &entry, int depth, int width) {
    const QString name = QString(depth * 2, ' ') + entry.item.value("name").toString() + (entry.folder() ? "/" : "");
    QString line = entry.id() + "  " + name;
    if (!entry.folder()) {
        line += QString(qMax(0, width - int(name.size())), ' ') + "  " + entry.item.value("path").toString();
        if (entry.item.value("kind") == "missing")
            line += "  (missing)";
    }
    m_out << line << Qt::endl;
}

void Command::printJson(const QJsonValue &value) {
    m_out << (value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject())).toJson(QJsonDocument::Indented);
    m_out.flush();
}

void Command::printItem(const Entry &entry) {
    if (m_line.flags.contains("json")) {
        QVariantMap map = entry.item;
        map.insert("parentId", entry.parentId);
        map.insert("position", entry.index + 1);
        map.insert("namePath", entry.namePath);
        printJson(QJsonObject::fromVariantMap(map));
        return;
    }
    m_out << entry.id() << Qt::endl;
}

int Command::list() {
    if (!takes(0, 1, {"json"}))
        return 2;
    QString folderId;
    if (m_line.words.size() > 1 && !folderOf(m_line.words[1], &folderId))
        return m_status;
    if (m_line.flags.contains("json")) {
        const QVariantList items = folderId.isEmpty()
            ? m_bookmarks.items() : m_entries[m_ids.value(folderId)].item.value("children").toList();
        printJson(QJsonArray::fromVariantList(items));
        return 0;
    }
    // The folder's own items and everything inside them, as a tree.
    QList<const Entry *> shown;
    int base = 0;
    for (const Entry &entry : m_entries)
        if (folderId.isEmpty() || (entry.id() != folderId && m_bookmarks.isWithin(entry.id(), folderId)))
            shown << &entry;
    if (!folderId.isEmpty())
        base = m_entries[m_ids.value(folderId)].depth + 1;
    int width = 0;
    for (const Entry *entry : shown)
        if (!entry->folder())
            width = qMax(width, (entry->depth - base) * 2 + int(entry->item.value("name").toString().size()));
    width = qMin(width, 40);
    for (const Entry *entry : shown)
        printLine(*entry, entry->depth - base, width);
    return 0;
}

int Command::show() {
    if (!takes(1, 1, {"json"}))
        return 2;
    const Entry *entry = item(m_line.words[1]);
    if (!entry)
        return 1;
    if (m_line.flags.contains("json")) {
        printItem(*entry);
        return 0;
    }
    m_out << "id:        " << entry->id() << Qt::endl
          << "type:      " << entry->item.value("type").toString() << Qt::endl
          << "name:      " << entry->item.value("name").toString() << Qt::endl;
    if (entry->folder()) {
        m_out << "items:     " << entry->item.value("children").toList().size() << Qt::endl;
    } else {
        m_out << "path:      " << entry->item.value("path").toString() << Qt::endl
              << "goes to:   " << m_bookmarks.resolve(entry->item.value("path").toString())
              << " (" << entry->item.value("kind").toString() << ")" << Qt::endl;
    }
    m_out << "in:        " << where(entry->parentId) << Qt::endl
          << "position:  " << entry->index + 1 << Qt::endl;
    return 0;
}

// Like grep: the bookmarks going to PATH, or nothing and 1.
int Command::find() {
    if (!takes(1, 1, {"json"}))
        return 2;
    const QString path = pathOf(m_line.words[1]);
    QVariantList found;
    for (const Entry &entry : m_entries) {
        if (entry.folder() || path.isEmpty() || entry.item.value("path").toString() != path)
            continue;
        QVariantMap map = entry.item;
        map.insert({{"parentId", entry.parentId}, {"position", entry.index + 1}, {"namePath", entry.namePath}});
        found << map;
        if (!m_line.flags.contains("json"))
            m_out << entry.id() << "  " << entry.namePath << Qt::endl;
    }
    if (m_line.flags.contains("json"))
        printJson(QJsonArray::fromVariantList(found));
    return found.isEmpty() ? 1 : 0;
}

int Command::add() {
    if (!takes(1, 1, {"json", "name", "in", "at", "before", "after"}))
        return 2;
    const QString path = pathOf(m_line.words[1]);
    if (path.isEmpty())
        return usage("A bookmark needs a path.");
    Bookmarks::Place place;
    if (!placeFor(&place))
        return m_status;
    QString id;
    const QString refused = m_bookmarks.addAt(place, false, m_line.options.value("name"), path, &id);
    if (!refused.isEmpty())
        return fail(refused);
    if (m_bookmarks.kindOf(path) == "missing")
        m_err << "Note: " << m_bookmarks.resolve(path) << " doesn't exist; bookmarked anyway." << Qt::endl;
    reindex();
    printItem(m_entries[m_ids.value(id)]);
    return 0;
}

int Command::mkdir() {
    if (!takes(1, 1, {"json", "in", "at", "before", "after"}))
        return 2;
    if (m_line.words[1].trimmed().isEmpty())
        return usage("A folder needs a name.");
    Bookmarks::Place place;
    if (!placeFor(&place))
        return m_status;
    QString id;
    const QString refused = m_bookmarks.addAt(place, true, m_line.words[1], {}, &id);
    if (!refused.isEmpty())
        return fail(refused);
    reindex();
    printItem(m_entries[m_ids.value(id)]);
    return 0;
}

int Command::rename() {
    if (!takes(2, 2, {}))
        return 2;
    const Entry *entry = item(m_line.words[1]);
    if (!entry)
        return 1;
    if (m_line.words[2].trimmed().isEmpty())
        return usage("A name can't be empty.");
    const QString refused = m_bookmarks.edit(entry->id(), m_line.words[2], {});
    return refused.isEmpty() ? 0 : fail(refused);
}

int Command::edit() {
    if (!takes(1, 1, {"name", "path"}))
        return 2;
    const Entry *entry = item(m_line.words[1]);
    if (!entry)
        return 1;
    const QString name = m_line.options.value("name");
    const QString path = m_line.has("path") ? pathOf(m_line.options.value("path")) : QString();
    if (!m_line.has("name") && !m_line.has("path"))
        return usage("'edit' needs --name, --path or both.");
    if ((m_line.has("name") && name.trimmed().isEmpty()) || (m_line.has("path") && path.isEmpty()))
        return usage("A name or path can't be empty.");
    if (entry->folder() && m_line.has("path"))
        return fail(QString("'%1' is a folder: it has no path.").arg(m_line.words[1]));
    const QString refused = m_bookmarks.edit(entry->id(), name, path);
    if (!refused.isEmpty())
        return fail(refused);
    if (!path.isEmpty() && m_bookmarks.kindOf(path) == "missing")
        m_err << "Note: " << m_bookmarks.resolve(path) << " doesn't exist; changed anyway." << Qt::endl;
    return 0;
}

int Command::move() {
    if (!takes(1, 1, {"in", "at", "before", "after"}))
        return 2;
    if (!m_line.has("in") && !m_line.has("at") && !m_line.has("before") && !m_line.has("after"))
        return usage("'move' needs --in, --at, --before or --after.");
    const Entry *entry = item(m_line.words[1]);
    if (!entry)
        return 1;
    Bookmarks::Place place;
    if (!placeFor(&place))
        return m_status;
    const QString refused = m_bookmarks.moveTo(entry->id(), place);
    return refused.isEmpty() ? 0 : fail(refused);
}

// All or nothing: every item is found, and a folder with things in it goes
// only with -r, or nothing is removed; the model checks again as it saves.
int Command::remove() {
    if (!takes(1, -1, {"recursive"}))
        return 2;
    QStringList ids;
    for (const QString &ref : m_line.words.mid(1)) {
        const Entry *entry = item(ref);
        if (!entry)
            return 1;
        const int inside = entry->item.value("children").toList().size();
        if (entry->folder() && inside && !m_line.flags.contains("recursive"))
            return fail(QString("'%1' has %2 in it; -r removes it with them.")
                            .arg(ref, inside == 1 ? QString("1 item") : QString("%1 items").arg(inside)));
        if (!ids.contains(entry->id()))
            ids << entry->id();
    }
    const QString refused = m_bookmarks.removeAll(ids, m_line.flags.contains("recursive"));
    return refused.isEmpty() ? 0 : fail(refused);
}

int Command::open() {
    if (!takes(1, 1, {}))
        return 2;
    const Entry *entry = item(m_line.words[1]);
    if (!entry)
        return 1;
    if (entry->folder())
        return fail(QString("'%1' is a folder of bookmarks: open one of them.").arg(m_line.words[1]));
    const QString path = m_bookmarks.resolve(entry->item.value("path").toString());
    // A new window starts in a folder or at a file; Recents, machines on the
    // tailnet and the like open from the bar.
    if (!path.startsWith('/'))
        return fail(QString("'%1' goes to %2, which opens from the bar only.").arg(m_line.words[1], path));
    if (m_bookmarks.kindOf(path) == "missing")
        return fail(QString("'%1' goes to %2, which doesn't exist.").arg(m_line.words[1], path));
    // In the environment the command was started in: a window, not this
    // command's own headless one.
    QProcess window;
    window.setProgram(QCoreApplication::applicationFilePath());
    window.setArguments({path});
    window.setProcessEnvironment(s_environment);
    return window.startDetached() ? 0 : fail("Couldn't open a window.");
}

int Command::run(const QString &name) {
    if (name == "list" || name == "ls")
        return list();
    if (name == "show")
        return show();
    if (name == "find")
        return find();
    if (name == "add")
        return add();
    if (name == "mkdir")
        return mkdir();
    if (name == "rename")
        return rename();
    if (name == "edit")
        return edit();
    if (name == "move" || name == "mv")
        return move();
    if (name == "remove" || name == "rm")
        return remove();
    if (name == "open")
        return open();
    return usage(QString("There's no command '%1'.").arg(name));
}

// The words a command goes by, and what each says in full: written for
// someone who has only this to go by, a person or a script or an agent.
QString commandNamed(const QString &word) {
    if (word == "ls")
        return "list";
    if (word == "mv")
        return "move";
    if (word == "rm")
        return "remove";
    return synopsis.contains(word) || word == "help" ? word : QString();
}

const QHash<QString, QString> details{
    {"list",
     "The bar as a tree, or what's in FOLDER and below it. Each line is the\n"
     "id, the name indented two spaces a level (a folder ends in /), and for a\n"
     "bookmark its path, with (missing) when nothing's there now. --json\n"
     "prints the items as an array, folders with their \"children\".\n"
     "\n"
     "  %1 bookmarks\n"
     "  %1 bookmarks list Clients --json\n"},
    {"show",
     "One bookmark or folder: its id, type, name, its path and what that goes\n"
     "to now (a folder, a file, or missing), or a folder's number of items,\n"
     "then the folder it's in and its position there (1 is first). --json\n"
     "is the item with \"parentId\", \"position\" and \"namePath\".\n"
     "\n"
     "  %1 bookmarks show Clients/ACME --json\n"},
    {"find",
     "The bookmarks going to PATH, one line each: the id and the names from\n"
     "the bar down. PATH is read as add reads it, so . and ~/Work work. Like\n"
     "grep, it exits 1 when there are none, so it fits in an if.\n"
     "\n"
     "  %1 bookmarks find . >/dev/null || %1 bookmarks add .\n"},
    {"add",
     "Bookmarks PATH and prints the new id. It's named after the folder or\n"
     "file unless --name says otherwise, and goes last on the bar unless\n"
     "told where. A PATH that doesn't exist now is bookmarked anyway, with a\n"
     "note on stderr. The same PATH can be bookmarked more than once.\n"
     "\n"
     "  %1 bookmarks add .\n"
     "  %1 bookmarks add ~/Work/folio --name Folio --in Work --at 1\n"},
    {"mkdir",
     "Makes an empty folder of bookmarks and prints its id. It goes last on\n"
     "the bar unless told where; folders go inside folders too. Two folders\n"
     "may share a name, so scripts keep the id.\n"
     "\n"
     "  id=$(%1 bookmarks mkdir Clients --at 1)\n"
     "  %1 bookmarks add ~/Clients/acme --name ACME --in \"$id\"\n"},
    {"rename",
     "Gives a bookmark or a folder of bookmarks a new name. The same as\n"
     "edit ITEM --name NAME.\n"
     "\n"
     "  %1 bookmarks rename Clients Customers\n"},
    {"edit",
     "Renames a bookmark, points it at another PATH, or both. A folder of\n"
     "bookmarks has a name only. A PATH that doesn't exist now is kept\n"
     "anyway, with a note on stderr.\n"
     "\n"
     "  %1 bookmarks edit Folio --path ~/Work/folio-next\n"},
    {"move",
     "Puts a bookmark or folder somewhere else: --in FOLDER (last there, or\n"
     "at --at N), --at N alone (another place in the folder it's in), or\n"
     "--before or --after another item (beside it, in that item's folder).\n"
     "N is the place it ends up in, 1 first; past the end is last. A folder\n"
     "can't go inside itself.\n"
     "\n"
     "  %1 bookmarks move Folio --in / --at 1\n"
     "  %1 bookmarks move Clients/ACME --before Clients/Zed\n"},
    {"remove",
     "Removes bookmarks and folders of them, never the files they go to. A\n"
     "folder with things in it needs -r, and then they go too. All or\n"
     "nothing: when one ITEM isn't found or needs -r, nothing is removed.\n"
     "There's no undo.\n"
     "\n"
     "  %1 bookmarks remove Folio Clients/ACME\n"
     "  %1 bookmarks remove Clients -r\n"},
    {"open",
     "Opens a bookmarked folder in a new window, or a bookmarked file's\n"
     "folder with the file selected, and returns at once. It needs a\n"
     "desktop. Recents, the machines on your tailnet and other places that\n"
     "aren't a folder on disk open from the bar only.\n"
     "\n"
     "  %1 bookmarks open Folio\n"},
};

void help(QTextStream &out, const QString &file) {
    const QString app = QCoreApplication::applicationName();
    out << QString(
        "Usage: %1 bookmarks [COMMAND] [ARGUMENTS] [OPTIONS]\n"
        "\n"
        "The bookmarks bar from a terminal: list, find, add, rename, move and\n"
        "remove bookmarks and folders of them. Safe while windows are open:\n"
        "each change is made under the bar's lock, and they show it at once.\n"
        "It never asks anything. What you asked for goes to stdout; problems\n"
        "and notes go to stderr.\n"
        "\n"
        "Commands:\n"
        "  list [FOLDER]                The bar, or a folder, as a tree (the default)\n"
        "  show ITEM                    A bookmark or folder: path, folder, place\n"
        "  find PATH                    The bookmarks going to PATH; 1 when none\n"
        "  add PATH [WHERE] [--name N]  Bookmark PATH; prints the new id\n"
        "  mkdir NAME [WHERE]           Make a folder of bookmarks; prints its id\n"
        "  rename ITEM NAME             Rename a bookmark or folder\n"
        "  edit ITEM [--name N] [--path P]\n"
        "                               Rename it, point it elsewhere, or both\n"
        "  move ITEM WHERE              Put it somewhere else on the bar\n"
        "  remove ITEM... [-r]          Remove them; -r for a folder with things in it\n"
        "  open ITEM                    Open a bookmarked folder or file in a window\n"
        "  help [COMMAND]               This, or one command in full\n"
        "ls, mv and rm are list, move and remove. COMMAND --help is help COMMAND.\n"
        "\n"
        "ITEM     An id (12 hex digits, from list; it never changes), the names\n"
        "         from the bar down (Clients/ACME: exact, else ignoring case),\n"
        "         or the path a bookmark goes to. Names and paths can repeat:\n"
        "         when one could be several, it lists their ids and exits 1.\n"
        "         Scripts should keep ids.\n"
        "FOLDER   An ITEM that's a folder of bookmarks; / is the bar itself.\n"
        "PATH     A folder or file: absolute, under ~, relative to here (.,\n"
        "         ../x) or a file:// URL. Kept with ~ for home. It needn't exist\n"
        "         (a drive that isn't plugged in): that's a note, not a refusal.\n"
        "WHERE    --in FOLDER   Last in FOLDER\n"
        "         --at N        At place N (1 is first, past the end is last)\n"
        "                       in --in's FOLDER, else on the bar; move\n"
        "                       without --in stays in its folder\n"
        "         --before ITEM, --after ITEM\n"
        "                       Beside ITEM, in ITEM's folder\n"
        "         With none, add and mkdir put it last on the bar.\n"
        "\n"
        "Output:\n"
        "  list        A line each: id, name indented by depth (a folder ends\n"
        "              in /), a bookmark's path, (missing) when nothing's there\n"
        "  show        Labeled lines: id, type, name, path, goes to, in, position\n"
        "  find        A line each: id and names from the bar\n"
        "  add, mkdir  The new id\n"
        "  the rest    Nothing\n"
        "\n"
        "--json, for list, show, find, add and mkdir:\n"
        "  bookmark    {\"id\", \"type\": \"bookmark\", \"name\", \"path\",\n"
        "               \"kind\": \"folder\" | \"file\" | \"missing\"}\n"
        "  folder      {\"id\", \"type\": \"folder\", \"name\", \"children\": [items]}\n"
        "  list        An array of the items, folders with their children\n"
        "  show, add, mkdir\n"
        "              The item, with \"parentId\" (\"\" on the bar), \"position\"\n"
        "              (1 is first) and \"namePath\" (\"Clients/ACME\")\n"
        "  find        An array of those, [] when none\n"
        "\n"
        "Options for every command:\n"
        "  --file FILE  Another bookmarks file than the one below\n"
        "  --           What follows are names and paths, - in front or not\n"
        "  -h, --help   Help, the command's own when there is one\n"
        "\n"
        "Exit status: 0 done; 1 not found or refused (for find: none); 2 not\n"
        "understood, with the command's usage on stderr.\n"
        "\n"
        "Examples:\n"
        "  %1 bookmarks add ~/Work/folio --name Folio --in Work\n"
        "  id=$(%1 bookmarks mkdir Clients --at 1)\n"
        "  %1 bookmarks add . --in \"$id\"\n"
        "  %1 bookmarks find . >/dev/null || %1 bookmarks add .\n"
        "  %1 bookmarks move Folio --after Clients\n"
        "  %1 bookmarks list --json |\n"
        "    jq -r '.. | objects | select(.type == \"bookmark\") | .path'\n"
        "\n"
        "Kept in %2\n").arg(app, file);
    out.flush();
}

// One command in full: its usage, what it does, and examples.
void helpOn(QTextStream &out, const QString &name) {
    const QString app = QCoreApplication::applicationName();
    out << "Usage: " << app << " bookmarks " << synopsis.value(name) << "\n\n"
        << QString(details.value(name)).arg(app);
    out.flush();
}

// Words, then options: --name value, --name=value, -r, and -- to end them.
std::optional<Line> parse(const QStringList &args, QString *why) {
    Line line;
    bool options = true;
    for (int i = 0; i < args.size(); ++i) {
        const QString arg = args[i];
        if (!options || arg == "-" || !arg.startsWith('-')) {
            line.words << arg;
            continue;
        }
        if (arg == "--") {
            options = false;
            continue;
        }
        if (arg == "-r") {
            line.flags << "recursive";
            continue;
        }
        if (arg == "-h") {
            line.flags << "help";
            continue;
        }
        QString name = arg.mid(2);
        std::optional<QString> value;
        const int equals = name.indexOf('=');
        if (equals >= 0) {
            value = name.mid(equals + 1);
            name = name.left(equals);
        }
        if (!arg.startsWith("--") || (!valued.contains(name) && !switches.contains(name))) {
            *why = QString("There's no option '%1'.").arg(arg);
            return std::nullopt;
        }
        if (switches.contains(name)) {
            if (value) {
                *why = QString("--%1 takes no value.").arg(name);
                return std::nullopt;
            }
            line.flags << name;
            continue;
        }
        if (!value) {
            if (i + 1 >= args.size()) {
                *why = QString("--%1 needs a value.").arg(name);
                return std::nullopt;
            }
            value = args[++i];
        }
        line.options.insert(name, *value);
    }
    return line;
}

} // namespace

int bookmarksCommand(const QStringList &args, QTextStream &out, QTextStream &err, const QString &home, const QString &cwd) {
    QString why;
    const std::optional<Line> parsed = parse(args, &why);
    if (!parsed) {
        err << QCoreApplication::applicationName() << " bookmarks: " << why << Qt::endl
            << "Try '" << QCoreApplication::applicationName() << " bookmarks help'." << Qt::endl;
        return 2;
    }
    Line line = *parsed;
    Bookmarks bookmarks(line.options.value("file"), home);
    // help, help COMMAND, COMMAND --help: the command's own when there is one.
    if (line.flags.contains("help") || line.words.value(0) == "help") {
        const bool asked = line.words.value(0) == "help";
        const QString word = line.words.value(asked ? 1 : 0);
        const QString name = commandNamed(word);
        if (!word.isEmpty() && name.isEmpty()) {
            err << QCoreApplication::applicationName() << " bookmarks: There's no command '" << word << "'." << Qt::endl
                << "Try '" << QCoreApplication::applicationName() << " bookmarks help'." << Qt::endl;
            return 2;
        }
        if (name.isEmpty() || name == "help")
            help(out, bookmarks.file());
        else
            helpOn(out, name);
        return 0;
    }
    if (!bookmarks.problem().isEmpty()) {
        err << QCoreApplication::applicationName() << " bookmarks: " << bookmarks.problem() << Qt::endl;
        return 1;
    }
    // What the paths go to now, not when they were last looked at.
    bookmarks.refresh();
    if (line.words.isEmpty())
        line.words << "list";
    Command command(bookmarks, line, out, err, cwd.isEmpty() ? QDir::currentPath() : cwd);
    return command.run(line.words[0]);
}

int bookmarksCommand(int argc, char **argv, void (*setUp)(QGuiApplication &)) {
    // Its words are names and paths, never Qt's own options: Qt gets none.
    QStringList args;
    for (int i = 2; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);
    // No window, so no display, and no platform theme waiting on one.
    s_environment = QProcessEnvironment::systemEnvironment();
    qputenv("QT_QPA_PLATFORM", "minimal");
    qputenv("QT_QPA_PLATFORMTHEME", "generic");
    int justTheProgram = 1;
    QGuiApplication app(justTheProgram, argv);
    setUp(app);
    QTextStream out(stdout);
    QTextStream err(stderr);
    return bookmarksCommand(args, out, err);
}

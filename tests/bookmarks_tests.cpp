// The bookmarks bar's model (src/bookmarks.*): the tree on disk, moves,
// paths as the path bar takes them, a file that isn't bookmarks never
// written over, and two windows' changes kept apart. In a file of its own,
// beside upstream's tests, so their changes never meet.

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUrl>
#include <QtTest>
#include <sys/stat.h>
#include <unistd.h>

#include "bookmarks.h"
#include "bookmarkscli.h"

static QStringList bookmarkNames(const QVariantList &items) {
    QStringList out;
    for (const QVariant &v : items)
        out << v.toMap().value("name").toString();
    return out;
}

static QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

static void writeAll(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(bytes);
}

// `folio bookmarks …` run in-process on `file`: its exit code, what it
// printed, and what it said went wrong.
struct Ran {
    int code;
    QString out;
    QString err;
};

static Ran cli(const QString &file, const QString &home, QStringList args, const QString &cwd = {}) {
    QString out, err;
    QTextStream o(&out), e(&err);
    args << "--file" << file;
    const int code = bookmarksCommand(args, o, e, home, cwd.isEmpty() ? home : cwd);
    o.flush();
    e.flush();
    return {code, out, err};
}

static QStringList namesIn(const QString &file, const QString &home, const QString &folder = {}) {
    const Bookmarks b(file, home);
    return bookmarkNames(folder.isEmpty() ? b.items() : b.get(folder).value("children").toList());
}

// Files that aren't bookmarks, most of them good JSON: reading what can be
// read of them would lose the rest at the next save.
static const QList<QByteArray> notBookmarks{
    "{ \"bookmarks\": [ oops",
    "[]",
    R"({"version":1})",
    R"({"version":1,"bookmarks":{}})",
    R"({"version":2,"bookmarks":[]})",
    R"({"version":1,"bookmarks":[3]})",
    R"({"version":1,"bookmarks":[{"name":"F","children":{}}]})",
    R"({"version":1,"bookmarks":[{"name":"X"}]})",
    R"({"version":1,"bookmarks":[{"name":"X","path":7}]})",
    R"({"version":1,"bookmarks":[{"path":"/x"}]})",
    // There but empty (an edit cut short): not the same as no file.
    " \n\t",
};

class BookmarksTests : public QObject {
    Q_OBJECT

private slots:
    void keepATreeAcrossRestarts()
    {
        QTemporaryDir home;
        QDir(home.path()).mkpath("Work/clients/acme");
        QVERIFY(QFile(home.filePath("taxes.pdf")).open(QIODevice::WriteOnly));
        const QString file = home.filePath(".config/app/bookmarks.json");
        {
            Bookmarks b(file, home.path());
            QVERIFY(b.items().isEmpty());
            QVERIFY(!b.add({}, "Inbox", home.filePath("Work")).isEmpty());
            const QString clients = b.addFolder({}, "Clients");
            QVERIFY(!clients.isEmpty());
            // Named apart from the folder it goes to.
            QVERIFY(!b.add(clients, "ACME Corp", home.filePath("Work/clients/acme")).isEmpty());
            const QString archive = b.addFolder(clients, "Archive");
            QVERIFY(!b.add(archive, {}, home.filePath("taxes.pdf")).isEmpty());
            QVERIFY(b.problem().isEmpty());
        }
        Bookmarks b(file, home.path());
        const QVariantList items = b.items();
        QCOMPARE(bookmarkNames(items), (QStringList{"Inbox", "Clients"}));
        const QVariantMap inbox = items.at(0).toMap();
        QCOMPARE(inbox.value("path").toString(), QString("~/Work"));
        QCOMPARE(inbox.value("kind").toString(), QString("folder"));
        const QVariantList clients = items.at(1).toMap().value("children").toList();
        QCOMPARE(bookmarkNames(clients), (QStringList{"ACME Corp", "Archive"}));
        const QVariantMap taxes = clients.at(1).toMap().value("children").toList().at(0).toMap();
        QCOMPARE(taxes.value("name").toString(), QString("taxes.pdf"));
        QCOMPARE(taxes.value("kind").toString(), QString("file"));
        // The folder list for choosing where a bookmark goes, bar first.
        QCOMPARE(bookmarkNames(b.folders()), (QStringList{"Bookmarks Bar", "Clients", "Archive"}));
        QCOMPARE(b.folders().at(2).toMap().value("depth").toInt(), 2);

        // Renamed and pointed elsewhere; a folder keeps having no path.
        const QString id = inbox.value("id").toString();
        QVERIFY(b.edit(id, "Desk", "~/Work/clients").isEmpty());
        QCOMPARE(b.get(id).value("name").toString(), QString("Desk"));
        QCOMPARE(b.get(id).value("path").toString(), QString("~/Work/clients"));
        QCOMPARE(Bookmarks(file, home.path()).items().at(0).toMap().value("name").toString(), QString("Desk"));
    }

    void moveReorderAndRefuseCycles()
    {
        QTemporaryDir home;
        Bookmarks b(home.filePath("bookmarks.json"), home.path());
        const QString a = b.add({}, "A", "/a");
        const QString c = b.add({}, "C", "/c");
        const QString f = b.addFolder({}, "F");
        const QString sub = b.addFolder(f, "Sub");
        QCOMPARE(bookmarkNames(b.items()), (QStringList{"A", "C", "F"}));

        // Index counts the bar as it is, as a drop between two chips does.
        QVERIFY(b.move(a, {}, 2));
        QCOMPARE(bookmarkNames(b.items()), (QStringList{"C", "A", "F"}));
        QVERIFY(b.move(f, {}, 0));
        QCOMPARE(bookmarkNames(b.items()), (QStringList{"F", "C", "A"}));

        // Into a folder, and into a folder inside it.
        QVERIFY(b.move(c, sub));
        QCOMPARE(b.get(c).value("parentId").toString(), sub);
        // A folder can't go inside itself or below itself.
        QVERIFY(!b.move(f, sub));
        QVERIFY(!b.move(f, f));
        QVERIFY(b.move(sub, {}));
        QCOMPARE(bookmarkNames(b.items()), (QStringList{"F", "A", "Sub"}));

        // Removing a folder removes what's in it.
        QVERIFY(b.remove(sub));
        QVERIFY(b.get(c).isEmpty());
        QVERIFY(!b.remove(sub));
        QCOMPARE(bookmarkNames(b.items()), (QStringList{"F", "A"}));
    }

    void pathsWorkLikeThePathBar()
    {
        QTemporaryDir home;
        QDir(home.path()).mkpath("Work");
        Bookmarks b(home.filePath("bookmarks.json"), home.path());
        // ~, file:// and relative paths are all one place, stored with ~.
        QCOMPARE(b.normalize("~/Work/"), QString("~/Work"));
        QCOMPARE(b.normalize(QUrl::fromLocalFile(home.filePath("Work")).toString()), QString("~/Work"));
        QCOMPARE(b.normalize("Work/../Work"), QString("~/Work"));
        QCOMPARE(b.normalize(home.path()), QString("~"));
        QCOMPARE(b.normalize("/etc//"), QString("/etc"));
        // Places that aren't paths stay as written.
        QCOMPARE(b.normalize("recent:"), QString("recent:"));
        QCOMPARE(b.resolve("~/Work"), home.filePath("Work"));
        QCOMPARE(b.defaultName("~"), QString("Home"));
        // Typed in a dialog: relative to the folder shown, else as written.
        QCOMPARE(b.absolute("sub/../x", "~/Work"), QString("~/Work/x"));
        QCOMPARE(b.absolute("x", "/etc"), QString("/etc/x"));
        QCOMPARE(b.absolute("~/a", "/etc"), QString("~/a"));
        QCOMPARE(b.absolute("/a", "~/Work"), QString("/a"));
        QCOMPARE(b.absolute("recent:", "~/Work"), QString("recent:"));
        // Recents isn't a folder: from home, as the path bar does.
        QCOMPARE(b.absolute("Docs", "recent:"), QString("~/Docs"));
        // The base is exact (a folder may end in a space), and a colon after
        // a slash is a file name's, not a scheme.
        QCOMPARE(b.absolute("Child", "~/Work/Target "), QString("~/Work/Target /Child"));
        QCOMPARE(b.absolute("nested/report:2026", "~/Work"), QString("~/Work/nested/report:2026"));

        const QString work = b.add({}, {}, home.filePath("Work"));
        QCOMPARE(b.get(work).value("name").toString(), QString("Work"));
        QCOMPARE(b.find("~/Work"), work);
        QCOMPARE(b.find(home.filePath("Work") + "/"), work);
        QVERIFY(b.find("~/Elsewhere").isEmpty());

        // Gone, then back: refresh() says so.
        const QString gone = b.add({}, "Later", "~/Later");
        QCOMPARE(b.get(gone).value("kind").toString(), QString("missing"));
        QDir(home.path()).mkdir("Later");
        // A click reads it as it is now, before any refresh: the bar opens it.
        QCOMPARE(b.kindOf("~/Later"), QString("folder"));
        QCOMPARE(b.get(gone).value("kind").toString(), QString("missing"));
        QSignalSpy changed(&b, &Bookmarks::changed);
        b.refresh();
        QCOMPARE(changed.count(), 1);
        QCOMPARE(b.get(gone).value("kind").toString(), QString("folder"));
        b.refresh();
        QCOMPARE(changed.count(), 1); // nothing new, no rebuild

        // A drop adds each local item at the drop point, in order, in one save.
        QVERIFY(QFile(home.filePath("a.txt")).open(QIODevice::WriteOnly));
        changed.clear();
        QCOMPARE(b.addUrls({}, {QUrl::fromLocalFile(home.filePath("a.txt")), QUrl("https://example.com"),
                                QUrl::fromLocalFile(home.filePath("Later"))}, 1), 2);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(bookmarkNames(b.items()), (QStringList{"Work", "a.txt", "Later", "Later"}));
    }

    void neverOverwriteABrokenFile()
    {
        QTemporaryDir home;
        const QString file = home.filePath("bookmarks.json");
        for (const QByteArray &junk : notBookmarks) {
            writeAll(file, junk);
            Bookmarks b(file, home.path());
            QVERIFY2(!b.problem().isEmpty(), junk.constData());
            QVERIFY(b.items().isEmpty());
            QVERIFY(b.add({}, "X", "/x").isEmpty());
            QCOMPARE(readAll(file), junk);
        }

        // Fixed by hand: read again, and saving works.
        Bookmarks b(file, home.path());
        writeAll(file, R"({"version":1,"bookmarks":[{"name":"Fixed","path":"/tmp"}]})");
        QVERIFY(QTest::qWaitFor([&] { return b.problem().isEmpty(); }, 3000));
        QCOMPARE(bookmarkNames(b.items()), QStringList{"Fixed"});
        QVERIFY(!b.add({}, "X", "/x").isEmpty());

        // Spoiled again just before a change, before the watcher says so:
        // the change is refused rather than saved over it.
        QSignalSpy changed(&b, &Bookmarks::changed);
        for (const QByteArray &junk : notBookmarks) {
            writeAll(file, R"({"version":1,"bookmarks":[]})");
            QVERIFY(!b.add({}, "Y", "/y").isEmpty());
            writeAll(file, junk);
            changed.clear();
            QVERIFY(b.add({}, "Z", "/z").isEmpty());
            QCOMPARE(readAll(file), junk);
            QVERIFY(!b.problem().isEmpty());
            QCOMPARE(changed.count(), 1);
        }
    }

    void followAnotherProcess()
    {
        QTemporaryDir home;
        const QString file = home.filePath("cfg/bookmarks.json");
        Bookmarks first(file, home.path());
        Bookmarks second(file, home.path());
        QVERIFY(!second.add({}, "From the other window", "/tmp").isEmpty());
        QVERIFY(QTest::qWaitFor([&] { return first.items().size() == 1; }, 3000));
        QCOMPARE(bookmarkNames(first.items()), QStringList{"From the other window"});
    }

    void twoWindowsKeepBothChanges()
    {
        QTemporaryDir home;
        const QString file = home.filePath("cfg/bookmarks.json");
        Bookmarks first(file, home.path());
        Bookmarks second(file, home.path());
        // Neither has heard of the other's change when it makes its own.
        QVERIFY(!first.add({}, "X", "/x").isEmpty());
        QVERIFY(!second.add({}, "Y", "/y").isEmpty());
        QCOMPARE(bookmarkNames(Bookmarks(file, home.path()).items()), (QStringList{"X", "Y"}));
        QVERIFY(QTest::qWaitFor([&] { return first.items().size() == 2; }, 3000));
        QCOMPARE(bookmarkNames(first.items()), (QStringList{"X", "Y"}));
        QCOMPARE(bookmarkNames(second.items()), (QStringList{"X", "Y"}));

        // A partial edit (a name only) keeps what another window changed
        // in the other fields, even before this one has heard of it.
        const QString x = first.find("/x");
        const QString folder = second.addFolder({}, "F");
        QVERIFY(second.move(x, folder));
        QVERIFY(second.edit(x, "", "/elsewhere").isEmpty());
        QVERIFY(first.edit(x, "Renamed", "").isEmpty());
        const Bookmarks fresh(file, home.path());
        QCOMPARE(fresh.get(x).value("name").toString(), QString("Renamed"));
        QCOMPARE(fresh.get(x).value("parentId").toString(), folder);
        QCOMPARE(fresh.get(x).value("path").toString(), QString("/elsewhere"));
    }

    void idsLastAcrossChangesFromElsewhere()
    {
        QTemporaryDir home;
        const QString file = home.filePath("cfg/bookmarks.json");
        Bookmarks first(file, home.path());
        const QString folder = first.addFolder({}, "F");
        const QString a = first.add(folder, "A", "/a");
        {
            Bookmarks other(file, home.path());
            QVERIFY(!other.addFolder({}, "From elsewhere", 0).isEmpty());
        }
        QVERIFY(QTest::qWaitFor([&] { return first.items().size() == 2; }, 3000));
        // An editor still holding `a` edits the same bookmark.
        QCOMPARE(first.get(a).value("name").toString(), QString("A"));
        QCOMPARE(first.get(a).value("parentId").toString(), folder);
        QVERIFY(first.edit(a, "A2", {}).isEmpty());
        QCOMPARE(Bookmarks(file, home.path()).get(a).value("name").toString(), QString("A2"));

        // A file written by hand, without ids: every window reading it
        // agrees on them, and the next save keeps them.
        writeAll(file, R"({"bookmarks":[{"name":"F","children":[{"name":"","path":"/tmp"}]}]})");
        Bookmarks one(file, home.path());
        Bookmarks two(file, home.path());
        QCOMPARE(one.items(), two.items());
        const QString tmp = one.find("/tmp");
        QVERIFY(!tmp.isEmpty());
        QCOMPARE(one.get(tmp).value("name").toString(), QString("tmp"));
        QVERIFY(!one.add({}, "B", "/b").isEmpty());
        QVERIFY(QTest::qWaitFor([&] { return two.items().size() == 2; }, 3000));
        QCOMPARE(two.get(tmp).value("path").toString(), QString("/tmp"));
        const QJsonArray saved = QJsonDocument::fromJson(readAll(file)).object().value("bookmarks").toArray();
        QCOMPARE(saved.at(0).toObject().value("children").toArray().at(0).toObject().value("id").toString(), tmp);
    }

    void aFailedSaveShowsWhatsOnDisk()
    {
        QTemporaryDir home;
        const QString dir = home.filePath("cfg");
        const QString file = dir + "/bookmarks.json";
        Bookmarks b(file, home.path());
        const QString a = b.add({}, "A", "/a");
        QVERIFY(!a.isEmpty());
        const QByteArray before = readAll(file);

        struct Restore {
            QString dir;
            ~Restore() { QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner); }
        } restore{dir};
        QFile::setPermissions(dir, QFile::ReadOwner | QFile::ExeOwner);
        if (QFileInfo(dir).isWritable())
            QSKIP("Permissions don't apply (running as root?)");

        // What the bar would rebuild from at each change.
        QVariantList shown;
        int changes = 0;
        connect(&b, &Bookmarks::changed, this, [&] {
            shown = b.items();
            ++changes;
        });
        QVERIFY(b.add({}, "B", "/b").isEmpty());
        QCOMPARE(changes, 1);
        QCOMPARE(bookmarkNames(shown), QStringList{"A"});
        QVERIFY(!b.problem().isEmpty());
        QVERIFY(!b.edit(a, "Renamed", {}, {}).isEmpty());
        QCOMPARE(changes, 2);
        QCOMPARE(bookmarkNames(shown), QStringList{"A"});
        QCOMPARE(readAll(file), before);

        QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QVERIFY(!b.add({}, "B", "/b").isEmpty());
        QVERIFY(b.problem().isEmpty());
        QCOMPARE(bookmarkNames(shown), (QStringList{"A", "B"}));
    }

    void editIsAllOrNothing()
    {
        QTemporaryDir home;
        const QString file = home.filePath("bookmarks.json");
        Bookmarks b(file, home.path());
        const QString f = b.addFolder({}, "F");
        const QString sub = b.addFolder(f, "Sub");
        const QString a = b.add({}, "A", "/a");
        QVERIFY(b.isWithin(sub, f));
        QVERIFY(b.isWithin(f, f));
        QVERIFY(b.isWithin(sub, {}));
        QVERIFY(!b.isWithin(f, sub));
        QVERIFY(!b.isWithin(a, f));

        // A folder into its own subfolder: nothing of the edit is saved.
        const QByteArray before = readAll(file);
        QCOMPARE(b.edit(f, "Renamed", {}, sub), QString("A folder can't go inside itself."));
        QCOMPARE(b.edit(f, "Renamed", {}, f), QString("A folder can't go inside itself."));
        QCOMPARE(readAll(file), before);
        QCOMPARE(b.get(f).value("name").toString(), QString("F"));
        QVERIFY(!b.edit("nothing", "X", {}, {}).isEmpty());

        // Renamed, pointed elsewhere and moved in one save.
        QSignalSpy changed(&b, &Bookmarks::changed);
        QCOMPARE(b.edit(a, "Desk", "/elsewhere", sub), QString());
        QCOMPARE(changed.count(), 1);
        const QVariantMap desk = Bookmarks(file, home.path()).get(a);
        QCOMPARE(desk.value("name").toString(), QString("Desk"));
        QCOMPARE(desk.value("path").toString(), QString("/elsewhere"));
        QCOMPARE(desk.value("parentId").toString(), sub);
        // Already there: stays where it is in the folder.
        QVERIFY(!b.add(sub, "B", "/b").isEmpty());
        QCOMPARE(b.edit(a, {}, {}, sub), QString());
        QCOMPARE(bookmarkNames(b.get(sub).value("children").toList()), (QStringList{"Desk", "B"}));
    }

    // The command line: the bar as a tree, one item, and the bookmarks
    // going to a path, as text and as JSON.
    void commandLineListsShowsAndFinds()
    {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        QDir(home).mkpath("Work/clients/acme");
        const QString file = dir.filePath("cfg/bookmarks.json");
        Bookmarks b(file, home);
        const QString work = b.add({}, "Work", home + "/Work");
        const QString clients = b.addFolder({}, "Clients");
        const QString acme = b.add(clients, "ACME Corp", home + "/Work/clients/acme");
        const QString gone = b.add({}, "Gone", home + "/nowhere");

        Ran r = cli(file, home, {});
        QCOMPARE(r.code, 0);
        QCOMPARE(r.out, QString(work + "  Work         ~/Work\n"
                                + clients + "  Clients/\n"
                                + acme + "    ACME Corp  ~/Work/clients/acme\n"
                                + gone + "  Gone         ~/nowhere  (missing)\n"));
        r = cli(file, home, {"list", "Clients"});
        QCOMPARE(r.out, QString(acme + "  ACME Corp  ~/Work/clients/acme\n"));
        r = cli(file, home, {"list", "--json"});
        const QJsonArray all = QJsonDocument::fromJson(r.out.toUtf8()).array();
        QCOMPARE(all.size(), 3);
        QCOMPARE(all[1].toObject().value("children").toArray()[0].toObject().value("id").toString(), acme);
        QCOMPARE(all[2].toObject().value("kind").toString(), QString("missing"));

        r = cli(file, home, {"show", "clients/acme corp", "--json"});
        QCOMPARE(r.code, 0);
        const QJsonObject shown = QJsonDocument::fromJson(r.out.toUtf8()).object();
        QCOMPARE(shown.value("id").toString(), acme);
        QCOMPARE(shown.value("parentId").toString(), clients);
        QCOMPARE(shown.value("position").toInt(), 1);
        QCOMPARE(shown.value("namePath").toString(), QString("Clients/ACME Corp"));
        r = cli(file, home, {"show", acme});
        QVERIFY(r.out.contains("in:        Clients\n"));
        QVERIFY(r.out.contains("path:      ~/Work/clients/acme\n"));

        // Like grep: what goes there, or nothing and 1. A relative path is
        // taken from where the command runs.
        r = cli(file, home, {"find", "."}, home + "/Work");
        QCOMPARE(r.code, 0);
        QCOMPARE(r.out, QString(work + "  Work\n"));
        r = cli(file, home, {"find", "/elsewhere"});
        QCOMPARE(r.code, 1);
        QVERIFY(r.out.isEmpty() && r.err.isEmpty());
        r = cli(file, home, {"find", "~/Work/clients/acme/", "--json"});
        QCOMPARE(QJsonDocument::fromJson(r.out.toUtf8()).array().size(), 1);

        r = cli(file, home, {"help"});
        QCOMPARE(r.code, 0);
        QVERIFY(r.out.contains(file));
    }

    void commandLineAddsWhereItsTold()
    {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        QDir(home).mkpath("Work/clients/acme");
        QDir(home).mkpath("Music");
        const QString file = dir.filePath("cfg/bookmarks.json");

        Ran r = cli(file, home, {"add", "clients"}, home + "/Work");
        QCOMPARE(r.code, 0);
        const QString clients = r.out.trimmed();
        QCOMPARE(Bookmarks(file, home).get(clients).value("path").toString(), QString("~/Work/clients"));
        QCOMPARE(cli(file, home, {"add", "~/Music", "--at", "1", "--name", "Tunes"}).code, 0);
        r = cli(file, home, {"mkdir", "Folder", "--after", "Tunes", "--json"});
        QCOMPARE(r.code, 0);
        const QString folder = QJsonDocument::fromJson(r.out.toUtf8()).object().value("id").toString();
        QCOMPARE(namesIn(file, home), (QStringList{"Tunes", "Folder", "clients"}));
        QCOMPARE(cli(file, home, {"add", "~/Work", "--in", "Folder"}).code, 0);
        QCOMPARE(cli(file, home, {"add", "~", "--in", folder, "--at", "9"}).code, 0);
        QCOMPARE(cli(file, home, {"add", "/", "--before", "Folder/Work"}).code, 0);
        QCOMPARE(namesIn(file, home, folder), (QStringList{"/", "Work", "Home"}));

        // Somewhere that doesn't exist yet: kept, with a word about it.
        r = cli(file, home, {"add", "~/Later"});
        QCOMPARE(r.code, 0);
        QVERIFY(r.err.contains("doesn't exist"));

        const QByteArray before = readAll(file);
        QCOMPARE(cli(file, home, {"add", "/tmp", "--at", "0"}).code, 2);
        QCOMPARE(cli(file, home, {"add", "/tmp", "--in", "Tunes"}).code, 1);
        QCOMPARE(cli(file, home, {"add", "/tmp", "--in", "Nowhere"}).code, 1);
        QCOMPARE(cli(file, home, {"add", "/tmp", "--before", "Tunes", "--at", "2"}).code, 2);
        QCOMPARE(cli(file, home, {"add"}).code, 2);
        QCOMPARE(cli(file, home, {"mkdir", " "}).code, 2);
        QCOMPARE(cli(file, home, {"add", "/tmp", "--frob"}).code, 2);
        QCOMPARE(cli(file, home, {"rename", "Tunes", "X", "--json"}).code, 2);
        QCOMPARE(cli(file, home, {"frob"}).code, 2);
        QCOMPARE(readAll(file), before);
    }

    // --at is where it ends up; --before and --after are beside another.
    void commandLineMovesWhereItsTold()
    {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString file = dir.filePath("cfg/bookmarks.json");
        Bookmarks b(file, home);
        for (const char *name : {"A", "B", "C", "D"})
            QVERIFY(!b.add({}, name, QString("/") + name).isEmpty());
        const auto move = [&](const QStringList &args) { return cli(file, home, QStringList{"move"} + args).code; };

        QCOMPARE(move({"A", "--at", "3"}), 0);
        QCOMPARE(namesIn(file, home), (QStringList{"B", "C", "A", "D"}));
        QCOMPARE(move({"D", "--at", "1"}), 0);
        QCOMPARE(namesIn(file, home), (QStringList{"D", "B", "C", "A"}));
        QCOMPARE(move({"D", "--at", "4"}), 0);
        QCOMPARE(namesIn(file, home), (QStringList{"B", "C", "A", "D"}));
        QCOMPARE(move({"B", "--at", "99"}), 0);
        QCOMPARE(namesIn(file, home), (QStringList{"C", "A", "D", "B"}));
        QCOMPARE(move({"B", "--after", "C"}), 0);
        QCOMPARE(namesIn(file, home), (QStringList{"C", "B", "A", "D"}));
        QCOMPARE(move({"C", "--before", "D"}), 0);
        QCOMPARE(namesIn(file, home), (QStringList{"B", "A", "C", "D"}));
        QCOMPARE(move({"B", "--before", "B"}), 0);
        QCOMPARE(namesIn(file, home), (QStringList{"B", "A", "C", "D"}));

        const QString f = b.addFolder({}, "F");
        const QString g = b.addFolder(f, "G");
        QCOMPARE(move({"/A", "--in", "F"}), 0);
        QCOMPARE(move({"B", "--in", "F", "--at", "1"}), 0);
        QCOMPARE(namesIn(file, home, f), (QStringList{"B", "G", "A"}));
        // Without --in, --at stays in its folder.
        QCOMPARE(move({"F/A", "--at", "1"}), 0);
        QCOMPARE(namesIn(file, home, f), (QStringList{"A", "B", "G"}));
        QCOMPARE(move({"F/B", "--in", "/"}), 0);
        QCOMPARE(namesIn(file, home), (QStringList{"C", "D", "F", "B"}));

        const QByteArray before = readAll(file);
        Ran r = cli(file, home, {"move", "F", "--in", "F/G"});
        QCOMPARE(r.code, 1);
        QVERIFY(r.err.contains("inside itself"));
        QCOMPARE(move({"F", "--in", "F"}), 1);
        QCOMPARE(move({"F", "--after", g}), 1);
        QCOMPARE(move({"C"}), 2);
        QCOMPARE(move({"C", "--before", "D", "--in", "F"}), 2);
        QCOMPARE(move({"Nothing", "--at", "1"}), 1);
        QCOMPARE(readAll(file), before);
    }

    void commandLineRenamesEditsAndRemoves()
    {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString file = dir.filePath("cfg/bookmarks.json");
        Bookmarks b(file, home);
        const QString x = b.add({}, "X", "/x");
        const QString twin = b.add({}, "Twin", "/x");
        const QString f = b.addFolder({}, "F");
        const QString inner = b.add(f, "Inner", "/inner");

        QCOMPARE(cli(file, home, {"rename", "X", "Ex"}).code, 0);
        QCOMPARE(cli(file, home, {"edit", "Ex", "--path", "/ex", "--name", "Y"}).code, 0);
        QCOMPARE(Bookmarks(file, home).get(x).value("path").toString(), QString("/ex"));
        QCOMPARE(Bookmarks(file, home).get(x).value("name").toString(), QString("Y"));
        QCOMPARE(cli(file, home, {"edit", "F", "--path", "/f"}).code, 1);
        QCOMPARE(cli(file, home, {"edit", "F"}).code, 2);
        QCOMPARE(cli(file, home, {"rename", "F", ""}).code, 2);

        // Two go to /x now: a path that's both is named by an id instead.
        QCOMPARE(cli(file, home, {"edit", "Y", "--path", "/x"}).code, 0);
        const QByteArray before = readAll(file);
        Ran r = cli(file, home, {"remove", "/x"});
        QCOMPARE(r.code, 1);
        QVERIFY(r.err.contains(x) && r.err.contains(twin));
        // A folder with things in it goes only with -r; nothing goes when
        // one of them can't.
        r = cli(file, home, {"remove", twin, "F"});
        QCOMPARE(r.code, 1);
        QVERIFY(r.err.contains("-r"));
        QCOMPARE(readAll(file), before);
        QCOMPARE(cli(file, home, {"remove", twin, "F", "F/Inner", "-r"}).code, 0);
        QCOMPARE(namesIn(file, home), QStringList{"Y"});
        QVERIFY(Bookmarks(file, home).get(inner).isEmpty());
        QCOMPARE(cli(file, home, {"rm", x}).code, 0);
        QVERIFY(namesIn(file, home).isEmpty());
        QCOMPARE(cli(file, home, {"open", "F"}).code, 1);
    }

    // The help is all there is to go by: every command, the exit codes and
    // the JSON in the whole, usage and examples in each command's own, and
    // a command used wrongly points to its own.
    void commandLineHelpsWithEveryCommand()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("bookmarks.json");
        const Ran all = cli(file, dir.path(), {"help"});
        QCOMPARE(all.code, 0);
        QCOMPARE(cli(file, dir.path(), {"--help"}).out, all.out);
        for (const QString &word : QStringList{"list", "show", "find", "add", "mkdir", "rename", "edit", "move", "remove", "open"}) {
            QVERIFY2(all.out.contains("\n  " + QString(word) + " "), qPrintable(word));
            const Ran one = cli(file, dir.path(), {"help", word});
            QCOMPARE(one.code, 0);
            QVERIFY2(one.out.contains(" bookmarks " + QString(word)), qPrintable(one.out));
            QVERIFY2(one.out.count("\n  ") >= 1, qPrintable(word + ": no example"));
            QCOMPARE(cli(file, dir.path(), {word, "--help"}).out, one.out);
        }
        QCOMPARE(cli(file, dir.path(), {"mv", "-h"}).out, cli(file, dir.path(), {"help", "move"}).out);
        for (const QString &part : QStringList{"Exit status", "--json", "\"parentId\"", "Examples:", file})
            QVERIFY2(all.out.contains(part), qPrintable(part));
        for (const QString &line : all.out.split('\n'))
            QVERIFY2(line.size() <= 80 || line.startsWith("Kept in"), qPrintable(line));
        const Ran unknown = cli(file, dir.path(), {"help", "nope"});
        QCOMPARE(unknown.code, 2);
        QVERIFY(unknown.out.isEmpty());
        const Ran wrong = cli(file, dir.path(), {"move", "x"});
        QCOMPARE(wrong.code, 2);
        QVERIFY2(wrong.err.contains("bookmarks help move'"), qPrintable(wrong.err));
        QVERIFY(!QFile::exists(file));
    }

    void commandLineLeavesABrokenFileAlone()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("cfg/bookmarks.json");
        QDir().mkpath(dir.filePath("cfg"));
        writeAll(file, notBookmarks[0]);
        for (const QStringList &args : {QStringList{"list"}, QStringList{"add", "/tmp"}, QStringList{"mkdir", "F"}}) {
            const Ran r = cli(file, dir.path(), args);
            QCOMPARE(r.code, 1);
            QVERIFY(r.err.contains(file));
        }
        QCOMPARE(readAll(file), notBookmarks[0]);
    }

    // A window open on the same file follows what the command line does.
    void commandLineChangesReachOpenWindows()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("cfg/bookmarks.json");
        Bookmarks window(file, dir.path());
        QCOMPARE(cli(file, dir.path(), {"add", "/tmp", "--name", "From a terminal"}).code, 0);
        QVERIFY(QTest::qWaitFor([&] { return window.items().size() == 1; }, 3000));
        QCOMPARE(bookmarkNames(window.items()), QStringList{"From a terminal"});
    }

    // The command line reads the bar, then saves: a window that saves in
    // between moves things, and the change is made to the bar as it is
    // then. Placement and removal are worked out under the lock.
    void commandLineChangesWhatsThereWhenItSaves()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("cfg/bookmarks.json");
        Bookmarks cli(file, dir.path());
        QStringList ids;
        for (const char *name : {"A", "B", "C", "D"})
            ids << cli.add({}, name, QString("/") + name);
        Bookmarks window(file, dir.path());
        // Not yet heard of by `cli`: no events run in between.
        QVERIFY(window.move(ids[1], {}, -1));
        QCOMPARE(namesIn(file, dir.path()), (QStringList{"A", "C", "D", "B"}));
        Bookmarks::Place after;
        after.anchor = ids[2];
        after.after = true;
        QCOMPARE(cli.moveTo(ids[0], after), QString());
        QCOMPARE(namesIn(file, dir.path()), (QStringList{"C", "A", "D", "B"}));

        QVERIFY(window.move(ids[0], {}, -1));
        QCOMPARE(namesIn(file, dir.path()), (QStringList{"C", "D", "B", "A"}));
        Bookmarks::Place third;
        third.at = 2;
        QCOMPARE(cli.moveTo(ids[0], third), QString());
        QCOMPARE(namesIn(file, dir.path()), (QStringList{"C", "D", "A", "B"}));

        // A folder that gained a bookmark isn't removed without -r, and
        // nothing is removed when one of them has gone.
        const QString f = cli.addFolder({}, "F");
        QVERIFY(!window.add(f, "New", "/new").isEmpty());
        QVERIFY(!cli.removeAll({f}, false).isEmpty());
        QVERIFY(window.remove(ids[3]));
        QVERIFY(!cli.removeAll({ids[0], ids[3]}, false).isEmpty());
        QCOMPARE(namesIn(file, dir.path()), (QStringList{"C", "A", "B", "F"}));
        QCOMPARE(cli.removeAll({f, ids[0]}, true), QString());
        QCOMPARE(namesIn(file, dir.path()), (QStringList{"C", "B"}));
        // Beside one that has gone is nowhere.
        Bookmarks::Place beside;
        beside.anchor = ids[3];
        QString id;
        QVERIFY(!cli.addAt(beside, false, "X", "/x", &id).isEmpty());
        QCOMPARE(namesIn(file, dir.path()), (QStringList{"C", "B"}));
    }

    // Names and paths are taken as they are: a name that ends in a slash,
    // a folder whose name ends in a space, something that only opens from
    // the bar.
    void commandLineTakesNamesAndPathsAsTheyAre()
    {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        QDir(home).mkpath("target");
        QDir(home).mkpath("target ");
        const QString file = dir.filePath("cfg/bookmarks.json");
        const QString slashed = cli(file, home, {"mkdir", "A/"}).out.trimmed();
        const QString plain = cli(file, home, {"mkdir", "A"}).out.trimmed();
        Ran r = cli(file, home, {"show", "A/", "--json"});
        QCOMPARE(QJsonDocument::fromJson(r.out.toUtf8()).object().value("id").toString(), slashed);
        QCOMPARE(cli(file, home, {"remove", "A/"}).code, 0);
        QCOMPARE(namesIn(file, home), QStringList{"A"});
        // As list shows a folder: A/ when there's no A/ any more.
        r = cli(file, home, {"show", "A/", "--json"});
        QCOMPARE(QJsonDocument::fromJson(r.out.toUtf8()).object().value("id").toString(), plain);

        r = cli(file, home, {"add", "target ", "--json"});
        QCOMPARE(QJsonDocument::fromJson(r.out.toUtf8()).object().value("path").toString(), QString("~/target "));
        QCOMPARE(cli(file, home, {"find", "target "}).code, 0);
        QCOMPARE(cli(file, home, {"find", "target"}).code, 1);

        QCOMPARE(cli(file, home, {"add", "recent:", "--name", "Recents"}).code, 0);
        r = cli(file, home, {"open", "Recents"});
        QCOMPARE(r.code, 1);
        QVERIFY(r.err.contains("from the bar"));
    }
};

QTEST_GUILESS_MAIN(BookmarksTests)
#include "bookmarks_tests.moc"

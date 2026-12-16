/* test_open_controller.cpp — T6 + T7 done-when, at the controller level:
 * 1. dialog and drag & drop both funnel into openPst and write the same
 *    §3.4 log record shape;
 * 2. clean.pst populates the model with the fixture's folders and counts;
 * 3. a non-PST leaves the tree in the "Kein Postfach geöffnet" state and the
 *    banner with the mapped German string;
 * 4. the app does not exit (AC-06) — verified on a real ShellWindow with a
 *    simulated drop;
 * 5. the §5.3 index write never changes the open outcome: with a usable
 *    PST_INDEX_DB the tree lands in the store, with an unusable one (or none)
 *    the open still returns PST_OK;
 * 6. (T7) every §3.3 error code reaches its own banner row, the meta line
 *    follows ui-design §3, damage surfaces as a warning plus the model role,
 *    and PST_ERR_ARG keeps the row-1 fallback (D-104).
 *
 * Run with QT_QPA_PLATFORM=offscreen. Fixtures come from FIXTURES_DIR.
 */
#include <QtTest>

#include <QApplication>
#include <QCoreApplication>
#include <QDropEvent>
#include <QFile>
#include <QMimeData>
#include <QTemporaryDir>
#include <QUrl>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "cap_fixture.h"

#include "../src/messages.h"
#include "../src/open_controller.h"
#include "../src/sha256.h"
#include "../src/shell_window.h"

namespace {

QString fixture(const char* name) {
    return QString(FIXTURES_DIR) + "/" + name;
}

/* A private copy of a fixture: the IO-cause tests must change a file's mode or
 * hold a lock on it without touching the pinned corpus. */
QString copyInto(const QTemporaryDir& dir, const char* name) {
    const QString path = dir.path() + "/" + name;
    return QFile::copy(fixture(name), path) ? path : QString();
}

std::vector<QString> logLines(const QString& path) {
    std::vector<QString> lines;
    std::ifstream in(path.toStdString());
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(QString::fromStdString(line));
    }
    return lines;
}

/* Key names of a §3.4 record, in order. */
std::vector<QString> keysOf(const QString& line) {
    std::vector<QString> keys;
    for (const QString& token : line.split(' ')) {
        keys.push_back(token.split('=')[0]);
    }
    return keys;
}

const std::vector<QString> kOkKeys = {
    "ts", "event", "outcome", "path_hash", "folders", "mail_estimate", "elapsed_ms"};
const std::vector<QString> kErrorKeys = {
    "ts", "event", "outcome", "code", "path_hash", "elapsed_ms"};

/* Qt delivers Drop only through its drag manager: a hand-built QDropEvent
 * posted to a widget is not dispatched to dropEvent (QWidget::event returns
 * false for it). The probe therefore calls the window's own dropEvent
 * override — the exact handler the platform invokes on a real drop — so the
 * window-level wiring (AC-04, AC-06) is still exercised. */
class ShellWindowProbe : public ShellWindow {
public:
    ShellWindowProbe(OpenController& controller, const Tokens& tokens, ThemeRole role)
        : ShellWindow(controller, tokens, role) {}
    void simulateDrop(QDropEvent* event) { dropEvent(event); }
};

}  // namespace

class TestOpenController : public QObject {
    Q_OBJECT

private slots:
    void sha256KnownVector();
    void dialogAndDropSameLogShape();
    void cleanFixturePopulatesModel();
    void nonPstErrorState();
    void windowSurvivesError();
    void capHitShowsWarning();
    void shortReadIsNotATruncation();
    void bannerRowsAndMetaFollowTheTable();
    void missingFileShowsItsOwnRow();
    void unreadableFileShowsItsOwnRow();
    void lockedFileShowsItsOwnRow();
    void encryptedShowsEncryptedBannerAndWindowSurvives();
    void damagedFixtureSurfacesWarningRatioAndRole();
    void argCodeKeepsTheRowOneFallback();
    void indexWriteRunsWhenConfigured();
    void indexWriteFailureNeverFailsTheOpen();
};

void TestOpenController::sha256KnownVector() {
    /* NFR-SEC-002: the log carries only the SHA-256 of the path; the
     * hand-rolled implementation must match the standard vector. */
    QCOMPARE(QString::fromStdString(sha256::hex("abc")),
             QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
}

void TestOpenController::dialogAndDropSameLogShape() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString log = dir.path() + "/open.log";

    OpenController controller(log.toStdString(), []() { return fixture("clean.pst"); });

    /* Toolbar entry point: picker stub stands in for the native dialog. */
    const auto viaDialog = controller.openViaDialog();
    QVERIFY(viaDialog.ok);

    /* Drag & drop entry point: simulated drop of the same file. */
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(fixture("clean.pst"))});
    const auto viaDrop = controller.openViaDrop(mime);
    QVERIFY(viaDrop.ok);

    const auto lines = logLines(log);
    QCOMPARE(lines.size(), size_t(2));
    QCOMPARE(keysOf(lines[0]), kOkKeys);
    QCOMPARE(keysOf(lines[1]), kOkKeys);
    QCOMPARE(keysOf(lines[0]), keysOf(lines[1]));
    QCOMPARE(viaDialog.folderCount, viaDrop.folderCount);
    QCOMPARE(viaDialog.mailEstimate, viaDrop.mailEstimate);
    /* Hash-only path: the plain path never appears in the record. */
    QVERIFY(!lines[0].contains("fixtures"));
}

void TestOpenController::cleanFixturePopulatesModel() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());

    const auto outcome = controller.openPst(fixture("clean.pst"));
    QVERIFY(outcome.ok);
    QCOMPARE(outcome.folderCount, 2u);
    QCOMPARE(outcome.mailEstimate, 7u);

    FolderTreeModel& model = controller.model();
    QCOMPARE(model.rowCount(), 1);  /* Postfach is the only top-level folder */
    const QModelIndex postfach = model.index(0, FolderTreeModel::Name);
    QCOMPARE(model.data(postfach, Qt::DisplayRole).toString(), QString("Postfach"));
    QCOMPARE(model.data(model.index(0, FolderTreeModel::Count), Qt::DisplayRole).toString(),
             QString("≈ 5"));  /* provisional counts carry "≈" (ui-design §3) */

    const QModelIndex child = model.index(0, FolderTreeModel::Name, postfach);
    QVERIFY(child.isValid());
    QCOMPARE(model.data(child, Qt::DisplayRole).toString(), QString("Gelöschte"));
    QCOMPARE(model.data(model.index(0, FolderTreeModel::Count, postfach), Qt::DisplayRole).toString(),
             QString("≈ 2"));
    QCOMPARE(model.parent(child), postfach);

    QVERIFY(controller.statusText().contains("clean.pst"));
    QVERIFY(controller.statusText().contains(QString::fromStdString(messages::indexingPending())));
    QCOMPARE(controller.bannerKind(), OpenController::None);
}

void TestOpenController::nonPstErrorState() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString log = dir.path() + "/open.log";
    OpenController controller(log.toStdString());

    const auto outcome = controller.openPst(fixture("garbage.bin"));
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.code, PST_ERR_NOT_A_PST);
    QCOMPARE(controller.bannerKind(), OpenController::Error);
    QCOMPARE(controller.bannerText(), QString::fromStdString(messages::notAPst()));
    QCOMPARE(controller.model().rowCount(), 0);
    QCOMPARE(controller.statusText(), QString::fromStdString(messages::emptyTree()));

    const auto lines = logLines(log);
    QCOMPARE(lines.size(), size_t(1));
    QCOMPARE(keysOf(lines[0]), kErrorKeys);
    QVERIFY(lines[0].contains("outcome=error code=1"));
}

void TestOpenController::windowSurvivesError() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());

    Tokens tokens;
    QVERIFY(Tokens::load(QStringLiteral(TOKENS_PATH), tokens));
    ShellWindowProbe window(controller, tokens, Light);
    window.show();
    QVERIFY(window.isVisible());

    /* Simulated drop of a non-PST file into the window's drop handler. */
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(fixture("garbage.bin"))});
    QDropEvent event(QPointF(10, 10), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    window.simulateDrop(&event);

    QVERIFY(window.isVisible());          /* AC-06: the app does not exit */
    QVERIFY(window.bannerVisible());
    QCOMPARE(window.bannerText(), QString::fromStdString(messages::notAPst()));
    QCOMPARE(window.treeRowCount(), 0);
    QVERIFY(!window.treeVisible());
    QCOMPARE(window.statusText(), QString::fromStdString(messages::emptyTree()));
}

/* FEAT-002 D-103 narrowed bit 0 to cap-truncation, so the warning banner is now
 * proven on a file that genuinely hits the §5.1 node cap rather than on
 * `truncated.pst` (a short read). Same banner, same text, real cause. */
void TestOpenController::capHitShowsWarning() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString capFile = cap_fixture::path(dir);
    QVERIFY(!capFile.isEmpty());
    OpenController controller((dir.path() + "/open.log").toStdString());

    const auto outcome = controller.openPst(capFile);
    QVERIFY(outcome.ok);
    QVERIFY(outcome.truncated);
    QCOMPARE(outcome.folderCount, 9999u);  /* NODE_CAP 10 000 nodes incl. root (§5.1) */
    QCOMPARE(controller.bannerKind(), OpenController::Warning);
    QCOMPARE(controller.bannerText(), QString::fromStdString(messages::truncatedWarning()));
    QCOMPARE(controller.model().rowCount(), 1);  /* the chain hangs off the root container */
}

/* The FEAT-001 assertion that read bit 0 on `truncated.pst` is updated to the
 * narrowed semantics (D-103): a short read is a damage cause, not a truncation.
 * T6 mirrored bit 1 in the ABI (version 2), so the observable state is now the
 * partial tree *plus* the damage banner — bit 0 stays clear. */
void TestOpenController::shortReadIsNotATruncation() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());

    const auto outcome = controller.openPst(fixture("truncated.pst"));
    QVERIFY(outcome.ok);
    QVERIFY(!outcome.truncated);
    QVERIFY(outcome.damaged);
    QCOMPARE(outcome.folderCount, 2u);  /* partial tree: Postfach + Inbox (§4 fixture note) */
    QCOMPARE(controller.bannerKind(), OpenController::Warning);
    QCOMPARE(controller.bannerText(), QString::fromStdString(messages::damagedWarning()));
    QCOMPARE(controller.model().rowCount(), 1);

    /* Both emitted folders lost a child reference, so none of them is readable:
     * §5.1 counts every folder the walk could not resolve. */
    FolderTreeModel& model = controller.model();
    QCOMPARE(model.totalFolderCount(), 2);
    QCOMPARE(model.damagedFolderCount(), 2);
    QVERIFY(controller.statusText().contains(QString::fromStdString(
        messages::readableRatio(0, 2))));
    /* Line 2 names the unreadable folders (§3, U-011), not the cap. */
    QVERIFY(!controller.bannerMeta().contains("Lesegrenze"));
    QVERIFY(controller.bannerMeta().contains("Postfach"));
}

/* §3.3 is the single source of every banner row (NFR-USE-002); ui-design §3
 * (U-008) adds line 2 only where a row names a cause without a next step. */
void TestOpenController::bannerRowsAndMetaFollowTheTable() {
    const std::string otherFile = "Bitte eine andere .pst-Datei auswählen.";
    struct Row { int code; const std::string& text; bool meta; };
    const Row rows[] = {
        {PST_ERR_NOT_A_PST,   messages::notAPst(),      true},
        {PST_ERR_IO_MISSING,  messages::ioMissing(),    false},
        {PST_ERR_IO_PERM,     messages::ioPermission(), false},
        {PST_ERR_IO_LOCKED,   messages::ioLocked(),     false},
        {PST_ERR_UNSUPPORTED, messages::unsupported(),  true},
        {PST_ERR_ENCRYPTED,   messages::encrypted(),    true},
        {PST_ERR_BAD_STRUCT,  messages::badStruct(),    true},
        {PST_ERR_INTERNAL,    messages::internal(),     true},
    };
    for (const Row& row : rows) {
        QCOMPARE(messages::bannerFor(row.code), row.text);
        QCOMPARE(messages::bannerMetaFor(row.code),
                 row.meta ? otherFile : std::string());
    }

    /* D-104: PST_ERR_ARG has no row in §3.3 — line 1 keeps the fallback and
     * line 2 stays empty, so the banner never invents a message. */
    QCOMPARE(messages::bannerFor(PST_ERR_ARG), messages::notAPst());
    QVERIFY(messages::bannerMetaFor(PST_ERR_ARG).empty());

    /* U-011: exactly one banner per open. Damaged outranks truncated on line 1;
     * when both bits are set line 2 names both facts. */
    QCOMPARE(messages::warningFor(true, true), messages::damagedWarning());
    QCOMPARE(messages::warningFor(false, true), messages::damagedWarning());
    QCOMPARE(messages::warningFor(true, false), messages::truncatedWarning());
    QCOMPARE(messages::warningFor(false, false), std::string());
    const std::string bothBits = messages::damageBannerMeta(true, {"Postfach", "Inbox"});
    QVERIFY(bothBits.find("Lesegrenze") != std::string::npos);
    QVERIFY(bothBits.find("Postfach, Inbox") != std::string::npos);

    /* §3 line 2 enumerates at most five names, then „… und N weitere". */
    QCOMPARE(messages::folderList({"a", "b", "c", "d", "e", "f", "g"}),
             std::string("a, b, c, d, e … und 2 weitere"));
    QCOMPARE(messages::readableRatio(2, 3), std::string("2 von 3 Ordnern lesbar"));
}

/* AC-01: the missing-file cause gets its own row, not the row-1 fallback. */
void TestOpenController::missingFileShowsItsOwnRow() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());

    const auto outcome = controller.openPst(dir.path() + "/no-such-file.pst");
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.code, PST_ERR_IO_MISSING);
    QCOMPARE(controller.bannerKind(), OpenController::Error);
    QCOMPARE(controller.bannerText(), QString::fromStdString(messages::ioMissing()));
    QVERIFY(controller.bannerMeta().isEmpty());  /* the row already names the step */
    QCOMPARE(controller.model().rowCount(), 0);
}

/* AC-01: an unreadable file (mode 000, not root) reports the permission row. */
void TestOpenController::unreadableFileShowsItsOwnRow() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString copy = copyInto(dir, "clean.pst");
    QVERIFY(!copy.isEmpty());
    QVERIFY(::chmod(copy.toUtf8().constData(), 0000) == 0);

    OpenController controller((dir.path() + "/open.log").toStdString());
    const auto outcome = controller.openPst(copy);
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.code, PST_ERR_IO_PERM);
    QCOMPARE(controller.bannerKind(), OpenController::Error);
    QCOMPARE(controller.bannerText(), QString::fromStdString(messages::ioPermission()));
    QVERIFY(controller.bannerMeta().isEmpty());
    QCOMPARE(controller.model().rowCount(), 0);

    /* Restore the mode: the failure came from the mode, not from the file. */
    QVERIFY(::chmod(copy.toUtf8().constData(), 0644) == 0);
    QVERIFY(controller.openPst(copy).ok);
}

/* AC-02: an externally locked file reports the lock row (the T4 probe), and the
 * same path opens once the holder releases it. */
void TestOpenController::lockedFileShowsItsOwnRow() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString copy = copyInto(dir, "clean.pst");
    QVERIFY(!copy.isEmpty());

    const int holder = ::open(copy.toUtf8().constData(), O_RDONLY);
    QVERIFY(holder >= 0);
    QVERIFY(::flock(holder, LOCK_EX) == 0);

    OpenController controller((dir.path() + "/open.log").toStdString());
    const auto outcome = controller.openPst(copy);
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.code, PST_ERR_IO_LOCKED);
    QCOMPARE(controller.bannerKind(), OpenController::Error);
    QCOMPARE(controller.bannerText(), QString::fromStdString(messages::ioLocked()));
    QVERIFY(controller.bannerMeta().isEmpty());

    ::flock(holder, LOCK_UN);
    ::close(holder);
    QVERIFY(controller.openPst(copy).ok);
}

/* AC-03 + AC-06: an encrypted file is refused with its own row and the window
 * keeps running on the placeholder tree. */
void TestOpenController::encryptedShowsEncryptedBannerAndWindowSurvives() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());

    const auto outcome = controller.openPst(fixture("encrypted.pst"));
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.code, PST_ERR_ENCRYPTED);
    QCOMPARE(controller.bannerKind(), OpenController::Error);
    QCOMPARE(controller.bannerText(), QString::fromStdString(messages::encrypted()));
    QCOMPARE(controller.bannerMeta(),
             QString::fromStdString("Bitte eine andere .pst-Datei auswählen."));
    QCOMPARE(controller.model().rowCount(), 0);
    QCOMPARE(controller.statusText(), QString::fromStdString(messages::emptyTree()));

    Tokens tokens;
    QVERIFY(Tokens::load(QStringLiteral(TOKENS_PATH), tokens));
    ShellWindowProbe window(controller, tokens, Light);
    window.show();
    QVERIFY(window.isVisible());

    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(fixture("encrypted.pst"))});
    QDropEvent event(QPointF(10, 10), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    window.simulateDrop(&event);

    QVERIFY(window.isVisible());                 /* AC-06: the app does not exit */
    QVERIFY(window.bannerVisible());
    QCOMPARE(window.bannerText(), QString::fromStdString(messages::encrypted()));
    QVERIFY(window.bannerMetaVisible());
    QCOMPARE(window.bannerMeta(),
             QString::fromStdString("Bitte eine andere .pst-Datei auswählen."));
    QCOMPARE(window.treeRowCount(), 0);
    QVERIFY(!window.treeVisible());
}

/* AC-05 + §5.1: a provably clipped reference opens as a partial tree with the
 * damage warning, the readable ratio and the flagged node in the model role. */
void TestOpenController::damagedFixtureSurfacesWarningRatioAndRole() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());

    const auto outcome = controller.openPst(fixture("damaged.pst"));
    QVERIFY(outcome.ok);          /* AC-05: damage is not an error */
    QVERIFY(outcome.damaged);
    QVERIFY(!outcome.truncated);  /* no §5.1 cap was hit (D-103) */
    QCOMPARE(outcome.folderCount, 3u);

    QCOMPARE(controller.bannerKind(), OpenController::Warning);
    QCOMPARE(controller.bannerText(), QString::fromStdString(messages::damagedWarning()));
    QCOMPARE(controller.bannerMeta(), QString::fromUtf8("Postfach"));  /* the one clipped parent */

    FolderTreeModel& model = controller.model();
    QCOMPARE(model.totalFolderCount(), 3);
    QCOMPARE(model.damagedFolderCount(), 1);
    QVERIFY(controller.statusText().contains(
        QString::fromUtf8("2 von 3 Ordnern lesbar")));

    const QModelIndex postfach = model.index(0, FolderTreeModel::Name);
    QCOMPARE(model.data(postfach, Qt::DisplayRole).toString(), QString("Postfach"));
    QVERIFY(model.data(postfach, FolderTreeModel::DamagedRole).toBool());

    const QModelIndex inbox = model.index(0, FolderTreeModel::Name, postfach);
    QVERIFY(inbox.isValid());
    QVERIFY(!model.data(inbox, FolderTreeModel::DamagedRole).toBool());
}

/* D-104 pinned at the window level: PST_ERR_ARG has no row, so line 1 keeps the
 * fallback string. */
void TestOpenController::argCodeKeepsTheRowOneFallback() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());

    const auto outcome = controller.openPst(QString());
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.code, PST_ERR_ARG);
    QCOMPARE(controller.bannerKind(), OpenController::Error);
    QCOMPARE(controller.bannerText(), QString::fromStdString(messages::notAPst()));
    QVERIFY(controller.bannerMeta().isEmpty());
}

void TestOpenController::indexWriteRunsWhenConfigured() {
    /* §5.3: pst_open's Ok arm writes the opened tree through the Rust seam
     * (rule 5 keeps the store call in Rust, out of the bridge). The shell
     * never opens the database itself, so the observable evidence is the file
     * the seam created: SQLite stores the folder names as text, so they are
     * readable in its bytes. */
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString db = dir.path() + "/index.db";
    setenv("PST_INDEX_DB", db.toUtf8().constData(), 1);

    OpenController controller((dir.path() + "/open.log").toStdString());
    const auto outcome = controller.openPst(fixture("clean.pst"));
    QVERIFY(outcome.ok);
    QCOMPARE(outcome.folderCount, 2u);

    std::ifstream in(db.toStdString(), std::ios::binary);
    QVERIFY(in);
    const std::string blob((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    QVERIFY(blob.find("Postfach") != std::string::npos);
    QVERIFY(blob.find(QString("Gelöschte").toStdString()) != std::string::npos);

    unsetenv("PST_INDEX_DB");
}

void TestOpenController::indexWriteFailureNeverFailsTheOpen() {
    /* An unusable database path (a directory is not a database) makes the
     * seam fail. §5.3 renders from the payload, not from SQLite (ADR-004),
     * so the user-visible outcome must be unchanged. */
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    setenv("PST_INDEX_DB", dir.path().toUtf8().constData(), 1);

    OpenController controller((dir.path() + "/open.log").toStdString());
    const auto outcome = controller.openPst(fixture("clean.pst"));
    QVERIFY(outcome.ok);
    QCOMPARE(outcome.folderCount, 2u);
    QCOMPARE(controller.bannerKind(), OpenController::None);
    QCOMPARE(controller.model().rowCount(), 1);

    unsetenv("PST_INDEX_DB");
}

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);  /* widgets in the window test need a QApplication */
    TestOpenController test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_open_controller.moc"  /* moc output for the Q_OBJECT test class */

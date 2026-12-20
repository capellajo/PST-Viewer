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
 *    and PST_ERR_ARG keeps the row-1 fallback (D-104);
 * 7. (T6) the index strip: live strip painted at the first poll, terminal
 *    state clears it and puts the §3.4 row in the status line, „Abbrechen"
 *    aborts and keeps the tree, the swap funnel clears the model before the
 *    new tree, and snapshot polls patch counts in place without a rebuild.
 *
 * Run with QT_QPA_PLATFORM=offscreen. Fixtures come from FIXTURES_DIR.
 */
#include <QtTest>

#include <QApplication>
#include <QCoreApplication>
#include <QDropEvent>
#include <QFile>
#include <QImage>
#include <QMimeData>
#include <QTemporaryDir>
#include <QUrl>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>
#include <functional>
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

/* The painted box of a rendered control (U-014): rows dominated by the tinted
 * inset border are not paint; fill background and label ink are. The border —
 * not the glyph coverage — delimits the box, so dense text in a narrow button
 * never cuts a row out of it. */
int paintedHeight(const QImage& image, QRgb borderTint) {
    int rows = 0;
    for (int y = 0; y < image.height(); ++y) {
        int tinted = 0;
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixel(x, y) == borderTint) ++tinted;
        }
        if (tinted * 2 <= image.width()) ++rows;
    }
    return rows;
}

/* Every Count cell of the tree, depth-first — the model's own view of the
 * counts (ui-design §SCR-TREE-001: "≈ 100" while provisional, "100" once the
 * index verified it). */
std::vector<QString> countCells(const FolderTreeModel& model) {
    std::vector<QString> cells;
    std::function<void(const QModelIndex&)> walk = [&](const QModelIndex& parent) {
        cells.push_back(model.data(parent, Qt::DisplayRole).toString());
        for (int row = 0; row < model.rowCount(parent); ++row) {
            walk(model.index(row, FolderTreeModel::Count, parent));
        }
    };
    for (int row = 0; row < model.rowCount(); ++row) {
        walk(model.index(row, FolderTreeModel::Count));
    }
    return cells;
}

uint32_t cellCount(const QString& cell) {
    QString digits;
    for (const QChar& character : cell) {
        if (character.isDigit()) {
            digits += character;
        }
    }
    return digits.isEmpty() ? 0u : digits.toUInt();
}

uint32_t sumCells(const std::vector<QString>& cells) {
    uint32_t total = 0;
    for (const QString& cell : cells) {
        total += cellCount(cell);
    }
    return total;
}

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
    /* QWidget::focusNextPrevChild is protected; the tab-order assertion in
     * cancelButtonIsKeyboardReachableAndAborts needs to walk the chain. */
    bool focusNext() { return focusNextPrevChild(true); }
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
    void progressStripPaintsLiveThenGoesTerminal();
    void indeterminateBarWhenEstimateIsZero();
    void abortHidesStripAndKeepsTheTree();
    void cancelButtonIsKeyboardReachableAndAborts();
    void swapFunnelClearsModelBeforeNewTree();
    void snapshotPatchesCountsInPlaceWithoutRebuild();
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
    /* FEAT-003 ui-design §SCR-DESK-003: no PST_INDEX_DB is set here, so no
     * worker ever ran — the status line carries no progress row at all. This
     * supersedes FEAT-002's „Indexierung: noch nicht gestartet" row, which the
     * index design explicitly rules out (§3.4: no regression to pending). */
    QCOMPARE(controller.statusText(), QString("clean.pst"));
    QVERIFY(!controller.statusText().contains(
        QString::fromStdString(messages::indexingPending())));
    QCOMPARE(controller.indexState().ran, false);
    QCOMPARE(controller.indexState().live, false);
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

void TestOpenController::progressStripPaintsLiveThenGoesTerminal() {
    /* Done-when (T6), AC-01: mails.pst with an index DB first paints the strip
     * — determinate bar below 100 %, „Abbrechen" present, no terminal row —
     * and once the worker is done the strip and button are gone while the
     * status line carries indexingDone() (ui-design §5, technical-design §3.4). */
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    setenv("PST_INDEX_DB", (dir.path() + "/index.db").toUtf8().constData(), 1);

    OpenController controller((dir.path() + "/open.log").toStdString());
    Tokens tokens;
    QVERIFY(Tokens::load(QStringLiteral(TOKENS_PATH), tokens));
    /* U-014 measures the painted box from the render, so the token QSS must
     * be live — applied the way production applies it (main.cpp:37). */
    applyTheme(qApp, tokens, ThemeRole::Light);
    ShellWindowProbe window(controller, tokens, ThemeRole::Light);
    /* QWidget::isVisible() walks the parent chain: the strip children can only
     * answer "visible" once the window itself is shown (offscreen platform). */
    window.show();

    /* Nothing opened yet: no strip, no progress line (ui-design §5 line 23). */
    QVERIFY(!window.stripVisible());
    QVERIFY(!window.cancelVisible());
    QVERIFY(!window.progressVisible());

    QVERIFY(controller.openPst(fixture("mails.pst")).ok);

    /* openPst() polls synchronously (D-114), so the first painted state is
     * deterministically live with nothing indexed yet: 0 of 250. */
    const OpenController::IndexState first = controller.indexState();
    QVERIFY(first.live);
    QVERIFY(!first.indeterminate);
    QCOMPARE(first.indexed, 0u);
    QCOMPARE(first.estimate, 250u);

    QVERIFY(window.progressVisible());
    QVERIFY(window.cancelVisible());
    QCOMPARE(window.progressMaximum(), 250);
    QCOMPARE(window.progressValue(), 0);
    QVERIFY(window.progressValue() < window.progressMaximum());  /* fill < 100 % */
    /* design.md §4: the determinate bar is 8 px tall — size.space.sm. */
    QCOMPARE(window.progressHeight(), tokens.dimension("size.space", "sm"));
    /* U-014: 40 px visual inside a 44 px hit area — the painted box is measured
     * from the render, not from the widget geometry. */
    QCOMPARE(window.cancelHitHeight(), tokens.dimension("size.control", "targetMin"));
    const QImage button = window.cancelRender();
    QCOMPARE(button.height(), window.cancelHitHeight());
    const QRgb insetTint = QColor(tokens.color("info-soft", ThemeRole::Light)).rgb();
    QCOMPARE(paintedHeight(button, insetTint), tokens.dimension("size.control", "height"));
    QCOMPARE(window.progressLabel(), QString::fromStdString(messages::progressText(0, 250)));
    /* ui-design §5 line 13: the strip never replaces the tree. */
    QVERIFY(window.treeVisible());
    QVERIFY(!window.statusText().contains(QString::fromStdString(messages::indexingDone())));

    /* The 250 ms timer drives it to terminal (AC-02: counts only grow). */
    for (int poll = 0; poll < 8 && controller.indexState().live; ++poll) {
        QTest::qWait(OpenController::pollIntervalMs());
    }
    QVERIFY(!controller.indexState().live);
    QVERIFY(controller.indexState().done);
    QVERIFY(controller.indexState().ran);
    QCOMPARE(window.stripVisible(), false);
    QCOMPARE(window.progressVisible(), false);
    QCOMPARE(window.cancelVisible(), false);
    QVERIFY(window.statusText().contains(QString::fromStdString(messages::indexingDone())));
    QCOMPARE(controller.statusKind(), OpenController::StatusSuccess);
    QCOMPARE(window.statusName(), QStringLiteral("status-success"));

    unsetenv("PST_INDEX_DB");
}

void TestOpenController::indeterminateBarWhenEstimateIsZero() {
    /* U-012: no estimate means the bar has nothing to fill — Qt's busy
     * indicator — and the label is „Indexierung läuft"; the tree region keeps
     * its own empty state beside the strip (ui-design §5 line 13, §3). */
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    setenv("PST_INDEX_DB", (dir.path() + "/index.db").toUtf8().constData(), 1);

    OpenController controller((dir.path() + "/open.log").toStdString());
    Tokens tokens;
    QVERIFY(Tokens::load(QStringLiteral(TOKENS_PATH), tokens));
    ShellWindowProbe window(controller, tokens, ThemeRole::Light);
    window.show();  /* visibility probes need a shown window (see above) */

    const auto outcome = controller.openPst(fixture("no-folders.pst"));
    QVERIFY(outcome.ok);
    QCOMPARE(outcome.folderCount, 0u);

    const OpenController::IndexState live = controller.indexState();
    QVERIFY(live.live);
    QVERIFY(live.indeterminate);
    QVERIFY(window.progressVisible());
    QCOMPARE(window.progressMaximum(), 0);   /* QProgressBar busy indicator */
    QCOMPARE(window.progressLabel(), QString::fromUtf8("Indexierung läuft"));
    QCOMPARE(window.progressLabel(), QString::fromStdString(messages::progressText(0, 0)));
    QCOMPARE(window.placeholderText(), QString::fromStdString(messages::noFolders()));
    QVERIFY(!window.treeVisible());

    /* Terminal without a terminal row: the ABI reports done with zero indexed
     * mails and zero snapshot rows, which is exactly what a worker that never
     * ran reports — so ui-design §5 line 23's "no progress line at all" holds
     * here for the right reason (see the T6 observation in tasks.md). */
    for (int poll = 0; poll < 8 && controller.indexState().live; ++poll) {
        QTest::qWait(OpenController::pollIntervalMs());
    }
    QVERIFY(!controller.indexState().live);
    QVERIFY(!controller.indexState().ran);
    QVERIFY(!window.statusText().contains(QString::fromUtf8("Indexierung")));
    QCOMPARE(window.placeholderText(), QString::fromStdString(messages::noFolders()));

    unsetenv("PST_INDEX_DB");
}

void TestOpenController::abortHidesStripAndKeepsTheTree() {
    /* D-113, AC-03: one click on „Abbrechen" stops the worker, the strip and
     * button disappear, the status line names the partial index, and the tree
     * that was already rendered stays browsable. */
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    setenv("PST_INDEX_DB", (dir.path() + "/index.db").toUtf8().constData(), 1);

    OpenController controller((dir.path() + "/open.log").toStdString());
    Tokens tokens;
    QVERIFY(Tokens::load(QStringLiteral(TOKENS_PATH), tokens));
    ShellWindowProbe window(controller, tokens, ThemeRole::Light);
    window.show();  /* visibility probes need a shown window (see above) */

    /* huge.pst indexes 10 000 records over 100 chunks: a real live window. */
    QVERIFY(controller.openPst(fixture("huge.pst")).ok);
    QVERIFY(controller.indexState().live);
    QCOMPARE(controller.indexState().estimate, 10000u);
    QVERIFY(window.cancelVisible());

    /* worker.rs sets `aborted` at the next chunk top, not inside the ABI call,
     * so the terminal state surfaces within a poll or two (§3.3 semantics). */
    for (int spin = 0; spin < 40 && !controller.indexState().aborted; ++spin) {
        QTest::qWait(25);
        controller.cancelIndexing();
    }
    QVERIFY(controller.indexState().aborted);
    const uint32_t frozen = controller.indexState().indexed;

    QTest::qWait(OpenController::pollIntervalMs());
    QCOMPARE(controller.indexState().indexed, frozen);  /* AC-03: frozen, not growing */
    QVERIFY(!window.progressVisible());
    QVERIFY(!window.cancelVisible());
    QVERIFY(window.statusText().contains(QString::fromStdString(messages::indexingAborted())));
    QCOMPARE(controller.statusKind(), OpenController::StatusWarning);
    QCOMPARE(window.statusName(), QStringLiteral("status-warning"));
    QCOMPARE(controller.model().totalFolderCount(), 4u);  /* D-113: tree untouched */
    QVERIFY(window.treeVisible());

    unsetenv("PST_INDEX_DB");
}

void TestOpenController::cancelButtonIsKeyboardReachableAndAborts() {
    /* U-014: "Keyboard-reachable" — the abort control must answer the keyboard,
     * not only a programmatic click. T8 recorded this as demonstrated by a
     * probe but unpinned; this case pins it (AC-03, FR-FILE-009). */
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    setenv("PST_INDEX_DB", (dir.path() + "/index.db").toUtf8().constData(), 1);

    OpenController controller((dir.path() + "/open.log").toStdString());
    Tokens tokens;
    QVERIFY(Tokens::load(QStringLiteral(TOKENS_PATH), tokens));
    applyTheme(qApp, tokens, ThemeRole::Light);
    ShellWindowProbe window(controller, tokens, ThemeRole::Light);
    window.show();

    /* bulk.pst (200 000 records / 2 000 chunks) keeps the worker live for about
     * four poll intervals; huge.pst finishes inside the first synchronous poll,
     * so the button would already be gone before the key event arrives. */
    QVERIFY(controller.openPst(fixture("bulk.pst")).ok);
    QVERIFY(controller.indexState().live);

    QPushButton* cancel = window.findChild<QPushButton*>(QStringLiteral("index-cancel"));
    QVERIFY(cancel != nullptr);
    QVERIFY(cancel->isVisible());
    /* Keyboard reachability requires a focusable control: Qt's QPushButton
     * default is StrongFocus; pinned so a future restyle cannot silently drop
     * the keyboard route while the mouse route still passes. */
    QCOMPARE(cancel->focusPolicy(), Qt::StrongFocus);

    /* The control is reachable through the window's own focus chain, not only
     * by calling setFocus() on it directly (U-014: "in toolbar/tab order"). */
    window.treeView()->setFocus();
    bool reachedByTab = false;
    for (int hop = 0; hop < 12 && !reachedByTab; ++hop) {
        if (window.focusNext()) {
            reachedByTab = window.focusWidget() == cancel;
        } else {
            break;
        }
    }
    QVERIFY2(reachedByTab, "the Abbrechen button is not in the window's tab order");

    /* Qt grants focus through the event loop: setFocus() alone leaves
     * hasFocus() false until the loop turns, so the assertion runs after one
     * qWait — the same ordering a real key press has. */
    cancel->setFocus();
    QTest::qWait(50);
    QVERIFY(cancel->hasFocus());
    const uint32_t indexedBefore = controller.indexState().indexed;
    QTest::keyClick(cancel, Qt::Key_Space);

    for (int spin = 0; spin < 40 && !controller.indexState().aborted; ++spin) {
        QTest::qWait(25);
    }
    QVERIFY2(controller.indexState().aborted,
             "Space on the focused Abbrechen button must reach pst_index_cancel");
    const uint32_t frozen = controller.indexState().indexed;
    QVERIFY(frozen >= indexedBefore);

    QTest::qWait(OpenController::pollIntervalMs());
    QCOMPARE(controller.indexState().indexed, frozen);  /* AC-03: frozen, not growing */
    QVERIFY(!window.progressVisible());
    QVERIFY(!window.cancelVisible());
    QVERIFY(window.statusText().contains(QString::fromStdString(messages::indexingAborted())));
    QCOMPARE(window.statusName(), QStringLiteral("status-warning"));
    QVERIFY(window.treeVisible());  /* D-113: the partial tree survives the abort */

    unsetenv("PST_INDEX_DB");
}

void TestOpenController::swapFunnelClearsModelBeforeNewTree() {
    /* AC-04, FR-FILE-007 / FR-BROW-008, U-016: every open funnels through
     * closeCurrent() — the model is cleared and refreshed *before* pst_open,
     * and exactly one handle is live afterwards. */
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    setenv("PST_INDEX_DB", (dir.path() + "/index.db").toUtf8().constData(), 1);

    OpenController controller((dir.path() + "/open.log").toStdString());
    std::vector<uint32_t> rowsAtRefresh;
    controller.setRefreshCallback([&rowsAtRefresh, &controller]() {
        rowsAtRefresh.push_back(static_cast<uint32_t>(controller.model().rowCount()));
    });

    QVERIFY(controller.openPst(fixture("mails.pst")).ok);
    const uint64_t first = controller.handle();
    QVERIFY(first != 0);
    QCOMPARE(controller.model().totalFolderCount(), 4u);

    QVERIFY(controller.openPst(fixture("clean.pst")).ok);
    const uint64_t second = controller.handle();
    QVERIFY(second != 0);
    QVERIFY(second != first);

    /* The refresh openPst fires paints the old payload; the refresh
     * closeCurrent() issued for the swap sees the cleared tree; the new
     * payload render comes after it — nothing stale survives the swap. */
    QVERIFY(rowsAtRefresh.size() >= 3);
    QCOMPARE(rowsAtRefresh[1], 0u);
    QVERIFY(rowsAtRefresh.back() > 0u);
    QCOMPARE(controller.model().totalFolderCount(), 2u);

    pst_progress progress{};
    QCOMPARE(pst_index_progress(first, &progress), PST_ERR_ARG);   /* AC-04: old handle gone */
    QCOMPARE(pst_index_progress(second, &progress), PST_OK);
    QCOMPARE(pst_index_cancel(first), PST_ERR_ARG);

    unsetenv("PST_INDEX_DB");
}

void TestOpenController::snapshotPatchesCountsInPlaceWithoutRebuild() {
    /* AC-02, D-115: applySnapshot patches the Count column in place — the
     * payload render is the only modelReset (ADR-004), the "≈" provisional
     * prefix disappears as folders are verified, and the totals never fall. */
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    setenv("PST_INDEX_DB", (dir.path() + "/index.db").toUtf8().constData(), 1);

    /* Declared before the controller: ~OpenController closes the handle, and
     * closeCurrent() clears the tree (FR-BROW-008), which fires modelReset —
     * so the lambdas below still run at teardown and must not point into
     * locals that were destroyed first. */
    int resets = 0;
    int patches = 0;
    std::vector<QString> payload;

    OpenController controller((dir.path() + "/open.log").toStdString());
    FolderTreeModel& model = controller.model();

    QObject::connect(&model, &QAbstractItemModel::modelReset,
                     [&model, &resets, &payload]() {
                         ++resets;
                         payload = countCells(model);  /* cells at render time */
                     });
    QObject::connect(&model, &QAbstractItemModel::dataChanged,
                     [&patches](const QModelIndex&, const QModelIndex&, const QVector<int>& roles) {
                         if (roles.contains(Qt::DisplayRole)) {
                             ++patches;
                         }
                     });

    QVERIFY(controller.openPst(fixture("mails.pst")).ok);
    QCOMPARE(resets, 1);  /* the payload render — snapshots never rebuild (D-115) */

    /* The payload render is the provisional state (ui-design §3): the ABI
     * payload carries only walked folders (marshal skips the root container,
     * abi.rs skip(1)) and every walked folder is count-provisional
     * (structure.rs:281), so every tree cell renders "≈ N" at first paint.
     * Captured at the reset itself — by the time openPst returns the fast
     * mails worker may already have verified some folders, so "every cell
     * is ≈" only holds at render time. */
    QCOMPARE(payload.size(), model.totalFolderCount());
    int provisionalCells = 0;
    for (const QString& cell : payload) {
        if (cell.startsWith(QString::fromUtf8("≈"))) {
            ++provisionalCells;
        }
    }
    QCOMPARE(provisionalCells, static_cast<int>(model.totalFolderCount()));
    const uint32_t startTotal = sumCells(payload);

    for (int poll = 0; poll < 8 && controller.indexState().live; ++poll) {
        QTest::qWait(OpenController::pollIntervalMs());
        const uint32_t total = sumCells(countCells(model));
        QVERIFY(total >= startTotal);  /* AC-02: counts never decrease */
    }

    const std::vector<QString> verified = countCells(model);
    QCOMPARE(patches > 0, true);
    for (const QString& cell : verified) {
        QVERIFY(!cell.startsWith(QString::fromUtf8("≈")));  /* FR-BROW-004 */
    }
    QCOMPARE(sumCells(verified), 250u);
    QCOMPARE(resets, 1);

    unsetenv("PST_INDEX_DB");
}

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);  /* widgets in the window test need a QApplication */
    TestOpenController test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_open_controller.moc"  /* moc output for the Q_OBJECT test class */

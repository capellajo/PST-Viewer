/* e2e_journey.cpp — FEAT-001 T8 + FEAT-002 T8 + FEAT-003 T7: the journey
 * the *real* binary. This is not a test of parts: it launches the built
 * `pstshell` through the automation seam (technical-design §8 escalation 3)
 * and asserts only what a user would see — painted pixels of the real window
 * plus the §3.4 log record — with no network and no Outlook present.
 *
 * Done-when (FEAT-001 T8):
 *   - tree with nested folders and counts is visible,
 *   - open-to-first-tree-paint ≤ 5 s (measured wall time of the real run),
 *   - log line recorded,
 *   - the same run against garbage.bin shows the banner and keeps the window
 *     open (clean exit, AC-06).
 * Done-when (FEAT-002 T8): UC-001 exception paths 3b (encrypted), 3c
 * (damaged) and 3d (locked) through the same seam — banner pixels and a
 * surviving window for each.
 * CI execution on the two target machines is deferred (no runners exist yet —
 * DEF-001); the journey itself is fully local and headless here. */
#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <vector>

#include <QDir>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <QFile>
#include <QImage>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRect>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "../src/theme.h"

namespace {

constexpr long long kOpenBudgetMs = 5000;   // §6 AC: open → first tree paint
constexpr int kColorTol = 10;               // anti-aliasing tolerance (T7)
constexpr int kDangerTol = 3;               // danger-vs-warning discriminant
constexpr int kHoldMs = 400;               // visible-alive hold (AC-06)

struct RunResult {
    int exitCode = -1;
    long long wallMs = -1;
    QImage frame;          /* the first painted frame */
    QImage liveFrame;      /* grabbed while the index strip is provably live */
    QImage terminalFrame;  /* grabbed when the controller reports a terminal state */
    QImage frame2;         /* time-based shot (the swap journey) */
    QString log;
    bool ok() const { return exitCode == 0 && !frame.isNull(); }
};

/* One real journey: the actual binary, a fixture as argv[1], its own scratch
 * data dir (log + index DB unambiguously its own), shot captured after the
 * paint has been flushed. holdMs=0 quits right after the grab; a non-zero
 * hold proves the window *stayed visible* before exiting (AC-06). */
/* The indexing journeys shoot on *state*, not on the clock: `liveShot` grabs a
 * frame the moment the controller reports a live worker with a determinate,
 * partially filled bar, `abortOnLive` presses the real „Abbrechen" in that same
 * instant, and `terminalShot` grabs once the state is terminal. A journey that
 * never reaches a state simply produces no frame — the assertion then fails, so
 * nothing can pass by luck. */
RunResult runJourney(const QString& fixture, int holdMs, const QString& scratchDir,
                     const QString& secondFixture = QString(), int open2Ms = 0,
                     int shot2AtMs = 0, bool liveShot = false, bool abortOnLive = false,
                     bool terminalShot = false) {
    RunResult result;
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("QT_QPA_PLATFORM", "offscreen");
    env.insert("PST_DATA_DIR", scratchDir);
    env.insert("PST_E2E_SHOT", scratchDir + "/frame.png");
    env.insert("PST_E2E_HOLD_MS", QString::number(holdMs));
    if (shot2AtMs > 0) {
        env.insert("PST_E2E_SHOT2", scratchDir + "/frame2.png");
        env.insert("PST_E2E_SHOT2_AT_MS", QString::number(shot2AtMs));
    }
    if (!secondFixture.isEmpty()) {
        env.insert("PST_E2E_OPEN2_MS", QString::number(open2Ms));
    }
    if (liveShot) env.insert("PST_E2E_SHOT_LIVE", scratchDir + "/live.png");
    if (abortOnLive) env.insert("PST_E2E_ABORT_ON_LIVE", "1");
    if (terminalShot) env.insert("PST_E2E_SHOT_TERMINAL", scratchDir + "/terminal.png");
    QStringList args = {fixture};
    if (!secondFixture.isEmpty()) args << secondFixture;
    proc.setEnvironment(env.toStringList());

    const auto start = std::chrono::steady_clock::now();
    proc.start(QStringLiteral(PSTSHELL_BIN), args);
    if (!proc.waitForStarted(5000)) return result;
    if (!proc.waitForFinished(15000)) {
        proc.kill();
        proc.waitForFinished(2000);
        return result;
    }
    result.exitCode = proc.exitCode();
    result.wallMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start).count();
    result.frame = QImage(scratchDir + "/frame.png");
    result.frame2 = QImage(scratchDir + "/frame2.png");
    result.liveFrame = QImage(scratchDir + "/live.png");
    result.terminalFrame = QImage(scratchDir + "/terminal.png");

    QFile logFile(scratchDir + "/open.log");
    if (logFile.open(QIODevice::ReadOnly)) {
        result.log = QString::fromUtf8(logFile.readAll());
    }
    return result;
}

bool pixelMatches(const QColor& px, const QColor& target, int tol) {
    return qAbs(px.red() - target.red()) <= tol
        && qAbs(px.green() - target.green()) <= tol
        && qAbs(px.blue() - target.blue()) <= tol;
}

bool hasColorIn(const QImage& img, int xLo, int xHi, int yLo, int yHi,
                const QColor& color, int tol) {
    for (int y = yLo; y < yHi; ++y) {
        for (int x = xLo; x < xHi; ++x) {
            if (pixelMatches(img.pixelColor(x, y), color, tol)) return true;
        }
    }
    return false;
}

/* Rows of glyph pixels (name = text colour, count = muted) inside the tree
 * band: below the toolbar, above the status bar. Consecutive glyph rows
 * merge into one band; each band records its top row and the leftmost glyph
 * column — the indentation AC-02's nesting is proven by. */
struct GlyphBand {
    int top;
    int leftmost;
};

std::vector<GlyphBand> glyphBands(const QImage& img, const QColor& text,
                                  const QColor& muted, int tol) {
    std::vector<GlyphBand> bands;
    int bandTop = -1;
    int bandLeft = INT_MAX;
    for (int y = 0; y < img.height(); ++y) {
        int leftmost = -1;
        for (int x = 0; x < img.width(); ++x) {
            const QColor px = img.pixelColor(x, y);
            if (pixelMatches(px, text, tol) || pixelMatches(px, muted, tol)) {
                leftmost = x;
                break;
            }
        }
        if (leftmost >= 0) {
            if (bandTop < 0) {
                bandTop = y;
                bandLeft = leftmost;
            } else {
                bandLeft = std::min(bandLeft, leftmost);
            }
        } else if (bandTop >= 0) {
            bands.push_back({bandTop, bandLeft});
            bandTop = -1;
        }
    }
    if (bandTop >= 0) bands.push_back({bandTop, bandLeft});
    return bands;
}

/* Rows whose glyphs are painted in the *folder-name* colour: tree rows only
 * (the banner meta line and the placeholder are muted, the status bar is
 * outside the band). Consecutive rows merge, so the count is the number of
 * painted name lines. */
int nameRowBands(const QImage& img, const QColor& text, int tol) {
    int bands = 0;
    bool inside = false;
    for (int y = 0; y < img.height(); ++y) {
        bool rowHasText = false;
        for (int x = 0; x < img.width(); ++x) {
            if (pixelMatches(img.pixelColor(x, y), text, tol)) {
                rowHasText = true;
                break;
            }
        }
        if (rowHasText && !inside) {
            ++bands;
            inside = true;
        } else if (!rowHasText) {
            inside = false;
        }
    }
    return bands;
}

/* A QSS fill is painted exactly, so a tolerance of 3 separates --danger-soft
 * from --warning-soft (they differ 2/10/9 per channel) and from --surface-alt.
 * Contiguous fill rows are grouped into runs: banner line 1 and line 2 are
 * separate labels, and the layout gap between them shows the pane background —
 * so one run is one banner line, and its ink can be attributed to that line. */
std::vector<QRect> tintRuns(const QImage& img, const QColor& fill, int tol) {
    std::vector<QRect> runs;
    for (int y = 0; y < img.height(); ++y) {
        int left = -1;
        int right = -1;
        for (int x = 0; x < img.width(); ++x) {
            if (pixelMatches(img.pixelColor(x, y), fill, tol)) {
                if (left < 0) left = x;
                right = x;
            }
        }
        if (left < 0) continue;
        if (!runs.empty() && runs.back().bottom() + 1 == y) {
            QRect& run = runs.back();
            run.setBottom(y);
            run.setLeft(std::min(run.left(), left));
            run.setRight(std::max(run.right(), right));
        } else {
            runs.push_back(QRect(left, y, right - left + 1, 1));
        }
    }
    return runs;
}

/* Glyph anti-aliasing splits one visual tree line into several consecutive
 * text rows (measured gaps of 3–7 px); rows within 10 px of each other merge
 * into one painted folder line. */
int nameLineCount(const QImage& img, const QColor& text, int tol, int mergeGap = 10) {
    int lines = 0;
    int prevTextRow = -1000;
    for (int y = 0; y < img.height(); ++y) {
        bool rowHasText = false;
        for (int x = 0; x < img.width(); ++x) {
            if (pixelMatches(img.pixelColor(x, y), text, tol)) {
                rowHasText = true;
                break;
            }
        }
        if (rowHasText) {
            if (y - prevTextRow > mergeGap) ++lines;
            prevTextRow = y;
        }
    }
    return lines;
}

/* Mean of the darkest pixels of a region: the ink of painted text. Glyph ink
 * never reaches its exact token value at meta/body sizes (anti-aliasing), so
 * ink is proven by *nearest token*, never by an exact match (T7 calibration). */
QColor inkOf(const QImage& img, int maxCount = 300) {
    std::vector<int> luminance;
    luminance.reserve(img.width() * img.height());
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor px = img.pixelColor(x, y);
            luminance.push_back(px.red() + px.green() + px.blue());
        }
    }
    std::sort(luminance.begin(), luminance.end());
    const int count = std::min<int>(maxCount, int(luminance.size()));
    long long sumR = 0, sumG = 0, sumB = 0, n = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor px = img.pixelColor(x, y);
            if (px.red() + px.green() + px.blue() <= luminance[count - 1]) {
                sumR += px.red();
                sumG += px.green();
                sumB += px.blue();
                ++n;
            }
        }
    }
    if (n == 0) return QColor();
    return QColor(int(sumR / n), int(sumG / n), int(sumB / n));
}

bool inkNearestTo(const QImage& img, const QColor& target,
                  const std::vector<QColor>& others, int inkCount = 300) {
    const QColor ink = inkOf(img, inkCount);
    if (!ink.isValid()) return false;
    const auto dist = [](const QColor& a, const QColor& b) {
        long long dr = a.red() - b.red();
        long long dg = a.green() - b.green();
        long long db = a.blue() - b.blue();
        return dr * dr + dg * dg + db * db;
    };
    const long long own = dist(ink, target);
    for (const QColor& other : others) {
        if (dist(ink, other) <= own) return false;
    }
    return true;
}

/* Progress-strip geometry (U-012): the strip fills whole rows with its exact
 * QSS tint — strip rows paint 94–212 --info-soft pixels, glyph anti-aliasing
 * never reaches 40. The determinate chunk fills a prefix of those rows in
 * --info; the "Abbrechen" button glyph ink never matches --info exactly, so
 * any --info pixel inside the strip rectangle is painted bar fill. */
struct StripGeometry {
    bool painted = false;
    int left = 0, right = -1, top = -1, bottom = -1;
    int fillRows = 0, fillWidth = 0;
    int width() const { return right - left + 1; }
};

StripGeometry stripGeometry(const QImage& img, const QColor& soft, const QColor& chunk, int tol) {
    StripGeometry g;
    for (int y = 0; y < img.height(); ++y) {
        int l = -1, r = -1, count = 0;
        for (int x = 0; x < img.width(); ++x) {
            if (pixelMatches(img.pixelColor(x, y), soft, tol)) {
                if (l < 0) l = x;
                r = x;
                ++count;
            }
        }
        if (count >= 40) {
            if (!g.painted) {
                g.painted = true;
                g.top = y;
                g.left = l;
                g.right = r;
            }
            g.bottom = y;
            g.left = std::min(g.left, l);
            g.right = std::max(g.right, r);
        }
    }
    if (!g.painted) return g;
    for (int y = g.top; y <= g.bottom; ++y) {
        int l = -1, r = -1;
        for (int x = g.left; x <= g.right; ++x) {
            if (pixelMatches(img.pixelColor(x, y), chunk, tol)) {
                if (l < 0) l = x;
                r = x;
            }
        }
        if (l >= 0) {
            ++g.fillRows;
            g.fillWidth = std::max(g.fillWidth, r - l + 1);
        }
    }
    return g;
}

}  // namespace

class E2eJourney : public QObject {
    Q_OBJECT

    Tokens tokens_;
    QColor text_;
    QColor muted_;
    QColor danger_;
    QColor dangerSoft_;
    QColor warning_;
    QColor warningSoft_;
    QColor info_;
    QColor infoSoft_;
    QColor success_;
    RunResult happy_;
    RunResult garbage_;
    RunResult encrypted_;
    RunResult damaged_;
    RunResult locked_;
    RunResult unlockedAgain_;
    RunResult indexing_;
    RunResult mailsDone_;
    RunResult swap_;

    void ensureHappyRun() {
        if (happy_.wallMs < 0) {
            QTemporaryDir dir;
            happy_ = runJourney(QStringLiteral(FIXTURES_DIR) + "/nested.pst", 0, dir.path());
        }
    }

    void ensureGarbageRun() {
        if (garbage_.wallMs < 0) {
            QTemporaryDir dir;
            /* Hold ~400 ms before quitting: the exit only happens if the
             * window actually reached the visible-and-open state (AC-06). */
            garbage_ = runJourney(QStringLiteral(FIXTURES_DIR) + "/garbage.bin", kHoldMs, dir.path());
        }
    }

    void ensureEncryptedRun() {
        if (encrypted_.wallMs < 0) {
            QTemporaryDir dir;
            encrypted_ = runJourney(QStringLiteral(FIXTURES_DIR) + "/encrypted.pst", kHoldMs, dir.path());
        }
    }

    void ensureDamagedRun() {
        if (damaged_.wallMs < 0) {
            QTemporaryDir dir;
            damaged_ = runJourney(QStringLiteral(FIXTURES_DIR) + "/damaged.pst", kHoldMs, dir.path());
        }
    }

    /* UC-001 exception 3d: the binary is launched against a fixture this test
     * process holds under an external exclusive flock — exactly the situation
     * the T5 probe detects. Afterwards the same, unlocked file is opened
     * again: a causal control proving the banner came from the lock and not
     * from the file itself. */
    void ensureLockedRun() {
        if (locked_.wallMs < 0) {
            QTemporaryDir dir;
            const QString path = dir.path() + "/locked.pst";
            QVERIFY2(QFile::copy(QStringLiteral(FIXTURES_DIR) + "/nested.pst", path),
                     "the locked fixture must be copyable");
            const int fd = ::open(path.toUtf8().constData(), O_RDONLY);
            QVERIFY2(fd >= 0, "the test process must be able to open the fixture");
            QVERIFY2(::flock(fd, LOCK_EX) == 0, "the external lock must be acquired");
            locked_ = runJourney(path, kHoldMs, dir.path());
            ::flock(fd, LOCK_UN);
            ::close(fd);
            unlockedAgain_ = runJourney(path, 0, dir.path());
        }
    }

    /* FEAT-003 T7 journeys. The indexing journeys are state-driven, not
     * clock-driven: the harness grabs a frame the moment the controller
     * reports a live worker with a partially filled determinate bar, presses
     * the real „Abbrechen" in that same instant, and grabs again when the
     * state turns terminal. The hold is only a wall-clock bound so that a run
     * which never reaches the expected state still exits cleanly — and the
     * missing frame fails the assertion instead of passing by luck. */
    void ensureIndexingRun() {
        if (indexing_.wallMs < 0) {
            QTemporaryDir dir;
            indexing_ = runJourney(QStringLiteral(FIXTURES_DIR) + "/bulk.pst",
                                   10000, debugScratch("idx", dir.path()),
                                   QString(), 0, 0, true, true, true);
        }
    }

    /* Observation, recorded rather than papered over (tasks.md T7 note): the
     * 250-record mails fixture indexes in a handful of milliseconds — faster
     * than the controller's 250 ms poll cadence — so a live mid-index strip is
     * physically unobservable for it through the real binary. Its journey
     * therefore proves the *done* terminal pixels. The partial-bar proof comes
     * from bulk.pst (200 000 records): it is the smallest fixture whose worker
     * survives more than one 250 ms poll — measured terminal at t = 519–723 ms over six clean reps,
     * while huge.pst's 10 000 records finish inside a single poll (t = 207–260 ms). */
    void ensureMailsRun() {
        if (mailsDone_.wallMs < 0) {
            QTemporaryDir dir;
            mailsDone_ = runJourney(QStringLiteral(FIXTURES_DIR) + "/mails.pst",
                                   8000, debugScratch("mails", dir.path()),
                                   QString(), 0, 0, false, false, true);
        }
    }

    void ensureSwapRun() {
        if (swap_.wallMs < 0) {
            QTemporaryDir dir;
            swap_ = runJourney(QStringLiteral(FIXTURES_DIR) + "/nested.pst",
                               1400, debugScratch("swap", dir.path()),
                               QStringLiteral(FIXTURES_DIR) + "/clean.pst", 300, 1200,
                               false, false, false);
        }
    }

    /* Local calibration hook: PST_E2E_DEBUG_DIR pins the scratch directory so
     * the captured frames survive the run. Never set in CI. */
    static QString debugScratch(const QString& name, const QString& fallback) {
        const char* dbg = getenv("PST_E2E_DEBUG_DIR");
        if (dbg == nullptr) return fallback;
        const QString path = QString::fromLocal8Bit(dbg) + "/" + name;
        QDir().mkpath(path);
        return path;
    }

    /* Everything below the toolbar and above the status bar — the tree pane
     * with its banner is what a banner assertion has to look at. */
    QImage treeBand(const QImage& frame) const {
        const int bandTop = tokens_.toolbarHeight();
        const int bandBottom = frame.height() - tokens_.statusBarHeight();
        return frame.copy(0, bandTop, frame.width(), bandBottom - bandTop);
    }

    QImage treeBand(const RunResult& run) const {
        return treeBand(run.frame);
    }

    /* The status bar: the bottom statusBarHeight rows of the frame. */
    QImage statusBand(const QImage& frame) const {
        const int top = frame.height() - tokens_.statusBarHeight();
        return frame.copy(0, top, frame.width(), frame.height() - top);
    }

private slots:
    void init() {
        QVERIFY2(Tokens::load(QStringLiteral(TOKENS_PATH), tokens_),
                 "tokens.json must load for the journey to assert anything");
        text_ = QColor(tokens_.color("text", Light));
        muted_ = QColor(tokens_.color("text-muted", Light));
        danger_ = QColor(tokens_.color("danger", Light));
        dangerSoft_ = QColor(tokens_.color("danger-soft", Light));
        warning_ = QColor(tokens_.color("warning", Light));
        warningSoft_ = QColor(tokens_.color("warning-soft", Light));
        info_ = QColor(tokens_.color("info", Light));
        infoSoft_ = QColor(tokens_.color("info-soft", Light));
        success_ = QColor(tokens_.color("success", Light));
    }

    /* Journey 1 — a real .pst opens, paints, and finishes within AC-01's
     * 5 s, measured as wall time of the real binary start→clean exit. */
    void nestedJourneyRunsCleanAndFast() {
        ensureHappyRun();
        QVERIFY2(happy_.exitCode == 0, "real binary must exit 0 on a successful open");
        QVERIFY2(!happy_.frame.isNull(), "PST_E2E_SHOT must produce a painted frame");
        QVERIFY(happy_.wallMs > 0);
        QVERIFY(happy_.wallMs <= kOpenBudgetMs);
    }

    /* AC-02/AC-03 through pixels: the tree band carries one glyph band per
     * painted folder row (≥ 3 for nested.pst's 4 folders), counts in the
     * muted colour, and leftmost columns spread by ≥ 12 px — depth
     * indentation is real, not collapsed. */
    void treePaintsNestedFoldersAndCounts() {
        ensureHappyRun();
        const QImage& frame = happy_.frame;
        const int bandTop = tokens_.toolbarHeight();
        const int bandBottom = frame.height() - tokens_.statusBarHeight();
        QVERIFY(bandBottom > bandTop);

        const QImage band = frame.copy(0, bandTop, frame.width(), bandBottom - bandTop);
        const auto bands = glyphBands(band, text_, muted_, kColorTol);
        QVERIFY2(bands.size() >= 3,
                 QString("expected >=3 painted folder rows, got %1").arg(int(bands.size())).toUtf8().constData());

        int leftmost = INT_MAX;
        int rightmost = 0;
        for (const GlyphBand& rowBand : bands) {
            leftmost = std::min(leftmost, rowBand.leftmost);
            rightmost = std::max(rightmost, rowBand.leftmost);
        }
        /* QTreeView's default branch indentation is 20 px; AC-02's nested
         * child must sit visibly deeper than its parent. */
        QVERIFY2(rightmost - leftmost >= 12,
                 QString("nesting indentation not painted: spread %1 px").arg(rightmost - leftmost).toUtf8().constData());

        QVERIFY2(hasColorIn(band, 0, band.width(), 0, band.height(), muted_, kColorTol),
                 "folder counts (text-muted glyphs) must be painted");
    }

    /* §3.4 contract on the actual log file the binary wrote. */
    void logRecordFollowsContract() {
        ensureHappyRun();
        QVERIFY(happy_.log.contains("event=pst_open outcome=ok"));
        QVERIFY(happy_.log.contains("folders=4"));
        QVERIFY(happy_.log.contains("mail_estimate="));

        const QRegularExpression hashRx("path_hash=([0-9a-f]{64})");
        const QRegularExpression elapsedRx("elapsed_ms=(\\d+)");
        const auto hashMatch = hashRx.match(happy_.log);
        const auto elapsedMatch = elapsedRx.match(happy_.log);
        QVERIFY(hashMatch.hasMatch());
        QVERIFY(elapsedMatch.hasMatch());
        /* NFR-SEC-002: only the hash rides the log, never the plain path. */
        QVERIFY(!happy_.log.contains("nested.pst"));
        QVERIFY(elapsedMatch.captured(1).toInt() <= int(kOpenBudgetMs));
    }

    /* Journey 2 — garbage.bin: the mapped banner (danger) is painted, the
     * tree stays empty, and the run exits 0 after the hold: the window
     * survived the error (AC-05 + AC-06). */
    void garbageShowsBannerAndKeepsWindowOpen() {
        ensureGarbageRun();
        QVERIFY2(garbage_.exitCode == 0, "error must not crash or abort the window (AC-06)");
        QVERIFY(!garbage_.frame.isNull());
        /* The hold only elapses if the window reached the visible state. */
        QVERIFY(garbage_.wallMs >= 400);

        const QImage& frame = garbage_.frame;
        const int bandTop = tokens_.toolbarHeight();
        const int bandBottom = frame.height() - tokens_.statusBarHeight();
        QVERIFY(bandBottom > bandTop);
        const QImage band = frame.copy(0, bandTop, frame.width(), bandBottom - bandTop);

        QVERIFY2(hasColorIn(band, 0, band.width(), 0, band.height(), danger_, kDangerTol),
                 "the danger-coloured banner must be painted on a non-PST open");
        /* Empty tree: no name/count glyphs anywhere in the tree band. */
        QVERIFY(!hasColorIn(band, 0, band.width(), 0, band.height(), text_, kColorTol));

        QVERIFY(garbage_.log.contains("outcome=error code=1"));
    }

    /* UC-001 exception 3b — encrypted.pst: the encrypted row in danger colour
     * plus its meta line in muted ink (U-008: a named cause gets a next step),
     * an empty tree, and a window that survives the error (AC-05 + AC-06). */
    void encryptedShowsBannerAndKeepsWindowOpen() {
        ensureEncryptedRun();
        QVERIFY2(encrypted_.exitCode == 0, "an encrypted open must not abort the window (AC-06)");
        QVERIFY(!encrypted_.frame.isNull());
        QVERIFY2(encrypted_.wallMs >= kHoldMs, "the window must have stayed visible before quitting");
        QVERIFY(encrypted_.log.contains("outcome=error code=6"));

        const QImage band = treeBand(encrypted_);
        const auto runs = tintRuns(band, dangerSoft_, kDangerTol);
        QVERIFY2(runs.size() >= 2,
                 "the encrypted banner must paint line 1 *and* its meta line (U-008, U-011)");
        QVERIFY2(inkNearestTo(band.copy(runs[0]), danger_, {muted_, text_, warning_}),
                 "banner line 1 must be painted in danger ink");

        bool metaIsMuted = false;
        for (size_t i = 1; i < runs.size(); ++i) {
            if (inkNearestTo(band.copy(runs[i]), muted_, {danger_, text_, warning_})) {
                metaIsMuted = true;
                break;
            }
        }
        QVERIFY2(metaIsMuted, "the meta line must be painted in text-muted ink");

        /* No tree: an encrypted open yields no folders. */
        QVERIFY(nameRowBands(band, text_, kColorTol) == 0);
    }

    /* UC-001 exception 3c — damaged.pst: the open succeeds with a warning
     * banner (not a danger banner — exactly one banner per open, U-011), the
     * partial tree really is painted, and the status bar carries the readable
     * ratio (U-010). */
    void damagedShowsWarningBannerPartialTreeAndRatio() {
        ensureDamagedRun();
        QVERIFY2(damaged_.exitCode == 0, "a partially damaged open is still a successful open (AC-05)");
        QVERIFY(!damaged_.frame.isNull());
        QVERIFY2(damaged_.wallMs >= kHoldMs, "the window must have stayed visible before quitting");
        QVERIFY(damaged_.log.contains("event=pst_open outcome=ok"));
        QVERIFY(damaged_.log.contains("folders=3"));

        const QImage& frame = damaged_.frame;
        const QImage band = treeBand(damaged_);
        const auto runs = tintRuns(band, warningSoft_, kDangerTol);
        QVERIFY2(!runs.empty(), "the damage warning must be painted in --warning-soft");
        QVERIFY2(inkNearestTo(band.copy(runs[0]), warning_, {danger_, muted_, text_}),
                 "the damage warning must be painted in warning ink");
        QVERIFY2(!hasColorIn(band, 0, band.width(), 0, band.height(), dangerSoft_, kDangerTol),
                 "a damaged open shows the warning banner only, never a danger banner (U-011)");

        /* The partial tree: 3 folder names painted in text ink. */
        const int nameRows = nameRowBands(band, text_, kColorTol);
        QVERIFY2(nameRows >= 3,
                 QString("expected >=3 painted folder rows, got %1").arg(nameRows).toUtf8().constData());
        /* Damage surfacing in the tree (the muted „(unvollständig)" suffix and
         * the counts) is present as muted glyph ink. */
        QVERIFY2(hasColorIn(band, 0, band.width(), 0, band.height(), muted_, kColorTol),
                 "folder counts / damage suffix (text-muted glyphs) must be painted");

        /* Status bar: the „X von Y Ordnern lesbar" line, muted meta ink. */
        const int bandBottom = frame.height() - tokens_.statusBarHeight();
        const QImage status = frame.copy(0, bandBottom, frame.width(), frame.height() - bandBottom);
        QVERIFY2(inkNearestTo(status, muted_, {text_, danger_, warning_}),
                 "the status bar must paint the readable-ratio line (U-010)");
    }

    /* UC-001 exception 3d — the fixture is held under an external exclusive
     * flock while the real binary opens it: the ioLocked row in danger colour,
     * no meta line (codes 2–4 name their next step inside the row, U-008),
     * empty tree, clean exit. The causal control: unlocked, the same file
     * opens cleanly through the same binary. */
    void lockedFileShowsTheLockRowAndKeepsWindowOpen() {
        ensureLockedRun();
        QVERIFY2(locked_.exitCode == 0, "a locked file must not abort the window (AC-06)");
        QVERIFY(!locked_.frame.isNull());
        QVERIFY2(locked_.wallMs >= kHoldMs, "the window must have stayed visible before quitting");
        QVERIFY2(locked_.log.contains("outcome=error code=4"),
                 "the lock must map to code 4 (§3.3 row 4)");

        const QImage band = treeBand(locked_);
        const auto runs = tintRuns(band, dangerSoft_, kDangerTol);
        QVERIFY2(!runs.empty(), "the lock banner must be painted in --danger-soft");
        QVERIFY2(inkNearestTo(band.copy(runs[0]), danger_, {muted_, text_, warning_}),
                 "the lock row must be painted in danger ink");
        QVERIFY2(runs.size() == 1, "code 4 gets no meta line (ui-design §3, U-008)");
        QVERIFY(nameRowBands(band, text_, kColorTol) == 0);

        QVERIFY2(unlockedAgain_.exitCode == 0, "the unlocked fixture must still open, exit 0");
        QVERIFY2(unlockedAgain_.log.contains("event=pst_open outcome=ok"),
                 "the control run must record an ok open (§3.4)");
        QVERIFY2(unlockedAgain_.log.contains("folders=4"),
                 "the identical fixture must show all four folders once the lock is released");
    }

    /* Journey 4 (FEAT-003 T7) — bulk.pst mid-index: the progress strip is a
     * live determinate bar — its --info-soft rows carry a painted --info
     * chunk that reaches only a fraction of the strip. The frame exists only
     * because the controller was *in that state* when it was grabbed (the
     * seam shoots on state, not on the clock), so the proof is painted pixels,
     * never a status string. */
    void midIndexPaintsAPartialInfoStrip() {
        ensureIndexingRun();
        QVERIFY2(indexing_.exitCode == 0, "the indexing journey must exit cleanly (AC-06)");
        QVERIFY2(!indexing_.liveFrame.isNull(),
                 "the worker must have been caught mid-index (live state with a partial bar)");
        QVERIFY2(indexing_.log.contains("mail_estimate=200000"),
                 "the open reports the chunk-cadence fixture's 200 000-record estimate (§3.4)");

        const QImage band = treeBand(indexing_.liveFrame);
        const StripGeometry strip = stripGeometry(band, infoSoft_, info_, kDangerTol);
        QVERIFY2(strip.painted,
                 "while the worker indexes, the strip paints its info-soft band (U-012)");
        QVERIFY2(strip.fillRows >= 4,
                 QString("the determinate bar must paint fill rows, got %1").arg(strip.fillRows).toUtf8().constData());
        QVERIFY2(strip.fillWidth >= 1 && strip.fillWidth < strip.width() / 2,
                 QString("mid-index the bar is partial: %1 px fill in a %2 px strip")
                     .arg(strip.fillWidth).arg(strip.width()).toUtf8().constData());
    }

    /* Journey 5 — the real „Abbrechen" button is pressed at the exact moment
     * the strip is live; the terminal frame is grabbed only when the
     * controller reports the state as terminal: no strip anywhere, warning
     * ink in the status bar (D-113), the payload tree still painted. */
    void abortButtonFreezesStripAndWarns() {
        ensureIndexingRun();
        QVERIFY2(indexing_.exitCode == 0, "the aborted run must still exit cleanly (AC-06)");
        QVERIFY2(!indexing_.terminalFrame.isNull(),
                 "the abort must actually drive the state to terminal");

        const QImage band = treeBand(indexing_.terminalFrame);
        QVERIFY2(!stripGeometry(band, infoSoft_, info_, kDangerTol).painted,
                 "after Abbrechen the strip is hidden — abort is terminal (D-113, U-012)");
        QVERIFY2(!hasColorIn(band, 0, band.width(), 0, band.height(), info_, kDangerTol),
                 "no info-tint chunk may survive the aborted terminal state");

        /* The status line's glyph cores are the darkest pixels of the bar;
         * measured cores cluster around the warning token (anti-aliasing
         * blends the 12 px micro type toward the surface), so the nearest
         * token of the darkest 100 pixels is warning — never the muted
         * default and never success. Danger ink is not a candidate: ui-design
         * §5 routes terminal index rows to --color-success/--color-warning
         * only; --color-danger belongs to the tree-region banner (§4). */
        const QImage status = statusBand(indexing_.terminalFrame);
        QVERIFY2(inkNearestTo(status, warning_, {muted_, text_, success_, infoSoft_}, 100),
                 "the status bar must paint the abort warning in warning ink");

        const int lines = nameLineCount(band, text_, kColorTol);
        QVERIFY2(lines >= 3,
                 QString("abort keeps the partial tree: got %1 painted name lines").arg(lines).toUtf8().constData());
    }

    /* Journey 6 — mails.pst against its index DB reaches the done terminal:
     * strip gone, no info tint, tree painted, and the §3.4 record with the
     * 250-record estimate. The worker ran to completion — the terminal frame is
     * grabbed by the observer only when the controller reports the state as
     * terminal, so this is an observed state, not a fixed hold. (The mid-index
     * partial-bar proof of journey (a) comes from bulk.pst: see the note above
     * on ensureMailsRun.) */
    void completedIndexingEndsTerminal() {
        ensureMailsRun();
        QVERIFY2(mailsDone_.exitCode == 0, "a completed indexing run exits 0 (AC-06)");
        QVERIFY2(!mailsDone_.terminalFrame.isNull(), "the completion shot must exist");

        const QImage band = treeBand(mailsDone_.terminalFrame);
        QVERIFY2(!stripGeometry(band, infoSoft_, info_, kDangerTol).painted,
                 "the strip is hidden in the done terminal state (U-012)");
        QVERIFY2(!hasColorIn(band, 0, band.width(), 0, band.height(), info_, kDangerTol),
                 "no info tint survives completion");
        QVERIFY2(nameLineCount(band, text_, kColorTol) >= 3,
                 "the tree is painted after indexing completes");
        QVERIFY2(mailsDone_.log.contains("event=pst_open outcome=ok"), "the open is recorded (§3.4)");
        QVERIFY2(mailsDone_.log.contains("mail_estimate=250"), "the index DB sees the 250-record table");
    }

/* Journey 7 — the swap funnel: nested.pst paints four folder lines; then
     * clean.pst is opened through the same openPst. Afterwards exactly
     * clean's two lines remain — the old model is cleared before the new
     * rows appear (FR-BROW-008) — and the log holds exactly two pst_open
     * records in open order. */
    void swapClearsModelBeforeNewTree() {
        ensureSwapRun();
        QVERIFY2(swap_.exitCode == 0, "the swap journey exits cleanly (AC-06)");
        QVERIFY2(!swap_.frame2.isNull(), "the post-swap shot must exist");

        const int before = nameLineCount(treeBand(swap_.frame), text_, kColorTol);
        const int after = nameLineCount(treeBand(swap_.frame2), text_, kColorTol);
        QVERIFY2(before >= 4,
                 QString("nested.pst must paint its four folders first, got %1").arg(before).toUtf8().constData());
        QVERIFY2(after == 2,
                 QString("after the swap only clean.pst's two folders remain, got %1 name lines — "
                         "nested's rows were not cleared").arg(after).toUtf8().constData());

        const QRegularExpression openRx("event=pst_open outcome=ok[^\\n]*?folders=(\\d+)");
        QList<int> counts;
        auto it = openRx.globalMatch(swap_.log);
        while (it.hasNext()) counts << it.next().captured(1).toInt();
        QVERIFY2(counts.size() == 2, "exactly two opens recorded — one record per open (§3.4)");
        QVERIFY2(counts[0] == 4 && counts[1] == 2, "the log sequence is nested, then clean");
    }
};

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    E2eJourney journey;
    return QTest::qExec(&journey, argc, argv);
}

#include "e2e_journey.moc"

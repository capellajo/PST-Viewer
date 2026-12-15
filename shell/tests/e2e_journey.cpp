/* e2e_journey.cpp — FEAT-001 T8: the thin E2E journey against the *real*
 * binary. This is not a test of parts: it launches the built `pstshell`
 * through the automation seam (technical-design §8 escalation 3) and asserts
 * only what a user would see — painted pixels of the real window plus the
 * §3.4 log record — with no network and no Outlook present.
 *
 * Done-when (tasks.md T8):
 *   - tree with nested folders and counts is visible,
 *   - open-to-first-tree-paint ≤ 5 s (measured wall time of the real run),
 *   - log line recorded,
 *   - the same run against garbage.bin shows the banner and keeps the window
 *     open (clean exit, AC-06).
 * CI execution on the two target machines is deferred to T10 (no runners
 * exist yet — see tasks.md environment note); the journey itself is fully
 * local and headless here. */
#include <chrono>
#include <climits>
#include <vector>

#include <QFile>
#include <QImage>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "../src/theme.h"

namespace {

constexpr long long kOpenBudgetMs = 5000;   // §6 AC: open → first tree paint
constexpr int kColorTol = 10;               // anti-aliasing tolerance (T7)
constexpr int kDangerTol = 3;               // danger-vs-warning discriminant

struct RunResult {
    int exitCode = -1;
    long long wallMs = -1;
    QImage frame;
    QString log;
    bool ok() const { return exitCode == 0 && !frame.isNull(); }
};

/* One real journey: the actual binary, a fixture as argv[1], its own scratch
 * data dir (log + index DB unambiguously its own), shot captured after the
 * paint has been flushed. holdMs=0 quits right after the grab; a non-zero
 * hold proves the window *stayed visible* before exiting (AC-06). */
RunResult runJourney(const QString& fixture, int holdMs, const QString& scratchDir) {
    RunResult result;
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("QT_QPA_PLATFORM", "offscreen");
    env.insert("PST_DATA_DIR", scratchDir);
    env.insert("PST_E2E_SHOT", scratchDir + "/frame.png");
    env.insert("PST_E2E_HOLD_MS", QString::number(holdMs));
    proc.setEnvironment(env.toStringList());

    const auto start = std::chrono::steady_clock::now();
    proc.start(QStringLiteral(PSTSHELL_BIN), {fixture});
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

}  // namespace

class E2eJourney : public QObject {
    Q_OBJECT

    Tokens tokens_;
    QColor text_;
    QColor muted_;
    QColor danger_;
    RunResult happy_;
    RunResult garbage_;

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
            garbage_ = runJourney(QStringLiteral(FIXTURES_DIR) + "/garbage.bin", 400, dir.path());
        }
    }

private slots:
    void init() {
        QVERIFY2(Tokens::load(QStringLiteral(TOKENS_PATH), tokens_),
                 "tokens.json must load for the journey to assert anything");
        text_ = QColor(tokens_.color("text", Light));
        muted_ = QColor(tokens_.color("text-muted", Light));
        danger_ = QColor(tokens_.color("danger", Light));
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
};

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    E2eJourney journey;
    return QTest::qExec(&journey, argc, argv);
}

#include "e2e_journey.moc"

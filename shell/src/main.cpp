/* main.cpp — application entry (§5.3): creates the app-data directory,
 * points the Rust index seam at the index DB, and shows the shell window.
 *
 * Automation seam (technical-design §8 escalation 3): an optional positional
 * path opens through the *same* OpenController::openPst that the toolbar
 * dialog and the drag & drop use, and PST_E2E_SHOT / PST_E2E_HOLD_MS /
 * PST_DATA_DIR let a test harness observe the real painted window and a
 * clean exit code. Nothing in the shipped contract changes: with no argv and
 * no env vars the behaviour is exactly the interactive one. */
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include <QApplication>
#include <QImage>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>

#include "open_controller.h"
#include "shell_window.h"
#include "theme.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    /* design.md §2: docs/tokens.json is the binding source of truth; the
     * stylesheet is generated from it at runtime (FR-SET-002: PST_THEME
     * selects the light/dark role set, the roles stay the same). */
    Tokens tokens;
#ifdef TOKENS_PATH
    Tokens::load(QStringLiteral(TOKENS_PATH), tokens);
#endif
    ThemeRole role = Light;
    if (const char* theme = getenv("PST_THEME"); theme && QString(theme) == QStringLiteral("dark")) {
        role = Dark;
    }
    if (tokens.valid()) {
        applyTheme(&app, tokens, role);
    }

    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dataDir.isEmpty()) {
        dataDir = QStringLiteral(".");
    }
    if (const char* envDir = getenv("PST_DATA_DIR"); envDir != nullptr) {
        /* Each E2E run gets its own scratch directory so its log record and
         * index DB are unambiguously its own; interactively nothing changes. */
        dataDir = QString::fromLocal8Bit(envDir);
    }
    std::filesystem::create_directories(dataDir.toStdString());

    /* The Rust seam in pst_open writes the index only when PST_INDEX_DB is
     * set (§5.3); the shell itself never touches the store. */
    if (getenv("PST_INDEX_DB") == nullptr) {
        setenv("PST_INDEX_DB", (dataDir + "/index.db").toUtf8().constData(), 1);
    }

    OpenController controller((dataDir + "/open.log").toStdString());
    /* The positional path rides the exact same openPst as the toolbar dialog
     * and the drag & drop: identical log record, identical pixels. */
    if (argc > 1) {
        controller.openPst(QString::fromLocal8Bit(argv[1]));
    }

    ShellWindow window(controller, tokens, role);
    window.show();

    /* Env-gated automation seam: after the window has painted, grab the real
     * frame to PNG (PST_E2E_SHOT), stay visibly alive for PST_E2E_HOLD_MS so a
     * harness can poll liveness, then quit through the normal event loop —
     * a clean exit code 0, which SIGTERM-kill could never produce (AC-06). */
    if (getenv("PST_E2E_SHOT") != nullptr) {
        for (int i = 0; i < 5; ++i) {
            app.processEvents();  /* let layout and the delegate actually paint */
        }
        const QImage frame = window.grab().toImage();
        if (!frame.save(QString::fromLocal8Bit(getenv("PST_E2E_SHOT")), "PNG")) {
            return 1;
        }
        /* quit() is only observed by a *running* event loop — calling it before
         * app.exec() leaves the loop alive. So the exit is always scheduled as
         * an event: 0 ms for a shot-only run, PST_E2E_HOLD_MS when the harness
         * needs to poll the window while it is still open. */
        const char* hold = getenv("PST_E2E_HOLD_MS");
        const int holdMs = hold ? atoi(hold) : 0;

        /* FEAT-003 T7 journeys need *events* mid-session, not just a frame
         * after the first paint: a second open through the *same* openPst
         * (PST_E2E_OPEN2_MS, argv[2]), a frame grabbed while the index strip
         * is *provably* live (PST_E2E_SHOT_LIVE), a press of the real
         * „Abbrechen" button at that same moment (PST_E2E_ABORT_ON_LIVE), and
         * a frame grabbed when the controller reports a terminal state
         * (PST_E2E_SHOT_TERMINAL). "Mid-index" and "terminal" are properties
         * of the indexing state, not of wall-clock time — a 50 ms observer
         * shoots when the state says so, so the journeys cannot pass by luck.
         * Every one of these is env-gated: with the vars unset the behaviour
         * is exactly the old shot-and-hold seam. PST_E2E_TRACE additionally
         * prints the observed index state per observer tick — the diagnostic
         * that proves a journey's shot was state-driven rather than timed. */
        const char* open2 = getenv("PST_E2E_OPEN2_MS");
        if (open2 != nullptr && argc > 2) {
            QTimer::singleShot(atoi(open2), &app, [&]() {
                controller.openPst(QString::fromLocal8Bit(argv[2]));
            });
        }
        const char* shot2 = getenv("PST_E2E_SHOT2");
        if (shot2 != nullptr) {
            const char* shot2At = getenv("PST_E2E_SHOT2_AT_MS");
            const int when = shot2At ? atoi(shot2At) : holdMs;
            /* Scheduled before the quit timer, so a frame is grabbed before
             * the loop closes even when the times collide. */
            QTimer::singleShot(when, &app, [&]() {
                window.grab().toImage().save(QString::fromLocal8Bit(shot2), "PNG");
            });
        }

        const char* liveShot = getenv("PST_E2E_SHOT_LIVE");
        const char* terminalShot = getenv("PST_E2E_SHOT_TERMINAL");
        const bool abortOnLive = getenv("PST_E2E_ABORT_ON_LIVE") != nullptr;
        if (liveShot != nullptr || terminalShot != nullptr) {
            /* Parented to the app: a local QTimer would be destroyed before
             * app.exec() ever runs its ticks. */
            QTimer* observer = new QTimer(&app);
            observer->setInterval(50);
            bool liveGrabbed = false;
            bool terminalGrabbed = false;
            const char* trace = getenv("PST_E2E_TRACE");
            long long traceTick = 0;
            const auto traceStart = std::chrono::steady_clock::now();
            QObject::connect(observer, &QTimer::timeout, [&]() {
                const OpenController::IndexState state = controller.indexState();
                if (trace != nullptr) {
                    ++traceTick;
                    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now() - traceStart).count();
                    std::fprintf(stderr, "t=%lld ms tick %lld: live=%d indeterminate=%d ran=%d indexed=%u estimate=%u done=%d aborted=%d failed=%d\n",
                                 ms, traceTick, int(state.live), int(state.indeterminate), int(state.ran),
                                 state.indexed, state.estimate, int(state.done), int(state.aborted), int(state.failed));
                }
                /* The determinate bar is partial when the worker is live with a
                 * known estimate and has indexed some but not all records
                 * (U-012). "Some" must be *paintable*: the track is ~94 px wide,
                 * so 100 of 10 000 rounds to 0 px and the proof would be a
                 * strip with no fill at all. The shot waits for ~5 % indexed —
                 * unmistakably partial, unmistakably filled. */
                const bool partialBar = state.live && !state.indeterminate
                                     && state.indexed * 20 >= state.estimate
                                     && state.indexed < state.estimate;
                if (!liveGrabbed && partialBar) {
                    liveGrabbed = true;
                    if (liveShot != nullptr) {
                        window.grab().toImage().save(QString::fromLocal8Bit(liveShot), "PNG");
                    }
                    if (abortOnLive) {
                        if (QPushButton* cancel = window.findChild<QPushButton*>(QStringLiteral("index-cancel"))) {
                            cancel->click();
                        }
                    }
                }
                if (!terminalGrabbed && !state.live && state.ran) {
                    terminalGrabbed = true;
                    if (terminalShot != nullptr) {
                        window.grab().toImage().save(QString::fromLocal8Bit(terminalShot), "PNG");
                        observer->stop();
                        QApplication::quit();  /* the window stayed open until terminal */
                    }
                }
            });
            observer->start();
        }
        QTimer::singleShot(holdMs, &app, &QApplication::quit);
    }

    return app.exec();
}

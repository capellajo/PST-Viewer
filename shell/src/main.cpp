/* main.cpp — application entry (§5.3): creates the app-data directory,
 * points the Rust index seam at the index DB, and shows the shell window.
 *
 * Automation seam (technical-design §8 escalation 3): an optional positional
 * path opens through the *same* OpenController::openPst that the toolbar
 * dialog and the drag & drop use, and PST_E2E_SHOT / PST_E2E_HOLD_MS /
 * PST_DATA_DIR let a test harness observe the real painted window and a
 * clean exit code. Nothing in the shipped contract changes: with no argv and
 * no env vars the behaviour is exactly the interactive one. */
#include <cstdlib>
#include <filesystem>

#include <QApplication>
#include <QImage>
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
        QTimer::singleShot(holdMs, &app, &QApplication::quit);
    }

    return app.exec();
}

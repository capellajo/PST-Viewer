#include "open_controller.h"

#include <chrono>
#include <fstream>
#include <vector>

#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QUrl>

#include "messages.h"
#include "sha256.h"

OpenController::OpenController(std::string logPath, PathPicker picker)
    : logPath_(std::move(logPath)), picker_(std::move(picker)) {
    statusText_ = QString::fromStdString(messages::emptyTree());
    /* D-114: while a worker lives, progress and snapshot are polled every
     * 250 ms; the window repaints through the injected callback. */
    timer_.setInterval(kPollIntervalMs);
    QObject::connect(&timer_, &QTimer::timeout, [this]() {
        pollIndex();
        if (refreshCallback_) {
            refreshCallback_();
        }
    });
}

/* The session handle dies with the controller (AC-04: never a handle
 * outliving the window). The refresh callback is dropped first: by the time
 * the controller is destroyed the window it painted is already gone. */
OpenController::~OpenController() {
    refreshCallback_ = nullptr;
    closeCurrent();
}

/* D-115 swap funnel: cancel -> join -> close -> clear, before every pst_open,
 * so never two handles are alive at once (AC-04). pst_close joins the worker
 * and purges its index rows (D-111). */
void OpenController::closeCurrent() {
    if (handle_ == 0) {
        return;
    }
    timer_.stop();
    pst_index_cancel(handle_);
    pst_close(handle_);
    handle_ = 0;
    indexState_ = IndexState{};
    snapshotRows_ = 0;
    model_.setFolders(nullptr, 0);  /* FR-BROW-008: old tree gone before the new one */
    /* U-016: the swap is silent (no confirmation), but nothing of the old file
     * may linger against the new one's name — banner, status line and strip are
     * cleared, and the window repaints the empty state before pst_open runs. */
    bannerKind_ = None;
    bannerText_.clear();
    bannerMeta_.clear();
    pstName_.clear();
    statusPrefix_.clear();
    statusText_ = QString::fromStdString(messages::emptyTree());
    statusKind_ = StatusPlain;
    if (refreshCallback_) {
        refreshCallback_();
    }
}

OpenController::Outcome OpenController::openPst(const QString& path) {
    closeCurrent();
    pst_open_result result{};
    const auto start = std::chrono::steady_clock::now();
    statusText_ = QString::fromStdString(messages::opening());

    pst_error_code code = pst_open(path.toUtf8().constData(), &result);
    const long long elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - start)
                                 .count();

    Outcome outcome;
    outcome.code = static_cast<int>(code);
    if (code == PST_OK) {
        outcome.ok = true;
        outcome.folderCount = result.folder_count;
        outcome.mailEstimate = result.mail_estimate;
        outcome.truncated = (result.flags & 1u) != 0;  /* §3.2 flags bit 0 */
        outcome.damaged = (result.flags & 2u) != 0;    /* §3.2 flags bit 1 (D-105) */
        model_.setFolders(result.folders, result.folder_count);
        /* U-011: one banner for an open, damaged outranks truncated on line 1. */
        bannerKind_ = (outcome.truncated || outcome.damaged) ? Warning : None;
        bannerText_ = QString::fromStdString(
            messages::warningFor(outcome.truncated, outcome.damaged));
        bannerMeta_ = outcome.damaged
            ? QString::fromStdString(
                  messages::damageBannerMeta(outcome.truncated, model_.damagedNames()))
            : QString();
        pstName_ = QFileInfo(path).fileName();
        statusPrefix_ = pstName_;
        if (outcome.damaged) {
            /* U-010: the readable ratio, composed shell-side from the payload. */
            statusPrefix_ += " · " + QString::fromStdString(messages::readableRatio(
                model_.totalFolderCount() - model_.damagedFolderCount(),
                model_.totalFolderCount()));
        }

        /* D-111: the handle stays live for the session; the index strip and the
         * „Abbrechen"-button are its UI. The first poll runs synchronously so
         * the strip is painted before the timer ever ticks (D-114). */
        handle_ = result.handle;
        indexState_ = IndexState{};
        snapshotRows_ = 0;
        pollIndex();
        if (indexState_.live) {
            timer_.start();
        }
    } else {
        pstName_ = QString();
        statusPrefix_.clear();
        model_.setFolders(nullptr, 0);  /* tree stays in the empty state (AC-06) */
        bannerKind_ = Error;
        bannerText_ = QString::fromStdString(messages::bannerFor(outcome.code));
        bannerMeta_ = QString::fromStdString(messages::bannerMetaFor(outcome.code));
        statusText_ = QString::fromStdString(messages::emptyTree());
        statusKind_ = StatusPlain;
    }

    /* D-114: the synchronous first poll is the first painted index state —
     * the window must repaint now, whether the open came up live or failed. */
    if (refreshCallback_) {
        refreshCallback_();
    }

    /* §3.2 rule 3: the result buffer is Rust-owned until freed here. The handle
     * is NOT closed here — it lives until the next open or the window closes. */
    pst_result_free(&result);

    writeLog(outcome.ok, outcome.code, path, outcome.folderCount, outcome.mailEstimate, elapsed);
    return outcome;
}

OpenController::Outcome OpenController::openViaDialog() {
    /* Injected picker in tests; production uses the native file dialog,
     * restricted to *.pst (ui-design §3). */
    const QString path = picker_
        ? picker_()
        : QFileDialog::getOpenFileName(nullptr, QStringLiteral("Postfach öffnen"),
                                      QString(), QStringLiteral("PST (*.pst)"));
    if (path.isEmpty()) {
        Outcome cancelled;
        cancelled.cancelled = true;
        return cancelled;
    }
    return openPst(path);
}

OpenController::Outcome OpenController::openViaDrop(const QMimeData& mime) {
    for (const QUrl& url : mime.urls()) {
        if (url.isLocalFile()) {
            return openPst(url.toLocalFile());
        }
    }
    Outcome ignored;
    ignored.cancelled = true;
    return ignored;
}

/* D-114 tick: read progress, patch the tree counts in place (D-115), and let
 * the status line carry the §3.4 row. Polling stops the moment the worker is
 * terminal — the strip is gone and there is nothing left to watch. */
void OpenController::pollIndex() {
    if (handle_ == 0) {
        return;
    }

    pst_progress progress{};
    if (pst_index_progress(handle_, &progress) != PST_OK) {
        return;  /* handle vanished: leave the last painted state in place */
    }

    /* §3.1: a handle without an index store answers with 0 rows — that is also
     * how the shell tells "no worker ever ran" from "worker finished empty". */
    const uint32_t capacity = static_cast<uint32_t>(
        model_.totalFolderCount() > 0 ? model_.totalFolderCount() : 1);
    std::vector<pst_folder> rows(capacity);
    int written = pst_folder_snapshot(handle_, rows.data(), capacity);
    if (written < 0) {
        written = 0;
    }
    snapshotRows_ = written;
    if (written > 0) {
        model_.applySnapshot(rows.data(), static_cast<uint32_t>(written));
    }

    IndexState state;
    state.indexed = progress.mails_indexed;
    state.estimate = progress.mail_estimate;
    state.done = progress.done != 0;
    state.aborted = progress.aborted != 0;
    state.failed = progress.failed != 0;
    state.live = !state.done && !state.aborted && !state.failed;
    state.indeterminate = state.live && progress.mail_estimate == 0;  /* U-012 */
    state.ran = state.live || progress.mails_indexed > 0 || snapshotRows_ > 0;
    indexState_ = state;

    if (!state.live) {
        timer_.stop();  /* terminal: the strip is hidden, stop the cadence */
    }
    composeStatus();
}

void OpenController::cancelIndexing() {
    if (handle_ == 0) {
        return;
    }
    pst_index_cancel(handle_);  /* U-014: the worker aborts at the next chunk top */
    pollIndex();                /* strip usually hides on the click itself */
    if (refreshCallback_) {
        refreshCallback_();
    }
}

void OpenController::composeStatus() {
    if (pstName_.isEmpty()) {
        statusText_ = QString::fromStdString(messages::emptyTree());
        statusKind_ = StatusPlain;
        return;
    }
    /* ui-design §SCR-DESK-003 "States": a file whose worker never ran (no
     * PST_INDEX_DB, or the index could not be opened) shows *no* progress line
     * at all — §3.4's rows all describe a worker that ran. FEAT-002's
     * „Indexierung: noch nicht gestartet" row is superseded here, so the status
     * line ends with the file name (and the U-010 ratio). */
    QString line = statusPrefix_;
    if (!indexState_.ran) {
        statusKind_ = StatusPlain;
    } else if (indexState_.live) {
        line += QString::fromStdString(
            messages::progressText(indexState_.indexed, indexState_.estimate));
        statusKind_ = StatusPlain;
    } else if (indexState_.aborted) {
        line += QString::fromStdString(messages::indexingAborted());
        statusKind_ = StatusWarning;
    } else if (indexState_.failed) {
        line += QString::fromStdString(messages::indexingFailed());
        statusKind_ = StatusWarning;
    } else {
        line += QString::fromStdString(messages::indexingDone());
        statusKind_ = StatusSuccess;
    }
    statusText_ = line;
}

void OpenController::writeLog(bool ok, int code, const QString& path,
                              uint32_t folders, uint32_t mailEstimate, long long elapsedMs) {
    /* §3.4, verbatim key order; NFR-SEC-002: hash only, never the plain path. */
    std::ofstream out(logPath_, std::ios::app);
    if (!out) {
        return;  /* the open outcome must not hinge on the log file (§5.3) */
    }
    out << "ts=" << QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString()
        << " event=pst_open outcome=" << (ok ? "ok" : "error");
    if (!ok) {
        out << " code=" << code;
    }
    out << " path_hash=" << sha256::hex(path.toStdString());
    if (ok) {
        out << " folders=" << folders << " mail_estimate=" << mailEstimate;
    }
    out << " elapsed_ms=" << elapsedMs << "\n";
}

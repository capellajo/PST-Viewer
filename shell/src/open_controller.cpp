#include "open_controller.h"

#include <chrono>
#include <fstream>

#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QUrl>

#include "messages.h"
#include "sha256.h"

OpenController::OpenController(std::string logPath, PathPicker picker)
    : logPath_(std::move(logPath)), picker_(std::move(picker)) {
    statusText_ = QString::fromStdString(messages::emptyTree());
}

OpenController::Outcome OpenController::openPst(const QString& path) {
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
        statusText_ = pstName_ + " · ";
        if (outcome.damaged) {
            /* U-010: the readable ratio, composed shell-side from the payload. */
            statusText_ += QString::fromStdString(messages::readableRatio(
                model_.totalFolderCount() - model_.damagedFolderCount(),
                model_.totalFolderCount()));
            statusText_ += " · ";
        }
        statusText_ += QString::fromStdString(messages::indexingPending());
    } else {
        model_.setFolders(nullptr, 0);  /* tree stays in the empty state (AC-06) */
        bannerKind_ = Error;
        bannerText_ = QString::fromStdString(messages::bannerFor(outcome.code));
        bannerMeta_ = QString::fromStdString(messages::bannerMetaFor(outcome.code));
        statusText_ = QString::fromStdString(messages::emptyTree());
    }

    /* §3.2 rule 3: the result buffer is Rust-owned until freed here; rule 4:
     * handle 0 (every error path) makes pst_close a no-op. */
    pst_close(result.handle);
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

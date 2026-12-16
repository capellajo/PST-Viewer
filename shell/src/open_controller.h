/* open_controller.h — OpenController (§5.3): the single entry point for
 * opening a PST, shared by the toolbar dialog and drag & drop (AC-04).
 *
 * Responsibilities wired here:
 *  - calls pst_open through the C-ABI and feeds the payload to the tree
 *    model on success (§5.3: "replace_tree + payload to tree model");
 *  - on error clears the model, sets the banner (§3.2 message table) and
 *    keeps the tree in the "Kein Postfach geöffnet" state (AC-06: the app
 *    does not exit);
 *  - writes one §3.4 log record per attempt, from both entry points with
 *    the identical key shape, hash-only path (NFR-SEC-002).
 *
 * The path picker is injectable so controller-level behavior tests can
 * drive the dialog entry point without a GUI (tasks.md T6 done-when).
 */
#ifndef PST_SHELL_OPEN_CONTROLLER_H
#define PST_SHELL_OPEN_CONTROLLER_H

#include <functional>
#include <string>

#include <QMimeData>
#include <QString>

#include "folder_tree_model.h"
#include "pst_abi.h"

class OpenController {
public:
    enum BannerKind { None, Warning, Error };

    struct Outcome {
        bool cancelled = false;   /* user closed the dialog without choosing */
        bool ok = false;
        int code = PST_OK;
        uint32_t folderCount = 0;
        uint32_t mailEstimate = 0;
        bool truncated = false;
        bool damaged = false;   /* §3.2 flags bit 1 (FEAT-002, D-105) */
    };

    using PathPicker = std::function<QString()>;

    explicit OpenController(std::string logPath, PathPicker picker = nullptr);

    /* The one entry point both the dialog and the drop funnel into (§5.3). */
    Outcome openPst(const QString& path);

    /* Toolbar "Öffnen": native file dialog restricted to *.pst (ui-design §3),
     * then openPst. Returns a cancelled outcome if the user aborts. */
    Outcome openViaDialog();

    /* Drag & drop: first local file URL in the MIME data, then openPst. */
    Outcome openViaDrop(const QMimeData& mime);

    FolderTreeModel& model() { return model_; }
    const FolderTreeModel& model() const { return model_; }

    BannerKind bannerKind() const { return bannerKind_; }
    const QString& bannerText() const { return bannerText_; }   /* banner line 1 */
    const QString& bannerMeta() const { return bannerMeta_; }   /* line 2, may be empty */
    const QString& statusText() const { return statusText_; }
    const QString& pstName() const { return pstName_; }

private:
    void writeLog(bool ok, int code, const QString& path,
                  uint32_t folders, uint32_t mailEstimate, long long elapsedMs);

    std::string logPath_;
    PathPicker picker_;
    FolderTreeModel model_;
    BannerKind bannerKind_ = None;
    QString bannerText_;
    QString bannerMeta_;
    QString statusText_;
    QString pstName_;
};

#endif /* PST_SHELL_OPEN_CONTROLLER_H */

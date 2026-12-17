/* shell_window.h — the main window (§5.3, ui-design §3): toolbar with the
 * "Öffnen" action, the tree region with the banner inside it (U-005), a
 * placeholder for the empty state, and the status bar. Drag & drop lands
 * here and funnels into the same OpenController as the toolbar dialog
 * (AC-04). Token-driven styling of the banner and provisional counts is
 * T7's job; this task wires the structure and state.
 */
#ifndef PST_SHELL_SHELL_WINDOW_H
#define PST_SHELL_SHELL_WINDOW_H

#include <QAction>
#include <QImage>
#include <QLabel>
#include <QMainWindow>
#include <QProgressBar>
#include <QPushButton>
#include <QSplitter>
#include <QToolBar>
#include <QTreeView>

#include "open_controller.h"
#include "theme.h"

class ShellWindow : public QMainWindow {
public:
    ShellWindow(OpenController& controller, const Tokens& tokens, ThemeRole role);

    /* State accessors the done-when checks run against. */
    QString bannerText() const { return bannerLabel_->text(); }     /* line 1, verbatim row */
    QString bannerMeta() const { return bannerMetaLabel_->text(); }  /* line 2, ui-design §3 */
    bool bannerVisible() const { return bannerLabel_->isVisible(); }
    bool bannerMetaVisible() const { return bannerMetaLabel_->isVisible(); }
    int treeRowCount() const { return controller_.model().rowCount(); }
    bool treeVisible() const { return treeView_->isVisible(); }
    QString statusText() const { return statusLabel_->text(); }
    QString statusName() const { return statusLabel_->objectName(); }
    QString placeholderText() const { return placeholderLabel_->text(); }

    /* Index strip (ui-design §3.4, U-012..U-014). */
    bool stripVisible() const { return indexStrip_->isVisible(); }
    bool progressVisible() const { return indexProgress_->isVisible(); }
    bool cancelVisible() const { return indexCancel_->isVisible(); }
    int progressValue() const { return indexProgress_->value(); }
    int progressMaximum() const { return indexProgress_->maximum(); }
    bool progressIndeterminate() const { return indexProgress_->maximum() == 0; }
    QString progressLabel() const { return indexText_->text(); }
    int cancelHitHeight() const { return indexCancel_->height(); }
    int progressHeight() const { return indexProgress_->height(); }

    /* U-014: the rendered "Abbrechen" button, so the done-when can measure the
     * painted box instead of trusting the geometry (44 px hit, 40 px visual). */
    QImage cancelRender() const { return indexCancel_->grab().toImage(); }

    /* Region geometry (ui-design SCR-DESK-003) for the T7 width checks. */
    int treePaneWidth() const { return treePane_->width(); }
    int treePaneMinimum() const { return treePane_->minimumWidth(); }
    int listPaneMinimum() const { return listPane_->minimumWidth(); }
    int detailPaneMinimum() const { return detailPane_->minimumWidth(); }
    int toolbarWidgetHeight() const { return toolbar_->height(); }
    QTreeView* treeView() { return treeView_; }

protected:
    void dropEvent(QDropEvent* event) override;

private:
    void refresh();

    OpenController& controller_;
    const Tokens& tokens_;
    ThemeRole role_;
    QToolBar* toolbar_;
    QSplitter* splitter_;
    QWidget* treePane_;
    QWidget* listPane_;
    QWidget* detailPane_;
    QAction* openAction_;
    QLabel* bannerLabel_;
    QLabel* bannerMetaLabel_;
    QLabel* placeholderLabel_;
    QTreeView* treeView_;
    QLabel* statusLabel_;
    QWidget* indexStrip_;
    QProgressBar* indexProgress_;
    QLabel* indexText_;
    QPushButton* indexCancel_;
};

#endif /* PST_SHELL_SHELL_WINDOW_H */

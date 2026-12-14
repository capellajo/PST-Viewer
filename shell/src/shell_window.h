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
#include <QLabel>
#include <QMainWindow>
#include <QTreeView>

#include "open_controller.h"

class ShellWindow : public QMainWindow {
public:
    explicit ShellWindow(OpenController& controller);

    /* State accessors the done-when checks run against. */
    QString bannerText() const { return bannerLabel_->text(); }
    bool bannerVisible() const { return bannerLabel_->isVisible(); }
    int treeRowCount() const { return controller_.model().rowCount(); }
    bool treeVisible() const { return treeView_->isVisible(); }
    QString statusText() const { return statusLabel_->text(); }

protected:
    void dropEvent(QDropEvent* event) override;

private:
    void refresh();

    OpenController& controller_;
    QAction* openAction_;
    QLabel* bannerLabel_;
    QLabel* placeholderLabel_;
    QTreeView* treeView_;
    QLabel* statusLabel_;
};

#endif /* PST_SHELL_SHELL_WINDOW_H */

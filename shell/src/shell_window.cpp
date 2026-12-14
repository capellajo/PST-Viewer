#include "shell_window.h"

#include <QDropEvent>
#include <QStatusBar>
#include <QToolBar>
#include <QVBoxLayout>

#include "messages.h"

ShellWindow::ShellWindow(OpenController& controller) : controller_(controller) {
    setWindowTitle(QStringLiteral("PST Viewer"));
    setAcceptDrops(true);

    QToolBar* toolbar = addToolBar(QStringLiteral("Datei"));
    openAction_ = new QAction(QStringLiteral("Öffnen"), this);
    toolbar->addAction(openAction_);
    QObject::connect(openAction_, &QAction::triggered, this, [this]() {
        openAction_->setEnabled(false);  /* disabled while opening (ui-design §3) */
        controller_.openViaDialog();
        openAction_->setEnabled(true);
        refresh();
    });

    QWidget* central = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(central);

    /* Banner sits inside the tree region and never auto-dismisses (U-005). */
    bannerLabel_ = new QLabel(central);
    bannerLabel_->setWordWrap(true);
    bannerLabel_->hide();

    placeholderLabel_ = new QLabel(QString::fromStdString(messages::emptyTree()), central);
    treeView_ = new QTreeView(central);
    treeView_->setModel(&controller_.model());
    treeView_->hide();

    layout->addWidget(bannerLabel_);
    layout->addWidget(placeholderLabel_);
    layout->addWidget(treeView_);
    setCentralWidget(central);

    statusLabel_ = new QLabel(controller_.statusText(), this);
    statusBar()->addWidget(statusLabel_);

    refresh();
}

void ShellWindow::dropEvent(QDropEvent* event) {
    openAction_->setEnabled(false);
    controller_.openViaDrop(*event->mimeData());
    openAction_->setEnabled(true);
    refresh();
}

void ShellWindow::refresh() {
    if (controller_.bannerKind() != OpenController::None) {
        bannerLabel_->setText(controller_.bannerText());
        bannerLabel_->show();
    } else {
        bannerLabel_->clear();
        bannerLabel_->hide();
    }

    const bool hasFolders = controller_.model().rowCount() > 0;
    treeView_->setVisible(hasFolders);
    placeholderLabel_->setVisible(!hasFolders);
    if (!hasFolders) {
        placeholderLabel_->setText(
            controller_.pstName().isEmpty()
                ? QString::fromStdString(messages::emptyTree())   /* nothing opened yet */
                : QString::fromStdString(messages::noFolders()));  /* opened, zero folders */
    }

    statusLabel_->setText(controller_.statusText());
}

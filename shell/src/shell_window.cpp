#include "shell_window.h"

#include <functional>

#include <QDropEvent>
#include <QHeaderView>
#include <QSplitter>
#include <QStyle>
#include <QStatusBar>
#include <QToolBar>
#include <QVBoxLayout>

#include "folder_tree_delegate.h"
#include "messages.h"

ShellWindow::ShellWindow(OpenController& controller, const Tokens& tokens, ThemeRole role)
    : controller_(controller), tokens_(tokens), role_(role) {
    setWindowTitle(QStringLiteral("PST Viewer"));
    setAcceptDrops(true);

    /* ui-design SCR-DESK-003: toolbar 48 px — composed from tokens
     * (design.md §3; §8 escalation 2), never a literal. */
    toolbar_ = addToolBar(QStringLiteral("Datei"));
    if (tokens_.toolbarHeight() > 0) {
        toolbar_->setFixedHeight(tokens_.toolbarHeight());
    }
    openAction_ = new QAction(QStringLiteral("Öffnen"), this);
    toolbar_->addAction(openAction_);
    QObject::connect(openAction_, &QAction::triggered, this, [this]() {
        openAction_->setEnabled(false);  /* disabled while opening (ui-design §3) */
        controller_.openViaDialog();
        openAction_->setEnabled(true);
        refresh();
    });

    /* Three regions: tree (treeWidth, bounded by treeMin/treeMax), list and
     * detail as empty placeholders at listMin/detailMin (FEAT-001 renders no
     * mail content yet — FR-IF-UI-001's pane skeleton). */
    splitter_ = new QSplitter(Qt::Horizontal, this);

    treePane_ = new QWidget(splitter_);
    treePane_->setObjectName(QStringLiteral("tree-pane"));
    treePane_->setMinimumWidth(tokens_.dimension("size.layout", "treeMin"));
    treePane_->setMaximumWidth(tokens_.dimension("size.layout", "treeMax"));
    QVBoxLayout* treeLayout = new QVBoxLayout(treePane_);

    /* Banner sits inside the tree region and never auto-dismisses (U-005). */
    bannerLabel_ = new QLabel(treePane_);
    bannerLabel_->setWordWrap(true);
    bannerLabel_->hide();

    /* Banner line 2 (ui-design §3): the meta line under line 1, muted at the
     * meta size. Its object name — and hence its tint — is picked per role in
     * refresh(), like line 1's. */
    bannerMetaLabel_ = new QLabel(treePane_);
    bannerMetaLabel_->setWordWrap(true);
    bannerMetaLabel_->hide();

    placeholderLabel_ = new QLabel(QString::fromStdString(messages::emptyTree()), treePane_);
    placeholderLabel_->setObjectName(QStringLiteral("placeholder"));

    treeView_ = new QTreeView(treePane_);
    treeView_->setModel(&controller_.model());
    treeView_->setItemDelegate(new FolderTreeDelegate(tokens_, role_));
    treeView_->header()->hide();  /* ui-design SCR-DESK-003: no column-header row */
    treeView_->hide();

    treeLayout->addWidget(bannerLabel_);
    treeLayout->addWidget(bannerMetaLabel_);
    treeLayout->addWidget(placeholderLabel_);
    treeLayout->addWidget(treeView_);

    listPane_ = new QWidget(splitter_);
    listPane_->setObjectName(QStringLiteral("list-pane"));
    listPane_->setMinimumWidth(tokens_.dimension("size.layout", "listMin"));

    detailPane_ = new QWidget(splitter_);
    detailPane_->setObjectName(QStringLiteral("detail-pane"));
    detailPane_->setMinimumWidth(tokens_.dimension("size.layout", "detailMin"));

    /* The tree pane takes exactly treeWidth and no slack; list and detail
     * share whatever width the window leaves. */
    splitter_->setStretchFactor(0, 0);  /* tree keeps its nominal width */
    splitter_->setStretchFactor(1, 1);
    splitter_->setStretchFactor(2, 1);
    splitter_->setSizes({tokens_.dimension("size.layout", "treeWidth"),
                         tokens_.dimension("size.layout", "listMin"),
                         tokens_.dimension("size.layout", "detailMin")});

    setCentralWidget(splitter_);

    /* ui-design §13 composition: the body needs treeWidth + listMin + detailMin
     * of width. At Qt's default window size the splitter would squeeze the tree
     * pane below treeMin and clip the Count column out of the tree viewport,
     * so the window starts at the composition's minimum. */
    resize(tokens_.dimension("size.layout", "treeWidth")
         + tokens_.dimension("size.layout", "listMin")
         + tokens_.dimension("size.layout", "detailMin"),
         tokens_.toolbarHeight() + tokens_.statusBarHeight()
         + tokens_.dimension("size.control", "rowHeight") * 8);

    statusLabel_ = new QLabel(controller_.statusText(), this);
    statusBar()->addWidget(statusLabel_);
    if (tokens_.statusBarHeight() > 0) {
        statusBar()->setFixedHeight(tokens_.statusBarHeight());
    }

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
        const bool isError = controller_.bannerKind() == OpenController::Error;
        /* The generated QSS styles #banner-error / #banner-warning — the role
         * picks the semantic token pair, the values come from tokens.json. */
        bannerLabel_->setObjectName(isError ? QStringLiteral("banner-error")
                                            : QStringLiteral("banner-warning"));
        /* ui-design §3: the meta line is the banner's second line, so it wears
         * the same tint at --text-meta / --color-text-muted (U-008). */
        bannerMetaLabel_->setObjectName(isError ? QStringLiteral("banner-meta-error")
                                                : QStringLiteral("banner-meta-warning"));
        /* Qt polishes a widget's style when it is created, so an object-name
         * change afterwards does not re-run the QSS name selectors on its own;
         * without this re-polish the banner stays unstyled. */
        bannerLabel_->style()->polish(bannerLabel_);
        bannerMetaLabel_->style()->polish(bannerMetaLabel_);
        bannerLabel_->setText(controller_.bannerText());
        bannerLabel_->show();
        if (controller_.bannerMeta().isEmpty()) {
            bannerMetaLabel_->clear();
            bannerMetaLabel_->hide();
        } else {
            bannerMetaLabel_->setText(controller_.bannerMeta());
            bannerMetaLabel_->show();
        }
    } else {
        bannerLabel_->clear();
        bannerLabel_->hide();
        bannerMetaLabel_->clear();
        bannerMetaLabel_->hide();
    }

    const bool hasFolders = controller_.model().rowCount() > 0;
    treeView_->setVisible(hasFolders);
    placeholderLabel_->setVisible(!hasFolders);
    /* ui-design §4: nesting is communicated through indentation, rows are
     * click-to-toggle — so a freshly opened tree is unfolded to its loaded
     * state, making AC-02's parent/child pair *visible* without a click.
     * Recursion is bounded by §4's walk limit (≤ 200 loaded rows). */
    if (hasFolders) {
        auto& model = controller_.model();
        std::function<void(const QModelIndex&)> unfold = [&](const QModelIndex& idx) {
            treeView_->expand(idx);
            for (int row = 0; row < model.rowCount(idx); ++row) {
                unfold(model.index(row, 0, idx));
            }
        };
        for (int row = 0; row < model.rowCount(); ++row) {
            unfold(model.index(row, 0));
        }
    }
    if (!hasFolders) {
        placeholderLabel_->setText(
            controller_.pstName().isEmpty()
                ? QString::fromStdString(messages::emptyTree())   /* nothing opened yet */
                : QString::fromStdString(messages::noFolders()));  /* opened, zero folders */
    }

    statusLabel_->setText(controller_.statusText());
}

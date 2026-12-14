/* folder_tree_delegate.h — design.md §4/§5: tree rows are 44 px tall, counts
 * are muted meta text, selection carries a 2 px --color-primary left bar and
 * focus a 2 px --color-focus ring. QSS has no outline support, so the ring
 * and the bar reach pixels here — painted from token values, never literals.
 */
#ifndef PST_SHELL_FOLDER_TREE_DELEGATE_H
#define PST_SHELL_FOLDER_TREE_DELEGATE_H

#include <QAbstractItemDelegate>
#include <QColor>
#include <QFont>

#include "theme.h"

class FolderTreeDelegate : public QAbstractItemDelegate {
public:
    FolderTreeDelegate(const Tokens& tokens, ThemeRole role);

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    QFont nameFont_;    /* size.text.body */
    QFont countFont_;   /* size.text.meta */
    QColor textColor_;
    QColor mutedColor_;
    QColor focusColor_;
    QColor primaryColor_;
    QColor primarySoftColor_;   /* hover / selected row background */
    QColor surfaceAltColor_;    /* resting row background */
    int rowHeight_;      /* size.control.rowHeight */
    int strongBorder_;   /* borderWidth.strong */
    int padding_;        /* size.space.sm, the in-pane padding */
};

#endif /* PST_SHELL_FOLDER_TREE_DELEGATE_H */

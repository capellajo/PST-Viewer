#include "folder_tree_delegate.h"

#include <QFontMetrics>
#include <QPainter>
#include <QStyle>

#include "folder_tree_model.h"
#include "messages.h"

namespace {

/* The first family of a token font stack ("system-ui, "Segoe UI", ...). */
QString firstFamily(const QString& stack) {
    const QStringList parts = stack.split(QLatin1Char(','));
    if (parts.isEmpty()) {
        return QString();
    }
    return parts.at(0).trimmed().remove(QLatin1Char('"'));
}

/* The damage marker's text, taken from messages.h (NFR-USE-002: the row string
 * has exactly one source). The leading space is the gap — no invented pixels. */
QString damageSuffix() {
    return QStringLiteral(" ") + QString::fromUtf8(messages::damagedSuffix().c_str());
}

}  // namespace

FolderTreeDelegate::FolderTreeDelegate(const Tokens& tokens, ThemeRole role)
    : textColor_(QString(tokens.color("text", role))),
      mutedColor_(QString(tokens.color("text-muted", role))),
      focusColor_(QString(tokens.color("focus", role))),
      primaryColor_(QString(tokens.color("primary", role))),
      primarySoftColor_(QString(tokens.color("primary-soft", role))),
      surfaceAltColor_(QString(tokens.color("surface-alt", role))) {
    const QString family = firstFamily(tokens.fontFamily("ui"));

    nameFont_ = QFont(family);
    nameFont_.setPixelSize(tokens.dimension("size.text", "body"));

    countFont_ = QFont(family);
    countFont_.setPixelSize(tokens.dimension("size.text", "meta"));

    rowHeight_ = tokens.dimension("size.control", "rowHeight");
    strongBorder_ = tokens.dimension("borderWidth", "strong");
    padding_ = tokens.dimension("size.space", "sm");
}

void FolderTreeDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                               const QModelIndex& index) const {
    const QString text = index.data(Qt::DisplayRole).toString();

    /* A non-QStyledItemDelegate owns the whole cell, so the row background is
     * painted here rather than left to the style: resting = surface-alt,
     * hover/selected = primary-soft (ui-design §5). QSS cannot express the
     * 2 px selection bar or the focus ring, so those are drawn from tokens. */
    const bool highlighted = (option.state & QStyle::State_Selected) ||
                            (option.state & QStyle::State_MouseOver);
    painter->fillRect(option.rect, highlighted ? primarySoftColor_ : surfaceAltColor_);

    if (option.state & QStyle::State_Selected) {
        painter->fillRect(option.rect.left(), option.rect.top(),
                          strongBorder_, option.rect.height(), primaryColor_);
    }
    if (option.state & QStyle::State_HasFocus) {
        painter->setPen(QPen(focusColor_, strongBorder_));
        painter->drawRect(option.rect.adjusted(1, 1, -2, -2));
    }

    if (index.column() == FolderTreeModel::Count) {
        painter->setPen(mutedColor_);
        painter->setFont(countFont_);
        painter->drawText(option.rect, Qt::AlignRight | Qt::AlignVCenter, text);
    } else {
        painter->setPen(textColor_);
        painter->setFont(nameFont_);
        painter->drawText(option.rect, Qt::AlignLeft | Qt::AlignVCenter, text);

        /* U-009 (ui-design SCR-DESK-003): a damaged node carries the text
         * suffix "(unvollständig)" after its name — text, never colour alone
         * (design.md §5 rule 6), and no icon (§9 gap 2). It is muted at the
         * meta size, mirroring FEAT-001's `≈` provisional marker (U-006); the
         * two markers are painted by orthogonal code paths and never merged. */
        if (index.data(FolderTreeModel::DamagedRole).toBool()) {
            const int nameAdvance = QFontMetrics(nameFont_).horizontalAdvance(text);
            QRect suffixRect = option.rect;
            suffixRect.setLeft(option.rect.left() + padding_ + nameAdvance);
            painter->setPen(mutedColor_);
            painter->setFont(countFont_);
            painter->drawText(suffixRect, Qt::AlignLeft | Qt::AlignVCenter, damageSuffix());
        }
    }
}

/* Qt 6 declares sizeHint pure virtual — there is no base implementation to
 * delegate to — so the row metric is composed from tokens: height is
 * size.control.rowHeight, width is the glyphs the column needs plus the
 * in-pane padding. Returning the full option.rect.width() here would make
 * the Name column swallow the pane and clip the Count column out of
 * existence — QTreeView gives the last column the leftover width, which is
 * exactly the ui-design §4 layout (name left, muted count right). */
QSize FolderTreeDelegate::sizeHint(const QStyleOptionViewItem&,
                                   const QModelIndex& index) const {
    const QFont& font = index.column() == FolderTreeModel::Count ? countFont_ : nameFont_;
    const QString text = index.data(Qt::DisplayRole).toString();
    int content = QFontMetrics(font).horizontalAdvance(text);
    /* A damaged row needs room for the suffix too, otherwise the marker would
     * be clipped out of the 44 px row (ui-design §40: responsive note). */
    if (index.column() == FolderTreeModel::Name &&
        index.data(FolderTreeModel::DamagedRole).toBool()) {
        content += QFontMetrics(countFont_).horizontalAdvance(damageSuffix());
    }
    return QSize(content + 2 * padding_, rowHeight_);
}

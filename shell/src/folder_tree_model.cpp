#include <algorithm>

#include "folder_tree_model.h"

void FolderTreeModel::setFolders(const pst_folder* folders, uint32_t count) {
    beginResetModel();
    nodes_.clear();
    roots_.clear();
    damagedNames_.clear();

    if (folders && count > 0) {
        nodes_.reserve(count);
        byId_.clear();
        byId_.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            Node node;
            node.name = folders[i].name ? QString::fromUtf8(folders[i].name) : QString();
            node.mailCount = folders[i].mail_count;
            node.provisional = folders[i].provisional != 0;
            node.damaged = folders[i].damaged != 0;
            if (node.damaged) {
                /* UTF-8 copy taken before pst_result_free (§3.2 rule 3). */
                damagedNames_.emplace_back(folders[i].name ? folders[i].name : "");
            }
            nodes_.push_back(node);
            byId_[folders[i].id] = static_cast<int>(i);
        }
        // Payload is parent-first BFS (§4), so every parent is already known.
        for (uint32_t i = 0; i < count; ++i) {
            uint64_t pid = folders[i].parent_id;
            auto it = pid == 0 ? byId_.end() : byId_.find(pid);
            if (it == byId_.end()) {
                roots_.push_back(static_cast<int>(i));  /* child of the root container */
            } else {
                nodes_[i].parentIdx = it->second;
                nodes_[it->second].children.push_back(static_cast<int>(i));
            }
        }
    }

    endResetModel();
}

/* Snapshot patch (D-115): no beginResetModel — the tree stays open and only
 * the affected rows repaint. Count/provisional are the worker's per-chunk
 * truth (AC-02); damage flags come from the same store row. */
void FolderTreeModel::applySnapshot(const pst_folder* folders, uint32_t count) {
    if (!folders || count == 0) {
        return;
    }
    for (uint32_t i = 0; i < count; ++i) {
        auto it = byId_.find(folders[i].id);
        if (it == byId_.end()) {
            continue;  /* snapshot row for a folder the tree never received */
        }
        Node& node = nodes_[it->second];
        const uint32_t mailCount = folders[i].mail_count;
        const bool provisional = folders[i].provisional != 0;
        const bool damaged = folders[i].damaged != 0;
        if (node.mailCount == mailCount && node.provisional == provisional &&
            node.damaged == damaged) {
            continue;
        }
        node.mailCount = mailCount;
        node.provisional = provisional;
        if (damaged && !node.damaged) {
            node.damaged = true;
            damagedNames_.emplace_back(folders[i].name ? folders[i].name : "");
        }
        const QModelIndex row = nodeIndex(it->second);
        emit dataChanged(row, row, {Qt::DisplayRole, DamagedRole});
    }
}

/* The model index of a node slot: its row is its position among its parent's
 * children (or among the roots). Used only by the snapshot patch. */
QModelIndex FolderTreeModel::nodeIndex(int nodeIdx) const {
    const int parentIdx = nodes_[nodeIdx].parentIdx;
    int row = 0;
    if (parentIdx < 0) {
        row = static_cast<int>(std::find(roots_.begin(), roots_.end(), nodeIdx) - roots_.begin());
    } else {
        const auto& siblings = nodes_[parentIdx].children;
        row = static_cast<int>(std::find(siblings.begin(), siblings.end(), nodeIdx) - siblings.begin());
    }
    return createIndex(row, Column::Name, nodeIdx);
}

int FolderTreeModel::rowCount(const QModelIndex& parent) const {
    if (!parent.isValid()) {
        return static_cast<int>(roots_.size());
    }
    const int node = static_cast<int>(parent.internalId());
    return static_cast<int>(nodes_[node].children.size());
}

int FolderTreeModel::columnCount(const QModelIndex&) const {
    return 2;
}

QModelIndex FolderTreeModel::index(int row, int column, const QModelIndex& parent) const {
    if (!hasIndex(row, column, parent) || row < 0) {
        return QModelIndex();
    }
    int childIdx;
    if (!parent.isValid()) {
        childIdx = roots_[row];
    } else {
        const int node = static_cast<int>(parent.internalId());
        childIdx = nodes_[node].children[row];
    }
    return createIndex(row, column, childIdx);
}

QModelIndex FolderTreeModel::parent(const QModelIndex& child) const {
    if (!child.isValid()) {
        return QModelIndex();
    }
    const int childIdx = static_cast<int>(child.internalId());
    const int parentIdx = nodes_[childIdx].parentIdx;
    if (parentIdx < 0) {
        return QModelIndex();  /* top level: parent is the root container, not a row */
    }
    const auto& siblings = nodes_[parentIdx].children;
    const int row = static_cast<int>(std::find(siblings.begin(), siblings.end(), childIdx) - siblings.begin());
    return createIndex(row, Column::Name, parentIdx);
}

QVariant FolderTreeModel::data(const QModelIndex& idx, int role) const {
    if (!idx.isValid()) {
        return QVariant();
    }
    const Node& node = nodes_[static_cast<int>(idx.internalId())];
    if (role == DamagedRole) {
        return node.damaged;  /* view-side marker; never a raw ABI value (NFR-USE-002) */
    }
    if (role != Qt::DisplayRole) {
        return QVariant();
    }
    if (idx.column() == Column::Name) {
        return node.name;
    }
    if (idx.column() == Column::Count) {
        // Provisional counts carry the "≈" prefix (ui-design §3); the muted
        // styling is T7's token-driven rendering.
        return node.provisional ? QString::fromUtf8("≈ %1").arg(node.mailCount)
                                : QString::number(node.mailCount);
    }
    return QVariant();
}

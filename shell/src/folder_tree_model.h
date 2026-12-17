/* folder_tree_model.h — the tree model fed by the pst_open payload
 * (technical-design §5.3: FolderTreeModel; ui-design §3: name + count
 * columns, provisional counts rendered "≈ N").
 *
 * The payload is flat and parent-first (BFS order, §4): `parent_id == 0`
 * marks children of the root container, which is itself not in the array.
 * Names are copied into QStrings immediately, before pst_result_free
 * releases the result-owned C strings (§3.2 rule 3).
 */
#ifndef PST_SHELL_FOLDER_TREE_MODEL_H
#define PST_SHELL_FOLDER_TREE_MODEL_H

#include <QAbstractItemModel>
#include <QString>
#include <string>
#include <unordered_map>
#include <vector>

#include "pst_abi.h"

/* Damage is carried on the payload (pst_abi.h, FEAT-002/D-105): a folder whose
 * child reference provably failed to resolve is flagged, and the tree view
 * reads it through DamagedRole (ui-design §3, U-009). The names are kept as
 * UTF-8 std::string so the message builder stays Qt-free. */
class FolderTreeModel : public QAbstractItemModel {
public:
    enum Column { Name = 0, Count = 1 };
    enum Role { DamagedRole = Qt::UserRole + 1 };

    void setFolders(const pst_folder* folders, uint32_t count);

    /* FEAT-003/D-115: a snapshot patch never rebuilds the tree — it updates the
     * count/provisional/damage flags of nodes that already exist and emits
     * dataChanged per row, so an open tree keeps its scroll position while the
     * index fills in. Rows whose id is not in the model are ignored. */
    void applySnapshot(const pst_folder* folders, uint32_t count);

    int totalFolderCount() const { return static_cast<int>(nodes_.size()); }
    int damagedFolderCount() const { return static_cast<int>(damagedNames_.size()); }
    const std::vector<std::string>& damagedNames() const { return damagedNames_; }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QModelIndex index(int row, int column, const QModelIndex& parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    QVariant data(const QModelIndex& idx, int role = Qt::DisplayRole) const override;

private:
    struct Node {
        QString name;
        uint32_t mailCount = 0;
        bool provisional = false;
        bool damaged = false;
        int parentIdx = -1;
        std::vector<int> children;
    };

    std::vector<Node> nodes_;
    std::vector<int> roots_;
    std::vector<std::string> damagedNames_;
    std::unordered_map<uint64_t, int> byId_;  /* folder id -> node slot, for snapshot patches */

    QModelIndex nodeIndex(int nodeIdx) const;
};

#endif /* PST_SHELL_FOLDER_TREE_MODEL_H */

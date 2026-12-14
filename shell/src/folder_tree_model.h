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
#include <unordered_map>
#include <vector>

#include "pst_abi.h"

class FolderTreeModel : public QAbstractItemModel {
public:
    enum Column { Name = 0, Count = 1 };

    void setFolders(const pst_folder* folders, uint32_t count);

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
        int parentIdx = -1;
        std::vector<int> children;
    };

    std::vector<Node> nodes_;
    std::vector<int> roots_;
};

#endif /* PST_SHELL_FOLDER_TREE_MODEL_H */

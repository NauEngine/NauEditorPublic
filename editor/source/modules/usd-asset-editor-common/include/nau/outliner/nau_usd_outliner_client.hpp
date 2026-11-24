// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.
//
// Outliner client USD implementation

#pragma once

#include "nau/nau_usd_asset_editor_common_config.hpp"
#include "nau/outliner/nau_outliner_client_interface.hpp"
#include "nau/selection/nau_document_selection_container.hpp"
#include "nau/document/nau_document_interface.hpp"
#include "nau/nau_usd_scene_config.hpp"

#include <pxr/usd/usd/prim.h>

#include <QObject>
#include <optional>
#include <unordered_map>
#include <vector>


// ** NauUsdOutlinerClient

class NAU_USD_ASSET_EDITOR_COMMON_API NauUsdOutlinerClient : public NauOutlinerClientInterface
{
    Q_OBJECT
public:
    NauUsdOutlinerClient(NauWorldOutlinerWidget* outlinerWidget, NauWorldOutlineTableWidget& outlinerTab, const NauDocumentSelectionContainerPtr& selectionContainer);
    ~NauUsdOutlinerClient() override;

    NauWorldOutlinerWidget* outlinerWidget();

    void rebuildCreationList() override;

    // TODO: Needed here?
    void deleteItems() override;
    void copyItems() override;
    void pasteItems() override;
    void duplicateItems() override;
    void renameItems(QTreeWidgetItem* item, const QString& newName) override;
    void createItem(const std::string& typeName) override;
    void focusOnItem(QTreeWidgetItem* item) override;
    void moveItems(const QModelIndex& destination, const std::vector<QString>& guids) override;

    // Document binding
    void setDocument(NauDocumentPtr document);
    NauDocumentPtr document() const;

    // Direct node manipulation
    void addNodeItem(NauDocumentNodeId id, NauDocumentNodeId parentId);
    void updateNodeItem(NauDocumentNodeId id);
    void removeNodeItem(NauDocumentNodeId id);

    // Transitional USD methods (kept while callers migrate)
    void addItemFromPrim(PXR_NS::UsdPrim newPrim);
    void updateItemFromPrim(PXR_NS::UsdPrim changedPrim);
    void removeItemsFromPrimPath(const PXR_NS::SdfPath& removedPath);
    void updateItemsFromScene(PXR_NS::UsdStageRefPtr scene);

    void clearItems();

    // Lookups
    NauDocumentNodeId nodeIdFromModelIndex(const QModelIndex& index) const;
    NauDocumentNodeId nodeIdFromItem(QTreeWidgetItem* item) const;
    QTreeWidgetItem* itemFromId(NauDocumentNodeId id) const;

    std::string pathFromModelIndex(const QModelIndex& index) const;
    QTreeWidgetItem* itemFromPath(const std::string& path);

signals:
    void eventPrimDeleteRequested();
    void eventPrimRenameRequested(const std::string& path, const std::string& newName);
    void eventPrimCreateRequested(const std::string& typeName);

    void eventBillboardCreateRequested(const std::string& typeName, const std::string& path);

    void eventPrimsPasteRequested(const std::vector<PXR_NS::UsdPrim>& primsToPaste);
    void eventPrimsDuplicateRequested();
    void eventPrimReparentRequested(const std::string& srcPath, const std::string& dstPath);

    void eventFocusOnPrim(const std::string& path);

private:
    void updateItemInternal(QTreeWidgetItem* item, const NauDocumentNodeInfo& info);
    void handleDocumentChanges(const NauDocumentChanges& changes);

private:
    NauDocumentPtr m_document;
    std::optional<NauCallbackId> m_subscriptionId;
    NauDocumentSelectionContainerPtr m_selectionContainer;
    std::vector<NauDocumentNodeId> m_bufferItems;

    std::unordered_map<NauDocumentNodeId, QTreeWidgetItem*> m_itemsByNodeId;
    std::unordered_map<QTreeWidgetItem*, NauDocumentNodeId> m_nodeIdsByItem;

    NauWorldOutlinerWidget* m_outlinerWidget;
    NauWorldOutlineTableWidget& m_outlinerTab;
};

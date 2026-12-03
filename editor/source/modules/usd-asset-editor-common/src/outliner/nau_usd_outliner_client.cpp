// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau/outliner/nau_usd_outliner_client.hpp"
#include "nau/outliner/nau_world_outline_panel.hpp"
#include "nau_log.hpp"
#include "nau_assert.hpp"
#include "themes/nau_theme.hpp"

#include "nau/document/nau_document_interface.hpp"
#include "nau/document-usd/nau_usd_document.hpp"
#include "nau/document-usd/nau_usd_document_factory.hpp"
#include "nau/utils/nau_usd_editor_utils.hpp"

#include <functional>


// ** NauUsdOutlinerClient

NauUsdOutlinerClient::NauUsdOutlinerClient(NauWorldOutlinerWidget* outlinerWidget, NauWorldOutlineTableWidget& outlinerTab, const NauDocumentSelectionContainerPtr& selectionContainer)
    : m_outlinerWidget(outlinerWidget)
    , m_selectionContainer(selectionContainer)
    , m_outlinerTab(outlinerTab)
{
}

NauUsdOutlinerClient::~NauUsdOutlinerClient()
{
    if (m_document && m_subscriptionId.has_value()) {
        m_document->unsubscribe(*m_subscriptionId);
        m_subscriptionId.reset();
    }
}

NauWorldOutlinerWidget* NauUsdOutlinerClient::outlinerWidget()
{
    return m_outlinerWidget;
}

void NauUsdOutlinerClient::setDocument(NauDocumentPtr document)
{
    if (m_document == document) {
        return;
    }

    if (m_document && m_subscriptionId.has_value()) {
        m_document->unsubscribe(*m_subscriptionId);
        m_subscriptionId.reset();
    }

    m_document = document;
    clearItems();

    if (!m_document) {
        return;
    }

    m_subscriptionId = m_document->subscribe([this](const NauDocumentChanges& changes) {
        handleDocumentChanges(changes);
    });

    std::function<void(NauDocumentNodeId)> addChildrenRecursive = [&](NauDocumentNodeId parentId) {
        for (const auto& childId : m_document->children(parentId)) {
            addNodeItem(childId, parentId);
            addChildrenRecursive(childId);
        }
    };

    addChildrenRecursive(m_document->rootNode());
}

NauDocumentPtr NauUsdOutlinerClient::document() const
{
    return m_document;
}

void NauUsdOutlinerClient::deleteItems()
{
    emit eventPrimDeleteRequested();
}

void NauUsdOutlinerClient::renameItems(QTreeWidgetItem* item, const QString& newName)
{
    if (!item) {
        return;
    }
    const std::string primPath = item->text(+NauWorldOutlineTableWidget::Columns::Guid).toUtf8().constData();
    emit eventPrimRenameRequested(primPath, newName.toUtf8().constData());
}

void NauUsdOutlinerClient::copyItems()
{
    m_bufferItems.clear();
    if (m_selectionContainer) {
        m_bufferItems = m_selectionContainer->selection();
    }
}

void NauUsdOutlinerClient::pasteItems()
{
    std::vector<pxr::UsdPrim> primsToPaste;
    if (auto usdDoc = std::dynamic_pointer_cast<NauUsdDocument>(m_document)) {
        if (auto stage = usdDoc->stage()) {
            for (const auto& id : m_bufferItems) {
                if (m_document->contains(id)) {
                    auto path = usdDoc->pathFromNode(id);
                    if (auto prim = stage->GetPrimAtPath(path)) {
                        primsToPaste.push_back(prim);
                    }
                }
            }
        }
    }

    emit eventPrimsPasteRequested(primsToPaste);
}

void NauUsdOutlinerClient::duplicateItems()
{
    emit eventPrimsDuplicateRequested();
}

void NauUsdOutlinerClient::createItem(const std::string& typeName)
{
    emit eventPrimCreateRequested(typeName);
}

void NauUsdOutlinerClient::focusOnItem(QTreeWidgetItem* item)
{
    if (!item) {
        return;
    }
    const std::string primPath = item->text(+NauWorldOutlineTableWidget::Columns::Guid).toUtf8().constData();
    emit eventFocusOnPrim(primPath);
}

void NauUsdOutlinerClient::moveItems(const QModelIndex& destination, const std::vector<QString>& guids)
{
    QTreeWidgetItem* destItem = m_outlinerTab.itemFromIndex(destination);
    const std::string destPath = destItem
        ? destItem->text(+NauWorldOutlineTableWidget::Columns::Guid).toStdString()
        : "/";

    for (const auto& guid : guids) {
        std::string movingPath = guid.toStdString();
        if (auto parsed = nau::Uid::parseString(movingPath)) {
            if (m_document && m_document->contains(*parsed)) {
                movingPath = m_document->debugPath(*parsed);
            }
        }
        emit eventPrimReparentRequested(movingPath, destPath);
    }
}

void NauUsdOutlinerClient::addNodeItem(NauDocumentNodeId id, NauDocumentNodeId parentId)
{
    if (!m_document || m_itemsByNodeId.count(id)) {
        return;
    }

    auto infoOpt = m_document->nodeInfo(id);
    if (!infoOpt || infoOpt->kind != NauDocumentNodeKind::Object) {
        return;
    }

    const auto& info = *infoOpt;

    QSignalBlocker blocker(m_outlinerTab);

    auto item = new QTreeWidgetItem;
    updateItemInternal(item, info);

    m_itemsByNodeId[id] = item;
    m_nodeIdsByItem[item] = id;

    if (parentId && parentId != m_document->rootNode()) {
        if (QTreeWidgetItem* parentTreeItem = itemFromId(parentId)) {
            parentTreeItem->addChild(item);
            m_outlinerTab.expandItem(parentTreeItem);
        } else {
            m_outlinerTab.addTopLevelItem(item);
        }
    } else {
        m_outlinerTab.addTopLevelItem(item);
    }

    if (info.typeName == "nau::scene::EnvironmentComponent") {
        m_outlinerWidget->updateCreationList(info.typeName, true);
    }

    emit eventBillboardCreateRequested(info.typeName, m_document->debugPath(id));
}

void NauUsdOutlinerClient::updateNodeItem(NauDocumentNodeId id)
{
    if (!m_document) {
        return;
    }

    auto it = m_itemsByNodeId.find(id);
    if (it != m_itemsByNodeId.end() && it->second != nullptr) {
        if (auto infoOpt = m_document->nodeInfo(id)) {
            QSignalBlocker blocker(m_outlinerTab);
            updateItemInternal(it->second, *infoOpt);
        }
    }
}

void NauUsdOutlinerClient::removeNodeItem(NauDocumentNodeId id)
{
    auto it = m_itemsByNodeId.find(id);
    if (it == m_itemsByNodeId.end() || it->second == nullptr) {
        return;
    }

    QTreeWidgetItem* treeItem = it->second;

    std::function<void(QTreeWidgetItem*)> eraseSubtree = [&](QTreeWidgetItem* parent) {
        for (int i = 0; i < parent->childCount(); ++i) {
            QTreeWidgetItem* child = parent->child(i);
            eraseSubtree(child);
            auto childIt = m_nodeIdsByItem.find(child);
            if (childIt != m_nodeIdsByItem.end()) {
                m_itemsByNodeId.erase(childIt->second);
                m_nodeIdsByItem.erase(childIt);
            }
        }
    };
    eraseSubtree(treeItem);

    m_itemsByNodeId.erase(it);
    m_nodeIdsByItem.erase(treeItem);

    QSignalBlocker blocker(m_outlinerTab);
    const QModelIndex modelIndex = m_outlinerTab.indexFromItem(treeItem);

    QModelIndex parentModelIndex;
    if (QTreeWidgetItem* treeItemParent = treeItem->parent()) {
        parentModelIndex = m_outlinerTab.indexFromItem(treeItemParent);
    }

    m_outlinerTab.model()->removeRow(modelIndex.row(), parentModelIndex);
}

void NauUsdOutlinerClient::addItemFromPrim(PXR_NS::UsdPrim newPrim)
{
    if (auto usdDoc = std::dynamic_pointer_cast<NauUsdDocument>(m_document)) {
        auto id = usdDoc->nodeFromPath(newPrim.GetPath());
        auto parentId = usdDoc->nodeFromPath(newPrim.GetParent().GetPath());
        addNodeItem(id, parentId);
    }
}

void NauUsdOutlinerClient::updateItemFromPrim(PXR_NS::UsdPrim changedPrim)
{
    if (auto usdDoc = std::dynamic_pointer_cast<NauUsdDocument>(m_document)) {
        auto id = usdDoc->nodeFromPath(changedPrim.GetPath());
        updateNodeItem(id);
    }
}

void NauUsdOutlinerClient::removeItemsFromPrimPath(const PXR_NS::SdfPath& removedPath)
{
    if (auto usdDoc = std::dynamic_pointer_cast<NauUsdDocument>(m_document)) {
        auto id = usdDoc->nodeFromPath(removedPath);
        removeNodeItem(id);
    }
}

void NauUsdOutlinerClient::updateItemsFromScene(PXR_NS::UsdStageRefPtr scene)
{
    if (scene) {
        setDocument(NauUsdDocument::fromStage(scene));
    } else {
        setDocument(nullptr);
    }
}

void NauUsdOutlinerClient::clearItems()
{
    m_outlinerTab.clear();
    m_itemsByNodeId.clear();
    m_nodeIdsByItem.clear();
}

NauDocumentNodeId NauUsdOutlinerClient::nodeIdFromModelIndex(const QModelIndex& index) const
{
    if (QTreeWidgetItem* item = m_outlinerTab.itemFromIndex(index)) {
        return nodeIdFromItem(item);
    }
    const QString uidStr = index.data(Qt::UserRole).toString();
    if (!uidStr.isEmpty()) {
        if (auto parsed = nau::Uid::parseString(uidStr.toStdString())) {
            return *parsed;
        }
    }
    return NauDocumentNodeId{};
}

NauDocumentNodeId NauUsdOutlinerClient::nodeIdFromItem(QTreeWidgetItem* item) const
{
    if (!item) {
        return NauDocumentNodeId{};
    }
    auto it = m_nodeIdsByItem.find(item);
    if (it != m_nodeIdsByItem.end()) {
        return it->second;
    }
    const QString uidStr = item->data(+NauWorldOutlineTableWidget::Columns::Guid, Qt::UserRole).toString();
    if (!uidStr.isEmpty()) {
        if (auto parsed = nau::Uid::parseString(uidStr.toStdString())) {
            return *parsed;
        }
    }
    return NauDocumentNodeId{};
}

QTreeWidgetItem* NauUsdOutlinerClient::itemFromId(NauDocumentNodeId id) const
{
    auto it = m_itemsByNodeId.find(id);
    return (it != m_itemsByNodeId.end()) ? it->second : nullptr;
}

std::string NauUsdOutlinerClient::pathFromModelIndex(const QModelIndex& index) const
{
    return index.data(+Qt::DisplayRole).toString().toUtf8().constData();
}

QTreeWidgetItem* NauUsdOutlinerClient::itemFromPath(const std::string& path)
{
    auto itemsList = m_outlinerTab.findItems(path.c_str(), Qt::MatchRecursive, +NauWorldOutlineTableWidget::Columns::Guid);

    if (itemsList.count() > 1) {
        NED_ERROR("Found more than one object with path {}.", path);
        return nullptr;
    }

    return !itemsList.isEmpty() ? itemsList.at(0) : nullptr;
}

void NauUsdOutlinerClient::updateItemInternal(QTreeWidgetItem* item, const NauDocumentNodeInfo& info)
{
    const std::string displayName = Nau::DocumentDisplayName(info);
    const std::string& typeName = info.displayTypeName;
    const std::string fullPath = m_document ? m_document->debugPath(info.id) : "";

    item->setIcon(+NauWorldOutlineTableWidget::Columns::Disabled, *m_outlinerTab.availabilityIcon());
    item->setIcon(+NauWorldOutlineTableWidget::Columns::Name, Nau::Theme::current().iconResourcePlaceholder());
    item->setText(+NauWorldOutlineTableWidget::Columns::Name, QString::fromUtf8(displayName.c_str()));
    item->setText(+NauWorldOutlineTableWidget::Columns::Type, QString::fromUtf8(typeName.c_str()));
    item->setText(+NauWorldOutlineTableWidget::Columns::Guid, QString::fromUtf8(fullPath.c_str()));
    item->setData(+NauWorldOutlineTableWidget::Columns::Guid, Qt::UserRole, QString::fromStdString(nau::toString(info.id)));

    item->setFont(+NauWorldOutlineTableWidget::Columns::Name, Nau::Theme::current().fontWorldOutlineSemibold());
    item->setFont(+NauWorldOutlineTableWidget::Columns::Type, Nau::Theme::current().fontWorldOutlineRegular());
    item->setFont(+NauWorldOutlineTableWidget::Columns::Guid, Nau::Theme::current().fontWorldOutlineRegular());

    auto itemFlags = item->flags();
    itemFlags.setFlag(Qt::ItemIsEditable, true);
    itemFlags.setFlag(Qt::ItemIsDragEnabled, true);
    itemFlags.setFlag(Qt::ItemIsSelectable, true);

    item->setFlags(itemFlags);
}

void NauUsdOutlinerClient::handleDocumentChanges(const NauDocumentChanges& changes)
{
    // 1. Removed nodes: children first
    bool hadRemovals = false;
    for (const auto& removed : changes.removedNodes) {
        if (m_itemsByNodeId.count(removed.node)) {
            removeNodeItem(removed.node);
            hadRemovals = true;
        }
    }
    if (hadRemovals && m_selectionContainer) {
        m_selectionContainer->clear();
    }

    // 2. Added nodes: parents first
    for (const auto& added : changes.addedNodes) {
        if (!m_itemsByNodeId.count(added.node)) {
            addNodeItem(added.node, added.parent);
        }
    }

    // 3. Moved nodes: reparent in tree widget
    for (const auto& moved : changes.movedNodes) {
        auto it = m_itemsByNodeId.find(moved.node);
        if (it != m_itemsByNodeId.end() && it->second != nullptr) {
            QTreeWidgetItem* item = it->second;

            if (QTreeWidgetItem* oldParentItem = item->parent()) {
                oldParentItem->removeChild(item);
            } else {
                int index = m_outlinerTab.indexOfTopLevelItem(item);
                if (index >= 0) {
                    m_outlinerTab.takeTopLevelItem(index);
                }
            }

            if (moved.newParent && moved.newParent != m_document->rootNode()) {
                if (QTreeWidgetItem* newParentItem = itemFromId(moved.newParent)) {
                    newParentItem->addChild(item);
                    m_outlinerTab.expandItem(newParentItem);
                } else {
                    m_outlinerTab.addTopLevelItem(item);
                }
            } else {
                m_outlinerTab.addTopLevelItem(item);
            }

            if (auto infoOpt = m_document->nodeInfo(moved.node)) {
                updateItemInternal(item, *infoOpt);
                emit eventBillboardCreateRequested(infoOpt->typeName, m_document->debugPath(moved.node));
            }
        }
        if (m_selectionContainer) {
            m_selectionContainer->clear();
        }
    }

    // 4. Changed nodes: update display
    for (const auto& changedId : changes.changedNodes) {
        updateNodeItem(changedId);
    }
}

void NauUsdOutlinerClient::rebuildCreationList()
{
    std::vector<std::pair<std::string, std::string>> creationList;
    const auto allTypes = Nau::DocumentTypeRegistry().types();

    // Basic objects
    auto basicFilter = [](const std::string& type) {
        return type == "Xform" || type == "NauAssetMesh" || type == "NauAssetVFX";
    };
    for (const auto& typeInfo : allTypes) {
        if (basicFilter(typeInfo.typeName)) {
            creationList.emplace_back(typeInfo.typeName, typeInfo.displayName);
        }
    }

    // Audio
    creationList.emplace_back("", "");
    auto audioFilter = [](const std::string& type) {
        return type == "AudioEmitter";
    };
    for (const auto& typeInfo : allTypes) {
        if (audioFilter(typeInfo.typeName)) {
            creationList.emplace_back(typeInfo.typeName, typeInfo.displayName);
        }
    }

    // Lightning
    creationList.emplace_back("", "");
    auto lightningFilter = [](const std::string& type) {
        return (type.find("nau::scene::") != std::string::npos &&
               type.find("Light") != std::string::npos) ||
               type.find("light") != std::string::npos ||
               type.find("Environment") != std::string::npos;
    };
    for (const auto& typeInfo : allTypes) {
        if (lightningFilter(typeInfo.typeName)) {
            creationList.emplace_back(typeInfo.typeName, typeInfo.displayName);
        }
    }

    // Camera
    creationList.emplace_back("", "");
    auto cameraFilter = [](const std::string& type) {
        return type.find("Camera") != std::string::npos;
    };
    for (const auto& typeInfo : allTypes) {
        if (cameraFilter(typeInfo.typeName)) {
            creationList.emplace_back(typeInfo.typeName, typeInfo.displayName);
        }
    }

    if (m_outlinerWidget) {
        m_outlinerWidget->getHeaderWidget().creationList()->initTypesList(creationList);
    }
}

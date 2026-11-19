// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau/selection/nau_document_selection_container.hpp"


// ** NauDocumentSelectionContainer

const NauDocumentPtr& NauDocumentSelectionContainer::document() const
{
    return m_document;
}

void NauDocumentSelectionContainer::setDocument(NauDocumentPtr document)
{
    m_document = std::move(document);
    m_selectedNodes.clear();
}

const NauDocumentSelection& NauDocumentSelectionContainer::selection() const
{
    return m_selectedNodes;
}

NauDocumentNodeId NauDocumentSelectionContainer::lastSelected() const
{
    if (m_selectedNodes.empty()) {
        return {};
    }

    return m_selectedNodes.back();
}

void NauDocumentSelectionContainer::clear(bool notify)
{
    m_selectedNodes.clear();

    if (notify) {
        selectionChangedDelegate.broadcast(m_selectedNodes);
    }
}

void NauDocumentSelectionContainer::updateFromIds(const NauDocumentSelection& ids)
{
    m_selectedNodes = ids;

    selectionChangedDelegate.broadcast(m_selectedNodes);
}

void NauDocumentSelectionContainer::add(NauDocumentNodeId id)
{
    m_selectedNodes.push_back(id);

    selectionChangedDelegate.broadcast(m_selectedNodes);
}

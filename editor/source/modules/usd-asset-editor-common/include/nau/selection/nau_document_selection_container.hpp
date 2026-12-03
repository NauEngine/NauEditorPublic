// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.
//
// Selection of document nodes

#pragma once

#include "nau/nau_usd_asset_editor_common_config.hpp"
#include "nau/document/nau_document_interface.hpp"

#include "nau/nau_delegate.hpp"

#include <memory>
#include <vector>


// ** NauDocumentSelectionContainer

using NauDocumentSelection = std::vector<NauDocumentNodeId>;

class NAU_USD_ASSET_EDITOR_COMMON_API NauDocumentSelectionContainer
{
public:
    NauDocumentSelectionContainer() = default;
    ~NauDocumentSelectionContainer() = default;

    // The document the selected nodes belong to. Setting a document clears the selection without notifying.
    const NauDocumentPtr& document() const;
    void setDocument(NauDocumentPtr document);

    // Ids of removed nodes stay selected until the selection changes
    const NauDocumentSelection& selection() const;
    // Null if nothing is selected
    NauDocumentNodeId lastSelected() const;

    void clear(bool notify = true);
    void updateFromIds(const NauDocumentSelection& ids);
    void add(NauDocumentNodeId id);

public:
    NauDelegate<const NauDocumentSelection&> selectionChangedDelegate;

private:
    NauDocumentPtr m_document;
    NauDocumentSelection m_selectedNodes;
};

using NauDocumentSelectionContainerPtr = std::shared_ptr<NauDocumentSelectionContainer>;

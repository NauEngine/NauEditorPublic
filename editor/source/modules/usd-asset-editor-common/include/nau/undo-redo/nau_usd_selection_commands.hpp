// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.
//
// Provides undo/redo commands for selection.

#pragma once

#include "nau/nau_usd_asset_editor_common_config.hpp"
#include "nau_document_commands.hpp"
#include "nau/selection/nau_document_selection_container.hpp"


// ** NauCommandSelectionChanged

class NAU_USD_ASSET_EDITOR_COMMON_API NauCommandSelectionChanged : public NauAbstractDocumentCommand
{
public:
    NauCommandSelectionChanged(
        NauDocumentPtr document,
        const NauDocumentSelectionContainerPtr selectionContainer,
        const NauDocumentSelection& oldSelection,
        const NauDocumentSelection& newSelection
    );

    void execute() override;
    void undo() override;
    NauCommandDescriptor description() const override;

private:
    // TODO: Usd weak ptr
    NauDocumentSelectionContainerPtr m_selectionContainer;

    const NauDocumentSelection m_oldSelection;
    const NauDocumentSelection m_newSelection;
};

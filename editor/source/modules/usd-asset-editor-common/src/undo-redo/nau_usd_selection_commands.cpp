// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau/undo-redo/nau_usd_selection_commands.hpp"
#include "nau_log.hpp"


// ** NauCommandSelectionChanged

NauCommandSelectionChanged::NauCommandSelectionChanged(
    NauDocumentPtr document,
    const NauDocumentSelectionContainerPtr selectionContainer,
    const NauDocumentSelection& oldSelection,
    const NauDocumentSelection& newSelection
    )
    : NauAbstractDocumentCommand(std::move(document))
    , m_selectionContainer(selectionContainer)
    , m_oldSelection(oldSelection)
    , m_newSelection(newSelection)
{
}

void NauCommandSelectionChanged::execute()
{
    m_selectionContainer->updateFromIds(m_newSelection);
    NED_DEBUG("Execute prim selection command");
}

void NauCommandSelectionChanged::undo()
{
    m_selectionContainer->updateFromIds(m_oldSelection);
    NED_DEBUG("Undo prim selection command");
}

NauCommandDescriptor NauCommandSelectionChanged::description() const
{
    return {
        .id = id,
        .name = "Selection changing",
        .objectId = "EditorSelection"
    };
}

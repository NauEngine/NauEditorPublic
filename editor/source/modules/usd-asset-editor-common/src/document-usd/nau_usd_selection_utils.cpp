// Copyright 2026 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau/document-usd/nau_usd_selection_utils.hpp"
#include "nau/document-usd/nau_usd_document.hpp"


namespace
{
    const NauUsdDocument* usdDocument(const NauDocumentSelectionContainer& selection)
    {
        return dynamic_cast<const NauUsdDocument*>(selection.document().get());
    }

    PXR_NS::UsdPrim primFromNode(const NauUsdDocument& document, NauDocumentNodeId id)
    {
        const PXR_NS::SdfPath path = document.pathFromNode(id);
        return path.IsEmpty() ? PXR_NS::UsdPrim() : document.stage()->GetPrimAtPath(path);
    }

    NauDocumentNodeId nodeFromPath(const NauDocumentSelectionContainer& selection, const PXR_NS::SdfPath& path)
    {
        const NauUsdDocument* document = usdDocument(selection);
        return document ? document->nodeFromPath(path) : NauDocumentNodeId();
    }
}


// ** NauUsdSelectionUtils

NauUsdPrimsSelection NauUsdSelectionUtils::selectedPrims(const NauDocumentSelectionContainer& selection)
{
    const NauUsdDocument* document = usdDocument(selection);
    if (!document) {
        return {};
    }

    NauUsdPrimsSelection prims;
    prims.reserve(selection.selection().size());
    for (const NauDocumentNodeId id : selection.selection()) {
        prims.push_back(primFromNode(*document, id));
    }

    return prims;
}

PXR_NS::SdfPath NauUsdSelectionUtils::lastSelectedPath(const NauDocumentSelectionContainer& selection)
{
    const NauUsdDocument* document = usdDocument(selection);
    return document ? document->pathFromNode(selection.lastSelected()) : PXR_NS::SdfPath();
}

void NauUsdSelectionUtils::updateFromPaths(NauDocumentSelectionContainer& selection, const std::vector<std::string>& paths)
{
    NauDocumentSelection ids;
    for (const std::string& path : paths) {
        if (const NauDocumentNodeId id = nodeFromPath(selection, PXR_NS::SdfPath(path))) {
            ids.push_back(id);
        }
    }

    selection.updateFromIds(ids);
}

void NauUsdSelectionUtils::addFromPath(NauDocumentSelectionContainer& selection, const PXR_NS::SdfPath& path)
{
    if (const NauDocumentNodeId id = nodeFromPath(selection, path)) {
        selection.add(id);
    }
}

// Copyright 2026 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.
//
// Prims and paths of the node selection, for code that still works on prims (USD migration Stage 1).
// Removed once the outliner, inspector and editors use node ids (T1.6-T1.8).

#pragma once

#include "nau/nau_usd_asset_editor_common_config.hpp"
#include "nau/selection/nau_document_selection_container.hpp"
#include "nau/selection/nau_usd_normalized_container.hpp"

#include "pxr/usd/sdf/path.h"

#include <string>
#include <vector>


// ** NauUsdSelectionUtils

namespace NauUsdSelectionUtils
{
    // The prims of the selected nodes in selection order, invalid for nodes that are gone.
    // Empty if the selection has no USD document.
    NAU_USD_ASSET_EDITOR_COMMON_API NauUsdPrimsSelection selectedPrims(const NauDocumentSelectionContainer& selection);

    // Empty if nothing is selected or the node is gone
    NAU_USD_ASSET_EDITOR_COMMON_API PXR_NS::SdfPath lastSelectedPath(const NauDocumentSelectionContainer& selection);

    // Paths without a prim are skipped
    NAU_USD_ASSET_EDITOR_COMMON_API void updateFromPaths(NauDocumentSelectionContainer& selection, const std::vector<std::string>& paths);
    NAU_USD_ASSET_EDITOR_COMMON_API void addFromPath(NauDocumentSelectionContainer& selection, const PXR_NS::SdfPath& path);
}

// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau/selection/nau_usd_normalized_container.hpp"
#include "nau/utils/nau_usd_editor_utils.hpp"


// ** NauUsdNormalizedContainer

NauUsdNormalizedContainer::NauUsdNormalizedContainer(const NauUsdPrimsSelection& data)
{
    m_normalizedData = NauUsdEditorUtils::normalizedPrimsList(data);

    // TODO: Try to get prims with child count in normalizedPrimsList function
    pxr::SdfPathSet primPaths;
    NauUsdEditorUtils::collectPrimsWithChildrensPaths(m_normalizedData, primPaths);

    m_allPrimsCount = primPaths.size();
}

const NauUsdPrimsSelection& NauUsdNormalizedContainer::data() const
{
    return m_normalizedData;
}

size_t NauUsdNormalizedContainer::count() const
{
    return m_allPrimsCount;
}

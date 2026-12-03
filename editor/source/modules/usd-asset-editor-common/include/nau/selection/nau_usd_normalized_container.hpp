// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.
//
// Normalized list of usd prims

#pragma once

#include "nau/nau_usd_asset_editor_common_config.hpp"

#include <pxr/usd/usd/prim.h>


// ** NauUsdNormalizedContainer

using NauUsdPrimsSelection = std::vector<pxr::UsdPrim>;

class NAU_USD_ASSET_EDITOR_COMMON_API NauUsdNormalizedContainer
{
public:
    NauUsdNormalizedContainer(const NauUsdPrimsSelection& selection);
    ~NauUsdNormalizedContainer() = default;

    const NauUsdPrimsSelection& data() const;
    size_t count() const;

private:
    NauUsdPrimsSelection m_normalizedData;
    size_t m_allPrimsCount;
};

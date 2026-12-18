// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.
//
// Widgets for VFX components

#pragma once

#include "nau\inspector\nau_usd_inspector_widgets.hpp"


// ** NauInspectorVFXAssetSelector
//
// Drop-down list of all VFX assets in the project for the vfxAssetPath component field.

class NAU_USD_ASSET_EDITOR_COMMON_API NauInspectorVFXAssetSelector : public NauUsdSingleRowPropertyBase
{
    Q_OBJECT

public:
    explicit NauInspectorVFXAssetSelector(NauWidget* parent = nullptr);

    static NauUsdPropertyAbstract* Create(const std::string& propertyTitle, const std::string& metaInfo);

    PXR_NS::VtValue getValue() override;

protected:
    virtual void setValueInternal(const PXR_NS::VtValue& value);

private:
    NauInspectorUSDResourceComboBox* m_comboBox = nullptr;
};

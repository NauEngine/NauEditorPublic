// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau/inspector/nau_vfx_inspector_widgets.hpp"
#include "nau/inspector/nau_usd_property_factory.hpp"

#include "nau/assets/asset_db.h"
#include "nau/app/nau_editor_services.hpp"


namespace
{
    // The key matches the vfxAssetPath component field attribute name
    bool vfxAssetRegResult = NauUsdPropertyFactory::addPropertyWidgetCreator("vfxAssetPath",
        NauInspectorVFXAssetSelector::Create);
}


// ** NauInspectorVFXAssetSelector

NauInspectorVFXAssetSelector::NauInspectorVFXAssetSelector(NauWidget* parent)
    : NauUsdSingleRowPropertyBase({}, parent)
    , m_comboBox(new NauInspectorUSDResourceComboBox(NauInspectorUSDResourceComboBox::ShowFileNameMode, this))
{
    setLabel(tr("VFX Asset"));

    m_comboBox->setFixedHeight(32);
    m_comboBox->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_comboBox->setAssetType(NauEditorFileType::VFX);

    // Controllers typically occupy 2/3 of the width of the inspector
    m_contentLayout->addWidget(m_comboBox, 0, 2, 0, 4);

    connect(m_comboBox, QOverload<const QString&>::of(&NauInspectorUSDResourceComboBox::eventSelectionChanged), this, &NauUsdSingleRowPropertyBase::eventValueChanged);
}

NauUsdPropertyAbstract* NauInspectorVFXAssetSelector::Create(const std::string&, const std::string&)
{
    return new NauInspectorVFXAssetSelector();
}

PXR_NS::VtValue NauInspectorVFXAssetSelector::getValue()
{
    // The component expects a db-relative path (e.g. "0/<uid>.nvfx")
    const auto& assetDb = nau::getServiceProvider().get<nau::IAssetDB>();
    const auto meta = assetDb.findAssetMetaInfoByUid(m_comboBox->getCurrentUid());

    return PXR_NS::VtValue(std::string(meta.dbPath.c_str()));
}

void NauInspectorVFXAssetSelector::setValueInternal(const PXR_NS::VtValue& value)
{
    if (!value.IsHolding<std::string>()) {
        return;
    }

    const std::string dbPath = value.Get<std::string>();

    const auto& assetDb = nau::getServiceProvider().get<nau::IAssetDB>();

    // Kind string must match the one written by the VFX asset compiler
    const auto assets = assetDb.findAssetMetaInfoByKind("VFX");
    for (const auto& asset : assets) {
        if (asset.dbPath == dbPath.c_str()) {
            m_comboBox->setText(QString(asset.sourcePath.c_str()));
            m_comboBox->setCurrentData(asset.uid, "/Asset");
            return;
        }
    }

    // Unrecognized value (e.g. path entered manually before the picker): show it as is
    m_comboBox->setText(QString::fromStdString(dbPath));
}

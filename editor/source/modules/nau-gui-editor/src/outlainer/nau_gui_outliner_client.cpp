// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau_gui_outliner_client.hpp"
#include "nau/document-usd/nau_usd_document_factory.hpp"


// ** NauGuiOutlinerClient

NauGuiOutlinerClient::NauGuiOutlinerClient(NauWorldOutlinerWidget* outlinerWidget, NauWorldOutlineTableWidget& outlinerTab, const NauDocumentSelectionContainerPtr& selectionContainer)
    : NauUsdOutlinerClient(outlinerWidget, outlinerTab, selectionContainer)
{
}

void NauGuiOutlinerClient::rebuildCreationList()
{
    std::vector<std::pair<std::string, std::string>> creationList;
    const auto types = Nau::DocumentTypeRegistry().types();
    for (const auto& typeInfo : types) {
        if (typeInfo.typeName.find("NauGui") != std::string::npos) {
            creationList.emplace_back(typeInfo.typeName, typeInfo.displayName);
        }
    }

    if (outlinerWidget()) {
        outlinerWidget()->getHeaderWidget().creationList()->initTypesList(creationList);
    }
}

// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau/inspector/nau_usd_inspector_client.hpp"

#include "nau/app/nau_editor_services.hpp"
#include "nau/assets/nau_asset_manager.hpp"
#include "nau/inspector/nau_usd_property_factory.hpp"
#include "nau/prim-factory/nau_usd_prim_creator.hpp"
#include "nau/prim-factory/nau_usd_prim_factory.hpp"
#include "nau/shared/file_system.h"
#include "nau/utils/nau_usd_editor_utils.hpp"
#include "nau/document-usd/nau_usd_document.hpp"
#include "nau/document-usd/nau_usd_document_factory.hpp"
#include "../document-usd/nau_usd_document_values.hpp"

#include "pxr/usd/sdf/listEditorProxy.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdGeom/xformCache.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

// ** Helper functions
namespace
{
    // Capitalizes the first character of a string if not-empty
    std::string GetCapitalizedName(const std::string &str)
    {
        if (!str.empty()) {
            auto capitalized = str;
            capitalized[0] = std::toupper(capitalized[0]);
            return capitalized;
        }
        return str;
    }
}


// ** NauUsdInspectorClient

NauUsdInspectorClient::NauUsdInspectorClient(NauInspectorPage* inspector)
    : m_inspector(inspector)
    , m_needUpdate(false)
    , m_needRebuild(false)
    , m_hideAddButton(false)
{
    connect(&m_updateTimer, &QTimer::timeout, this, &NauUsdInspectorClient::tick);
}

NauUsdInspectorClient::~NauUsdInspectorClient()
{
    if (m_document && m_subscriptionId.has_value()) {
        m_document->unsubscribe(*m_subscriptionId);
        m_subscriptionId.reset();
    }
    stopComponentBuildTimers();
}

void NauUsdInspectorClient::setDocument(NauDocumentPtr document)
{
    if (m_document == document) {
        return;
    }

    if (m_document && m_subscriptionId.has_value()) {
        m_document->unsubscribe(*m_subscriptionId);
        m_subscriptionId.reset();
    }

    m_document = document;
    clear();

    if (!m_document) {
        return;
    }

    m_subscriptionId = m_document->subscribe([this](const NauDocumentChanges& changes) {
        handleDocumentChanges(changes);
    });
}

void NauUsdInspectorClient::handleNotice(NauUITranslatorProxyNotice const& notice)
{
    // If document is set, document subscription handles change events
    if (m_document) {
        return;
    }

    if (m_currentPrimPath.IsEmpty() || !m_currentScene) {
        return;
    }

    bool needClear = false;

    // Check resynced paths
    for (const pxr::SdfPath& path : notice.resyncedPaths()) {
        pxr::UsdPrim prim = m_currentScene->GetPrimAtPath(path);
        needClear = (m_currentPrimPath == path) && !prim.IsValid();
        if (needClear) {
            break;
        }

        m_needUpdate = m_currentPrimPath == path;
        m_needRebuild = m_currentPrimPath == path.GetParentPath();
        if (m_needUpdate || m_needRebuild) {
            break;
        }
    }

    if (needClear) {
        clear();
        return;
    }

    // Check info changes
    if (!(m_needUpdate || m_needRebuild)) {
        for (const pxr::SdfPath& path : notice.infoChanges()) {
            m_needUpdate = m_currentPrimPath == path.GetParentPath();
            if (m_needUpdate) {
                break;
            }
        }
    }
}

void NauUsdInspectorClient::handleDocumentChanges(const NauDocumentChanges& changes)
{
    if (!m_currentNodeId) {
        return;
    }

    // 1. Current node was removed -> clear inspector
    for (const auto& removed : changes.removedNodes) {
        if (removed.node == m_currentNodeId) {
            clear();
            return;
        }
        if (removed.parent == m_currentNodeId) {
            m_needRebuild = true;
        }
    }

    // 2. Child added, moved or removed -> rebuild inspector
    if (!m_needRebuild) {
        for (const auto& added : changes.addedNodes) {
            if (added.parent == m_currentNodeId) {
                m_needRebuild = true;
                break;
            }
        }
    }

    if (!m_needRebuild) {
        for (const auto& moved : changes.movedNodes) {
            if (moved.newParent == m_currentNodeId || moved.oldParent == m_currentNodeId) {
                m_needRebuild = true;
                break;
            }
        }
    }

    // 3. Current node or its properties changed -> update
    if (!m_needRebuild) {
        for (const auto& changedId : changes.changedNodes) {
            if (changedId == m_currentNodeId) {
                m_needUpdate = true;
                break;
            }
        }
        if (!m_needUpdate) {
            for (const auto& propChange : changes.changedProperties) {
                if (propChange.node == m_currentNodeId) {
                    m_needUpdate = true;
                    break;
                }
            }
        }
    }
}

void NauUsdInspectorClient::buildFromMaterial(PXR_NS::UsdPrim prim)
{
    m_inspector->clear();
    m_inspector->mainLayout()->addStretch(1);

    m_currentPrimPath = prim.GetPath();
    m_currentScene = prim.GetStage();

    std::string displayName = m_currentScene->GetRootLayer()->GetDisplayName();
    std::string typeName = "Material";

    const bool hideAddButton = true;
    auto header = m_inspector->addHeader(displayName, typeName, hideAddButton);

    // Build for pipelines
    PXR_NS::VtArray<PXR_NS::TfToken> transformTokens;
    for (auto component : prim.GetAllChildren()) {
        buildProperties(component, component.GetName().GetString(), transformTokens);
    }

    m_updateTimer.start(16);
}

void NauUsdInspectorClient::buildFromPrim(PXR_NS::UsdPrim prim, bool hideAddButton)
{
    if (!prim || !prim.IsValid()) {
        clear();
        return;
    }

    if (auto usdDoc = std::dynamic_pointer_cast<NauUsdDocument>(m_document)) {
        if (usdDoc->stage() == prim.GetStage()) {
            auto id = usdDoc->nodeFromPath(prim.GetPath());
            buildFromNode(id, hideAddButton);
            return;
        }
    }

    m_hideAddButton = hideAddButton;
    buildFromPrimInternal(prim);
}

void NauUsdInspectorClient::buildFromNode(NauDocumentNodeId id, bool hideAddButton)
{
    m_hideAddButton = hideAddButton;
    buildFromNodeInternal(id);
}

void NauUsdInspectorClient::buildFromNodeInternal(NauDocumentNodeId id)
{
    m_inspector->clear();
    m_inspector->mainLayout()->addStretch(1);
    m_propertyMap.clear();
    stopComponentBuildTimers();

    m_currentNodeId = id;
    if (!m_document || !m_document->contains(id)) {
        return;
    }

    // For backwards compatibility with USD path getters
    if (auto usdDoc = std::dynamic_pointer_cast<NauUsdDocument>(m_document)) {
        m_currentPrimPath = usdDoc->pathFromNode(id);
        m_currentScene = usdDoc->stage();
    }

    auto infoOpt = m_document->nodeInfo(id);
    if (!infoOpt) {
        return;
    }
    const auto& info = *infoOpt;

    std::string displayName = Nau::DocumentDisplayName(info);
    std::string typeName = info.displayTypeName.empty() ? "Prim" : info.displayTypeName;

    auto header = m_inspector->addHeader(displayName, typeName, m_hideAddButton);

    // Exclusion list for component creation
    std::vector<std::string> excludeList = {
        "AudioComponentEmitter",
        "AudioComponentListener",
        "Mesh",
        "VFXInstance",
        "SphereLight",
        "Xform",
        "nau::SkinnedMeshComponent",
        "nau::scene::EnvironmentComponent",
        "nau::scene::SceneComponent",
        "nau::scene::StaticMeshComponent",
        "nau::scene::CameraComponent",
        "nau::scene::BillboardComponent"
    };

    const auto allTypes = Nau::DocumentTypeRegistry().types();
    std::vector<std::pair<std::string, std::string>> resultTypes;
    for (const auto& typeInfo : allTypes) {
        if (typeInfo.typeName.find("NauGui") != std::string::npos) {
            continue;
        }
        auto it = std::find_if(excludeList.begin(), excludeList.end(), [&typeInfo](const std::string& exc) {
            return typeInfo.displayName == exc || typeInfo.typeName == exc;
        });
        if (it != excludeList.end()) {
            continue;
        }
        resultTypes.emplace_back(typeInfo.typeName, typeInfo.displayName);
    }

    header->creationList()->initTypesList(resultTypes);
    header->creationList()->connect(header->creationList(), &NauObjectCreationList::eventCreateObject, [this](const std::string& compTypeName) {
        emit eventNodeComponentAdded(m_currentNodeId, compTypeName);
        if (m_document) {
            emit eventComponentAdded(PXR_NS::SdfPath(m_document->debugPath(m_currentNodeId)), PXR_NS::TfToken(compTypeName));
        }
    });

    // Build properties for the node itself (including transform and asset references)
    buildPropertiesForNode(id, typeName, /*isComponent=*/false);

    // Build component sections
    for (const auto& compId : m_document->components(id)) {
        auto compInfo = m_document->nodeInfo(compId);
        if (!compInfo) {
            continue;
        }
        std::string compName = Nau::DocumentDisplayName(*compInfo);
        if (compName.empty()) {
            compName = compInfo->displayTypeName;
        }

        QTimer* buildTimer = new QTimer(this);
        buildTimer->setSingleShot(true);
        connect(buildTimer, &QTimer::timeout, [this, compId, compName]() {
            buildPropertiesForNode(compId, compName, /*isComponent=*/true);
        });
        m_componentBuildTimers.push_back(buildTimer);
        buildTimer->start();
    }

    m_updateTimer.start(16);
}

void NauUsdInspectorClient::buildPropertiesForNode(NauDocumentNodeId id, const std::string& typeName, bool isComponent)
{
    if (!m_document) {
        return;
    }

    NauComponentSpoiler* componentSpoiler = nullptr;

    // 1. Asset references
    const auto assetRefs = m_document->assetReferences(id);
    for (const auto& ref : assetRefs) {
        auto assetManager = Nau::Editor().assetManager();
        std::string newAssetPath = ref.asset;
        if (newAssetPath.starts_with("../")) {
            newAssetPath = newAssetPath.substr(3);
        }

        std::string sourcePath = nau::FileSystemExtensions::resolveToNativePathContentFolder(newAssetPath.c_str());
        auto& assetDb = nau::getServiceProvider().get<nau::IAssetDB>();
        if (sourcePath.empty()) {
            std::string uidStr = "";
            if (newAssetPath.starts_with("uid:")) {
                uidStr = newAssetPath.substr(4);
            }

            if (auto uid = nau::Uid::parseString(uidStr)) {
                sourcePath = nau::FileSystemExtensions::resolveToNativePathContentFolder(assetDb.getNausdPathFromUid(*uid).c_str());
            }
        }

        auto m_assetType = assetManager->typeResolver()->resolve(sourcePath.c_str()).type;

        PXR_NS::SdfReference sdfRef;
        sdfRef.SetAssetPath(ref.asset);
        if (!ref.subAsset.empty()) {
            sdfRef.SetPrimPath(PXR_NS::SdfPath(ref.subAsset));
        }
        PXR_NS::VtValue val(sdfRef);

        auto propertyWidget = NauUsdPropertyFactory::createPropertyWidget("reference", "asset", magic_enum::enum_name(m_assetType).data());
        if (propertyWidget) {
            propertyWidget->setValue(val);
            m_inspector->connect(propertyWidget, &NauUsdPropertyAbstract::eventValueChanged, m_inspector, [this, id, propertyWidget]() {
                auto vtVal = propertyWidget->getValue();
                if (vtVal.IsHolding<PXR_NS::SdfReference>()) {
                    auto sdf = vtVal.Get<PXR_NS::SdfReference>();
                    NauDocumentAssetRef docRef { .asset = sdf.GetAssetPath(), .subAsset = sdf.GetPrimPath().GetString() };
                    emit eventNodeAssetReferenceChanged(id, docRef);
                }
                if (m_document) {
                    emit eventAssetReferenceChanged(PXR_NS::SdfPath(m_document->debugPath(id)), vtVal);
                }
            });

            if (!componentSpoiler) {
                componentSpoiler = m_inspector->addComponent("Asset");
            }
            componentSpoiler->addWidget(propertyWidget);
        }
    }

    // 2. Properties
    const auto nodeInfoOpt = m_document->nodeInfo(id);
    const std::string nodeTypeName = nodeInfoOpt ? nodeInfoOpt->typeName : std::string{};

    // Properties are iterated in alphabetical order, which scatters the corner
    // offsets of a DrawNode across the inspector. Group them together, but only
    // for DrawNode prims, where these properties actually exist.
    const auto rawProps = m_document->properties(id);
    std::vector<NauDocumentPropertyDescriptor> props;
    if (nodeTypeName == "NauGuiDrawNode") {
        const std::vector<std::string> cornerPropertyNames = {
            "bottomLeftCorner",
            "bottomRightCorner",
            "upperLeftCorner",
            "upperRightCorner"
        };

        props.reserve(rawProps.size());
        for (const std::string& cornerName : cornerPropertyNames) {
            auto it = std::find_if(rawProps.begin(), rawProps.end(), [&cornerName](const NauDocumentPropertyDescriptor& desc) {
                return desc.key == cornerName;
            });
            if (it != rawProps.end()) {
                props.push_back(*it);
            }
        }
        for (const auto& desc : rawProps) {
            if (std::find(cornerPropertyNames.begin(), cornerPropertyNames.end(), desc.key) == cornerPropertyNames.end()) {
                props.push_back(desc);
            }
        }
    } else {
        props = rawProps;
    }

    // Skip the colorRGBA property for components where it has no effect:
    // the Button color is defined by default/hovered/clicked/disable colors,
    // the DrawNode appearance is defined by borderColorRGBA/fillColorRGBA
    const bool skipColorRGBA =
        nodeTypeName == "NauGuiButton" ||
        nodeTypeName == "NauGuiDrawNode";

    for (const auto& desc : props) {
        if (skipColorRGBA && desc.key == "colorRGBA") {
            continue;
        }
        if (desc.hidden) {
            continue;
        }

        if (desc.role == NauDocumentPropertyRole::Transform) {
            auto valOpt = m_document->property(id, desc.key);
            PXR_NS::GfMatrix4d gfMat;
            if (valOpt && std::holds_alternative<NauDocumentMat4>(*valOpt)) {
                gfMat = NauUsdDocumentValues::toUsdMatrix(std::get<NauDocumentMat4>(*valOpt));
            }
            PXR_NS::VtValue transformVal(gfMat);

            auto transformPropertyWidget = NauUsdPropertyFactory::createPropertyWidget("matrix4d", desc.key, "");
            if (transformPropertyWidget) {
                transformPropertyWidget->setValue(transformVal);
                m_inspector->connect(transformPropertyWidget, &NauUsdPropertyAbstract::eventValueChanged, m_inspector, [this, id, transformPropertyWidget]() {
                    auto vtVal = transformPropertyWidget->getValue();
                    if (vtVal.IsHolding<PXR_NS::GfMatrix4d>()) {
                        NauDocumentMat4 docMat = NauUsdDocumentValues::toDocumentMatrix(vtVal.Get<PXR_NS::GfMatrix4d>());
                        emit eventNodePropertyChanged(id, std::string(NauDocumentPropertyKeys::transform), docMat);
                    }
                    if (m_document) {
                        emit eventPropertyChanged(PXR_NS::SdfPath(m_document->debugPath(id)), PXR_NS::TfToken(std::string(NauDocumentPropertyKeys::transform)), vtVal);
                    }
                });

                m_propertyMap[desc.key] = transformPropertyWidget;

                auto transformSpoiler = m_inspector->addComponent(PXR_NS::UsdGeomTokens->Xformable.GetString());
                transformSpoiler->addWidget(transformPropertyWidget);
                m_inspector->addSpoiler(transformSpoiler);
            }
            continue;
        }

        std::string fallbackType;
        switch (desc.type) {
        case NauDocumentValueType::Bool: fallbackType = "bool"; break;
        case NauDocumentValueType::Int: fallbackType = "int"; break;
        case NauDocumentValueType::Float: fallbackType = "float"; break;
        case NauDocumentValueType::Double: fallbackType = "double"; break;
        case NauDocumentValueType::String: fallbackType = "string"; break;
        case NauDocumentValueType::Double2: fallbackType = "double2"; break;
        case NauDocumentValueType::Double3: fallbackType = "double3"; break;
        case NauDocumentValueType::Double4: fallbackType = "double4"; break;
        case NauDocumentValueType::Int2: fallbackType = "int2"; break;
        case NauDocumentValueType::Int3: fallbackType = "int3"; break;
        case NauDocumentValueType::Int4: fallbackType = "int4"; break;
        case NauDocumentValueType::Color4: fallbackType = "color4d"; break;
        case NauDocumentValueType::Matrix4: fallbackType = "matrix4d"; break;
        case NauDocumentValueType::Asset: fallbackType = "asset"; break;
        default: break;
        }

        std::string usdType;
        if (desc.key == "physics:collisionChannelSettings" ||
            desc.key == "physics:collisionChannel" ||
            desc.key == "PhysicsMaterial:material") {
            usdType = desc.key;
        } else if (desc.type == NauDocumentValueType::Asset || desc.group.empty()) {
            usdType = fallbackType;
        } else {
            usdType = desc.key;
        }

        if (usdType.empty()) {
            continue;
        }

        auto valOpt = m_document->property(id, desc.key);
        PXR_NS::VtValue vtVal;
        if (valOpt) {
            if (auto converted = NauUsdDocumentValues::toUsdValue(*valOpt, desc.type)) {
                vtVal = *converted;
            }
        }

        auto propertyWidget = NauUsdPropertyFactory::createPropertyWidget(usdType, desc.key, desc.group);
        if (!propertyWidget && !fallbackType.empty() && usdType != fallbackType) {
            propertyWidget = NauUsdPropertyFactory::createPropertyWidget(fallbackType, desc.key, desc.group);
        }

        if (propertyWidget) {
            propertyWidget->setValue(vtVal);
            auto key = desc.key;
            auto valType = desc.type;
            m_inspector->connect(propertyWidget, &NauUsdPropertyAbstract::eventValueChanged, m_inspector, [this, id, key, valType, propertyWidget]() {
                auto currentVt = propertyWidget->getValue();
                if (auto docVal = NauUsdDocumentValues::toDocumentValue(currentVt, valType)) {
                    emit eventNodePropertyChanged(id, key, *docVal);
                }
                if (m_document) {
                    emit eventPropertyChanged(PXR_NS::SdfPath(m_document->debugPath(id)), PXR_NS::TfToken(key), currentVt);
                }
            });

            m_propertyMap[desc.key] = propertyWidget;

            if (!componentSpoiler) {
                const auto capitalizedName = GetCapitalizedName(typeName);
                componentSpoiler = m_inspector->addComponent(capitalizedName);
            }
            componentSpoiler->addWidget(propertyWidget);
        }
    }

    if (componentSpoiler) {
        m_inspector->addSpoiler(componentSpoiler);
        if (isComponent) {
            m_inspector->connect(componentSpoiler, &NauComponentSpoiler::eventComponentRemoved, m_inspector, [this, id]() {
                emit eventNodeComponentRemoved(id);
                if (m_document) {
                    emit eventComponentRemoved(PXR_NS::SdfPath(m_document->debugPath(id)));
                }
            });
        }
    }
}

void NauUsdInspectorClient::buildFromPrimInternal(PXR_NS::UsdPrim prim)
{
    m_inspector->clear();
    m_inspector->mainLayout()->addStretch(1);

    m_currentPrimPath = prim.GetPath();
    m_currentScene = prim.GetStage();

    std::string displayName = prim.GetDisplayName();
    if (displayName.empty()) {
        displayName = prim.GetName().GetString();
    }

    std::string typeName = prim.GetTypeName().GetString();

    if (typeName.empty()) {
        typeName = "Prim";
    }

    // Add header
    auto header = m_inspector->addHeader(displayName, typeName, m_hideAddButton);

    std::vector<std::string> excludeList = {
        "AudioComponentEmitter",
        "AudioComponentListener",
        "Mesh",
        "VFXInstance",
        "SphereLight",
        "Xform",
        "nau::SkinnedMeshComponent",
        "nau::scene::EnvironmentComponent",
        "nau::scene::SceneComponent",
        "nau::scene::StaticMeshComponent",
        "nau::scene::CameraComponent",
        "nau::scene::BillboardComponent"
    };

    auto allComponents = NauUsdPrimFactory::instance().registeredPrimCreatorsWithDisplayNames([](const std::string& value) {
        return value.find("NauGui") == std::string::npos;
    });

    std::vector<std::pair<std::string, std::string>> resultTypes;

    for (auto existedType : allComponents) {
        auto it = std::find_if(excludeList.begin(), excludeList.end(), [&existedType](const std::string& exc) {
            return existedType.second == exc;
        });

        if (it != excludeList.end()) {
            continue;
        }

        resultTypes.emplace_back(existedType);
    }

    header->creationList()->initTypesList(resultTypes);

    header->creationList()->connect(header->creationList(), &NauObjectCreationList::eventCreateObject, [this](const std::string& typeName) {
        emit eventComponentAdded(m_currentPrimPath, pxr::TfToken(typeName));
    });

    // Build the transform separately
    PXR_NS::VtArray<PXR_NS::TfToken> transformTokens;
    buildTransformProperty(prim, transformTokens);

    // Build other prim properties
    buildProperties(prim, typeName, transformTokens);

    // Build prim components properties
    for (auto component : prim.GetAllChildren()) {
        if (!NauUsdPrimUtils::isPrimComponent(component)) {
            continue;
        }

        std::string componentName = component.GetDisplayName();
        if (componentName.empty()) {
            componentName = component.GetTypeName().GetString();
        }

        QTimer* buildTimer = new QTimer(this);
        buildTimer->setSingleShot(true);
        connect(buildTimer, &QTimer::timeout, [this, component, componentName, transformTokens]() {
            buildProperties(component, componentName, transformTokens);
        });
        m_componentBuildTimers.push_back(buildTimer);
        buildTimer->start();
    }

    m_updateTimer.start(16);
}

void NauUsdInspectorClient::buildTransformProperty(PXR_NS::UsdPrim prim, PXR_NS::VtArray<PXR_NS::TfToken>& transformTokens)
{
    if (auto xform = PXR_NS::UsdGeomXformable(prim)) {
        PXR_NS::UsdGeomXformCache cache;
        bool resetsStack = false;
        PXR_NS::VtValue transformVal(cache.GetLocalTransformation(prim, &resetsStack));

        auto transformOp = xform.GetTransformOp();
        if (!transformOp) {
            transformOp = xform.AddTransformOp();
        }

        auto transformPropertyWidget = createPropertyWidget(prim.GetPath(), transformVal, "matrix4d", "", transformOp.GetName());
        if (transformPropertyWidget) {
            auto transformSpoiler = m_inspector->addComponent(PXR_NS::UsdGeomTokens->Xformable.GetString());
            transformSpoiler->addWidget(transformPropertyWidget);
            m_inspector->addSpoiler(transformSpoiler);
        }
    }
}

void NauUsdInspectorClient::buildProperties(const UsdProxy::UsdProxyPrim& proxyPrim, const std::string& typeName, const PXR_NS::VtArray<PXR_NS::TfToken>& transformTokensToSkip)
{
    NauComponentSpoiler* componentSpoiler = nullptr;

    // Trying to get resource information from prim references, if any
    for (auto stack : proxyPrim.getPrim().GetPrimStack()) {
        for (auto ref : stack->GetReferenceList().GetPrependedItems()) {
            PXR_NS::SdfReference sdfRef = ref;
            PXR_NS::VtValue val = PXR_NS::VtValue(sdfRef);

            auto assetManager = Nau::Editor().assetManager();
            std::string newAssetPath = sdfRef.GetAssetPath();
            if (sdfRef.GetAssetPath().starts_with("../")) {
                newAssetPath = sdfRef.GetAssetPath().substr(3);
            }

            auto& assetProcessor = Nau::EditorServiceProvider().get<NauAssetFileProcessorInterface>();
            std::string sourcePath = nau::FileSystemExtensions::resolveToNativePathContentFolder(newAssetPath.c_str());

            auto& assetDb = nau::getServiceProvider().get<nau::IAssetDB>();
            if (sourcePath.empty()) {
                std::string uidStr = "";
                if (newAssetPath.starts_with("uid:")) {
                    uidStr = newAssetPath.substr(4);
                }

                auto uid = nau::Uid::parseString(uidStr);
                if (uid) {
                    sourcePath = nau::FileSystemExtensions::resolveToNativePathContentFolder(assetDb.getNausdPathFromUid(*uid).c_str());
                }
            }

            auto m_assetType = assetManager->typeResolver()->resolve(sourcePath.c_str()).type;

            auto propertyWidget = createReferenceWidget(proxyPrim.getPrim().GetPath(), val, "reference", magic_enum::enum_name(m_assetType).data());

            if (propertyWidget) {
                if (!componentSpoiler) componentSpoiler = m_inspector->addComponent("Asset");
                componentSpoiler->addWidget(propertyWidget);
            }
        }
    }

    // Properties are iterated in alphabetical order, which scatters the corner
    // offsets of a DrawNode across the inspector. Group them together, but only
    // for DrawNode prims, where these properties actually exist.
    std::vector<std::pair<pxr::TfToken, UsdProxy::UsdProxyPropertyPtr>> properties;

    const UsdProxy::UsdProxyPropertyMap proxyProperties = proxyPrim.getProperties();
    if (proxyPrim.getPrim().GetTypeName() == pxr::TfToken("NauGuiDrawNode")) {
        const std::vector<pxr::TfToken> cornerPropertyNames = {
            pxr::TfToken("bottomLeftCorner"),
            pxr::TfToken("bottomRightCorner"),
            pxr::TfToken("upperLeftCorner"),
            pxr::TfToken("upperRightCorner")
        };

        properties.reserve(proxyProperties.size());
        for (const pxr::TfToken& cornerName : cornerPropertyNames) {
            if (auto it = proxyProperties.find(cornerName); it != proxyProperties.end()) {
                properties.emplace_back(*it);
            }
        }
        for (const auto& prop : proxyProperties) {
            if (std::find(cornerPropertyNames.begin(), cornerPropertyNames.end(), prop.first) == cornerPropertyNames.end()) {
                properties.emplace_back(prop);
            }
        }
    } else {
        properties.assign(proxyProperties.begin(), proxyProperties.end());
    }

    const auto primTypeName = proxyPrim.getPrim().GetTypeName();
    // Skip the colorRGBA property for components where it has no effect:
    // the Button color is defined by default/hovered/clicked/disable colors,
    // the DrawNode appearance is defined by borderColorRGBA/fillColorRGBA
    const bool skipColorRGBA =
        primTypeName == pxr::TfToken("NauGuiButton") ||
        primTypeName == pxr::TfToken("NauGuiDrawNode");

    for (const auto& prop : properties) {
        if (skipColorRGBA && prop.first == pxr::TfToken("colorRGBA")) {
            continue;
        }

        // Skip invisible properties
        pxr::VtValue visibilityValue;
        if (prop.second->getMetadata(pxr::TfToken("visible"), visibilityValue)) {
            if (visibilityValue.IsHolding<bool>() && !visibilityValue.Get<bool>()) {
                continue;
            }
        }

        // Skip hidden properties
        if (prop.second->getPrim().GetAttribute(prop.second->getName()).IsHidden()) {
            continue;
        }

        // Skip transform properties operations
        if (std::find(transformTokensToSkip.begin(), transformTokensToSkip.end(), prop.second->getName()) != transformTokensToSkip.end()) {
            continue;
        }

        auto valueTypeName = prop.second->getTypeName().GetAsToken().GetString();
        std::string valueNamespace = prop.second->getNamespace().GetString();

        PXR_NS::VtValue val;
        prop.second->getValue(&val);
        auto propertyName = prop.second->getName();

        auto usdType = valueTypeName == "asset" || valueNamespace == "" ? valueTypeName : prop.second->getName().GetString();

        if (propertyName.GetString() == "physics:collisionChannelSettings") {
            usdType = prop.second->getName().GetString();
        }

        if (propertyName.GetString() == "physics:collisionChannel") {
            usdType = prop.second->getName().GetString();
        }

        if (propertyName.GetString() == "PhysicsMaterial:material") {
            usdType = prop.second->getName().GetString();
        }

        auto propertyWidget = createPropertyWidget(proxyPrim.getPrim().GetPath(), val, usdType, valueNamespace, propertyName);

        if (propertyWidget) {
            if (!componentSpoiler) {
                const auto capitalizedName = GetCapitalizedName(typeName);
                componentSpoiler = m_inspector->addComponent(capitalizedName);
            }
            componentSpoiler->addWidget(propertyWidget);
        }
    }

    if (componentSpoiler) {
        m_inspector->addSpoiler(componentSpoiler);
        const pxr::SdfPath primPath = proxyPrim.getPrim().GetPath();
        m_inspector->connect(componentSpoiler, &NauComponentSpoiler::eventComponentRemoved, m_inspector, [this, primPath]() {
            emit eventComponentRemoved(primPath);
        });
    }
}

void NauUsdInspectorClient::stopComponentBuildTimers()
{
    for (QTimer* timer : m_componentBuildTimers) {
        timer->stop();
        timer->deleteLater();
    }
    m_componentBuildTimers.clear();
}

void NauUsdInspectorClient::updateFromPrim(PXR_NS::UsdPrim prim)
{
    QSignalBlocker blocker(this);
    UsdProxy::UsdProxyPrim proxy(prim);

    if (!m_needRebuild && m_needUpdate) {
        auto transformOpToken = pxr::UsdGeomXformOp::GetOpName(pxr::UsdGeomXformOp::TypeTransform);
        if (auto transformProperty = m_propertyMap.find(transformOpToken.GetString()); transformProperty != m_propertyMap.end()) {
            const auto transformWidget = transformProperty->second;
            if (!transformWidget) {
                return;
            }
            auto oldVt = transformWidget->getValue();
            if (oldVt.IsHolding<pxr::GfMatrix4d>()) {
                auto transformOld = oldVt.Get<pxr::GfMatrix4d>();

                PXR_NS::UsdGeomXformCache cache;
                [[maybe_unused]] bool resetsStack = false;
                auto transformNew = cache.GetLocalTransformation(prim, &resetsStack);

                if (transformOld != transformNew) {
                    PXR_NS::VtValue transformValueNew(transformNew);
                    transformWidget->setValue(transformValueNew);
                    return;
                }
            }
        }
    }

    if (m_needRebuild) {
        buildFromPrimInternal(prim);
    }
}

void NauUsdInspectorClient::updateFromNode(NauDocumentNodeId id)
{
    QSignalBlocker blocker(this);

    if (!m_needRebuild && m_needUpdate) {
        if (auto it = m_propertyMap.find(std::string(NauDocumentPropertyKeys::transform)); it != m_propertyMap.end()) {
            if (auto transformWidget = it->second) {
                if (auto transformOpt = m_document->property(id, std::string(NauDocumentPropertyKeys::transform))) {
                    if (std::holds_alternative<NauDocumentMat4>(*transformOpt)) {
                        auto transformNew = NauUsdDocumentValues::toUsdMatrix(std::get<NauDocumentMat4>(*transformOpt));
                        auto oldVt = transformWidget->getValue();
                        if (oldVt.IsHolding<PXR_NS::GfMatrix4d>()) {
                            auto transformOld = oldVt.Get<PXR_NS::GfMatrix4d>();
                            if (transformOld != transformNew) {
                                transformWidget->setValue(PXR_NS::VtValue(transformNew));
                            }
                        }
                    }
                }
            }
        }
    }

    if (m_needRebuild) {
        buildFromNodeInternal(id);
    }
}

void NauUsdInspectorClient::tick()
{
    if (m_currentNodeId && (m_needUpdate || m_needRebuild)) {
        updateFromNode(m_currentNodeId);
        m_needUpdate = false;
        m_needRebuild = false;
    } else if (!m_currentPrimPath.IsEmpty() && (m_needUpdate || m_needRebuild) && m_currentScene) {
        auto prim = m_currentScene->GetPrimAtPath(m_currentPrimPath);
        updateFromPrim(prim);
        m_needUpdate = false;
        m_needRebuild = false;
    }
}

void NauUsdInspectorClient::clear()
{
    m_updateTimer.stop();
    m_needUpdate = false;
    m_needRebuild = false;
    m_propertyMap.clear();
    m_currentNodeId = {};
    m_currentPrimPath = pxr::SdfPath::EmptyPath();
    m_currentScene = nullptr;
    m_inspector->clear();
    stopComponentBuildTimers();
}

NauUsdPropertyAbstract* NauUsdInspectorClient::createPropertyWidget(const PXR_NS::SdfPath& primPath, const PXR_NS::VtValue& value, const std::string& rawTypeName, const std::string& metaInfo, PXR_NS::TfToken propertyName)
{
    auto typeName = rawTypeName;
    auto propertyWidget = NauUsdPropertyFactory::createPropertyWidget(typeName, propertyName.GetString(), metaInfo);

    if (propertyWidget != nullptr) {
        propertyWidget->setValue(value);

        m_inspector->connect(propertyWidget, &NauUsdPropertyAbstract::eventValueChanged, m_inspector, [this, primPath, propertyName, propertyWidget]() {
            emit eventPropertyChanged(primPath, pxr::TfToken(propertyName), propertyWidget->getValue());
        });

        m_propertyMap[propertyName.GetString()] = propertyWidget;
    }

    return propertyWidget;
}

NauUsdPropertyAbstract* NauUsdInspectorClient::createReferenceWidget(const PXR_NS::SdfPath& primPath, const PXR_NS::VtValue& value, const std::string& rawTypeName, const std::string& metaInfo)
{
    auto propertyWidget = NauUsdPropertyFactory::createPropertyWidget(rawTypeName, "asset", metaInfo);

    if (propertyWidget != nullptr) {
        propertyWidget->setValue(value);

        m_inspector->connect(propertyWidget, &NauUsdPropertyAbstract::eventValueChanged, m_inspector, [this, primPath, propertyWidget]() {
            emit eventAssetReferenceChanged(primPath, propertyWidget->getValue());
        });
    }

    return propertyWidget;
}

// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau/nau_usd_scene_synchronizer.hpp"
#include "nau/document-usd/nau_usd_document.hpp"
#include "nau/scene/scene_manager.h"
#include "nau/scene/scene_factory.h"
#include "nau/service/service_provider.h"

#include "nau/assets/asset_ref.h"
#include "nau/scene/components/static_mesh_component.h"
#include "nau/scene/camera/camera_manager.h"

#include "nau/editor-engine/nau_editor_engine_services.hpp"
#include "nau/utils/nau_usd_editor_utils.hpp"
#include "nau/prim-factory/nau_usd_prim_factory.hpp"

#include "pxr/usd/usd/primRange.h"
#include "pxr/usd/usdGeom/xformCache.h"
#include "nau/assets/asset_manager.h"

#include "nau_log.hpp"

#include "nau/scene/components/billboard_component.h"
#include "nau/viewport/nau_base_viewport_controller.hpp"
#include "usd_proxy/usd_stage_watcher.h"
#include "usd_translator/usd_component_adapter.h"
#include "magic_enum/magic_enum_containers.hpp"

#include <algorithm>
#include <vector>

namespace
{
    // UsdTranslator is built without RTTI (/GR-), so dynamic_pointer_cast across IPrimAdapter
    // triggers __RTDynamicCast crashes on MSVC. Dispatch via IPrimAdapter::getType() instead.
    UsdTranslator::ComponentAdapter::Ptr asComponentAdapter(const UsdTranslator::IPrimAdapter::Ptr& adapter)
    {
        if (adapter && adapter->getType() == "NauComponent") {
            return std::static_pointer_cast<UsdTranslator::ComponentAdapter>(adapter);
        }
        return nullptr;
    }
}

// ** NauEngineSceneListener

NauEngineSceneListener::NauEngineSceneListener(pxr::UsdStageRefPtr editorScene, nau::scene::IScene::WeakRef engineScene)
    : m_editorCurrentScene(editorScene)
    , m_engineCurrentScene(engineScene)
{
}

void NauEngineSceneListener::onSceneBegin()
{
}

void NauEngineSceneListener::onSceneEnd()
{
}

void NauEngineSceneListener::onAfterActivatingObjects(eastl::span<const nau::scene::SceneObject*> objects)
{
    for (auto object : objects) {
        onActivateObject(object);
    }
}

void NauEngineSceneListener::onActivateObject(const nau::scene::SceneObject* object)
{
    if (m_objectsMap.contains(object->getUid())) {
        return;
    }

    const pxr::TfToken objectType(object->getRootComponent().getClassDescriptor()->getClassName().c_str());
    const std::string displayName = object->getName() == "/" || object->getName().empty() ? "Prim" : object->getName().data();

    const pxr::GfMatrix4d initialTransform = NauUsdEditorMathUtils::nauMatrixToGfMatrix(object->getTransform().getMatrix());
        
    std::function<std::string(nau::scene::SceneObject::WeakRef parentObject)> constructPath;

    std::string parentPath = "";
    if (object->getParentObject()) {
        constructPath = [&constructPath](nau::scene::SceneObject::WeakRef parentObject) {
            std::string result;
            const std::string name = parentObject->getName() == "/" || parentObject->getName().empty() ? "Prim" : parentObject->getName().data();
            result = std::format("{}", name);

            if (parentObject->getParentObject() == nullptr) {
                return result;
            }

            return std::format("{}/{}", constructPath(parentObject->getParentObject()), result);
        };
        parentPath = std::format("/{}", constructPath(object->getParentObject()));
    }

    const pxr::SdfPath primPath(NauUsdSceneUtils::generateUniquePrimPath(m_editorCurrentScene, parentPath, displayName));

    const bool isComponent = false;
    auto prim = NauUsdPrimFactory::instance().createPrim(m_editorCurrentScene, primPath, objectType, displayName, initialTransform, isComponent);

    m_objectsMap[object->getUid()] = prim.GetPrimPath();

    for (auto child : const_cast<nau::scene::SceneObject*>(object)->getChildObjects(false)) {
        onActivateObject(child);
    }
}

void NauEngineSceneListener::onBeforeDeletingObjects(eastl::span<const nau::scene::SceneObject*> objects)
{
    for (auto object : objects) {
        if (auto primPath = m_objectsMap.find(object->getUid()); primPath != m_objectsMap.end()) {
            m_editorCurrentScene->RemovePrim(primPath->second);
            m_objectsMap.erase(object->getUid());
        }
    }
}

void NauEngineSceneListener::onAfterActivatingComponents(eastl::span<const nau::scene::Component*> components)
{
    for (auto component : components) {
        if (m_objectsMap.contains(component->getUid())) {
            continue;
        }

        const pxr::TfToken objectType(component->getClassDescriptor()->getClassName().c_str());
        const std::string displayName = objectType.GetString();

        pxr::GfMatrix4d initialTransform;
        if (component->is<nau::scene::SceneComponent>()) {
            initialTransform = NauUsdEditorMathUtils::nauMatrixToGfMatrix(component->as<const nau::scene::SceneComponent*>()->getTransform().getMatrix());
        }

        std::function<std::string(nau::scene::SceneObject::WeakRef parentObject)> constructPath;
        constructPath = [&constructPath](nau::scene::SceneObject::WeakRef parentObject) {
            std::string result;
            result = std::format("/{}", parentObject->getName().data());

            if (parentObject->getParentObject() == nullptr) {
                return result;
            }

            return std::format("{}/{}", result, constructPath(parentObject->getParentObject()));
        };

        const std::string parentPath = std::format("{}/{}", constructPath(component->getParentObject()), displayName);

        const pxr::SdfPath primPath(NauUsdSceneUtils::generateUniquePrimPath(m_editorCurrentScene, parentPath, displayName));

        const bool isComponent = true;
        auto prim = NauUsdPrimFactory::instance().createPrim(m_editorCurrentScene, primPath, objectType, displayName, initialTransform, isComponent);

        m_objectsMap[component->getUid()] = prim.GetPrimPath();
    }
}

void NauEngineSceneListener::onBeforeDeletingComponents(eastl::span<const nau::scene::Component*> components)
{
    for (auto component : components) {
        if (auto primPath = m_objectsMap.find(component->getUid()); primPath != m_objectsMap.end()) {
            m_editorCurrentScene->RemovePrim(primPath->second);
            m_objectsMap.erase(component->getUid());
        }
    }
}

void NauEngineSceneListener::onComponentsChange(eastl::span<const nau::scene::Component*> components)
{

}

// ** NauUsdSceneSynchronizer

NauUsdSceneSynchronizer::NauUsdSceneSynchronizer()
    : m_sceneListener(nullptr)
    , m_syncMode(SyncMode::None)
    , m_aliveToken(std::make_shared<bool>(true))
{
    m_billboardIcons[BillboardTypes::SphereLight] = "file:/res/Images/billbords/Banner_Light_Bulb.png";
    m_billboardIcons[BillboardTypes::DirectionalLightComponent] = "file:/res/Images/billbords/Banner_Light_Direct.png";
    m_billboardIcons[BillboardTypes::VFXInstance] = "file:/res/Images/billbords/Banner_VFX.png";
    m_billboardIcons[BillboardTypes::CameraComponent] = "file:/res/Images/billbords/Banner_Camera.png";
    m_billboardIcons[BillboardTypes::AudioComponentEmitter] = "file:/res/Images/billbords/Banner_Sound_Emitter.png";
    m_billboardIcons[BillboardTypes::AudioComponentListener] = "file:/res/Images/billbords/Banner_Sound_Listener.png";
    m_billboardIcons[BillboardTypes::AudioEmitter] = "file:/res/Images/billbords/Banner_Sound_Emitter.png";
}

NauUsdSceneSynchronizer::~NauUsdSceneSynchronizer()
{
    m_aliveToken.reset();
    ++m_syncGeneration;
    m_stageWatcher.reset();
    m_billboardsByPrim.clear();
    m_billboardPrimByUid.clear();
}

void NauUsdSceneSynchronizer::startSyncFromEditorScene(pxr::UsdStageRefPtr scene)
{
    if (m_syncMode == SyncMode::FromEngine) {
        stopSyncFromEngineSceneInternal();
    } else if (!scene) {
        stopSyncFromEditorSceneInternal();
        return;
    }

    startSyncFromEditorSceneInternal(scene);
}

void NauUsdSceneSynchronizer::startSyncFromEditorSceneInternal(pxr::UsdStageRefPtr editorScene)
{
    if (m_engineCurrentScene) {
        NED_ERROR("Error loading a new scene. Current engine scene has not been unloaded.");
        return;
    }

    m_editorCurrentScene = editorScene;
    auto sceneCreateTask = [this]() -> nau::async::Task<>
    {
        auto& sceneFactory = nau::getServiceProvider().get<nau::scene::ISceneFactory>();
        auto newEngineScene = sceneFactory.createEmptyScene();
      
        m_sceneTranslator = std::make_unique<UsdTranslator::StageTranslator>();
        m_sceneTranslator->setSource(m_editorCurrentScene);
        m_sceneTranslator->setTarget(*newEngineScene);
        co_await m_sceneTranslator->initScene();
        m_sceneTranslator->follow();

        // Create camera
        auto& cameraManager = nau::getServiceProvider().get<nau::scene::ICameraManager>();

        // Create detached camera in default world
        auto cameraControl = cameraManager.createDetachedCamera();
        cameraManager.setMainCamera(cameraControl->getCameraUid());

        // Set initial camera params
        // Will be overwritten from user settings
        cameraControl->setClipNearPlane(0.1);
        cameraControl->setClipFarPlane(1000);
        cameraControl->setFov(90);
        cameraControl->setCameraName(NauEditorCameraManager::MainCameraName);
            
        // Set active camera to editor camera manager 
        Nau::EditorEngine().cameraManager()->setActiveCamera(cameraControl);

        auto& sceneManager = nau::getServiceProvider().get<nau::scene::ISceneManager>();
        m_engineCurrentScene = co_await sceneManager.getDefaultWorld().addScene(std::move(newEngineScene));
    };

    Nau::EditorEngine().runTaskSync(sceneCreateTask().detach());
    m_syncMode = SyncMode::FromEditor;

    // WORKAROUND(engine): ComponentAdapter does not create its own SceneObject — it attaches
    // its component directly to the parent's SceneObject. This means billboards for component
    // prims land on the wrong SceneObject at (0,0,0). We watch USD stage changes to manually
    // sync billboard transforms from USD prim xformOps. Remove this watcher when ComponentAdapter
    // gains its own SceneObject or billboards become component-aware.
    if (m_editorCurrentScene) {
        m_stageWatcher = std::make_unique<UsdProxy::StageObjectChangedWatcher>(
            m_editorCurrentScene,
            [this](const pxr::UsdNotice::ObjectsChanged& notice) {
                onEditorSceneObjectsChanged(notice);
            });
    }
}

void NauUsdSceneSynchronizer::stopSyncFromEditorSceneInternal()
{
    ++m_syncGeneration;
    m_stageWatcher.reset();
    m_billboardsByPrim.clear();
    m_billboardPrimByUid.clear();

    if (!m_engineCurrentScene) {
        return;
    }

    m_sceneTranslator.reset();

    nau::getServiceProvider().get<nau::scene::ISceneManager>().deactivateScene(m_engineCurrentScene);
    m_engineCurrentScene = nullptr;

    auto& cameraManager = nau::getServiceProvider().get<nau::scene::ICameraManager>();
    cameraManager.resetWorldMainCamera();

    m_syncMode = SyncMode::None;
}

void NauUsdSceneSynchronizer::startSyncFromEngineScene(pxr::UsdStageRefPtr emptyEditorScene, const std::string& scenePath)
{
    if (m_syncMode == SyncMode::FromEditor) {
        stopSyncFromEditorSceneInternal();
    } else if (scenePath.empty()) {
        stopSyncFromEngineSceneInternal();
        return;
    }

    startSyncFromEngineSceneInternal(emptyEditorScene, scenePath);
}

void NauUsdSceneSynchronizer::startSyncFromEngineSceneInternal(pxr::UsdStageRefPtr emptyEditorScene, const std::string& scenePath)
{
    if (m_engineCurrentScene) {
        NED_ERROR("Error loading a new scene. Current engine scene has not been unloaded.");
        return;
    }

    m_editorCurrentScene = emptyEditorScene;
    auto sceneCreateTask = [this, &scenePath]() -> nau::async::Task<>
    {          
        nau::IAssetDescriptor::Ptr asset = nau::getServiceProvider().get<nau::IAssetManager>().openAsset(nau::strings::toStringView(scenePath));
        asset->unload();
        asset->load();
        nau::SceneAsset::Ptr sceneAsset = co_await asset->getAssetView();

        auto scene = nau::getServiceProvider().get<nau::scene::ISceneFactory>().createSceneFromAsset(*sceneAsset);
        auto& sceneManager = nau::getServiceProvider().get<nau::scene::ISceneManager>();

        // TODO: Uncomment when the broadcast from the engine scene to usd is completed 
        //m_sceneListener = std::make_shared<NauEngineSceneListener>(m_editorCurrentScene, m_engineCurrentScene);
        //m_sceneListenerReg = nau::getServiceProvider().get<nau::scene::ISceneManagerInternal>().addSceneListener(*m_sceneListener);
        m_engineCurrentScene = co_await sceneManager.getDefaultWorld().addScene(std::move(scene));
    };

    Nau::EditorEngine().runTaskSync(sceneCreateTask().detach());
    m_syncMode = SyncMode::FromEngine;
}

void NauUsdSceneSynchronizer::stopSyncFromEngineSceneInternal()
{
    ++m_syncGeneration;

    if (!m_engineCurrentScene) {
        return;
    }
    
    // TODO: Uncomment when the broadcast from the engine scene to usd is completed 
    //m_sceneListenerReg.reset();
    //m_sceneListener.reset();

    nau::getServiceProvider().get<nau::scene::ISceneManager>().deactivateScene(m_engineCurrentScene);
    m_engineCurrentScene = nullptr;

    m_syncMode = SyncMode::None;
}

UsdTranslator::StageTranslator* NauUsdSceneSynchronizer::translator() const
{
    return m_sceneTranslator.get();
}

UsdTranslator::IPrimAdapter::Ptr NauUsdSceneSynchronizer::adapterByPrimPath(const pxr::SdfPath& path) const
{
    if (!m_sceneTranslator || path.IsEmpty()) {
        return nullptr;
    }

    auto rootAdapter = m_sceneTranslator->getRootAdapter();
    if (!rootAdapter) {
        return nullptr;
    }

    std::function<UsdTranslator::IPrimAdapter::Ptr(const UsdTranslator::IPrimAdapter::Ptr&)> findAdapter;
    findAdapter = [&findAdapter, &path](const UsdTranslator::IPrimAdapter::Ptr& adapter) -> UsdTranslator::IPrimAdapter::Ptr {
        if (!adapter) {
            return nullptr;
        }
        if (path == adapter->getPrimPath()) {
            return adapter;
        }

        for (const auto& child : adapter->getChildren()) {
            if (auto found = findAdapter(child.second)) {
                return found;
            }
        }

        return nullptr;
    };

    return findAdapter(rootAdapter);
}

nau::scene::SceneObject::WeakRef NauUsdSceneSynchronizer::sceneObjectByPrimPath(const pxr::SdfPath& path) const
{
    if (auto adapter = adapterByPrimPath(path)) {
        return adapter->getSceneObject();
    }

    return nullptr;
}

void NauUsdSceneSynchronizer::focusOnObject(const pxr::SdfPath& primPath) const
{
    auto adapter = adapterByPrimPath(primPath);
    if (!adapter) {
        NED_ERROR("Focus operation failed");
        return;
    }

    auto viewportManager = Nau::EditorEngine().viewportManager();
    auto viewport = viewportManager ? viewportManager->mainViewport() : nullptr;
    auto controller = viewport ? viewport->controller() : nullptr;

    if (auto compAdapter = asComponentAdapter(adapter)) {
        if (auto comp = compAdapter->getComponent()) {
            if (auto* sceneComp = comp->as<nau::scene::SceneComponent*>()) {
                if (auto editorController = std::dynamic_pointer_cast<NauBaseEditorViewportController>(controller)) {
                    if (auto cameraController = editorController->cameraController()) {
                        cameraController->focusOn(sceneComp->getWorldTransform().getMatrix());
                        return;
                    }
                }
            }
        }
    }

    nau::scene::SceneObject::WeakRef object = adapter->getSceneObject();
    if (object && controller) {
        controller->focusOnObject(object);
    } else {
        NED_ERROR("Focus operation failed");
    }
}

void NauUsdSceneSynchronizer::addBillboard(const pxr::SdfPath& primPath, const std::string& primType) const
{
    std::string normalizePrimType = primType;
    if (const auto sepPos = normalizePrimType.rfind("::"); sepPos != std::string::npos) {
        normalizePrimType = normalizePrimType.substr(sepPos + 2);
    }

    auto type = magic_enum::enum_cast<BillboardTypes>(normalizePrimType).value_or(BillboardTypes::Unrecognized);
    if (!m_billboardIcons.contains(type)) {
        return;
    }

    QTimer::singleShot(200, [this, alive = std::weak_ptr<bool>(m_aliveToken), gen = m_syncGeneration, type, primPath]() {
        if (alive.expired() || gen != m_syncGeneration || !m_sceneTranslator || !m_editorCurrentScene) {
            return;
        }

        if (auto it = m_billboardsByPrim.find(primPath); it != m_billboardsByPrim.end()) {
            if (it->second.billboard) {
                return;
            }
            m_billboardPrimByUid.erase(it->second.billboardUid);
            m_billboardsByPrim.erase(it);
        }

        auto adapter = adapterByPrimPath(primPath);
        if (!adapter) {
            return;
        }

        nau::scene::SceneObject* object = adapter->getSceneObject().get();
        if (!object || object->getActivationState() == nau::scene::ActivationState::Deactivating) {
            return;
        }

        auto& billboardObj = object->addComponent<nau::scene::BillboardComponent>();
        billboardObj.setScale({ 1.0f, 1.0f, 1.0f });
        billboardObj.setTextureRef(eastl::string_view(m_billboardIcons.at(type).c_str()));
        billboardObj.setScreenPercentageSize(0.025f);

        const nau::Uid billboardUid = billboardObj.getUid();
        // WORKAROUND(engine): ComponentAdapter shares the parent's SceneObject, so the billboard
        // is attached at (0,0,0) relative to the parent rather than at the component prim's
        // transform. We flag these billboards to manually sync their position from the USD prim's
        // local transform. Remove when ComponentAdapter creates its own SceneObject.
        const bool tracksPrimTransform = (asComponentAdapter(adapter) != nullptr);

        BillboardEntry entry;
        entry.billboard = nau::scene::ObjectWeakRef<nau::scene::BillboardComponent>(billboardObj);
        entry.billboardUid = billboardUid;
        entry.tracksPrimTransform = tracksPrimTransform;

        m_billboardsByPrim[primPath] = std::move(entry);
        m_billboardPrimByUid[billboardUid] = primPath;

        if (tracksPrimTransform) {
            updateBillboardTransform(primPath);
        }

        NED_DEBUG("Added billboard for prim '{}' (tracksPrimTransform={})", primPath.GetString(), tracksPrimTransform);
    });
}

void NauUsdSceneSynchronizer::onEditorSceneObjectsChanged(const pxr::UsdNotice::ObjectsChanged& notice)
{
    if (m_billboardsByPrim.empty() || !m_editorCurrentScene || !m_sceneTranslator) {
        return;
    }

    std::vector<pxr::SdfPath> pathsToRemove;
    std::vector<pxr::SdfPath> pathsToUpdate;

    const auto enqueueUnique = [](std::vector<pxr::SdfPath>& target, const pxr::SdfPath& path) {
        if (std::find(target.begin(), target.end(), path) == target.end()) {
            target.push_back(path);
        }
    };

    for (const auto& resyncPath : notice.GetResyncedPaths()) {
        if (resyncPath.IsPropertyPath()) {
            const pxr::SdfPath ownerPrimPath = resyncPath.GetPrimPath();
            if (auto it = m_billboardsByPrim.find(ownerPrimPath);
                it != m_billboardsByPrim.end() && it->second.tracksPrimTransform
                && resyncPath.GetName().starts_with("xformOp")) {
                enqueueUnique(pathsToUpdate, ownerPrimPath);
            }
            continue;
        }

        for (const auto& [trackedPath, entry] : m_billboardsByPrim) {
            if (!trackedPath.HasPrefix(resyncPath)) {
                continue;
            }

            const pxr::UsdPrim prim = m_editorCurrentScene->GetPrimAtPath(trackedPath);
            if (!prim || !prim.IsValid() || !prim.IsActive() || !entry.billboard || !entry.billboard->isOperable()) {
                enqueueUnique(pathsToRemove, trackedPath);
            } else if (entry.tracksPrimTransform) {
                enqueueUnique(pathsToUpdate, trackedPath);
            }
        }
    }

    for (const auto& changedPath : notice.GetChangedInfoOnlyPaths()) {
        const pxr::SdfPath primPath = changedPath.GetPrimPath();
        if (auto it = m_billboardsByPrim.find(primPath); it != m_billboardsByPrim.end() && it->second.tracksPrimTransform) {
            if (!changedPath.IsPropertyPath() || changedPath.GetName().starts_with("xformOp")) {
                enqueueUnique(pathsToUpdate, primPath);
            }
        }
    }

    for (const auto& path : pathsToRemove) {
        removeBillboard(path);
    }

    for (const auto& path : pathsToUpdate) {
        updateBillboardTransform(path);
    }
}

// WORKAROUND(engine): Manually reads the USD prim's local transform and applies it to the
// billboard component. This entire method exists because ComponentAdapter doesn't own a
// SceneObject, so the billboard has no natural transform to inherit. Remove when
// ComponentAdapter creates a child SceneObject for the component prim.
void NauUsdSceneSynchronizer::updateBillboardTransform(const pxr::SdfPath& primPath) const
{
    auto it = m_billboardsByPrim.find(primPath);
    if (it == m_billboardsByPrim.end() || !it->second.tracksPrimTransform) {
        return;
    }

    auto& billboard = it->second.billboard;
    if (!billboard || !billboard->isOperable() || !m_editorCurrentScene) {
        return;
    }

    const pxr::UsdPrim prim = m_editorCurrentScene->GetPrimAtPath(primPath);
    if (!prim || !prim.IsValid()) {
        return;
    }

    pxr::UsdGeomXformCache xformCache;
    bool resetsXformStack = false;
    const pxr::GfMatrix4d localTransform = xformCache.GetLocalTransformation(prim, &resetsXformStack);
    const pxr::GfVec3d translation = localTransform.ExtractTranslation();

    billboard->setTranslation({
        static_cast<float>(translation[0]),
        static_cast<float>(translation[1]),
        static_cast<float>(translation[2])
    });
}

void NauUsdSceneSynchronizer::removeBillboard(const pxr::SdfPath& primPath) const
{
    auto it = m_billboardsByPrim.find(primPath);
    if (it == m_billboardsByPrim.end()) {
        return;
    }

    BillboardEntry entry = it->second;
    m_billboardPrimByUid.erase(entry.billboardUid);
    m_billboardsByPrim.erase(it);

    nau::scene::BillboardComponent* billboard = entry.billboard.get();
    if (!billboard || !billboard->isOperable()) {
        return;
    }

    const auto componentState = billboard->getActivationState();
    const auto parentState = billboard->getParentObject().getActivationState();
    if (parentState == nau::scene::ActivationState::Active
        && (componentState == nau::scene::ActivationState::Active || componentState == nau::scene::ActivationState::Inactive)) {
        billboard->destroy();
    }
}

// TODO: Use fast access containers from UsdTranslator with SdfPath-Uid pair, when it will be implemented
pxr::SdfPath NauUsdSceneSynchronizer::primFromSceneObject(const nau::Uid& uid)
{
    if (auto it = m_billboardPrimByUid.find(uid); it != m_billboardPrimByUid.end()) {
        return it->second;
    }

    if (!m_sceneTranslator) {
        return pxr::SdfPath("");
    }

    auto rootAdapter = m_sceneTranslator->getRootAdapter();
    if (!rootAdapter) {
        return pxr::SdfPath("");
    }

    std::function<pxr::SdfPath(UsdTranslator::IPrimAdapter::Ptr)> findPrim;
    findPrim = [this, &findPrim, &uid](UsdTranslator::IPrimAdapter::Ptr adapter) {
        if (!adapter) {
            return pxr::SdfPath("");
        }

        if (!adapter->getPrimPath().IsAbsoluteRootPath()) {
            if (auto compAdapter = asComponentAdapter(adapter)) {
                if (!NauUsdPrimUtils::isPrimComponent(adapter->getPrim())) {
                    if (auto comp = compAdapter->getComponent()) {
                        if (uid == comp->getUid()) {
                            return adapter->getPrimPath();
                        }
                    }
                }
            } else if (adapter->getSceneObject() && uid == adapter->getSceneObject()->getUid()) {
                return adapter->getPrimPath();
            }
        }

        pxr::SdfPath primPath;
        for (const auto& child : adapter->getChildren()) {
            primPath = findPrim(child.second);
            if (!primPath.IsEmpty()) {
                break;
            }
        }

        return primPath;
    };

    return findPrim(rootAdapter);
}

void NauUsdSceneSynchronizer::setDocument(NauDocumentPtr document)
{
    m_document = std::dynamic_pointer_cast<NauUsdDocument>(document);
}

nau::scene::SceneObject::WeakRef NauUsdSceneSynchronizer::sceneObjectByNode(NauDocumentNodeId id) const
{
    if (!m_document || !id) {
        return nullptr;
    }
    return sceneObjectByPrimPath(m_document->pathFromNode(id));
}

NauDocumentNodeId NauUsdSceneSynchronizer::nodeFromSceneObject(const nau::Uid& uid)
{
    if (!m_document) {
        return {};
    }
    pxr::SdfPath path = primFromSceneObject(uid);
    if (path.IsEmpty()) {
        return {};
    }
    return m_document->nodeFromPath(path);
}

void NauUsdSceneSynchronizer::focusOnObject(NauDocumentNodeId id) const
{
    if (!m_document || !id) {
        return;
    }
    focusOnObject(m_document->pathFromNode(id));
}

void NauUsdSceneSynchronizer::addBillboard(NauDocumentNodeId id, const std::string& primType) const
{
    if (!m_document || !id) {
        return;
    }
    addBillboard(m_document->pathFromNode(id), primType);
}


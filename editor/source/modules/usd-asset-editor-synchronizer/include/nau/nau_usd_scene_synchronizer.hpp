// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.
//
// Provides bidirectional synchronization between UsdStage and nau engine scene

#pragma once

#include "nau/nau_usd_scene_synchronizer_config.hpp"
#include "nau/document/nau_document_interface.hpp"
#include "usd_translator/usd_translator.h"

#include "nau/scene/components/billboard_component.h"
#include "nau/scene/internal/scene_listener.h"
#include "nau/scene/internal/scene_manager_internal.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include <EASTL/unique_ptr.h>

class QObject;

namespace UsdProxy
{
    class StageObjectChangedWatcher;
}

namespace nau::editor
{
    class CameraVisuals;
}

// ** NauEngineSceneListener

class NAU_USD_SCENE_SYNCHRONIZER_API NauEngineSceneListener final : public nau::scene::ISceneListener
{
public:
    NauEngineSceneListener(pxr::UsdStageRefPtr editorScene, nau::scene::IScene::WeakRef engineScene);

private:
    void onSceneBegin() override;
    void onSceneEnd() override;
    void onAfterActivatingObjects(eastl::span<const nau::scene::SceneObject*> objects) override;
    void onBeforeDeletingObjects(eastl::span<const nau::scene::SceneObject*> objects) override;
    void onAfterActivatingComponents(eastl::span<const nau::scene::Component*> components) override;
    void onBeforeDeletingComponents(eastl::span<const nau::scene::Component*> components) override;
    void onComponentsChange(eastl::span<const nau::scene::Component*> components) override;

    void onActivateObject(const nau::scene::SceneObject* object);

private:
    std::unordered_map<nau::Uid, pxr::SdfPath> m_objectsMap;

    pxr::UsdStageRefPtr m_editorCurrentScene;
    nau::scene::IScene::WeakRef m_engineCurrentScene;
};


class NauUsdDocument;

// ** NauUsdSceneSynchronizer
// TODO: Make an interface for the scene synchronizer

class NAU_USD_SCENE_SYNCHRONIZER_API NauUsdSceneSynchronizer
{
public:
    enum class SyncMode
    {
        None,
        FromEditor,
        FromEngine
    };

    // TODO: Get the list from the engine
    enum BillboardTypes
    {
        // Lights
        SphereLight,
        DirectionalLightComponent,
        // VFX
        VFXInstance,
        // Camera
        CameraComponent,
        // Audio
        AudioComponentEmitter,
        AudioComponentListener,
        AudioEmitter,

        // In case magic_enim fails to bring a value
        Unrecognized
    };

    NauUsdSceneSynchronizer();
    ~NauUsdSceneSynchronizer();

    void startSyncFromEditorScene(pxr::UsdStageRefPtr editorScene);
    void startSyncFromEngineScene(pxr::UsdStageRefPtr emptyEditorScene, const std::string& coreScenePath);
    void setDocument(NauDocumentPtr document);
    void stopCameraVisuals();
    void setCameraPreviewPrim(const pxr::UsdPrim& prim);
    void setCameraPreviewNode(NauDocumentNodeId id);

    nau::scene::SceneObject::WeakRef sceneObjectByPrimPath(const pxr::SdfPath& path) const;
    nau::scene::SceneObject::WeakRef sceneObjectByNode(NauDocumentNodeId id) const;
    pxr::SdfPath primFromSceneObject(const nau::Uid& uid);
    NauDocumentNodeId nodeFromSceneObject(const nau::Uid& uid);
    pxr::SdfPath primFromCameraMesh(const nau::Uid& uid) const;
    NauDocumentNodeId nodeFromCameraMesh(const nau::Uid& uid) const;
    std::vector<nau::Uid> cameraMeshUidsForPrim(const pxr::SdfPath& path) const;
    std::vector<nau::Uid> cameraMeshUidsForNode(NauDocumentNodeId id) const;

    // TODO: Move to controller
    void focusOnObject(const pxr::SdfPath& primPath) const;
    void focusOnObject(NauDocumentNodeId id) const;
    void addBillboard(const pxr::SdfPath& primPath, const std::string& primType) const;
    void addBillboard(NauDocumentNodeId id, const std::string& primType) const;

    UsdTranslator::StageTranslator* translator() const;

private:
    struct BillboardEntry
    {
        nau::scene::ObjectWeakRef<nau::scene::BillboardComponent> billboard;
        nau::Uid billboardUid;
        // WORKAROUND(engine): ComponentAdapter shares the parent SceneObject, so transform is synced from USD.
        bool tracksPrimTransform = false;
    };

    void startSyncFromEditorSceneInternal(pxr::UsdStageRefPtr editorScene);
    void stopSyncFromEditorSceneInternal();

    void startSyncFromEngineSceneInternal(pxr::UsdStageRefPtr emptyEditorScene, const std::string& editorScene);
    void stopSyncFromEngineSceneInternal();

    void unloadEngineScene();
    void refreshCameraPreview();

    UsdTranslator::IPrimAdapter::Ptr adapterByPrimPath(const pxr::SdfPath& path) const;
    void onEditorSceneObjectsChanged(const pxr::UsdNotice::ObjectsChanged& notice);
    void updateBillboardTransform(const pxr::SdfPath& primPath) const;
    void removeBillboard(const pxr::SdfPath& primPath) const;

private:
    pxr::UsdStageRefPtr m_editorCurrentScene;
    std::shared_ptr<NauUsdDocument> m_document;
    nau::scene::IScene::WeakRef m_engineCurrentScene;

    std::shared_ptr<UsdTranslator::StageTranslator> m_sceneTranslator;
    eastl::unique_ptr<nau::editor::CameraVisuals> m_cameraVisuals;
    std::unique_ptr<UsdProxy::StageObjectChangedWatcher> m_stageWatcher;
    std::unique_ptr<UsdProxy::StageObjectChangedWatcher> m_cameraTransformWatcher;
    std::unique_ptr<QObject> m_billboardTimerContext;
    pxr::SdfPath m_previewSelection;

    std::shared_ptr<NauEngineSceneListener> m_sceneListener;
    nau::scene::SceneListenerRegistration m_sceneListenerReg;

    SyncMode m_syncMode;

    std::unordered_map<BillboardTypes, std::string> m_billboardIcons;
    mutable std::unordered_map<pxr::SdfPath, BillboardEntry, pxr::SdfPath::Hash> m_billboardsByPrim;
    mutable std::unordered_map<nau::Uid, pxr::SdfPath> m_billboardPrimByUid;
    std::shared_ptr<bool> m_aliveToken;
    uint64_t m_syncGeneration = 0;
};

// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau_camera_visuals.hpp"
#include "nau_camera_preview_layout.hpp"

#include "nau_camera_transform.hpp"
#include "pxr/usd/usdGeom/xformCache.h"

#include <utility>

#include "nau/graphics/core_graphics.h"
#include "nau/render/render_window.h"
#include "nau/scene/scene_factory.h"
#include "nau/scene/scene_manager.h"
#include "nau/scene/scene_object.h"
#include "nau/service/service_provider.h"

namespace nau::editor
{
    CameraVisuals::CameraVisuals(scene::IScene& scene, PrimResolver primResolver) :
        m_scene(scene),
        m_primResolver(std::move(primResolver))
    {
        for (const scene::Component* component : scene.getRoot().getComponents(true))
        {
            trackCamera(*component);
        }
        m_registration = getServiceProvider().get<scene::ISceneManagerInternal>().addSceneListener(*this);
    }

    async::Task<> CameraVisuals::activate()
    {
        scene::IWorld* const world = m_scene ? m_scene->getWorld() : nullptr;
        if (!world)
        {
            co_return;
        }

        scene::IScene::Ptr visualScene = getServiceProvider().get<scene::ISceneFactory>().createEmptyScene();
        visualScene->setName("Editor camera visuals");
        for (auto& [uid, visual] : m_visuals)
        {
            if (visual.camera)
            {
                visualScene->getRoot().attachChild(createVisual(visual));
            }
        }
        m_visualScene = co_await world->addScene(eastl::move(visualScene));
        m_running = static_cast<bool>(m_visualScene);
    }

    async::Task<> CameraVisuals::shutdown()
    {
        m_running = false;
        setPreviewCamera({});
        m_registration.reset();
        for (auto& [uid, visual] : m_visuals)
        {
            if (visual.activation)
            {
                co_await visual.activation;
            }
        }
        if (m_visualScene)
        {
            getServiceProvider().get<scene::ISceneManager>().deactivateScene(m_visualScene);
            m_visualScene = nullptr;
        }
        m_visuals.clear();
        m_editorBillboards.clear();
    }

    Uid CameraVisuals::cameraUidForMesh(Uid meshUid) const
    {
        for (const auto& [uid, visual] : m_visuals)
        {
            if (visual.camera && visual.mesh && visual.mesh->getUid() == meshUid)
            {
                return uid;
            }
        }
        return NullUid;
    }

    Uid CameraVisuals::meshUidForCamera(Uid cameraUid) const
    {
        const auto visual = m_visuals.find(cameraUid);
        return visual != m_visuals.end() && visual->second.camera && visual->second.mesh
                   ? visual->second.mesh->getUid()
                   : NullUid;
    }

    void CameraVisuals::setPreviewCamera(std::function<PreviewCamera()> resolver)
    {
        m_resolvePreviewCamera = std::move(resolver);
        updatePreview();
    }

    void CameraVisuals::trackEditorBillboard(scene::BillboardComponent& billboard)
    {
        m_editorBillboards.emplace_back(billboard);
        m_previewDirty = true;
    }

    void CameraVisuals::updatePreview()
    {
        const auto [uid, worldPose] = m_running && m_resolvePreviewCamera ? m_resolvePreviewCamera() : PreviewCamera{};
        const auto visual = m_visuals.find(uid);
        const bool hasCamera = visual != m_visuals.end() && visual->second.camera;
        if (!hasCamera && !m_previewCameraUid)
        {
            return;
        }
        auto* graphics = getServiceProvider().find<ICoreGraphics>();
        auto window = graphics ? graphics->getDefaultRenderWindow().acquire() : nullptr;
        if (!window)
        {
            return;
        }

        QRect rect;
        if (hasCamera)
        {
            int32_t width = 0, height = 0;
            window->getViewportSize(width, height);
            rect = cameraPreviewRect(width, height);
        }
        if (rect.isEmpty())
        {
            if (m_previewCameraUid)
            {
                window->setCameraPreview(std::nullopt);
                m_previewCameraUid = NullUid;
            }
            return;
        }

        if (uid == m_previewCameraUid && rect == m_previewRect && worldPose == m_submittedPose && !m_previewDirty)
        {
            return;
        }

        render::CameraPreview preview{uid, {}, worldPose, CameraPreviewRenderWidth, CameraPreviewRenderHeight,
                                      rect.x(), rect.y(), rect.width(), rect.height()};
        preview.excludedComponents.reserve(m_visuals.size() + m_editorBillboards.size());
        for (const auto& [cameraUid, cameraVisual] : m_visuals)
        {
            if (cameraVisual.mesh)
            {
                preview.excludedComponents.push_back(cameraVisual.mesh->getUid());
            }
        }
        for (const auto& billboard : m_editorBillboards)
        {
            if (billboard)
            {
                preview.excludedComponents.push_back(billboard->getUid());
            }
        }
        window->setCameraPreview(std::move(preview));
        m_previewCameraUid = uid;
        m_previewRect = rect;
        m_submittedPose = worldPose;
        m_previewDirty = false;
    }

    scene::SceneObject::Ptr CameraVisuals::createVisual(Visual& visual)
    {
        scene::SceneObject::Ptr object = getServiceProvider().get<scene::ISceneFactory>().createSceneObject<scene::StaticMeshComponent>();
        object->setName("Editor camera mesh");
        scene::StaticMeshComponent& mesh = object->getRootComponent<scene::StaticMeshComponent>();
        visual.mesh = mesh;
        m_previewDirty = true;
        mesh.setMeshGeometry(StaticMeshAssetRef("file:/editor_camera/SM_EditorCamera_Nau.gltf+[mesh/0]"));
        mesh.setMaterial(MaterialAssetRef("file:/editor_camera/M_EditorCamera_Nau.nmat_inst_json"));
        mesh.setCastShadow(false);
        updateTransform(visual);
        return object;
    }

    void CameraVisuals::trackCamera(const scene::Component& component)
    {
        if (component.getParentObject().getScene() != m_scene.get())
        {
            return;
        }
        if (component.is<scene::CameraComponent>())
        {
            auto* active = getServiceProvider().get<scene::ISceneManagerInternal>().findComponent(component.getUid());
            if (active != &component)
            {
                return;
            }
            Visual& visual = m_visuals[component.getUid()];
            if (visual.camera.get() != active)
            {
                // A replacement can reuse the UID while the old mesh is still activating.
                visual.camera = *active->as<scene::CameraComponent*>();
                visual.prim = {};
                visual.dirty = true;
            }
        }
    }

    void CameraVisuals::updateTransform(Visual& visual)
    {
        if (!visual.prim && m_primResolver)
        {
            visual.prim = m_primResolver(*visual.camera);
        }
        const math::Transform transform = visual.prim
            ? cameraTransformFromMatrix(pxr::UsdGeomXformCache().GetLocalToWorldTransform(visual.prim))
            : visual.camera->getWorldTransform();
        visual.mesh->setWorldTransform(transform);
        visual.dirty = false;
    }

    void CameraVisuals::updateCameraPrim(const scene::Component& camera, const pxr::UsdPrim& prim)
    {
        auto entry = m_visuals.find(camera.getUid());
        if (entry == m_visuals.end() || entry->second.camera.get() != &camera)
        {
            return;
        }
        Visual& visual = entry->second;
        visual.prim = prim;
        visual.dirty = true;
        if (m_running && visual.mesh && (!visual.activation || visual.activation.isReady()))
        {
            updateTransform(visual);
        }
    }

    void CameraVisuals::updateVisuals()
    {
        for (auto visualEntry = m_visuals.begin(); visualEntry != m_visuals.end();)
        {
            Visual& visual = visualEntry->second;
            if (visual.activation)
            {
                if (!visual.activation.isReady())
                {
                    ++visualEntry;
                    continue;
                }
                visual.activation = {};
            }
            if (!visual.camera)
            {
                if (visual.mesh)
                {
                    visual.mesh->getParentObject().destroy();
                }
                visualEntry = m_visuals.erase(visualEntry);
                m_previewDirty = true;
                continue;
            }

            if (!visual.mesh)
            {
                if (m_visualScene)
                {
                    visual.activation = m_visualScene->getRoot().attachChildAsync(createVisual(visual));
                }
            }
            else if (visual.dirty)
            {
                updateTransform(visual);
            }
            ++visualEntry;
        }
    }

    void CameraVisuals::onSceneBegin()
    {
    }

    void CameraVisuals::onSceneEnd()
    {
        if (m_running)
        {
            updateVisuals();
            if (eastl::erase_if(m_editorBillboards, [](const auto& billboard) { return !billboard; }))
            {
                m_previewDirty = true;
            }
            updatePreview();
        }
    }

    void CameraVisuals::onAfterActivatingObjects(eastl::span<const scene::SceneObject*> objects)
    {
        for (const scene::SceneObject* object : objects)
        {
            for (const scene::Component* component : object->getComponents(true))
            {
                trackCamera(*component);
            }
        }
    }

    void CameraVisuals::onBeforeDeletingObjects(eastl::span<const scene::SceneObject*> objects)
    {
        for (const scene::SceneObject* object : objects)
        {
            for (const scene::Component* component : object->getComponents(true))
            {
                if (auto visual = m_visuals.find(component->getUid()); visual != m_visuals.end() && visual->second.camera.get() == component)
                {
                    // keep proxy alive until its graphics activation finishes
                    visual->second.camera = nullptr;
                }
            }
        }
    }

    void CameraVisuals::onAfterActivatingComponents(eastl::span<const scene::Component*> components)
    {
        for (const scene::Component* component : components)
        {
            trackCamera(*component);
        }
    }

    void CameraVisuals::onBeforeDeletingComponents(eastl::span<const scene::Component*> components)
    {
        for (const scene::Component* component : components)
        {
            if (auto visual = m_visuals.find(component->getUid()); visual != m_visuals.end() && visual->second.camera.get() == component)
            {
                visual->second.camera = nullptr;
            }
        }
    }

    void CameraVisuals::onComponentsChange(eastl::span<const scene::Component*> components)
    {
        for (const scene::Component* component : components)
        {
            auto entry = m_visuals.find(component->getUid());
            // Bound meshes already follow USD notices, including changes to ancestors.
            if (entry != m_visuals.end() && entry->second.camera.get() == component && !entry->second.prim)
            {
                entry->second.dirty = true;
            }
        }
    }
}  // namespace nau::editor

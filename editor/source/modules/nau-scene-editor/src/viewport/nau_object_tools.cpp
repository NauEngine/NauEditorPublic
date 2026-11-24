// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau_object_tools.hpp"
#include "nau_transform_tools.hpp"
#include "nau/nau_constants.hpp"
#include "nau/math/nau_matrix_math.hpp"
#include "nau/math/math.h"
#include "nau/gizmo/nau_camera_gizmo.hpp"
#include "nau/gizmo/nau_directional_light_gizmo.hpp"
#include "nau/NauComponentSchema/nauComponent.h"

#include "nau/utils/nau_usd_editor_utils.hpp"
#include "nau/document-usd/nau_usd_selection_utils.hpp"
#include "usd_proxy/usd_prim_proxy.h"

#include <pxr/base/gf/frustum.h>
#include <pxr/usd/usdGeom/camera.h>
#include <algorithm>


// ** NauObjectTools

NauObjectTools::NauObjectTools(NauDocumentSelectionContainerPtr container)
        : m_applyDeltaCallbackId(), m_stoppedUsingCallbackId(), m_container(container)
{
    init();
}

NauObjectTools::~NauObjectTools() noexcept
{
    terminate();
}

void NauObjectTools::handleMouseInput(QMouseEvent* mouseEvent, float dpi)
{
    for (auto& gizmo: m_gizmos) {
        gizmo->handleMouseInput(mouseEvent, dpi);
    }
}

bool NauObjectTools::isUsing() const
{
    for (auto& gizmo: m_gizmos) {
        if (gizmo->isUsing()) {
            return true;
        }
    }
    return false;
}

void NauObjectTools::updateBasis()
{
    if (!m_container || !m_container->document()) {
        return;
    }
    const auto& selection = m_container->selection();
    if (selection.empty()) {
        return;
    }
    auto primTransform = m_container->document()->worldTransform(selection.back());
    const nau::math::mat4 transform = NauUsdEditorMathUtils::docMatrixToNauMatrix(primTransform);
    for (auto& gizmo: m_gizmos) {
        if (gizmo->isActive()) {
            gizmo->setBasis(transform);
        }
    }
}

nau::math::mat4 NauObjectTools::transform(const nau::math::mat4& transform, const nau::math::vec3& delta) const
{
    nau::math::mat4 newTransform = transform;
    newTransform.setCol3({
        std::clamp(newTransform[3][0] + delta.getX(), NAU_POSITION_MIN_LIMITATION, NAU_POSITION_MAX_LIMITATION),
        std::clamp(newTransform[3][1] + delta.getY(), NAU_POSITION_MIN_LIMITATION, NAU_POSITION_MAX_LIMITATION),
        std::clamp(newTransform[3][2] + delta.getZ(), NAU_POSITION_MIN_LIMITATION, NAU_POSITION_MAX_LIMITATION),
        newTransform[3][3]
    });

    return newTransform;
}

void NauObjectTools::applyDeltaToSelection(nau::math::vec3 delta)
{
    if (!m_container || !m_container->document()) {
        return;
    }
    auto doc = m_container->document();
    for (auto selected: m_container->selection()) {
        auto primTransform = doc->worldTransform(selected);
        const nau::math::mat4 oldTransform = NauUsdEditorMathUtils::docMatrixToNauMatrix(primTransform);
        const NauDocumentMat4 newTransform = NauUsdEditorMathUtils::nauMatrixToDocMatrix(transform(oldTransform, delta));
        doc->setWorldTransform(selected, newTransform);
    }
}

void NauObjectTools::init()
{
    if (m_container && m_container->document()) {
        const auto& selection = m_container->selection();
        for (auto& gizmo: m_gizmos) {
            if (!selection.empty()) {
                auto primTransform = m_container->document()->worldTransform(selection.back());
                const nau::math::mat4 transform = NauUsdEditorMathUtils::docMatrixToNauMatrix(primTransform);
                gizmo->activate(transform);
            }
        }
    }

    for (auto& gizmo: m_gizmos) {
        m_startedUsingCallbackId = gizmo->startedUsing.addCallback([this]() {
            startUse();
        });

        // Called on every gizmo update, doesn't generate an undo step
        m_applyDeltaCallbackId = gizmo->deltaUpdated.addCallback([this](nau::math::vec3 delta) {
            applyDeltaToSelection(delta);
        });

        // Called at the end of gizmo interactions, generates an undo step
        m_stoppedUsingCallbackId = gizmo->stoppedUsing.addCallback([this]() {
            stopUse();
        });
    }

    auto selectionChangedLambda = [this](const NauDocumentSelection& selection) {
        onSelectionChanged(selection);
    };
    m_selectionChangedCallbackId = m_container->selectionChangedDelegate.addCallback(selectionChangedLambda);

    m_transformToolCallbackId = NauTransformTool::StopUsingDelegate.addCallback(
            [this](const NauDocumentNodeId& nodeId,
                   const NauDocumentMat4& originalTransform,
                   const NauDocumentMat4& newTransform)
            {
                const nau::math::mat4 transform = NauUsdEditorMathUtils::docMatrixToNauMatrix(newTransform);
                for (auto& gizmo: m_gizmos) {
                    gizmo->setBasis(transform);
                }
            });
}

void NauObjectTools::terminate()
{
    NauTransformTool::StopUsingDelegate.deleteCallback(m_transformToolCallbackId);
    for (auto& gizmo: m_gizmos) {
        gizmo->deactivate();
        gizmo->startedUsing.deleteCallback(m_startedUsingCallbackId);
        gizmo->deltaUpdated.deleteCallback(m_applyDeltaCallbackId);
        gizmo->stoppedUsing.deleteCallback(m_stoppedUsingCallbackId);
        m_container->selectionChangedDelegate.deleteCallback(m_selectionChangedCallbackId);
    }
}

void NauObjectTools::startUse()
{
    m_originalSelectedObjectsTransform.clear();
    if (!m_container || !m_container->document()) {
        return;
    }
    auto doc = m_container->document();
    for (auto selected: m_container->selection()) {
        auto valOpt = doc->property(selected, std::string(NauDocumentPropertyKeys::transform));
        if (valOpt && std::holds_alternative<NauDocumentMat4>(*valOpt)) {
            m_originalSelectedObjectsTransform[selected] = std::get<NauDocumentMat4>(*valOpt);
        } else {
            m_originalSelectedObjectsTransform[selected] = NauDocumentMat4{};
        }
    }
}

void NauObjectTools::stopUse()
{
    m_originalSelectedObjectsTransform.clear();
}

void NauObjectTools::onSelectionChanged(const NauDocumentSelection& selection)
{
    for (auto& gizmo: m_gizmos) {
        gizmo->deactivate();
    }
    m_gizmos.clear();
    if (!selection.empty()) {
        createObjectGizoms(selection.back());
    }
    if (m_container && m_container->document() && !selection.empty()) {
        auto primTransform = m_container->document()->worldTransform(selection.back());
        const nau::math::mat4 transform = NauUsdEditorMathUtils::docMatrixToNauMatrix(primTransform);
        for (auto& gizmo: m_gizmos) {
            gizmo->activate(transform);
        }
    }
}

void NauObjectTools::createObjectGizoms(NauDocumentNodeId id)
{
    if (!m_container || !m_container->document()) {
        return;
    }
    auto doc = m_container->document();
    constexpr std::string_view CAMERA_TYPE = "nau::scene::CameraComponent";
    constexpr std::string_view DIRECTIONAL_LIGHT_TYPE = "nau::scene::DirectionalLightComponent";

    auto infoOpt = doc->nodeInfo(id);
    std::string typeName = infoOpt ? infoOpt->typeName : "";

    if (typeName == CAMERA_TYPE) {
        addCameraGizmo(id);
        return;
    }

    if (typeName == DIRECTIONAL_LIGHT_TYPE) {
        m_gizmos.emplace_back(std::make_unique<NauDirectionalLightGizmo>());
    }

    for (auto child: doc->components(id)) {
        auto childInfoOpt = doc->nodeInfo(child);
        typeName = childInfoOpt ? childInfoOpt->typeName : "";
        if (typeName == CAMERA_TYPE) {
            addCameraGizmo(child);
            return;
        }
        if (typeName == DIRECTIONAL_LIGHT_TYPE) {
            m_gizmos.emplace_back(std::make_unique<NauDirectionalLightGizmo>());
            break;
        }
    }
}

void NauObjectTools::addCameraGizmo(NauDocumentNodeId id)
{
    auto container = m_container;
    auto getCameraParams = [container, id]() -> std::vector<nau::math::Point3> {
        float fovValue = 60.f;
        float nearValue = 0.f;
        float farValue = 1000.f;

        if (container && container->document()) {
            auto doc = container->document();
            NauDocumentNodeId camId = id;
            constexpr std::string_view CAMERA_TYPE = "nau::scene::CameraComponent";
            auto infoOpt = doc->nodeInfo(id);
            if (infoOpt && infoOpt->typeName != CAMERA_TYPE) {
                for (auto comp : doc->components(id)) {
                    auto compInfoOpt = doc->nodeInfo(comp);
                    if (compInfoOpt && compInfoOpt->typeName == CAMERA_TYPE) {
                        camId = comp;
                        break;
                    }
                }
            }
            if (auto v = doc->property(camId, "FieldOfView")) {
                if (const auto* val = std::get_if<double>(&*v)) fovValue = static_cast<float>(*val);
            }
            if (auto v = doc->property(camId, "ClipFarPlane")) {
                if (const auto* val = std::get_if<double>(&*v)) farValue = static_cast<float>(*val);
            }
            if (auto v = doc->property(camId, "ClipNearPlane")) {
                if (const auto* val = std::get_if<double>(&*v)) nearValue = static_cast<float>(*val);
            }
        }

        pxr::GfCamera camera;
        camera.SetClippingRange({nearValue, farValue});
        camera.SetPerspectiveFromAspectRatioAndFieldOfView(16.f / 9.f, fovValue, pxr::GfCamera::FOVHorizontal);

        const std::vector<pxr::GfVec3d> frustumPoints = camera.GetFrustum().ComputeCorners();
        std::vector<nau::math::Point3> frustumPointsNew;
        frustumPointsNew.reserve(frustumPoints.size());
        for (const auto& point: frustumPoints) {
            frustumPointsNew.emplace_back(point[0], point[1], point[2]);
        }
        return frustumPointsNew;
    };
    auto&& gizmo = std::make_unique<NauCameraGizmo>(std::move(getCameraParams()));
    gizmo->setCallback(getCameraParams);
    m_gizmos.emplace_back(std::move(gizmo));
}

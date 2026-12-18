// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#include "nau_camera_transform.hpp"
#include <gtest/gtest.h>

namespace nau::editor
{
    namespace
    {
        pxr::GfMatrix4d cameraMatrix(const pxr::GfVec3d& scale)
        {
            pxr::GfMatrix4d pose(1.0);
            pose.SetRotate(pxr::GfRotation(pxr::GfVec3d(1, 2, 3), 57));
            pose.SetTranslateOnly(pxr::GfVec3d(7, -3, 11));
            return pxr::GfMatrix4d(1.0).SetScale(scale) * pose;
        }

        void expectRoundTrip(const pxr::GfVec3d& scale)
        {
            const auto source = cameraMatrix(scale);
            const auto matrix = cameraTransformFromMatrix(source).getMatrix();
            for (int axis = 0; axis < 4; ++axis)
            {
                for (int element = 0; element < 4; ++element)
                {
                    EXPECT_NEAR(float(matrix.getCol(axis)[element]), source[axis][element], 1e-5);
                }
            }
        }
    }

    TEST(CameraTransform, rotationAndTranslation) { expectRoundTrip({1, 1, 1}); }
    TEST(CameraTransform, nonUniformScale) { expectRoundTrip({2, 3, 5}); }
    TEST(CameraTransform, reflectedAxis) { expectRoundTrip({2, -3, 5}); }
    TEST(CameraTransform, oneCollapsedAxis) { expectRoundTrip({2, 0, 5}); }
    TEST(CameraTransform, twoCollapsedAxes) { expectRoundTrip({0, 3, 0}); }

    TEST(CameraTransform, allCollapsedAxes)
    {
        expectRoundTrip({0, 0, 0});
        const auto rotation = cameraTransformFromMatrix(cameraMatrix({0, 0, 0})).getRotation();
        EXPECT_FLOAT_EQ(float(rotation.getW()), 1.0f);
    }

    TEST(CameraTransform, shearPreservesTranslationAndProducesUnitRotation)
    {
        auto source = cameraMatrix({1, 1, 1});
        source.SetRow3(1, source.GetRow3(1) + 0.75 * source.GetRow3(0));
        const auto transform = cameraTransformFromMatrix(source);
        const auto& position = transform.getTranslation();
        EXPECT_FLOAT_EQ(float(position.getX()), 7.0f);
        EXPECT_FLOAT_EQ(float(position.getY()), -3.0f);
        EXPECT_FLOAT_EQ(float(position.getZ()), 11.0f);
        EXPECT_NEAR(float(norm(transform.getRotation())), 1.0f, 1e-5);
        EXPECT_NEAR(float(transform.getScale().getY()), 1.25f, 1e-5);
    }
}

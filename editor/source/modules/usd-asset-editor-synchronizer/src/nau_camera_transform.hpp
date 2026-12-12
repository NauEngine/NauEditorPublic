// Copyright 2024 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.

#pragma once

#include "nau/math/transform.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/rotation.h"

namespace nau::editor
{
    inline nau::math::Transform cameraTransformFromMatrix(const pxr::GfMatrix4d& matrix)
    {
        const pxr::GfVec3d translation = matrix.ExtractTranslation();
        pxr::GfVec3d scale;
        pxr::GfMatrix4d rotationMatrix(1.0);
        int axisCount = 0;
        int lastAxis = 0;
        for (int axis = 0; axis < 3; ++axis)
        {
            const pxr::GfVec3d row = matrix.GetRow3(axis);
            scale[axis] = row.GetLength();
            if (scale[axis] > 0.0)
            {
                rotationMatrix.SetRow3(axis, row / scale[axis]);
                ++axisCount;
                lastAxis = axis;
            }
        }

        pxr::GfQuatd rotation(1.0);
        if (axisCount >= 2)
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                if (scale[axis] == 0.0)
                {
                    rotationMatrix.SetRow3(axis, pxr::GfCross(rotationMatrix.GetRow3((axis + 1) % 3), rotationMatrix.GetRow3((axis + 2) % 3)).GetNormalized());
                }
            }
            if (rotationMatrix.GetDeterminant3() < 0.0)
            {
                rotationMatrix.SetRow3(0, -rotationMatrix.GetRow3(0));
                scale[0] = -scale[0];
            }
            rotationMatrix.Orthonormalize(false);
            rotation = rotationMatrix.ExtractRotationQuat().GetNormalized();
        }
        else if (axisCount == 1)
        {
            rotation = pxr::GfRotation(pxr::GfVec3d::Axis(lastAxis), rotationMatrix.GetRow3(lastAxis)).GetQuat();
        }

        const pxr::GfVec3d imaginary = rotation.GetImaginary();
        return nau::math::Transform(
            {static_cast<float>(imaginary[0]), static_cast<float>(imaginary[1]), static_cast<float>(imaginary[2]), static_cast<float>(rotation.GetReal())},
            {static_cast<float>(translation[0]), static_cast<float>(translation[1]), static_cast<float>(translation[2])},
            {static_cast<float>(scale[0]), static_cast<float>(scale[1]), static_cast<float>(scale[2])});
    }
}

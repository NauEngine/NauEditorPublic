// Copyright 2026 N-GINN LLC. All rights reserved.
// Use of this source code is governed by a BSD-3 Clause license that can be found in the LICENSE file.
//
// Property value type of the editor document interface: a closed set of value types converted by backends.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <variant>


// ** NauDocumentVec2, NauDocumentVec3, NauDocumentVec4
//
// Double precision on purpose: values read from the USD backend must survive a round trip unchanged.

struct NauDocumentVec2
{
    double x = 0.0;
    double y = 0.0;

    bool operator==(const NauDocumentVec2&) const = default;
};

struct NauDocumentVec3
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    bool operator==(const NauDocumentVec3&) const = default;
};

struct NauDocumentVec4
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 0.0;

    bool operator==(const NauDocumentVec4&) const = default;
};


// ** NauDocumentIVec2, NauDocumentIVec3, NauDocumentIVec4

struct NauDocumentIVec2
{
    int32_t x = 0;
    int32_t y = 0;

    bool operator==(const NauDocumentIVec2&) const = default;
};

struct NauDocumentIVec3
{
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;

    bool operator==(const NauDocumentIVec3&) const = default;
};

struct NauDocumentIVec4
{
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;
    int32_t w = 0;

    bool operator==(const NauDocumentIVec4&) const = default;
};


// ** NauDocumentColor4
//
// Linear RGBA, components usually in [0, 1].

struct NauDocumentColor4
{
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double a = 1.0;

    bool operator==(const NauDocumentColor4&) const = default;
};


// ** NauDocumentMat4
//
// Row-major 4x4 matrix with the translation in the last row (row vectors), the same layout as GfMatrix4d.

struct NauDocumentMat4
{
    std::array<double, 16> values = {
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        0.0, 0.0, 0.0, 1.0
    };

    bool operator==(const NauDocumentMat4&) const = default;
};


// ** NauDocumentAssetRef
//
// Reference to an asset ("uid:<uid>" or document-relative path) and an optional sub-asset path (empty for whole-asset properties).

struct NauDocumentAssetRef
{
    std::string asset;
    std::string subAsset;

    bool operator==(const NauDocumentAssetRef&) const = default;
};


// ** NauDocumentValue
//
// Integers and floats are widened (int64_t, double); the backend narrows them on write using the property descriptor.

using NauDocumentValue = std::variant<
    bool,
    int64_t,
    double,
    std::string,
    NauDocumentVec2,
    NauDocumentVec3,
    NauDocumentVec4,
    NauDocumentIVec2,
    NauDocumentIVec3,
    NauDocumentIVec4,
    NauDocumentColor4,
    NauDocumentMat4,
    NauDocumentAssetRef
>;


// ** NauDocumentValueType
//
// Stored property type determining the active NauDocumentValue alternative. Unsupported properties have no value at the interface.

enum class NauDocumentValueType
{
    Unsupported,
    Bool,
    Int,
    Float,
    Double,
    String,
    Double2,
    Double3,
    Double4,
    Int2,
    Int3,
    Int4,
    Color4,
    Matrix4,
    Asset
};

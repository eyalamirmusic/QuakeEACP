#pragma once

// GPU vertex animation and skinning in eacp's shader EDSL (Phase 5c): what
// USE_VERTEX_ANIMATION and USE_BONE_ANIMATION add to generic_vp, lightall_vp
// and fogpass_vp.
//
// The EDSL feeds one per-vertex stream, slot 0, and has no integer vertex
// attributes nor uniform arrays (plan.md G11, G12). So what GL reads as a
// second position stream (attr_Position2 ...) or as bone-index attributes and
// a u_BoneMatrix[] array, these read out of storage buffers by vertexId():
//
//   - frames: the static geometry's side buffer, QEACP_FRAME_RECORDS float4s
//     per vertex per frame (position, normal, tangent), frame-major. The draw
//     says which two frames (animation.xy, each frame * vertices) and how far
//     between them (animation.z, u_VertexLerp).
//   - skin: the static geometry's side buffer, QEACP_SKIN_RECORDS float4s per
//     vertex (the four bone indexes as floats, the four weights).
//   - bones: the draw's, streamed, QEACP_BONE_RECORDS float4s per bone (the
//     rows of its 3x4 matrix, which is what IQM computes).
//
// vertexId() is the index the draw fetched: static geometry is drawn with its
// own indices and no base vertex, so it is the vao's vertex number on every
// backend.

#include "tr_eacp_bridge.h"

#include <eacp/GPU/GPU.h>

namespace QEACP::Shaders::Animation
{
using namespace eacp;
using namespace eacp::GPU;

static_assert(QEACP_FRAME_RECORDS == 3 && QEACP_SKIN_RECORDS == 2 && QEACP_BONE_RECORDS == 3,
              "the record reads below are written for these sizes");

// One vertex's two frames, mixed as the GLSL mixes attr_Position and
// attr_Position2: mix(a, b, u_VertexLerp), spelled a + (b - a) * lerp as the
// CPU gather does (tr_rhi_eacp.c), so both paths compute the same thing.
struct Frames
{
    Frames(const InputBuffer& frames, const UInt& vertex, const Float4& animation)
        : current((toUInt(animation.x()) + vertex) * 3u)
        , old((toUInt(animation.y()) + vertex) * 3u)
        , lerp(animation.z())
        , buffer(frames)
    {
    }

    Float3 position() const { return mixed(0u).xyz(); }
    Float3 normal() const { return mixed(1u).xyz(); }

    // lightall_vp mixes the tangent's xyz; its w (the bitangent's sign) is the
    // current frame's
    Float4 tangent() const
    {
        auto a = buffer.read4(current + 2u);
        auto b = buffer.read4(old + 2u);
        return float4(a.xyz() + (b.xyz() - a.xyz()) * lerp, a.w());
    }

private:
    Float4 mixed(unsigned record) const
    {
        auto a = buffer.read4(current + record);
        auto b = buffer.read4(old + record);
        return a + (b - a) * lerp;
    }

    UInt current;
    UInt old;
    Float lerp;
    const InputBuffer& buffer;
};

// vtxMat = sum of u_BoneMatrix[index] * weight over the four influences, kept
// as its three rows (the fourth is (0, 0, 0, 1) for every IQM bone and stays
// so under weights that sum to one).
struct Skin
{
    Skin(const InputBuffer& skin, const InputBuffer& bones, const UInt& vertex)
        : row0(blendRow(skin, bones, vertex, 0u))
        , row1(blendRow(skin, bones, vertex, 1u))
        , row2(blendRow(skin, bones, vertex, 2u))
    {
    }

    // vec3(vtxMat * vec4(attr_Position, 1.0))
    Float3 position(const Float3& p) const
    {
        auto at = float4(p, 1.f);
        return float3(dot(row0, at), dot(row1, at), dot(row2, at));
    }

    // normalize(nrmMat * v), nrmMat = mat3(cross(c1, c2), cross(c2, c0),
    // cross(c0, c1)) over vtxMat's first three columns
    Float3 direction(const Float3& v) const
    {
        auto c0 = float3(row0.x(), row1.x(), row2.x());
        auto c1 = float3(row0.y(), row1.y(), row2.y());
        auto c2 = float3(row0.z(), row1.z(), row2.z());

        return normalize(cross(c1, c2) * v.x() + cross(c2, c0) * v.y() + cross(c0, c1) * v.z());
    }

private:
    static Float4 blendRow(const InputBuffer& skin,
                           const InputBuffer& bones,
                           const UInt& vertex,
                           unsigned row)
    {
        auto indexes = skin.read4(vertex * 2u);
        auto weights = skin.read4(vertex * 2u + 1u);

        auto bone = [&](const Float& index) { return bones.read4(toUInt(index) * 3u + row); };

        return bone(indexes.x()) * weights.x() + bone(indexes.y()) * weights.y()
               + bone(indexes.z()) * weights.z() + bone(indexes.w()) * weights.w();
    }

    Float4 row0;
    Float4 row1;
    Float4 row2;
};
} // namespace QEACP::Shaders::Animation

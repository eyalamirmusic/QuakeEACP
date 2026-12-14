#pragma once

// Q3 shader-stage arithmetic in eacp's shader EDSL (Phase 5b): the pieces the
// GLSL programs share, written once as free C++ functions over EDSL handles
// (plan.md section 4, "Permutations as composition"). Each is the GLSL
// function it is named after; a program calls the ones its permutation bits
// ask for while define() records its graph, so a function a program does not
// call is not in its shader at all.
//
// Where the GLSL branches on a uniform (u_DeformGen, u_TCGen0, u_ColorGen,
// u_AlphaGen), the EDSL computes the arms and selects, on uniforms holding
// the same values (or 1/0 flags the C half derives from them). Every arm is
// kept finite - a normalize of a zero vector is guarded - because the arm
// select does not take is still evaluated.

#include "tr_eacp_bridge.h"

#include <eacp/GPU/GPU.h>

#include <optional>

namespace QEACP::Shaders::Stages
{
using namespace eacp;
using namespace eacp::GPU;

constexpr float pi = 3.14159265358979323846f;
constexpr float twoPi = 2.f * pi;

// value == k for a uniform that holds a small integer as a float
inline Bool is(const Float& value, int k)
{
    return abs(value - (float) k) < 0.5f;
}

// normalize(v), with a zero vector staying (nearly) zero rather than NaN
inline Float3 safeNormalize(const Float3& v)
{
    return v * rsqrt(max(dot(v, v), 1e-20f));
}

// The two spellings of DeformPosition. generic_vp.glsl's has no early return
// for DGEN_NONE and squares as sign(fract(0.5 - v)); fogpass_vp.glsl's and
// dlight_vp.glsl's return the position unchanged for DGEN_NONE and square as
// sign(0.5 - fract(v)).
enum class DeformDialect
{
    Generic,
    FogDlight
};

// DeformPosition: deform = (u_DeformGen, u_Time, spread, -), params =
// u_DeformParams[0..3] (base, amplitude, phase, frequency).
inline Float3 deformPosition(const Float3& position,
                             const Float3& normal,
                             const Float2& st,
                             const Float4& deform,
                             const Float4& params,
                             DeformDialect dialect)
{
    auto gen = deform.x();
    auto spread = deform.z();

    auto phase = select(is(gen, QEACP_DGEN_BULGE),
                        params.z() * st.x(),
                        params.z() + dot(position, float3(spread, spread, spread)));

    auto value = phase + deform.y() * params.w();

    auto square = dialect == DeformDialect::Generic ? sign(fract(0.5f - value))
                                                    : sign(0.5f - fract(value));

    auto func = select(
        is(gen, QEACP_DGEN_WAVE_SIN),
        sin(value * twoPi),
        select(is(gen, QEACP_DGEN_WAVE_SQUARE),
               square,
               select(is(gen, QEACP_DGEN_WAVE_TRIANGLE),
                      abs(fract(value + 0.75f) - 0.5f) * 4.f - 1.f,
                      select(is(gen, QEACP_DGEN_WAVE_SAWTOOTH),
                             fract(value),
                             select(is(gen, QEACP_DGEN_WAVE_INVERSE_SAWTOOTH),
                                    1.f - fract(value),
                                    sin(value))))));

    auto deformed = position + normal * (params.x() + func * params.y());

    if (dialect == DeformDialect::Generic)
        return deformed;

    return select(is(gen, QEACP_DGEN_NONE), position, deformed);
}

// GenTexCoords: tcGen = 1/0 flags (x texture, y lightmap, z environment,
// w vector), which the C half derives from u_TCGen0; texture coordinates for
// a program without USE_TCGEN are attr_TexCoord0, which tcGen = (1, 0, 0, 0)
// gives.
inline Float2 genTexCoords(const Float2& st0,
                           const Float2& st1,
                           const Float3& position,
                           const Float3& normal,
                           const Float4& tcGen,
                           const Float4& tcGenVector0,
                           const Float4& tcGenVector1,
                           const Float4& localViewOrigin)
{
    auto viewer = safeNormalize(localViewOrigin.xyz() - position);
    auto reflected = reflect(viewer, normal);
    auto environment = float2(reflected.y() * -0.5f + 0.5f, reflected.z() * 0.5f + 0.5f);
    auto vector = float2(dot(position, tcGenVector0.xyz()), dot(position, tcGenVector1.xyz()));

    return select(tcGen.w() > 0.5f,
                  vector,
                  select(tcGen.z() > 0.5f, environment, select(tcGen.y() > 0.5f, st1, st0)));
}

// One of ModTexCoords' four stages: the affine pair a, b (texMatrix[2i],
// texMatrix[2i + 1]) and its turbulence term.
inline Float2 modStage(const Float2& st, const Float2& offsetPos, const Float4& a, const Float4& b)
{
    auto affine = float2(st.x() * a.x() + st.y() * a.y() + a.z(),
                         st.x() * b.x() + st.y() * b.y() + b.z());
    auto phase = b.w() * twoPi;

    return affine + a.w() * sin(offsetPos * (twoPi / 1024.f) + float2(phase, phase));
}

// ModTexCoords: u_DiffuseTexMatrix0..7 as the columns of two matrices
// (stages 0-1 in the first, 2-3 in the second). The identity with no
// turbulence, which the C half sends for a program without USE_TCMOD, leaves
// st as it is.
inline Float2 modTexCoords(const Float2& st,
                           const Float3& position,
                           const Float4x4& stages01,
                           const Float4x4& stages23)
{
    auto offsetPos = float2(position.x() + position.z(), position.y());

    auto result = modStage(st, offsetPos, stages01[0], stages01[1]);
    result = modStage(result, offsetPos, stages01[2], stages01[3]);
    result = modStage(result, offsetPos, stages23[0], stages23[1]);
    result = modStage(result, offsetPos, stages23[2], stages23[3]);
    return result;
}

// generic_vp.glsl's CalcColor (USE_RGBAGEN): rgbaGen = 1/0 flags (x
// CGEN_LIGHTING_DIFFUSE, y AGEN_LIGHTING_SPECULAR, z AGEN_PORTAL) and
// w u_PortalRange.
inline Float4 calcColor(const Float4& color,
                        const Float3& position,
                        const Float3& normal,
                        const Float4& rgbaGen,
                        const Float4& ambientLight,
                        const Float4& directedLight,
                        const Float4& modelLightDir,
                        const Float4& localViewOrigin)
{
    auto incoming = clamp(dot(normal, modelLightDir.xyz()), 0.f, 1.f);
    auto lit = clamp(directedLight.xyz() * incoming + ambientLight.xyz(), 0.f, 1.f);
    auto rgb = select(rgbaGen.x() > 0.5f, lit, color.xyz());

    auto viewer = localViewOrigin.xyz() - position;

    // vec3(-960.0, 1980.0, 96.0) - position (an all-literal vector has no graph)
    auto lightDir = safeNormalize(
        float3(-960.f - position.x(), 1980.f - position.y(), 96.f - position.z()));
    auto reflected = -reflect(lightDir, normal);
    auto specular = clamp(dot(reflected, safeNormalize(viewer)), 0.f, 1.f);
    specular = specular * specular;
    specular = specular * specular;

    auto portal = clamp(length(viewer) / max(rgbaGen.w(), 1e-20f), 0.f, 1.f);

    auto alpha =
        select(rgbaGen.y() > 0.5f, specular, select(rgbaGen.z() > 0.5f, portal, color.w()));

    return float4(rgb, alpha);
}

// CalcFog (generic_vp.glsl, fogpass_vp.glsl): the fog density at a vertex,
// unclamped.
inline Float calcFog(const Float3& position,
                     const Float4& fogDistance,
                     const Float4& fogDepth,
                     const Float& fogEyeT)
{
    auto at = float4(position, 1.f);
    auto s = dot(at, fogDistance) * 8.f;
    auto t = dot(at, fogDepth);

    auto eyeOutside = toFloat(fogEyeT < 0.f);
    auto fogged = toFloat(t >= eyeOutside);

    t = t + 1e-6f;
    t = t * (fogged / (t - fogEyeT * eyeOutside));

    return s * t;
}

// CalcLightAttenuation (lightall), clamped (NO_LIGHT_CLAMP is never defined)
inline Float lightAttenuation(const Float& point, const Float& normDist)
{
    return clamp((0.5f * normDist - 1.5f) * point + 1.f, 0.f, 1.f);
}

// CalcSpecular (lightall_fp.glsl)
inline Float3 calcSpecular(const Float3& specular, const Float& NH, const Float& EH, const Float& roughness)
{
    auto rr = roughness * roughness;
    auto rrrr = rr * rr;
    auto d = (NH * NH) * (rrrr - 1.f) + 1.f;
    auto v = (EH * EH) * (roughness + 0.5f) + 0.00000001f;
    return specular * (rrrr / (4.f * d * d * v));
}

// Parallax mapping (lightall_fp.glsl's USE_PARALLAXMAP). depthAt(st) is
// SampleDepth: one less the height in the normal map's alpha. The GLSL's
// loops run a fixed number of steps, so they are unrolled here, each step's
// `if` a select: no sample sits in control flow, which keeps the implicit
// derivatives (and WGSL's uniformity rules) as they are for any other sample.

// RayIntersectDisplaceMap: how far along ds (the view ray's step in texture
// space, scaled by the parallax depth) the ray first goes below the height
// field, from a 16-step linear search refined by a secant step
// (r_parallaxMapping 1) or a 6-step binary search (relief, r_parallaxMapping
// 2, USE_RELIEFMAP). offset is r_parallaxMapOffset.
template <typename DepthAt>
Float rayIntersectDisplaceMap(
    DepthAt&& depthAt, const Float2& start, const Float2& ds, const Float& offset, bool relief)
{
    constexpr int linearSearchSteps = 16;
    constexpr int binarySearchSteps = 6;

    // current size of search window
    float size = 1.f / (float) linearSearchSteps;

    // adjust position if offset above surface
    auto dp = start - ds * offset;

    // current depth position
    float depth = size;

    Float prevT = depthAt(dp);

    // best match found (starts with last position 1.0), and the texture's
    // depth there and one step before: the first step sets them from those
    // starting values, (1.0, 0.0, prevT), with no match found yet
    Float t = depthAt(dp + ds * depth);
    Float bestDepth = select(t <= depth, depth, 1.f);
    Float texDepth = select(t <= depth, t, 0.f);
    Float prevTexDepth = prevT;
    prevT = t;

    // search front to back for first point inside object
    for (int i = 1; i < linearSearchSteps - 1; ++i)
    {
        depth += size;

        t = depthAt(dp + ds * depth);
        auto found = (bestDepth > 0.996f) && (t <= depth); // no depth found yet, and inside

        bestDepth = select(found, depth, bestDepth);
        texDepth = select(found, t, texDepth);
        prevTexDepth = select(found, prevT, prevTexDepth);
        prevT = t;
    }

    if (!relief)
    {
        auto div = 1.f / (1.f + (prevTexDepth - texDepth) * (float) linearSearchSteps);
        bestDepth = bestDepth - (bestDepth - size - prevTexDepth) * div;
    }
    else
    {
        // recurse around first point (depth) for closest match
        Float at = bestDepth;

        for (int i = 0; i < binarySearchSteps; ++i)
        {
            size *= 0.5f;

            t = depthAt(dp + ds * at);
            auto inside = at >= t;

            bestDepth = select(inside, at, bestDepth);
            at = select(inside, at - 2.f * size, at) + size;
        }
    }

    return bestDepth - offset;
}

// LightRay (USE_PARALLAXMAP_SHADOWS): 1 when the ray from the surface point
// towards the light (ds, its step in texture space) escapes the height field
// within 16 steps, 0 when it hits it first. `open` is 1 until the GLSL would
// have returned (it starts at 1, so the first step's is its own test).
template <typename DepthAt>
Float lightRay(DepthAt&& depthAt, const Float2& dp, const Float2& ds)
{
    constexpr int linearSearchSteps = 16;

    const float size = 1.f / (float) linearSearchSteps;
    float height = 0.f;

    Float startDepth = depthAt(dp);
    std::optional<Float> open;
    std::optional<Float> hit; // 1 once the ray has hit

    // find a collision or escape
    for (int i = 0; i < linearSearchSteps - 1; ++i)
    {
        height += size;

        auto notEscaped = toFloat(startDepth >= height);
        open = open ? *open * notEscaped : notEscaped;

        Float t = depthAt(dp + ds * height);
        auto blocked = toFloat(startDepth > t + height) * *open;

        hit = hit ? *hit + blocked : blocked;
        *open = *open - blocked;
    }

    return 1.f - *hit;
}

// The roughness each GLOSS_IS_* reads out of gloss (r_glossType 0..3)
inline Float roughnessFrom(const Float& gloss, int glossType)
{
    switch (glossType)
    {
        case 1: return 1.f - gloss;                                     // smoothness
        case 2: return gloss;                                           // roughness
        case 3: return pow(2.f / (8190.f * gloss + 2.f), 0.25f);        // shininess
        default: return exp2(-3.f * gloss);                             // gloss
    }
}
} // namespace QEACP::Shaders::Stages

#pragma once

// renderergl2's post-processing programs (Phase 5d), in eacp's shader EDSL:
// the HDR chain RB_PostProcess runs between the 3D view and the 2D on top of
// it - calclevels4x (the average log luminance auto-exposure reads), tonemap -
// and the copy the RHI draws for glBlitFramebuffer.
//
// What differs from the GLSL:
//
//   - Every texture these programs sample is a render target, whose row 0 is
//     GL's top row rather than its bottom one (plan.md section 4): FBO_Blit's
//     GL texture coordinates are flipped by texFlip, t * x + y, which the C
//     half sets from the texture it binds.
//   - gl_FragCoord is bottom-left in GL and fragmentCoordinate top-left in
//     eacp; tonemap's dither reads GL's (x + y) through the target's height.
//   - USE_PBR is a variant bit (r_pbr is latched, as the GLSL's define is).

#include "EacpShaders.h"

namespace QEACP::Shaders
{
using namespace eacp;
using namespace eacp::GPU;

namespace Post
{
// tonemap_fp.glsl's FilmicTonemap, per channel or on one value
template <typename T>
T filmic(const T& x)
{
    constexpr float SS = 0.22f; // Shoulder Strength
    constexpr float LS = 0.30f; // Linear Strength
    constexpr float LA = 0.10f; // Linear Angle
    constexpr float TS = 0.20f; // Toe Strength
    constexpr float TAN = 0.01f; // Toe Angle Numerator
    constexpr float TAD = 0.30f; // Toe Angle Denominator

    return ((x * (x * SS + LA * LS) + TS * TAN) / (x * (x * SS + LS) + TS * TAD)) - TAN / TAD;
}

inline Float luminance(const Float3& rgb)
{
    // vec3(0.2125, 0.7154, 0.0721)
    return rgb.x() * 0.2125f + rgb.y() * 0.7154f + rgb.z() * 0.0721f;
}
} // namespace Post

// tonemap_vp.glsl / tonemap_fp.glsl
struct ToneMapProgram final : ShaderProgram
{
    ToneMapProgram(int variantToUse, int sampling)
        : variant(variantToUse)
    {
        image.sampling = samplingFor(sampling);
        levels.sampling = samplingFor(0);
        compile();
    }

    void define() override
    {
        auto position = vertexInput(&qeacpVertex_t::xyz);
        auto st0 = vertexInput(&qeacpVertex_t::st0);

        setPosition(modelViewProjection * float4(position, 1.0f));

        auto texCoords = varying(float2(st0.x(), st0.y() * texFlip.x() + texFlip.y()));

        auto color = sample(image, texCoords) * colorScale;
        auto rgb = color.xyz();

        if (variant & QEACP_TONEMAP_PBR)
            rgb = rgb * rgb;

        // only the average is read: clamp(minAvgMax * 20.0 - 10.0, -max, -min).y
        auto minAvgMax = sample(levels, texCoords).xyz();
        auto logAvgLum = min(max(minAvgMax.y() * 20.0f - 10.0f, -autoExposure.y()), -autoExposure.x());

        auto invAvgLum = tone.y() * exp2(-logAvgLum);

        rgb = max(rgb * invAvgLum - float3(tone.x(), tone.x(), tone.x()), 0.0f);

        auto invWhite = 1.0f / Post::filmic(tone.z() - tone.x());

        rgb = clamp(Post::filmic(rgb) * invWhite, 0.0f, 1.0f);

        if (variant & QEACP_TONEMAP_PBR)
            rgb = sqrt(rgb);

        // the dither, on GL's gl_FragCoord: x + y with y from the bottom
        auto fragment = fragmentCoordinate();
        auto diagonal = fragment.x() + (target.x() - fragment.y());
        auto parity = diagonal - 2.0f * floor(diagonal * 0.5f);

        auto dither = parity * (1.0f / 510.0f) - 1.0f / 1020.0f;

        rgb = rgb + float3(dither, dither, dither);

        setFragment(float4(rgb, color.w()));
    }

    int variant;

    Uniform<Float4x4> modelViewProjection;
    Uniform<Float4> colorScale;
    Uniform<Float4> texFlip;
    Uniform<Float4> autoExposure;
    Uniform<Float4> tone;
    Uniform<Float4> target;
    Uniform<Texture2D> image;
    Uniform<Texture2D> levels;

    EACP_SHADER(modelViewProjection, colorScale, texFlip, autoExposure, tone, target, image, levels)
};

// calclevels4x_vp.glsl / calclevels4x_fp.glsl
struct CalcLevelsProgram final : ShaderProgram
{
    CalcLevelsProgram(int variantToUse, int sampling)
        : variant(variantToUse)
    {
        image.sampling = samplingFor(sampling);
        compile();
    }

    void define() override
    {
        auto position = vertexInput(&qeacpVertex_t::xyz);
        auto st0 = vertexInput(&qeacpVertex_t::st0);

        setPosition(modelViewProjection * float4(position, 1.0f));

        auto texCoords = varying(float2(st0.x(), st0.y() * texFlip.x() + texFlip.y()));

        if (variant & QEACP_CALCLEVELS_FIRSTPASS)
        {
            // GetValues(vec2(0.0), vec3(1.0, 0.0, 0.0)): the three channels of
            // one log luminance in [0, 1], which min(1, v), 0 + v and max(0, v)
            // all leave as it is
            auto rgb = sample(image, texCoords).xyz();

            if (variant & QEACP_CALCLEVELS_PBR)
                rgb = rgb * rgb;

            auto lumi = max(Post::luminance(rgb), 0.000001f);
            auto logLumi = clamp(log2(lumi), -10.0f, 10.0f) * 0.05f + 0.5f;

            setFragment(float4(logLumi, logLumi, logLumi, 1.0f));
            return;
        }

        // the sixteen taps of the later passes (unused by RB_ToneMap, which
        // downsamples with blits instead), symmetric about the centre, so the
        // flip does not move them
        auto current = float3(constant(1.0f), constant(0.0f), constant(0.0f));

        for (int y = 0; y < 4; y++)
        {
            for (int x = 0; x < 4; x++)
            {
                auto offset = float2(invTexRes.x() * (x - 1.5f), invTexRes.y() * (y - 1.5f));
                auto value = sample(image, texCoords + offset).xyz();

                current = float3(min(current.x(), value.x()), current.y() + value.y(), max(current.z(), value.z()));
            }
        }

        setFragment(float4(current.x(), current.y() * 0.0625f, current.z(), 1.0f));
    }

    int variant;

    Uniform<Float4x4> modelViewProjection;
    Uniform<Float4> texFlip;
    Uniform<Float4> invTexRes;
    Uniform<Texture2D> image;

    EACP_SHADER(modelViewProjection, texFlip, invTexRes, image)
};

// glBlitFramebuffer of colour: a quad already in clip space over the
// destination box, its texture coordinates already eacp's (top-left).
struct CopyProgram final : ShaderProgram
{
    explicit CopyProgram(bool linear)
    {
        image.sampling.filter = linear ? TextureFilter::Linear : TextureFilter::Nearest;
        image.sampling.addressMode = TextureAddressMode::Clamp;
        compile();
    }

    void define() override
    {
        auto position = vertexInput(&BlitVertex::xy);
        auto texcoord = vertexInput(&BlitVertex::st);

        setPosition(float4(position, 0.0f, 1.0f));
        setFragment(sample(image, varying(texcoord)));
    }

    Uniform<Texture2D> image;

    EACP_SHADER(image)
};
} // namespace QEACP::Shaders

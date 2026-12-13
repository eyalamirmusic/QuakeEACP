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

// glBlitFramebuffer / glCopyTexSubImage2D of depth (5e): the whole depth
// plane of one target into another's of the same size, through the fragment's
// depth (the pipeline writes depth only). The MSAA depth resolve and the
// direct-to-window copy into tr.renderDepthImage, which the sun's mask reads.
struct DepthCopyProgram final : ShaderProgram
{
    DepthCopyProgram() { compile(); }

    void define() override
    {
        auto position = vertexInput(&BlitVertex::xy);
        auto texcoord = vertexInput(&BlitVertex::st);

        setPosition(float4(position, 0.0f, 1.0f));

        auto depth = sample(plane, varying(texcoord));

        setFragmentDepth(depth);
        setFragment(float4(depth, 0.0f, 0.0f, 1.0f)); // no colour is written
    }

    Uniform<TextureDepth2D> plane; // the source target

    EACP_SHADER(plane)
};

// shadowmask_vp.glsl / shadowmask_fp.glsl (5e): the sun's screen-space shadow
// mask, one full-screen quad after the depth prepass. Each pixel's world
// position comes back from the view's depth, is projected into the cascades
// with the engine's own sunShadowMvp (GL's clip space, as the GLSL reads it),
// and is tested against them with comparison samples (hardware PCF), which
// lightall then reads at its own fragment.
//
// What differs from the GLSL:
//   - The depth planes are render targets', sampled with TextureDepth2D. Their
//     row 0 is GL's top row, so the view's depth is read at (s, 1 - t) of the
//     quad's GL texture coordinates, and a cascade at (s, 1 - t) of GL's
//     projected coordinates; the depth values themselves are GL's (the C
//     half's clip z [0, 1] is GL's window depth).
//   - The cascade choice is selects rather than branches: every cascade's taps
//     are taken, and the first that contains the point is kept. The same
//     result, and the comparison samples stay out of divergent control flow.
//   - The PCF rotation's "random" angle is GL's arithmetic, but it is a float
//     modulo of a number near 1.2e8, so its low bits are the GPU's and the
//     compiler's and may differ from GL's per pixel (measured: not what keeps
//     the mask from matching GL's exactly; plan.md G53).
struct ShadowMaskProgram final : ShaderProgram
{
    explicit ShadowMaskProgram(int variantToUse)
        : variant(variantToUse)
    {
        screenDepth.sampling = TextureSampling {TextureFilter::Nearest, TextureAddressMode::Clamp};

        // sampler2DShadow, GL_LINEAR, GL_LEQUAL: the hardware's 2x2 PCF
        const auto shadow = TextureSampling {
            TextureFilter::Linear, TextureAddressMode::Clamp, TextureCompare::LessEqual};

        shadowMap1.sampling = shadow;
        shadowMap2.sampling = shadow;
        shadowMap3.sampling = shadow;
        shadowMap4.sampling = shadow;
        compile();
    }

    // GL's texture coordinates on a render target
    static Float2 flipped(const Float2& st) { return float2(st.x(), 1.0f - st.y()); }

    // PCF() of shadowmask_fp.glsl: one comparison tap, or three (nine with
    // FILTER2) rotated by the pixel's "random" angle
    Float pcf(const Uniform<TextureDepth2D>& map, const Float2& st, const Float& dist, const Float2& seed)
    {
        if (!(variant & QEACP_SHADOWMASK_FILTER))
            return sampleCompare(map, flipped(st), dist);

        // random(): mod(123456789., 1e-7 + 256. * dot(p, r))
        auto divisor = 1e-7f + 256.0f * dot(seed, float2(constant(23.1406926327792690f), constant(2.6651441426902251f)));
        auto r = 123456789.0f - divisor * floor(123456789.0f / divisor);

        auto sinr = sin(r) * shadowInfo.x();
        auto cosr = cos(r) * shadowInfo.x();

        // mat2(cosr, sinr, -sinr, cosr) * v
        auto tap = [&](float x, float y)
        {
            auto offset = float2(cosr * x - sinr * y, sinr * x + cosr * y);
            return sampleCompare(map, flipped(st + offset), dist);
        };

        auto mult = tap(-0.7055767f, 0.196515f);
        mult = mult + tap(0.3524343f, -0.7791386f);
        mult = mult + tap(0.2391056f, 0.9189604f);

        if (!(variant & QEACP_SHADOWMASK_FILTER2))
            return mult * 0.33333f;

        mult = mult + tap(-0.07580382f, -0.09224417f);
        mult = mult + tap(0.5784913f, -0.002528916f);
        mult = mult + tap(0.192888f, 0.4064181f);
        mult = mult + tap(-0.6335801f, -0.5247476f);
        mult = mult + tap(-0.5579782f, 0.7491854f);
        mult = mult + tap(0.7320465f, 0.6317794f);

        return mult * 0.11111f;
    }

    void define() override
    {
        // the quad is in clip space already (RB_InstantQuad2's quadVerts)
        auto position = vertexInput(&qeacpVertex_t::xyz);
        auto st0 = vertexInput(&qeacpVertex_t::st0);

        setPosition(float4(position, 1.0f));

        // var_ViewDir, from GL's clip position (geometry is not flipped)
        auto viewDir = varying(viewForward.xyz() + viewLeft.xyz() * -position.x() + viewUp.xyz() * position.y());
        auto depthTex = varying(st0);

        // getLinearDepth: depth is GL_DEPTH_COMPONENT24 there, so the maximum
        // error is 1.0 / 2^24; mix(zFarDivZNear, 1.0, z) as GLSL defines it
        auto sampleZDivW = sample(screenDepth, flipped(depthTex)) - 0.000000059604644775390625f;
        auto depth = 1.0f / (viewInfo.x() * (1.0f - sampleZDivW) + sampleZDivW);

        auto biasPos = float4(viewOrigin.xyz() + viewDir * (depth - 0.5f / viewInfo.x()), 1.0f);

        // one cascade: whether the point is inside it, and its PCF there
        struct Lookup
        {
            Bool inside;
            Float result;
        };

        auto lookup = [&](const Uniform<Float4x4>& mvp, const Uniform<TextureDepth2D>& map)
        {
            auto shadowpos = mvp * biasPos;
            auto w = abs(shadowpos.w());
            auto inside = all(abs(shadowpos.xyz()) < float3(w, w, w));

            auto st = shadowpos.xyz() * (0.5f / shadowpos.w()) + 0.5f;
            return Lookup {inside, pcf(map, st.xy(), st.z(), depthTex)};
        };

        auto shadowed = [&]() -> Float
        {
            if (!(variant & QEACP_SHADOWMASK_CASCADE))
                return lookup(shadowMvp1, shadowMap1).result;

            auto cascade1 = lookup(shadowMvp1, shadowMap1);
            auto cascade2 = lookup(shadowMvp2, shadowMap2);
            auto cascade3 = lookup(shadowMvp3, shadowMap3);
            auto cascade4 = lookup(shadowMvp4, shadowMap4);

            return select(cascade1.inside,
                          cascade1.result,
                          select(cascade2.inside,
                                 cascade2.result,
                                 select(cascade3.inside, cascade3.result, cascade4.result)));
        };

        auto result = select(depth >= 0.999f, 1.0f, shadowed());

        setFragment(float4(result, result, result, 1.0f));
    }

    int variant;

    Uniform<Float4x4> shadowMvp1;
    Uniform<Float4x4> shadowMvp2;
    Uniform<Float4x4> shadowMvp3;
    Uniform<Float4x4> shadowMvp4;
    Uniform<Float4> viewOrigin;
    Uniform<Float4> viewForward;
    Uniform<Float4> viewLeft;
    Uniform<Float4> viewUp;
    Uniform<Float4> viewInfo; // zfar / znear, zfar
    Uniform<Float4> shadowInfo; // x: 2 / r_shadowMapSize
    Uniform<TextureDepth2D> screenDepth;
    Uniform<TextureDepth2D> shadowMap1;
    Uniform<TextureDepth2D> shadowMap2;
    Uniform<TextureDepth2D> shadowMap3;
    Uniform<TextureDepth2D> shadowMap4;

    EACP_SHADER(shadowMvp1,
                shadowMvp2,
                shadowMvp3,
                shadowMvp4,
                viewOrigin,
                viewForward,
                viewLeft,
                viewUp,
                viewInfo,
                shadowInfo,
                screenDepth,
                shadowMap1,
                shadowMap2,
                shadowMap3,
                shadowMap4)
};
} // namespace QEACP::Shaders

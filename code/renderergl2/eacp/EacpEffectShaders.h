#pragma once

// renderergl2's 5f-A programs, in eacp's shader EDSL: SSAO and the depth blurs
// it shares with the sun's shadow mask (r_ssao, r_shadowBlur), the projected
// shadows (r_shadows 4), bokeh (RB_BokehBlur) and greyscale (r_greyscale), and
// texturecolor reading a depth image (the copy of the view's depth into
// tr.hdrDepthImage that SSAO and the blurs sample).
//
// What differs from the GLSL:
//
//   - Every texture these programs sample is a render target, whose row 0 is
//     GL's top row (plan.md section 4). The arithmetic stays in GL's texture
//     coordinates, which matters for the GLSL's coordinate-seeded "random"
//     rotation and its derivatives, and only the reads flip: by texFlip
//     (t * x + y, the C half's, from the texture it binds) where the program
//     samples the diffuse unit, unconditionally (1 - t) on a depth plane or on
//     depthBlur's depth map, which are always targets.
//   - dFdy is taken down the eacp target where GL takes it up, so it changes
//     sign for every value; the GLSL only ever divides one dFdy by another
//     (the depth's slope over the texture coordinate's), where the sign
//     cancels.
//   - The GLSL's early returns and discards are selects and one
//     setDiscardBelow, so every texture read stays in uniform control flow.

#include "EacpShaders.h"

namespace QEACP::Shaders
{
using namespace eacp;
using namespace eacp::GPU;

namespace Effects
{
// getLinearDepth's arithmetic: 1 / mix(zFarDivZNear, 1, z), as GLSL's mix
inline Float linearDepth(const Float& zDivW, const Float& zFarDivZNear)
{
    return 1.0f / (zFarDivZNear * (1.0f - zDivW) + zDivW);
}

// GL's texture coordinates on a render target
inline Float2 flipped(const Float2& st)
{
    return float2(st.x(), 1.0f - st.y());
}

// ... and on a texture the C half's texFlip says how to read
inline Float2 flippedBy(const Float2& st, const Uniform<Float4>& texFlip)
{
    return float2(st.x(), st.y() * texFlip.x() + texFlip.y());
}

// mat2(cos r, sin r, -sin r, cos r) * v
inline Float2 rotated(const Float& cosr, const Float& sinr, float x, float y)
{
    return float2(cosr * x - sinr * y, sinr * x + cosr * y);
}
} // namespace Effects

// ssao_vp.glsl / ssao_fp.glsl: three taps of the view's linear depth
// (tr.hdrDepthImage) around each quarter-resolution pixel, rotated by the
// pixel's "random" angle, with the GLSL's slope test.
struct SsaoProgram final : ShaderProgram
{
    explicit SsaoProgram(int sampling)
    {
        depthMap.sampling = samplingFor(sampling);
        compile();
    }

    void define() override
    {
        // the quad is in clip space already (RB_InstantQuad2's quadVerts)
        auto position = vertexInput(&qeacpVertex_t::xyz);
        auto st0 = vertexInput(&qeacpVertex_t::st0);

        setPosition(float4(position, 1.0f));

        auto tex = varying(st0); // var_ScreenTex, GL's

        auto zFarDivZNear = viewInfo.x();
        auto zFar = viewInfo.y();
        auto scale = float2(viewInfo.w(), viewInfo.z()); // u_ViewInfo.wz, as the GLSL passes it

        auto depthAt = [&](const Float2& at)
        { return Effects::linearDepth(sample(depthMap, Effects::flippedBy(at, texFlip)).x(), zFarDivZNear); };

        auto sampleZ = depthAt(tex);
        auto scaleZ = zFarDivZNear * sampleZ;

        auto slope = float2(dfdx(sampleZ), dfdy(sampleZ)) / float2(dfdx(tex.x()), dfdy(tex.y()));
        auto steep = length(slope) * zFar > 5000.0f;

        auto offsetScale = scale * 1024.0f / scaleZ;

        // randomRotation(tex): mod(123456789., 1e-7 + 256. * dot(p, r))
        auto divisor =
            1e-7f
            + 256.0f
                  * dot(tex, float2(constant(23.1406926327792690f), constant(2.6651441426902251f)));
        auto r = 123456789.0f - divisor * floor(123456789.0f / divisor);
        auto sinr = sin(r);
        auto cosr = cos(r);

        auto invZFar = 1.0f / zFar;
        auto zLimit = 20.0f * invZFar;

        // NUM_SAMPLES 3: the first three of the Poisson disc
        static constexpr float disc[3][2] = {
            {-0.7055767f, 0.196515f}, {0.3524343f, -0.7791386f}, {0.2391056f, 0.9189604f}};

        auto result = constant(0.0f);

        for (const auto& point: disc)
        {
            auto offset = Effects::rotated(cosr, sinr, point[0], point[1]) * offsetScale;
            auto sampleDiff = depthAt(tex + offset) - sampleZ;

            auto s1 = abs(sampleDiff) > zLimit;
            auto s2 = sampleDiff + invZFar > dot(slope, offset);
            result = result + select(s1 || s2, 1.0f, 0.0f);
        }

        result = select(steep, 1.0f, result * (1.0f / 3.0f));

        setFragment(float4(result, result, result, 1.0f));
    }

    Uniform<Float4> viewInfo; // zfar / znear, zfar, 1 / width, 1 / height
    Uniform<Float4> texFlip;
    Uniform<Texture2D> depthMap;

    EACP_SHADER(viewInfo, texFlip, depthMap)
};

// depthblur_vp.glsl / depthblur_fp.glsl: tr.depthBlurShader[i], one direction
// of a 7-tap blur that skips the taps off the centre's depth plane
// (QEACP_DEPTHBLUR_*: i & 1 vertical, i & 2 without the depth test). USE_GAUSS
// is not defined by the engine, so every kept tap weighs one.
struct DepthBlurProgram final : ShaderProgram
{
    DepthBlurProgram(int variantToUse, int sampling)
        : variant(variantToUse)
    {
        image.sampling = samplingFor(sampling);
        depthMap.sampling = lightmapSampling(); // tr.hdrDepthImage: linear, clamped
        compile();
    }

    void define() override
    {
        const bool vertical = (variant & QEACP_DEPTHBLUR_VERTICAL) != 0;
        const bool useDepth = (variant & QEACP_DEPTHBLUR_NODEPTH) == 0;

        auto position = vertexInput(&qeacpVertex_t::xyz);
        auto st0 = vertexInput(&qeacpVertex_t::st0);

        setPosition(float4(position, 1.0f));

        // the vertex snaps the quad's coordinates to texel centres:
        // (floor(tc * wh) + 0.5) * zw, wh = 1 / zw - 1
        auto zw = float2(viewInfo.z(), viewInfo.w());
        auto wh = float2(1.0f / viewInfo.z() - 1.0f, 1.0f / viewInfo.w() - 1.0f);
        auto tex = varying((floor(st0 * wh) + 0.5f) * zw);

        auto zFarDivZNear = viewInfo.x();
        auto zFar = viewInfo.y();
        auto scale = zw;

        auto imageAt = [&](const Float2& at) { return sample(image, Effects::flippedBy(at, texFlip)); };
        auto depthAt = [&](const Float2& at)
        { return Effects::linearDepth(sample(depthMap, Effects::flipped(at)).x(), zFarDivZNear); };

        auto depthCenter = constant(0.0f);
        auto slope = float2(constant(0.0f), constant(0.0f));

        if (useDepth)
        {
            depthCenter = depthAt(tex);
            slope = float2(dfdx(depthCenter), dfdy(depthCenter)) / float2(dfdx(tex.x()), dfdy(tex.y()));
            scale = scale / clamp(zFarDivZNear * depthCenter / 32.0f, 1.0f, 2.0f);
        }

        auto direction = float2(scale.x() * 2.0f, constant(0.0f));
        auto nudge = float2(constant(0.0f), scale.y() * 0.5f);

        if (vertical)
        {
            direction = float2(constant(0.0f), scale.y() * 2.0f);
            nudge = float2(scale.x() * -0.5f, constant(0.0f));
        }

        auto result = imageAt(tex);
        auto total = constant(1.0f);
        auto zLimit = 5.0f / zFar;

        for (int i = 0; i < 2; i++)
        {
            for (int j = 1; j < 4; j++) // BLUR_SIZE 4
            {
                auto offset = direction * ((float) j - 0.25f) + nudge;

                if (useDepth)
                {
                    auto depthSample = depthAt(tex + offset);
                    auto depthExpected = depthCenter + dot(slope, offset);
                    auto useSample = select(abs(depthSample - depthExpected) < zLimit, 1.0f, 0.0f);

                    result = result + imageAt(tex + offset) * useSample;
                    total = total + useSample;
                }
                else
                {
                    result = result + imageAt(tex + offset);
                    total = total + 1.0f;
                }

                nudge = nudge * -1.0f;
            }

            direction = direction * -1.0f;
            nudge = nudge * -1.0f;
        }

        setFragment(result / total);
    }

    int variant;

    Uniform<Float4> viewInfo; // zfar / znear, zfar, 1 / width, 1 / height
    Uniform<Float4> texFlip;
    Uniform<Texture2D> image;
    Uniform<Texture2D> depthMap;

    EACP_SHADER(viewInfo, texFlip, image, depthMap)
};

// pshadow_vp.glsl / pshadow_fp.glsl with USE_PCF and USE_DISCARD (what
// GLSL_InitGPUShaders defines): a projected shadow's map laid over the world
// surfaces under it, darkening where the map holds anything nearer than the
// far plane. The map is a depth image's plane, read as a depth value, not
// compared; nearest, where GL filters it (the depth is only ever tested
// against 1.0, which a filter moves by a fraction of a texel at the edges).
struct PshadowProgram final : ShaderProgram
{
    PshadowProgram()
    {
        shadowMap.sampling = TextureSampling {TextureFilter::Nearest, TextureAddressMode::Clamp};
        compile();
    }

    void define() override
    {
        auto position = vertexInput(&qeacpVertex_t::xyz);
        auto normalIn = vertexInput(&qeacpVertex_t::normal);

        setPosition(modelViewProjection * float4(position, 1.0f));

        auto worldPosition = varying(position);
        auto normal = varying(normalIn);

        auto lightToPos = worldPosition - lightOrigin.xyz();
        auto st = float2(dot(lightRight.xyz(), lightToPos) * -1.0f, dot(lightUp.xyz(), lightToPos));

        auto fadeLength = length(st);
        auto keep = fadeLength < 1.0f;

        auto fade = clamp(8.0f - fadeLength * 8.0f, 0.0f, 1.0f);

        st = st * 0.5f + 0.5f;

        auto radius = lightInfo.x();
        auto intensity =
            clamp((1.0f - dot(lightToPos, lightToPos) / (radius * radius)) * 2.0f, 0.0f, 1.0f);

        keep = keep && dot(lightForward.xyz(), lightToPos) > 0.0f;
        keep = keep && dot(normal, lightToPos) <= 0.0f;

        intensity = intensity * fade;

        auto tap = [&](float x, float y)
        {
            auto depth = sample(shadowMap, Effects::flipped(st + float2(constant(x), constant(y))));
            return select(depth != 1.0f, 1.0f, 0.0f);
        };

        constexpr float texel = 1.0f / 512.0f;

        auto part = tap(-texel, -texel);
        part = part + tap(texel, -texel);
        part = part + tap(-texel, texel);
        part = part + tap(texel, texel);

        keep = keep && part > 0.0f;

        intensity = intensity * part * 0.25f;

        setDiscardBelow(select(keep, 1.0f, -1.0f), 0.0f);
        setFragment(float4(constant(0.0f), constant(0.0f), constant(0.0f), clamp(intensity, 0.0f, 0.75f)));
    }

    Uniform<Float4x4> modelViewProjection;
    Uniform<Float4> lightOrigin;
    Uniform<Float4> lightForward;
    Uniform<Float4> lightRight;
    Uniform<Float4> lightUp;
    Uniform<Float4> lightInfo; // x: u_LightRadius
    Uniform<TextureDepth2D> shadowMap;

    EACP_SHADER(modelViewProjection, lightOrigin, lightForward, lightRight, lightUp, lightInfo, shadowMap)
};

// bokeh_vp.glsl / bokeh_fp.glsl: sixteen taps on a circle of u_InvTexRes,
// averaged and tinted by u_Color.
struct BokehProgram final : ShaderProgram
{
    explicit BokehProgram(int sampling)
    {
        image.sampling = samplingFor(sampling);
        compile();
    }

    void define() override
    {
        auto position = vertexInput(&qeacpVertex_t::xyz);
        auto st0 = vertexInput(&qeacpVertex_t::st0);

        setPosition(modelViewProjection * float4(position, 1.0f));

        auto texCoords = varying(st0); // GL's

        constexpr float c[5] = {1.0f, 0.9238795325f, 0.7071067812f, 0.3826834324f, 0.0f};

        // the GLSL's taps, in its order
        const float taps[16][2] = {
            {c[0], c[4]},
            {c[1], c[3]},
            {c[2], c[2]},
            {c[3], c[1]},
            {c[4], c[0]},
            {c[1], -c[3]},
            {c[2], -c[2]},
            {c[3], -c[1]},
            {c[4], -c[0]},
            {-c[0], c[4]},
            {-c[1], c[3]},
            {-c[2], c[2]},
            {-c[3], c[1]},
            {-c[1], -c[3]},
            {-c[2], -c[2]},
            {-c[3], -c[1]},
        };

        auto tapAt = [&](float x, float y)
        {
            auto tc = texCoords + invTexRes.xy() * float2(constant(x), constant(y));
            return sample(image, Effects::flippedBy(tc, texFlip));
        };

        auto color = tapAt(taps[0][0], taps[0][1]);

        for (int i = 1; i < 16; i++)
            color = color + tapAt(taps[i][0], taps[i][1]);

        setFragment(color * 0.0625f * colorScale);
    }

    Uniform<Float4x4> modelViewProjection;
    Uniform<Float4> colorScale; // u_Color
    Uniform<Float4> invTexRes;
    Uniform<Float4> texFlip;
    Uniform<Texture2D> image;

    EACP_SHADER(modelViewProjection, colorScale, invTexRes, texFlip, image)
};

// greyscale_vp.glsl / greyscale_fp.glsl: the render FBO onto the window,
// mixed toward its Rec. 709 luminance by u_Greyscale.
struct GreyscaleProgram final : ShaderProgram
{
    explicit GreyscaleProgram(int sampling)
    {
        image.sampling = samplingFor(sampling);
        compile();
    }

    void define() override
    {
        auto position = vertexInput(&qeacpVertex_t::xyz);
        auto st0 = vertexInput(&qeacpVertex_t::st0);

        // (attr_Position.xy * r_FBufScale) * 2.0 - 1.0, y negated
        auto clipX = position.x() * fbufScale.x() * 2.0f - 1.0f;
        auto clipY = position.y() * fbufScale.y() * 2.0f - 1.0f;

        setPosition(float4(clipX, clipY * -1.0f, 0.0f, 1.0f));

        auto texCoords = varying(Effects::flippedBy(st0, texFlip));
        auto color = sample(image, texCoords);
        auto rgb = color.xyz();

        // vec3(0.2125, 0.7154, 0.0721); u_Greyscale <= 0 leaves the colour
        auto y = rgb.x() * 0.2125f + rgb.y() * 0.7154f + rgb.z() * 0.0721f;
        auto amount = clamp(greyscale.x(), 0.0f, 1.0f);
        auto grey = rgb + (float3(y, y, y) - rgb) * amount;

        setFragment(float4(select(greyscale.x() > 0.0f, grey, rgb), color.w()));
    }

    Uniform<Float4> fbufScale;
    Uniform<Float4> greyscale; // x: u_Greyscale
    Uniform<Float4> texFlip;
    Uniform<Texture2D> image;

    EACP_SHADER(fbufScale, greyscale, texFlip, image)
};

// texturecolor sampling a depth image's plane (QEACP_TEXTURECOLOR_DEPTH):
// FBO_BlitFromTexture(tr.renderDepthImage) into tr.hdrDepthImage, which GL
// reads as (depth, ..., 1) through texturecolor_fp; only red is used.
struct TextureColorDepthProgram final : ShaderProgram
{
    TextureColorDepthProgram()
    {
        plane.sampling = TextureSampling {TextureFilter::Nearest, TextureAddressMode::Clamp};
        compile();
    }

    void define() override
    {
        auto position = vertexInput(&qeacpVertex_t::xyz);
        auto st0 = vertexInput(&qeacpVertex_t::st0);

        setPosition(modelViewProjection * float4(position, 1.0f));

        auto depth = sample(plane, varying(Effects::flipped(st0)));

        setFragment(float4(depth, depth, depth, 1.0f) * color);
    }

    Uniform<Float4x4> modelViewProjection;
    Uniform<Float4> color;
    Uniform<TextureDepth2D> plane;

    EACP_SHADER(modelViewProjection, color, plane)
};
} // namespace QEACP::Shaders

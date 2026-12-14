// tr_rhi_eacp.cpp - the eacp implementation of tr_rhi.h, C++ half (Phase 5a).
//
// tr_rhi_eacp.c turns renderergl2's RHI calls into the plain-C calls of
// tr_eacp_bridge.h; this file carries them out on eacp's GPU module:
//
//   - The engine draws into a frame target owned here - BGRA8 with depth, at
//     glConfig.vidWidth x vidHeight - never into the drawable, so that its
//     contents survive from one pass to the next (GL's back buffer does, and
//     the 2D path never clears it) and so that ReadPixels has a texture to
//     read. RendererEacp.h's endFrame blits it onto the drawable.
//   - Passes are opened lazily, by the first draw or clear of a frame, and
//     closed by anything that needs none open (a submit, a readback, a full
//     clear, the end of the view's frame).
//   - Conventions (plan.md section 4) are applied here and nowhere else:
//     GL's bottom-left viewport and scissor rectangles become eacp's
//     top-left ones (y' = height - (y + h)), and readback rows come back
//     bottom-up. Clip z was moved to [0, 1] in the matrix by the C half.
//     Geometry is not flipped: GL's clip-space y up is eacp's too, and so is
//     its counter-clockwise front face.
//   - Pipelines are built lazily and cached by a 64-bit key (section 4's
//     cache): program and sampling variant, the GLS_* blend/depth bits, cull,
//     polygon offset and colour mask, and (since 5d) the bound target's
//     colour format and sample count. Every target has a depth plane, so
//     that is not in the key.
//   - 5d: the engine's FBOs are render-target textures (QEacpR_BindTarget).
//     The bound target - the frame target or one of them - is what passes
//     open on, what viewport and scissor rectangles flip against, and what
//     ReadPixels reads. glBlitFramebuffer is a draw (QEacpR_BlitTarget).

#include "RendererEacp.h"
#include "EacpShaders.h"
#include "EacpPostShaders.h"
#include "EacpEffectShaders.h"
#include "tr_eacp_bridge.h"

#include <eacp/GPU/GPU.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>

// renderercommon/tr_gate.c: this frame is a Web gate frame, shown without the
// gamma ramp (set by R_GateEndFrame, cleared as it is presented)
extern "C" int r_gatePresentRaw;
#endif

namespace
{
using namespace eacp;
using namespace eacp::GPU;
using namespace QEACP::Shaders;

struct GLRect
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    bool set = false;
};

struct TextureSlot
{
    std::unique_ptr<Texture> texture;
    int levels = 1;
    int format = QEACP_FORMAT_RGBA8;

    // a render target (5d): its sample count, and its passes' state as the
    // frame target keeps it in Backend
    bool renderTarget = false;
    int samples = 1;
    bool needsClear = true;
    bool depthValid = false;

    // 5f-B: a cube (QEacpR_TextureDefineCube), rendered into face by face; not
    // a renderTarget in the 2D sense above, so nothing takes it for one
    bool cube = false;
    bool cubeDepth = false;
};

// The target passes open on: the frame target or a target texture, with the
// depth plane they take.
struct BoundTarget
{
    const Texture* texture = nullptr;
    int width = 0;
    int height = 0;
    PixelFormat format = PixelFormat::BGRA8Unorm;
    int samples = 1;
    int signature = 0; // pipelineKey's bits 48-51: format code, log2 samples
    bool* needsClear = nullptr;
    bool* depthValid = nullptr;
    const Texture* depthTexture = nullptr; // another target's plane, or null for its own

    // 5f-B: a face of a cube (QEacpR_BindCubeFace), -1 otherwise. Draws into
    // a face have clip y negated (the C half) and the front face reversed.
    int slice = -1;
};

struct ProgramVariant
{
    std::unique_ptr<ShaderProgram> program;
    std::optional<ShaderLibrary> library;
};

struct StaticGeometry
{
    std::unique_ptr<Buffer> vertices;
    std::unique_ptr<Buffer> indices;
    std::unique_ptr<Buffer> extra; // 5c: an MD3's frames or an IQM's skin
    std::int64_t bytes = 0;
};

struct Backend
{
    bool initialised = false;

    std::optional<StreamingBuffers> vertexStream;
    std::optional<StreamingBuffers> indexStream;

    std::vector<TextureSlot> textures;
    std::unique_ptr<Texture> white;
    std::unique_ptr<Texture> gammaRamp;
#ifdef __EMSCRIPTEN__
    std::unique_ptr<Texture> identityRamp;
#endif

    // mips by render passes, where the device has no generateMipmaps
    // (generateMipsByPasses): the program, a pipeline per format and depth,
    // a scratch texture per format and size, and the textures asked for
    // outside a frame, built as the next one begins
    std::unique_ptr<DownsampleProgram> downsampleProgram;
    std::optional<ShaderLibrary> downsampleLibrary;
    std::unordered_map<int, std::unique_ptr<RenderPipeline>> downsamplePipelines;
    std::unordered_map<std::uint64_t, std::unique_ptr<Texture>> mipScratch;
    std::vector<unsigned int> pendingMips;

    // the flares' visibility on the GPU (QEacpR_TestFlaresOnGpu): a state
    // drawn from the other each test, the current one what flares read
    std::unique_ptr<Texture> flareState[2];
    int flareCurrent = 0;
    std::unique_ptr<FlareTestProgram> flareTestProgram;
    std::optional<ShaderLibrary> flareTestLibrary;
    std::unique_ptr<RenderPipeline> flareTestPipeline;

    // by programKey: program, variant bits, sampling
    std::unordered_map<std::uint32_t, ProgramVariant> programs;
    std::unordered_map<std::uint64_t, std::unique_ptr<RenderPipeline>> pipelines;
    bool scissorEmpty = false; // the scissor misses the bound target (5d)

    std::unordered_map<unsigned int, StaticGeometry> geometry;
    std::int64_t staticBytes = 0;

    // the last streamed draw's ranges, for reuseStream
    BufferRange streamedVertices;
    BufferRange streamedIndices;
    unsigned int streamSerial = 1;
    unsigned int streamedSerial = 0;

    std::unique_ptr<ClearProgram> clearProgram;
    std::optional<ShaderLibrary> clearLibrary;
    // by bit 0 colour, bit 1 depth, the target signature from bit 4
    std::unordered_map<int, std::unique_ptr<RenderPipeline>> clearPipelines;

    // glBlitFramebuffer (5d), by filter
    std::unique_ptr<CopyProgram> copyPrograms[2];
    std::optional<ShaderLibrary> copyLibraries[2];
    // by bit 0 linear, the target signature from bit 4
    std::unordered_map<int, std::unique_ptr<RenderPipeline>> copyPipelines;

    // the bound FBO (5d): 0 is the frame target
    unsigned int boundColor = 0;
    unsigned int boundDepth = 0;

    // the depth copies (5e), by target signature
    std::unique_ptr<DepthCopyProgram> depthCopyProgram;
    std::optional<ShaderLibrary> depthCopyLibrary;
    std::unordered_map<int, std::unique_ptr<RenderPipeline>> depthCopyPipelines;

    std::unique_ptr<BlitProgram> blitProgram;
    std::optional<ShaderLibrary> blitLibrary;
    std::unique_ptr<RenderPipeline> blitPipeline;
    PixelFormat blitFormat = PixelFormat::BGRA8Unorm;
    int blitSampleCount = 0;

    // the frame
    Frame* frame = nullptr;
    int drawableSampleCount = 1;
    std::unique_ptr<RenderPass> pass;

    std::unique_ptr<Texture> target;
    int targetWidth = 0;
    int targetHeight = 0;
    int wantedWidth = 0;
    int wantedHeight = 0;
    bool targetNeedsClear = true;
    bool depthValid = false;

    GLRect viewport;
    GLRect scissor;
    float depthNear = 0.f;
    float depthFar = 1.f;

    int draws = 0;
    int pipelinesBuilt = 0;
    int programsBuilt = 0;

    // 5c: the draws' bone matrices, streamed and read as a storage buffer
    std::optional<StreamingBuffers> boneStream;

    // 5c: the flares' depth probes (QEacpR_TestDepths)
    std::unique_ptr<OcclusionQueries> queries;
    std::unordered_map<int, std::unique_ptr<RenderPipeline>> probePipelines; // by target signature
    std::vector<std::uint64_t> queryResults;

    // 5f-A: GL's occlusion queries (the sun rays'), a set of one per id;
    // whether the last Begin..End of each reached a pass; the query begun and
    // waiting for the next pass, and whether the open pass counts into one
    std::unordered_map<unsigned int, std::unique_ptr<OcclusionQueries>> glQueries;
    std::unordered_map<unsigned int, bool> glQueryRecorded;
    unsigned int pendingQuery = 0;
    bool queryOpen = false;

    // 5f-B: cube targets. The face draws go into (QEacpR_BindCubeFace, -1 for
    // none: boundColor is then the cube); a black cube for a lightall draw
    // whose cube went away; the face copies' pipelines (QEacpR_CopyToCubeFace),
    // by target signature, bit 4 for a cube with depth.
    int boundFace = -1;
    std::unique_ptr<Texture> blackCube;
    std::unordered_map<int, std::unique_ptr<RenderPipeline>> faceCopyPipelines;
};

Backend backend;

void buildPendingMips();

Array<float, 4> asFloat4(const float v[4])
{
    return Array<float, 4> {v[0], v[1], v[2], v[3]};
}

Array<float, 16> asFloat4x4(const float m[16])
{
    return Array<float, 16> {m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7],
                             m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]};
}

/*
-----------------------------------------------------------------------------
Programs
-----------------------------------------------------------------------------
*/

// Which variant bits each program is built with; the others are dropped from
// its key, so a bit a program ignores cannot multiply its variants.
int variantBitsFor(int program, int variant)
{
    switch (program)
    {
        case QEACP_PROGRAM_GENERIC: return variant & 0x3f;
        // 5f-B: 17 bits with CUBEMAP (0x8000) and BOXPARALLAX (0x10000);
        // 20 with PARALLAX, RELIEF and PARALLAXSHADOWS (0x20000-0x80000)
        case QEACP_PROGRAM_LIGHTALL: return variant & 0xfffff;
        case QEACP_PROGRAM_SHADOWMASK:
            return variant
                   & (QEACP_SHADOWMASK_FILTER | QEACP_SHADOWMASK_FILTER2 | QEACP_SHADOWMASK_CASCADE);
        case QEACP_PROGRAM_FOGPASS:
            return variant & (QEACP_FOG_DEFORM | QEACP_FOG_VERTEXANIM | QEACP_FOG_BONEANIM);
        case QEACP_PROGRAM_DLIGHT: return variant & QEACP_DLIGHT_DEFORM;
        case QEACP_PROGRAM_TONEMAP: return variant & QEACP_TONEMAP_PBR;
        case QEACP_PROGRAM_CALCLEVELS:
            return variant & (QEACP_CALCLEVELS_PBR | QEACP_CALCLEVELS_FIRSTPASS);

        // 5f-A
        case QEACP_PROGRAM_TEXTURECOLOR: return variant & QEACP_TEXTURECOLOR_DEPTH;
        case QEACP_PROGRAM_DEPTHBLUR:
            return variant & (QEACP_DEPTHBLUR_VERTICAL | QEACP_DEPTHBLUR_NODEPTH);

        default: return 0;
    }
}

// fogpass samples nothing, so it has one variant per bit set, not four, and
// shadowmask's samplers are fixed (5e), as are the pshadow's (5f-A)
int samplingBitsFor(int program, int sampling)
{
    return (program == QEACP_PROGRAM_FOGPASS || program == QEACP_PROGRAM_SHADOWMASK
            || program == QEACP_PROGRAM_PSHADOW)
               ? 0
               : (sampling & 3);
}

std::uint32_t programKey(int program, int variant, int sampling)
{
    // bits 0-3 sampling, 4-23 the variant (lightall's 20), 24-31 the program
    static_assert(QEACP_LIGHTALL_PARALLAXSHADOWS < (1 << 20), "the variant does not fit bits 4-23");
    return ((std::uint32_t) program << 24) | ((std::uint32_t) variantBitsFor(program, variant) << 4)
           | (std::uint32_t) samplingBitsFor(program, sampling);
}

ProgramVariant& variantFor(int program, int variantBits, int samplingBits)
{
    auto& variant = backend.programs[programKey(program, variantBits, samplingBits)];

    const int bits = variantBitsFor(program, variantBits);
    const int sampling = samplingBitsFor(program, samplingBits);

    if (!variant.program)
    {
        switch (program)
        {
            case QEACP_PROGRAM_GENERIC:
                variant.program = std::make_unique<GenericProgram>(bits, sampling);
                break;
            case QEACP_PROGRAM_FLARE:
                variant.program = std::make_unique<FlareProgram>(sampling);
                break;
            case QEACP_PROGRAM_LIGHTALL:
                variant.program = std::make_unique<LightAllProgram>(bits, sampling);
                break;
            case QEACP_PROGRAM_FOGPASS:
                variant.program = std::make_unique<FogPassProgram>(bits);
                break;
            case QEACP_PROGRAM_DLIGHT:
                variant.program = std::make_unique<DlightProgram>(bits, sampling);
                break;
            case QEACP_PROGRAM_TONEMAP:
                variant.program = std::make_unique<ToneMapProgram>(bits, sampling);
                break;
            case QEACP_PROGRAM_CALCLEVELS:
                variant.program = std::make_unique<CalcLevelsProgram>(bits, sampling);
                break;
            case QEACP_PROGRAM_SHADOWMASK:
                variant.program = std::make_unique<ShadowMaskProgram>(bits);
                break;

            // 5f-A
            case QEACP_PROGRAM_TEXTURECOLOR:
                if (bits & QEACP_TEXTURECOLOR_DEPTH)
                    variant.program = std::make_unique<TextureColorDepthProgram>();
                else
                    variant.program = std::make_unique<TextureColorProgram>(sampling);
                break;
            case QEACP_PROGRAM_DEPTHBLUR:
                variant.program = std::make_unique<DepthBlurProgram>(bits, sampling);
                break;
            case QEACP_PROGRAM_SSAO:
                variant.program = std::make_unique<SsaoProgram>(sampling);
                break;
            case QEACP_PROGRAM_PSHADOW:
                variant.program = std::make_unique<PshadowProgram>();
                break;
            case QEACP_PROGRAM_BOKEH:
                variant.program = std::make_unique<BokehProgram>(sampling);
                break;
            case QEACP_PROGRAM_GREYSCALE:
                variant.program = std::make_unique<GreyscaleProgram>(sampling);
                break;

            default:
                variant.program = std::make_unique<TextureColorProgram>(sampling);
                break;
        }

        backend.programsBuilt++;
    }

    if (!variant.library)
        variant.library.emplace(Device::shared(), variant.program->source());

    return variant;
}

BlendFactor sourceFactor(std::uint32_t bits)
{
    switch (bits & QEACP_GLS_SRCBLEND_BITS)
    {
        case 0x1: return BlendFactor::Zero;
        case 0x2: return BlendFactor::One;
        case 0x3: return BlendFactor::DestinationColor;
        case 0x4: return BlendFactor::OneMinusDestinationColor;
        case 0x5: return BlendFactor::SourceAlpha;
        case 0x6: return BlendFactor::OneMinusSourceAlpha;
        case 0x7: return BlendFactor::DestinationAlpha;
        case 0x8: return BlendFactor::OneMinusDestinationAlpha;
        case 0x9: return BlendFactor::SourceAlphaSaturated;
        default: return BlendFactor::One;
    }
}

BlendFactor destinationFactor(std::uint32_t bits)
{
    switch (bits & QEACP_GLS_DSTBLEND_BITS)
    {
        case 0x10: return BlendFactor::Zero;
        case 0x20: return BlendFactor::One;
        case 0x30: return BlendFactor::SourceColor;
        case 0x40: return BlendFactor::OneMinusSourceColor;
        case 0x50: return BlendFactor::SourceAlpha;
        case 0x60: return BlendFactor::OneMinusSourceAlpha;
        case 0x70: return BlendFactor::DestinationAlpha;
        case 0x80: return BlendFactor::OneMinusDestinationAlpha;
        default: return BlendFactor::Zero;
    }
}

// GL_State's blend: off when neither factor is set, glBlendFunc's one pair
// for colour and alpha alike otherwise
BlendState blendFor(std::uint32_t bits)
{
    auto state = BlendState {};

    if ((bits & (QEACP_GLS_SRCBLEND_BITS | QEACP_GLS_DSTBLEND_BITS)) == 0)
        return state;

    state.enabled = true;
    state.sourceColor = state.sourceAlpha = sourceFactor(bits);
    state.destinationColor = state.destinationAlpha = destinationFactor(bits);
    return state;
}

std::uint64_t pipelineKey(const qeacpDraw_t& draw, int targetSignature)
{
    const std::uint32_t bits = draw.stateBits
                               & (QEACP_GLS_SRCBLEND_BITS | QEACP_GLS_DSTBLEND_BITS
                                  | QEACP_GLS_DEPTHMASK_TRUE | QEACP_GLS_DEPTHTEST_DISABLE
                                  | QEACP_GLS_DEPTHFUNC_EQUAL | QEACP_GLS_DEPTHFUNC_GREATER);

    // bits 0-18: GLS_*; 20-22 program; 23-24 sampling; 25-26 cull; 27 polygon
    // offset; 28-31 colour mask; 32-47 the program's variant bits (16: 5c's
    // animation variants take lightall to 13); 48-51 the target (format,
    // sample count); 52-55 the program's high bits; 56-58 the variant's bits
    // 17-19 (lightall's parallax); 62-63 5f-B's (below). 59-61 are free.
    static_assert(QEACP_PROGRAM_COUNT <= (1 << 7), "program does not fit bits 20-22 + 52-55");
    std::uint64_t key = bits;
    key |= (std::uint64_t) (draw.program & 0x7) << 20;
    key |= (std::uint64_t) (targetSignature & 0xf) << 48;
    key |= (std::uint64_t) ((draw.program >> 3) & 0xf) << 52;
    key |= (std::uint64_t) samplingBitsFor(draw.program, draw.sampling) << 23;
    key |= (std::uint64_t) (draw.cull & 0x3) << 25;
    key |= (std::uint64_t) (draw.polygonOffset ? 1 : 0) << 27;
    key |= (std::uint64_t) (draw.colorMask & 0xf) << 28;
    key |= (std::uint64_t) (variantBitsFor(draw.program, draw.variant) & 0xffff) << 32;

    // 5f-B, from the top down: bit 63 a cube face target (the front face
    // reversed, pipelineFor), bit 62 a variant's 17th bit (lightall's
    // BOXPARALLAX)
    key |= (std::uint64_t) ((variantBitsFor(draw.program, draw.variant) >> 16) & 0x1) << 62;
    key |= (std::uint64_t) ((variantBitsFor(draw.program, draw.variant) >> 17) & 0x7) << 56;
    return key;
}

// 5f-B: the key's bit 63, for a pipeline drawing into a cube face
constexpr std::uint64_t faceKeyBit = std::uint64_t {1} << 63;

const RenderPipeline*
    pipelineFor(const qeacpDraw_t& draw, ProgramVariant& variant, const BoundTarget& target)
{
    const auto key = pipelineKey(draw, target.signature) | (target.slice >= 0 ? faceKeyBit : 0);
    auto found = backend.pipelines.find(key);

    if (found != backend.pipelines.end())
        return found->second.get();

    auto descriptor = RenderPipelineDescriptor {};
    descriptor.library = &*variant.library;
    descriptor.vertexLayout = variant.program->vertexLayout();
    descriptor.topology = PrimitiveTopology::Triangles;
    descriptor.colorFormat = target.format;
    descriptor.sampleCount = target.samples;
    descriptor.blend = blendFor(draw.stateBits);

    descriptor.colorWriteMask.red = (draw.colorMask & 1) != 0;
    descriptor.colorWriteMask.green = (draw.colorMask & 2) != 0;
    descriptor.colorWriteMask.blue = (draw.colorMask & 4) != 0;
    descriptor.colorWriteMask.alpha = (draw.colorMask & 8) != 0;

    // The target always has a depth plane, so every pipeline says so; a
    // disabled depth test is GL's: no test and no write.
    descriptor.depth = true;

    if (draw.stateBits & QEACP_GLS_DEPTHTEST_DISABLE)
    {
        descriptor.depthCompare = CompareFunction::Always;
        descriptor.depthWrite = false;
    }
    else
    {
        if (draw.stateBits & QEACP_GLS_DEPTHFUNC_EQUAL)
            descriptor.depthCompare = CompareFunction::Equal;
        else if (draw.stateBits & QEACP_GLS_DEPTHFUNC_GREATER)
            descriptor.depthCompare = CompareFunction::Greater;
        else
            descriptor.depthCompare = CompareFunction::LessEqual;

        descriptor.depthWrite = (draw.stateBits & QEACP_GLS_DEPTHMASK_TRUE) != 0;
    }

    if (draw.polygonOffset)
    {
        descriptor.depthBias.constant = draw.offsetUnits;
        descriptor.depthBias.slopeScale = draw.offsetFactor;
    }

    switch (draw.cull)
    {
        case QEACP_CULL_FRONT: descriptor.cullMode = CullMode::Front; break;
        case QEACP_CULL_BACK: descriptor.cullMode = CullMode::Back; break;
        default: descriptor.cullMode = CullMode::None; break;
    }

    // 5f-B: a cube face is drawn with clip y negated (QEacpR_BindCubeFace), which
    // reverses every triangle's winding; reversing the front face with it
    // keeps GL's culling and gl_FrontFacing
    descriptor.frontFace = target.slice >= 0 ? Winding::Clockwise : Winding::CounterClockwise;

    auto pipeline = std::make_unique<RenderPipeline>(Device::shared(), descriptor);

    if (!pipeline->isValid())
        pipeline.reset();
    else
        backend.pipelinesBuilt++;

    // a failed build is remembered too, as a null, so it is not retried per draw
    return backend.pipelines.emplace(key, std::move(pipeline)).first->second.get();
}

/*
-----------------------------------------------------------------------------
The frame target and its passes
-----------------------------------------------------------------------------
*/

bool ensureTarget()
{
    if (backend.wantedWidth < 1 || backend.wantedHeight < 1)
        return false;

    if (backend.target && backend.targetWidth == backend.wantedWidth
        && backend.targetHeight == backend.wantedHeight)
        return true;

    backend.target.reset();

    auto descriptor = TextureDescriptor {};
    descriptor.width = backend.wantedWidth;
    descriptor.height = backend.wantedHeight;
    descriptor.format = TextureFormat::BGRA8Unorm;
    descriptor.renderTarget = true;
    descriptor.depth = true;
    // 5e: with r_hdr 0 and no MSAA the view's depth is the window's, copied
    // out for the sun's shadow mask (RHI_CopyFramebufferToTexture)
    descriptor.sampleableDepth = true;

    auto target = std::make_unique<Texture>(Device::shared(), descriptor, nullptr);

    if (!target->isValid() || !target->isRenderTarget())
        return false;

    backend.target = std::move(target);
    backend.targetWidth = backend.wantedWidth;
    backend.targetHeight = backend.wantedHeight;
    backend.targetNeedsClear = true;
    backend.depthValid = false;
    return true;
}

/*
-----------------------------------------------------------------------------
Target textures (5d)
-----------------------------------------------------------------------------
*/

TextureFormat textureFormatOf(int format)
{
    switch (format)
    {
        case QEACP_FORMAT_RGBA16F: return TextureFormat::RGBA16Float;
        case QEACP_FORMAT_R32F: return TextureFormat::R32Float;
        case QEACP_FORMAT_BC1: return TextureFormat::BC1RGBA;
        case QEACP_FORMAT_BC2: return TextureFormat::BC2RGBA;
        case QEACP_FORMAT_BC3: return TextureFormat::BC3RGBA;
        case QEACP_FORMAT_BC4: return TextureFormat::BC4RUnorm;
        case QEACP_FORMAT_BC4S: return TextureFormat::BC4RSnorm;
        case QEACP_FORMAT_BC5: return TextureFormat::BC5RGUnorm;
        case QEACP_FORMAT_BC5S: return TextureFormat::BC5RGSnorm;
        case QEACP_FORMAT_BC6H: return TextureFormat::BC6HRGBUfloat;
        case QEACP_FORMAT_BC7: return TextureFormat::BC7RGBA;
        default: return TextureFormat::RGBA8Unorm;
    }
}

// pipelineKey's target bits: 0 is the frame target (BGRA8), then the
// QEACP_FORMAT_*s, and log2 of the sample count above them
int targetSignature(int format, int samples)
{
    const int samplesCode = samples >= 8 ? 3 : samples >= 4 ? 2 : samples >= 2 ? 1 : 0;
    return ((format + 1) & 0x3) | (samplesCode << 2);
}

TextureSlot* targetSlot(unsigned int id)
{
    if (id == 0 || id >= backend.textures.size())
        return nullptr;

    auto& slot = backend.textures[id];

    return (slot.texture && slot.renderTarget) ? &slot : nullptr;
}

// What passes open on now: the frame target, or the bound target texture and
// the depth plane it takes. False when there is none (a target that failed to
// be made, no frame target yet).
bool boundTarget(BoundTarget& out)
{
    out = BoundTarget {};

    // 5f-B: a face of a cube target, with the face's own depth plane
    if (backend.boundFace >= 0)
    {
        if (backend.boundColor >= backend.textures.size())
            return false;

        auto& cube = backend.textures[backend.boundColor];

        if (!cube.texture || !cube.cube || !cube.cubeDepth)
            return false;

        out.texture = cube.texture.get();
        out.width = cube.texture->width();
        out.height = cube.texture->height();
        out.format = pixelFormatFor(textureFormatOf(cube.format));
        out.samples = 1;
        out.signature = targetSignature(cube.format, 1);
        out.needsClear = &cube.needsClear;
        out.depthValid = &cube.depthValid;
        out.slice = backend.boundFace;
        return true;
    }

    if (backend.boundColor == 0)
    {
        if (!ensureTarget())
            return false;

        out.texture = backend.target.get();
        out.width = backend.targetWidth;
        out.height = backend.targetHeight;
        out.needsClear = &backend.targetNeedsClear;
        out.depthValid = &backend.depthValid;
        return true;
    }

    auto* slot = targetSlot(backend.boundColor);

    if (!slot)
        return false;

    out.texture = slot->texture.get();
    out.width = slot->texture->width();
    out.height = slot->texture->height();
    out.format = pixelFormatFor(textureFormatOf(slot->format));
    out.samples = slot->samples;
    out.signature = targetSignature(slot->format, slot->samples);
    out.needsClear = &slot->needsClear;
    out.depthValid = &slot->depthValid;

    // another target's depth plane: one image, of the same size, single-sampled
    if (backend.boundDepth != 0 && backend.boundDepth != backend.boundColor)
    {
        auto* depth = targetSlot(backend.boundDepth);

        if (depth && depth->samples == 1 && slot->samples == 1
            && depth->texture->width() == out.width && depth->texture->height() == out.height)
        {
            out.depthTexture = depth->texture.get();
            out.depthValid = &depth->depthValid;
        }
    }

    return true;
}

// GL's rectangle (origin bottom-left) as eacp's (origin top-left) on a target
// `height` high
Graphics::Rect toTarget(const GLRect& rect, int height)
{
    return Graphics::Rect {
        (float) rect.x, (float) (height - (rect.y + rect.h)), (float) rect.w, (float) rect.h};
}

void applyViewport()
{
    if (!backend.pass)
        return;

    BoundTarget target;

    if (!boundTarget(target))
        return;

    const auto& v = backend.viewport;

    // eacp ignores a viewport outside the target rather than clamping it;
    // the engine's never are, but an unset one is the whole target
    if (!v.set || v.x < 0 || v.y < 0 || v.w <= 0 || v.h <= 0 || v.x + v.w > target.width
        || v.y + v.h > target.height)
    {
        backend.pass->setViewport(
            Graphics::Rect {0.f, 0.f, (float) target.width, (float) target.height},
            backend.depthNear,
            backend.depthFar);
        return;
    }

    backend.pass->setViewport(toTarget(v, target.height), backend.depthNear, backend.depthFar);
}

void applyScissor()
{
    backend.scissorEmpty = false;

    if (!backend.pass)
        return;

    BoundTarget target;

    if (!boundTarget(target))
        return;

    if (!backend.scissor.set)
    {
        backend.pass->clearScissorRect();
        return;
    }

    // GL's scissor outlives the FBO it was set for (a 1x1 blit's leaves a
    // 1x1 one), and eacp's must lie in the target: clamped to it, and a
    // scissor that misses the target draws nothing
    const auto& s = backend.scissor;
    const int x0 = std::max(s.x, 0);
    const int y0 = std::max(s.y, 0);
    const int x1 = std::min(s.x + s.w, target.width);
    const int y1 = std::min(s.y + s.h, target.height);

    if (x1 <= x0 || y1 <= y0)
    {
        backend.scissorEmpty = true;
        return;
    }

    backend.pass->setScissorRect(toTarget(GLRect {x0, y0, x1 - x0, y1 - y0, true}, target.height));
}

void endPass()
{
    if (backend.pass)
    {
        // 5f-A: a GL occlusion query counts what its pass drew
        if (backend.queryOpen)
        {
            backend.pass->endOcclusionQuery();
            backend.queryOpen = false;
        }

        backend.pass->end();
        backend.pass.reset();
    }
}

void clearQuad(bool color, bool depth, const float rgba[4], float depthValue);

// D3D12 (eacp's one backend on Windows): eacp makes a target texture with no
// optimised clear value (no D3D12_CLEAR_VALUE), so every ClearRenderTargetView
// on one is the debug layer's warning #820,
// CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE. A pass's colour clear is drawn
// there instead, as a quad over the whole target; its depth plane, made with a
// clear value of 1, still clears as the pass begins. Metal and Vulkan keep the
// load action, which on a tiler is cheaper than any draw.
#ifdef _WIN32
constexpr bool colorClearsAsDraws = true;
#else
constexpr bool colorClearsAsDraws = false;
#endif

bool beginPass(bool clearColor, const float* color, bool clearDepth)
{
    if (backend.pass)
        return true;

    BoundTarget target;

    if (!backend.frame || !boundTarget(target))
        return false;

    auto descriptor = RenderPassDescriptor {};

    if (*target.needsClear)
    {
        // a new target's contents are undefined; GL's back buffer starts
        // black, and so is a new FBO here, for runs to be repeatable. A depth
        // plane borrowed from another target is that one's to clear.
        descriptor.clear = true;
        descriptor.clearColor = Graphics::Color {0.f, 0.f, 0.f, 1.f};
        clearDepth = clearDepth || !target.depthTexture;
        *target.needsClear = false;
    }
    else
    {
        descriptor.clear = clearColor;
    }

    if (clearColor && color)
        descriptor.clearColor = Graphics::Color {color[0], color[1], color[2], color[3]};

    const bool drawColorClear = colorClearsAsDraws && descriptor.clear;

    if (drawColorClear)
        descriptor.clear = false;

    descriptor.clearDepth = 1.f;
    descriptor.depthAction =
        (clearDepth || !*target.depthValid) ? DepthAction::Keep : DepthAction::Resume;
    descriptor.depthTarget.texture = target.depthTexture;
    descriptor.label = "renderergl2";

    // 5f-A: the first pass after a GL occlusion query began counts into it
    OcclusionQueries* queries = nullptr;

    if (backend.pendingQuery)
    {
        auto found = backend.glQueries.find(backend.pendingQuery);

        if (found != backend.glQueries.end() && found->second && found->second->isValid())
            queries = found->second.get();
    }

    descriptor.occlusionQueries = queries;

    if (target.slice >= 0)
    {
        // 5f-B: one face of a cube, its depth plane at the same face
        auto face = ColorTarget {};
        face.texture = target.texture;
        face.clear = descriptor.clear;
        face.clearColor = descriptor.clearColor;
        face.slice = target.slice;

        backend.pass.reset(new RenderPass(
            backend.frame->beginMultiTargetPass(std::span<const ColorTarget>(&face, 1), descriptor)));
    }
    else
    {
        backend.pass.reset(new RenderPass(backend.frame->beginPass(*target.texture, descriptor)));
    }

    *target.depthValid = true;

    if (drawColorClear)
    {
        // the whole target, as the load action clears it: not cut by the
        // scissor, and before an occlusion query can count it
        const auto& c = descriptor.clearColor;
        const float rgba[4] = {c.r, c.g, c.b, c.a};

        backend.scissorEmpty = false;
        backend.pass->clearScissorRect();
        clearQuad(true, false, rgba, 1.f);
    }

    if (queries)
    {
        backend.pass->beginOcclusionQuery(0, OcclusionMode::SampleCount);
        backend.queryOpen = true;
        backend.glQueryRecorded[backend.pendingQuery] = true;
        backend.pendingQuery = 0;
    }

    applyViewport();
    applyScissor();
    return true;
}

bool scissorCoversTarget()
{
    const auto& s = backend.scissor;
    BoundTarget target;

    if (!boundTarget(target))
        return true;

    return !s.set
           || (s.x <= 0 && s.y <= 0 && s.x + s.w >= target.width && s.y + s.h >= target.height);
}

void clearQuad(bool color, bool depth, const float rgba[4], float depthValue)
{
    BoundTarget target;

    if (backend.scissorEmpty || !boundTarget(target))
        return;

    const int variant = (color ? 1 : 0) | (depth ? 2 : 0) | (target.signature << 4);

    if (!backend.clearProgram)
        backend.clearProgram = std::make_unique<ClearProgram>();

    if (!backend.clearLibrary)
        backend.clearLibrary.emplace(Device::shared(), backend.clearProgram->source());

    auto& pipeline = backend.clearPipelines[variant];

    if (!pipeline)
    {
        auto descriptor = RenderPipelineDescriptor {};
        descriptor.library = &*backend.clearLibrary;
        descriptor.vertexLayout = backend.clearProgram->vertexLayout();
        descriptor.colorFormat = target.format;
        descriptor.sampleCount = target.samples;
        descriptor.colorWriteMask = color ? ColorWriteMask {} : ColorWriteMask::none();
        descriptor.depth = true;
        descriptor.depthCompare = CompareFunction::Always;
        descriptor.depthWrite = depth;

        pipeline = std::make_unique<RenderPipeline>(Device::shared(), descriptor);

        if (!pipeline->isValid())
        {
            pipeline.reset();
            return;
        }
    }

    // glClear ignores the viewport: the quad covers the target, the scissor cuts it
    static const ClearVertex quad[6] = {
        {{-1.f, 1.f}}, {{-1.f, -1.f}}, {{1.f, -1.f}}, {{-1.f, 1.f}}, {{1.f, -1.f}}, {{1.f, 1.f}}};

    backend.pass->clearViewport();

    auto& program = *backend.clearProgram;
    program.color = asFloat4(rgba);
    program.depth = Array<float, 4> {depthValue, 0.f, 0.f, 0.f};

    backend.pass->setPipeline(*pipeline);
    backend.pass->setVertexBuffer(backend.vertexStream->write(quad, sizeof(quad)));
    backend.pass->setUniforms(program);
    backend.pass->draw(6);

    applyViewport();
}

/*
-----------------------------------------------------------------------------
GPU animation (5c)
-----------------------------------------------------------------------------
*/

// Whether a draw animating on the GPU has what its shader reads: the static
// geometry's side buffer, and for skinning the bones.
bool animationReady(const qeacpDraw_t& draw, const StaticGeometry* geometry, int vertexBit, int boneBit)
{
    if (!(draw.variant & (vertexBit | boneBit)))
        return true;

    if (!geometry || !geometry->extra)
        return false;

    return !(draw.variant & boneBit) || (draw.bones && draw.numBones > 0);
}

// The frames or the skin from the geometry, the bones streamed; unbound for a
// variant that does not animate, so no draw keeps a buffer that may go away.
template <typename Program>
void bindAnimation(Program& program,
                   const qeacpDraw_t& draw,
                   const StaticGeometry* geometry,
                   int vertexBit,
                   int boneBit)
{
    program.animation = asFloat4(draw.animation);
    program.vertexData = BufferRange {};
    program.bones = BufferRange {};

    if (!(draw.variant & (vertexBit | boneBit)) || !geometry || !geometry->extra)
        return;

    program.vertexData = *geometry->extra;

    if (draw.variant & boneBit)
        program.bones = backend.boneStream->write(
            draw.bones, (std::int64_t) sizeof(float) * 4 * QEACP_BONE_RECORDS * draw.numBones);
}

Texture& textureFor(unsigned int id)
{
    if (id < backend.textures.size() && backend.textures[id].texture && !backend.textures[id].cube)
        return *backend.textures[id].texture;

    return *backend.white;
}

// 5f-B: a cube texture by id, or a black cube (which adds nothing where a
// cube is added) when it is not one
Texture& cubeFor(unsigned int id)
{
    if (id < backend.textures.size() && backend.textures[id].texture && backend.textures[id].cube)
        return *backend.textures[id].texture;

    if (!backend.blackCube)
    {
        auto descriptor = TextureDescriptor {};
        descriptor.width = 1;
        descriptor.height = 1;
        descriptor.format = TextureFormat::RGBA8Unorm;
        descriptor.cube = true;

        const std::uint8_t black[6 * 4] = {};
        backend.blackCube = std::make_unique<Texture>(Device::shared(), descriptor, black);
    }

    return *backend.blackCube;
}

// 5f-B: back to a binding saved before a detour through another target
void rebindTarget(unsigned int color, unsigned int depth, int face)
{
    if (face >= 0)
        QEacpR_BindCubeFace(color, face);
    else
        QEacpR_BindTarget(color, depth);
}

/*
-----------------------------------------------------------------------------
5f-A: SSAO, the depth blurs, pshadows, bokeh, greyscale
-----------------------------------------------------------------------------
*/

// A depth plane a program samples: the sampleable target holding it, and not
// one the pass attaches. Null when there is none to read.
const Texture* depthPlaneFor(unsigned int id, const BoundTarget& target)
{
    auto* slot = targetSlot(id);

    if (!slot || !slot->texture->hasSampleableDepth())
        return nullptr;

    const auto* plane = slot->texture.get();

    if (plane == target.texture || plane == target.depthTexture)
        return nullptr;

    return plane;
}

// The uniforms and textures of a 5f-A draw (and of texturecolor reading a
// depth image); false to drop it.
bool bindEffect(const qeacpDraw_t& draw, ProgramVariant& variant, const BoundTarget& target, Texture& diffuse)
{
    switch (draw.program)
    {
        case QEACP_PROGRAM_SSAO:
        {
            auto& program = static_cast<SsaoProgram&>(*variant.program);

            program.viewInfo = asFloat4(draw.viewInfo);
            program.texFlip = asFloat4(draw.texFlip);
            program.depthMap = diffuse;
            return true;
        }

        case QEACP_PROGRAM_DEPTHBLUR:
        {
            auto& program = static_cast<DepthBlurProgram&>(*variant.program);
            auto& depth = textureFor(draw.textures[QEACP_TEXTURE_LIGHTMAP]);

            if (&depth == target.texture)
                return false;

            program.viewInfo = asFloat4(draw.viewInfo);
            program.texFlip = asFloat4(draw.texFlip);
            program.image = diffuse;
            program.depthMap = depth;
            return true;
        }

        case QEACP_PROGRAM_PSHADOW:
        {
            auto& program = static_cast<PshadowProgram&>(*variant.program);
            const auto* plane = depthPlaneFor(draw.depthTextures[QEACP_DEPTH_SCREEN], target);

            if (!plane)
                return false;

            program.modelViewProjection = asFloat4x4(draw.mvp);
            program.lightOrigin = asFloat4(draw.lightOrigin);
            program.lightForward = asFloat4(draw.lightForward);
            program.lightRight = asFloat4(draw.lightRight);
            program.lightUp = asFloat4(draw.lightUp);
            program.lightInfo = asFloat4(draw.lightInfo);
            program.shadowMap = *plane;
            return true;
        }

        case QEACP_PROGRAM_BOKEH:
        {
            auto& program = static_cast<BokehProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw.mvp);
            program.colorScale = asFloat4(draw.color);
            program.invTexRes = asFloat4(draw.invTexRes);
            program.texFlip = asFloat4(draw.texFlip);
            program.image = diffuse;
            return true;
        }

        case QEACP_PROGRAM_GREYSCALE:
        {
            auto& program = static_cast<GreyscaleProgram&>(*variant.program);

            program.fbufScale = asFloat4(draw.fbufScale);
            program.greyscale = asFloat4(draw.greyscale);
            program.texFlip = asFloat4(draw.texFlip);
            program.image = diffuse;
            return true;
        }

        case QEACP_PROGRAM_TEXTURECOLOR:
        {
            if (!(draw.variant & QEACP_TEXTURECOLOR_DEPTH))
                return false;

            auto& program = static_cast<TextureColorDepthProgram&>(*variant.program);
            const auto* plane = depthPlaneFor(draw.depthTextures[QEACP_DEPTH_SCREEN], target);

            if (!plane)
                return false;

            program.modelViewProjection = asFloat4x4(draw.mvp);
            program.color = asFloat4(draw.color);
            program.plane = *plane;
            return true;
        }

        default: return false;
    }
}

/*
-----------------------------------------------------------------------------
Presenting
-----------------------------------------------------------------------------
*/

void present()
{
    auto* frame = backend.frame;

    auto descriptor = RenderPassDescriptor {};
    descriptor.clear = true;
    descriptor.clearColor = Graphics::Color {0.f, 0.f, 0.f, 1.f};

    auto screen = frame->beginPass(descriptor);

    if (backend.target && backend.gammaRamp)
    {
        const auto format = pixelFormatFor(frame->drawableFormat());

        if (!backend.blitProgram)
            backend.blitProgram = std::make_unique<BlitProgram>();

        if (!backend.blitLibrary)
            backend.blitLibrary.emplace(Device::shared(), backend.blitProgram->source());

        if (!backend.blitPipeline || backend.blitFormat != format
            || backend.blitSampleCount != backend.drawableSampleCount)
        {
            auto pipelineDescriptor = RenderPipelineDescriptor {};
            pipelineDescriptor.library = &*backend.blitLibrary;
            pipelineDescriptor.vertexLayout = backend.blitProgram->vertexLayout();
            pipelineDescriptor.colorFormat = format;
            pipelineDescriptor.sampleCount = backend.drawableSampleCount;

            backend.blitPipeline =
                std::make_unique<RenderPipeline>(Device::shared(), pipelineDescriptor);
            backend.blitFormat = format;
            backend.blitSampleCount = backend.drawableSampleCount;

            if (!backend.blitPipeline->isValid())
                backend.blitPipeline.reset();
        }

        if (backend.blitPipeline)
        {
            // the target's row 0 at the top of the screen: clip y = +1 samples t = 0
            static const BlitVertex quad[6] = {
                {{-1.f, 1.f}, {0.f, 0.f}},
                {{-1.f, -1.f}, {0.f, 1.f}},
                {{1.f, -1.f}, {1.f, 1.f}},
                {{-1.f, 1.f}, {0.f, 0.f}},
                {{1.f, -1.f}, {1.f, 1.f}},
                {{1.f, 1.f}, {1.f, 0.f}},
            };

            auto& program = *backend.blitProgram;
            program.image = *backend.target;
            program.gammaRamp = *backend.gammaRamp;

#ifdef __EMSCRIPTEN__
            // A Web gate frame (tr_gate.c): the page reads it from the canvas,
            // so it is shown as RB_ReadPixels reads it on the desktops, before
            // the gamma ramp
            if (r_gatePresentRaw && backend.identityRamp)
                program.gammaRamp = *backend.identityRamp;

            r_gatePresentRaw = 0;
#endif

            screen.setPipeline(*backend.blitPipeline);
            screen.setVertexBuffer(backend.vertexStream->write(quad, sizeof(quad)));
            program.bindTextures(screen);
            screen.draw(6);
        }
    }

    screen.end();
}
} // namespace

/*
-----------------------------------------------------------------------------
RendererEacp.h
-----------------------------------------------------------------------------
*/

namespace QEACP::Renderer
{
void beginFrame(Frame& frame, int drawableSampleCount)
{
    backend.frame = &frame;
    backend.drawableSampleCount = drawableSampleCount > 0 ? drawableSampleCount : 1;

    // what the last frame streamed is not this frame's to reuse
    backend.streamSerial++;

    if (!backend.pendingMips.empty())
        buildPendingMips();
}

void endFrame()
{
    if (!backend.frame)
        return;

    endPass();

    if (backend.initialised)
        present();
    else
    {
        auto screen = backend.frame->beginPass({Graphics::Color {0.f, 0.f, 0.f}});
        screen.end();
    }

    backend.frame = nullptr;
    backend.streamSerial++;
}
} // namespace QEACP::Renderer

/*
-----------------------------------------------------------------------------
tr_eacp_bridge.h
-----------------------------------------------------------------------------
*/

extern "C" int QEacpR_Init(void)
{
    if (backend.initialised)
        return 1;

    if (!Device::shared().isValid())
        return 0;

    backend.vertexStream.emplace(BufferUsage::Vertex);
    backend.indexStream.emplace(BufferUsage::Index);

    // 5c: bones are read as a storage buffer, but streamed like vertices: a
    // vertex arena is CPU-written in place (D3D12's upload heap), which a
    // root shader-resource view reads as well; a Storage arena would be device
    // memory and a staged copy per draw
    backend.boneStream.emplace(BufferUsage::Vertex);

    auto descriptor = TextureDescriptor {};
    descriptor.width = 1;
    descriptor.height = 1;
    descriptor.format = TextureFormat::RGBA8Unorm;

    const std::uint8_t white[4] = {255, 255, 255, 255};
    backend.white = std::make_unique<Texture>(Device::shared(), descriptor, white);

    std::uint8_t ramp[256 * 4];

    for (int i = 0; i < 256; i++)
    {
        ramp[i * 4 + 0] = ramp[i * 4 + 1] = ramp[i * 4 + 2] = (std::uint8_t) i;
        ramp[i * 4 + 3] = 255;
    }

    descriptor.width = 256;
    backend.gammaRamp = std::make_unique<Texture>(Device::shared(), descriptor, ramp);

#ifdef __EMSCRIPTEN__
    // the Web gate's frames are shown through this one (r_gatePresentRaw)
    backend.identityRamp = std::make_unique<Texture>(Device::shared(), descriptor, ramp);
#endif

    backend.initialised = true;
    return 1;
}

extern "C" void QEacpR_Shutdown(void)
{
    endPass();

    backend.textures.clear();
    backend.geometry.clear();
    backend.staticBytes = 0;
    backend.streamSerial++;
    backend.target.reset();
    backend.targetWidth = backend.targetHeight = 0;
    backend.wantedWidth = backend.wantedHeight = 0;
    backend.viewport = {};
    backend.scissor = {};
    backend.boundColor = backend.boundDepth = 0;

    // 5f-A
    backend.glQueries.clear();
    backend.glQueryRecorded.clear();
    backend.pendingQuery = 0;

    // 5f-B
    backend.boundFace = -1;
}

extern "C" const char* QEacpR_DeviceName(void)
{
    static std::string name;

    name = "eacp: " + Device::shared().name();
    return name.c_str();
}

#ifdef __EMSCRIPTEN__
// The page's WebGPU device's own 2D limit (G22): eacp has no limits query,
// but its CMake/Web/WebGPU.js leaves the device it asked for (with the
// adapter's highest limits) on Module.preinitializedWebGPUDevice. 8192, what
// WebGPU guarantees, when there is none to ask.
EM_JS(int, qeacp_web_max_texture_size, (void), {
    const device = Module['preinitializedWebGPUDevice'];
    const limit = device && device.limits ? device.limits.maxTextureDimension2D : 0;
    return limit > 0 ? limit : 8192;
});
#endif

extern "C" int QEacpR_MaxTextureSize(void)
{
#ifdef __EMSCRIPTEN__
    return std::min(qeacp_web_max_texture_size(), 16384);
#else
    // D3D12's and Metal's 2D limit on every device eacp runs on
    return 16384;
#endif
}

extern "C" int QEacpR_SupportsFormat(int format)
{
    const auto textureFormat = textureFormatOf(format);

    if (!isCompressedFormat(textureFormat))
        return 1;

    return Device::shared().supportsTextureFormat(textureFormat) ? 1 : 0;
}

extern "C" void QEacpR_SetTargetSize(int width, int height)
{
    backend.wantedWidth = width;
    backend.wantedHeight = height;
}

extern "C" void QEacpR_TextureDefine(unsigned int id, int width, int height, int levels)
{
    QEacpR_TextureDefineFormat(id, width, height, levels, QEACP_FORMAT_RGBA8);
}

extern "C" void
    QEacpR_TextureDefineFormat(unsigned int id, int width, int height, int levels, int format)
{
    if (id >= backend.textures.size())
        backend.textures.resize(id + 64);

    // a target bound or being drawn into is replaced: nothing may go on
    // drawing into the old one
    if (id == backend.boundColor || id == backend.boundDepth)
        endPass();

    auto descriptor = TextureDescriptor {};
    descriptor.width = width;
    descriptor.height = height;
    descriptor.format = textureFormatOf(format);
    descriptor.mipLevels = levels > 1 ? levels : 0;

    // a chain the GPU builds by passes (generateMipsByPasses) is drawn into;
    // a compressed one is a DDS's, every level uploaded, and can be no target
    descriptor.renderTarget = levels > 1 && !isCompressedFormat(descriptor.format)
                              && !Device::shared().supportsMipGeneration(descriptor.format);

    auto& slot = backend.textures[id];
    slot = TextureSlot {};
    slot.format = format;

    // The engine uploads every level itself (RHI_TexSubImage per level, the
    // CPU's mips). With mipLevels the pixel-pointer constructor refuses null
    // pixels (a chain only the CPU fills, and none given), so a mipmapped
    // texture is made from no subresources: every level left to the uploads,
    // as a compressed one's level is (a DDS's blocks).
    if (levels > 1 || isCompressedFormat(descriptor.format))
        slot.texture = std::make_unique<Texture>(
            Device::shared(), descriptor, std::span<const TextureSubresource> {});
    else
        slot.texture = std::make_unique<Texture>(Device::shared(), descriptor, nullptr);
    slot.levels = levels;

    if (!slot.texture->isValid())
        slot.texture.reset();
}

extern "C" void QEacpR_TextureUpload(
    unsigned int id, int level, int x, int y, int width, int height, const void* rgba)
{
    if (id >= backend.textures.size() || !backend.textures[id].texture)
        return;

    auto region = TextureRegion {};
    region.level = level;
    region.origin = TextureOrigin {x, y, 0};
    region.size = TextureExtent {width, height, 1};

    backend.textures[id].texture->updateSubresource(region, rgba);

    // a target given contents (the levels images, made targets after they
    // were filled) is not cleared by its first pass
    backend.textures[id].needsClear = false;
}

extern "C" void QEacpR_TextureDelete(unsigned int id)
{
    if (id < backend.textures.size())
    {
        if (id == backend.boundColor || id == backend.boundDepth)
            endPass();

        backend.textures[id] = TextureSlot {};
    }
}

/*
-----------------------------------------------------------------------------
Render targets (5d)
-----------------------------------------------------------------------------
*/

extern "C" void QEacpR_TextureDefineTarget(
    unsigned int id, int width, int height, int format, int samples, int sampleableDepth)
{
    if (id == 0 || width < 1 || height < 1)
        return;

    if (id >= backend.textures.size())
        backend.textures.resize(id + 64);

    if (id == backend.boundColor || id == backend.boundDepth)
        endPass();

    auto descriptor = TextureDescriptor {};
    descriptor.width = width;
    descriptor.height = height;
    descriptor.format = textureFormatOf(format);
    descriptor.renderTarget = true;
    descriptor.depth = true;
    descriptor.sampleCount = samples > 1 ? samples : 1;
    descriptor.sampleableDepth =
        sampleableDepth != 0
        && (descriptor.sampleCount == 1 || Device::shared().supportsMultisampledSampleableDepth());

    auto& slot = backend.textures[id];
    slot = TextureSlot {};
    slot.format = format;
    slot.renderTarget = true;
    slot.samples = descriptor.sampleCount;
    slot.texture = std::make_unique<Texture>(Device::shared(), descriptor, nullptr);

    if (!slot.texture->isValid() || !slot.texture->isRenderTarget())
        slot = TextureSlot {};
}

extern "C" void QEacpR_BindTarget(unsigned int color, unsigned int depth)
{
    if (depth == color)
        depth = 0;

    if (color == backend.boundColor && depth == backend.boundDepth && backend.boundFace < 0)
        return;

    endPass();
    backend.boundColor = color;
    backend.boundDepth = depth;
    backend.boundFace = -1;
}

/*
-----------------------------------------------------------------------------
Cube targets (5f-B)
-----------------------------------------------------------------------------
*/

extern "C" void
    QEacpR_TextureDefineCube(unsigned int id, int size, int levels, int format, int depth)
{
    if (id == 0 || size < 1)
        return;

    if (id >= backend.textures.size())
        backend.textures.resize(id + 64);

    if (id == backend.boundColor || id == backend.boundDepth)
        endPass();

    // a compressed cube is a DDS's: sampled only, every face's levels uploaded
    const bool compressed = isCompressedFormat(textureFormatOf(format));

    auto descriptor = TextureDescriptor {};
    descriptor.width = size;
    descriptor.height = size;
    descriptor.format = textureFormatOf(format);
    descriptor.cube = true;
    descriptor.renderTarget = !compressed;
    descriptor.depth = depth != 0 && !compressed;
    descriptor.mipLevels = levels > 1 ? levels : 0;

    auto& slot = backend.textures[id];
    slot = TextureSlot {};
    slot.format = format;
    slot.cube = true;
    slot.cubeDepth = descriptor.depth;
    slot.levels = levels > 1 ? levels : 1;

    // every level is the GPU's (the faces' passes and generateMipmaps) or
    // the uploads' (QEacpR_TextureUploadFace)
    if (levels > 1 || compressed)
        slot.texture = std::make_unique<Texture>(
            Device::shared(), descriptor, std::span<const TextureSubresource> {});
    else
        slot.texture = std::make_unique<Texture>(Device::shared(), descriptor, nullptr);

    if (!slot.texture->isValid() || !slot.texture->isCube()
        || slot.texture->isRenderTarget() == compressed)
        slot = TextureSlot {};
}

extern "C" void QEacpR_BindCubeFace(unsigned int cube, int face)
{
    if (cube == backend.boundColor && backend.boundDepth == 0 && face == backend.boundFace)
        return;

    // a compressed cube (a DDS's) is no target
    if (cube < backend.textures.size() && backend.textures[cube].texture
        && !backend.textures[cube].texture->isRenderTarget())
        return;

    endPass();
    backend.boundColor = cube;
    backend.boundDepth = 0;
    backend.boundFace = face >= 0 && face < 6 ? face : 0;

    // a face's plane is another face's: what the last pass left is not it
    if (cube < backend.textures.size())
        backend.textures[cube].depthValid = false;
}

extern "C" void
    QEacpR_CopyToCubeFace(unsigned int cube, int face, int x, int y, int width, int height)
{
    if (!backend.frame || face < 0 || face > 5 || width <= 0 || height <= 0)
        return;

    if (cube >= backend.textures.size() || !backend.textures[cube].texture
        || !backend.textures[cube].cube)
        return;

    auto& slot = backend.textures[cube];
    BoundTarget source;

    // the source is the bound target, a 2D one, sampled as QEacpR_BlitTarget
    // samples its source
    if (!boundTarget(source) || source.slice >= 0 || source.texture == slot.texture.get())
        return;

    if (!backend.copyPrograms[0])
        backend.copyPrograms[0] = std::make_unique<CopyProgram>(false);

    if (!backend.copyLibraries[0])
        backend.copyLibraries[0].emplace(Device::shared(), backend.copyPrograms[0]->source());

    const int signature = targetSignature(slot.format, 1);
    auto& pipeline = backend.faceCopyPipelines[signature | (slot.cubeDepth ? 0x10 : 0)];

    if (!pipeline)
    {
        auto descriptor = RenderPipelineDescriptor {};
        descriptor.library = &*backend.copyLibraries[0];
        descriptor.vertexLayout = backend.copyPrograms[0]->vertexLayout();
        descriptor.colorFormat = pixelFormatFor(textureFormatOf(slot.format));
        descriptor.sampleCount = 1;
        descriptor.depth = slot.cubeDepth;
        descriptor.depthCompare = CompareFunction::Always;
        descriptor.depthWrite = false;

        pipeline = std::make_unique<RenderPipeline>(Device::shared(), descriptor);

        if (!pipeline->isValid())
        {
            pipeline.reset();
            return;
        }
    }

    endPass();

    // The face's texel row 0 is GL's bottom row of the box (glCopyTexSubImage2D
    // copies rows upwards) and the top of a pass into it, clip y +1; the box in
    // the source's eacp coordinates, whose t = 0 is GL's top row.
    const float size = (float) slot.texture->width();
    const float sw = (float) source.width;
    const float sh = (float) source.height;

    const float x0 = -1.f;
    const float x1 = -1.f + 2.f * width / size;
    const float y0 = 1.f;
    const float y1 = 1.f - 2.f * height / size;

    const float s0 = x / sw;
    const float s1 = (x + width) / sw;
    const float t0 = 1.f - y / sh;
    const float t1 = 1.f - (y + height) / sh;

    const BlitVertex quad[6] = {
        {{x0, y0}, {s0, t0}},
        {{x1, y0}, {s1, t0}},
        {{x1, y1}, {s1, t1}},
        {{x0, y0}, {s0, t0}},
        {{x1, y1}, {s1, t1}},
        {{x0, y1}, {s0, t1}},
    };

    auto target = ColorTarget {};
    target.texture = slot.texture.get();
    target.clear = false;
    target.slice = face;

    auto descriptor = RenderPassDescriptor {};
    descriptor.label = "renderergl2 cube face copy";

    auto pass = backend.frame->beginMultiTargetPass(std::span<const ColorTarget>(&target, 1),
                                                    descriptor);

    auto& program = *backend.copyPrograms[0];
    program.image = *source.texture;

    pass.setViewport(Graphics::Rect {0.f, 0.f, size, size}, 0.f, 1.f);
    pass.setPipeline(*pipeline);
    pass.setVertexBuffer(backend.vertexStream->write(quad, sizeof(quad)));
    program.bindTextures(pass);
    pass.draw(6);
    pass.end();

    slot.needsClear = false;
}

extern "C" void QEacpR_TextureUploadFace(
    unsigned int cube, int face, int level, int x, int y, int width, int height, const void* pixels)
{
    if (face < 0 || face > 5 || width <= 0 || height <= 0 || !pixels)
        return;

    if (cube >= backend.textures.size() || !backend.textures[cube].texture
        || !backend.textures[cube].cube)
        return;

    auto& slot = backend.textures[cube];

    if (level >= slot.levels)
        return;

    // the face's slice, eacp's face order being GL's, its row 0 GL's texel
    // row 0 (as a draw into the face leaves it)
    auto region = TextureRegion {};
    region.level = level;
    region.slice = face;
    region.origin = TextureOrigin {x, y, 0};
    region.size = TextureExtent {width, height, 1};

    slot.texture->updateSubresource(region, pixels);

    // a cube given contents is not cleared by a pass into one of its faces
    slot.needsClear = false;
}

extern "C" void QEacpR_BlitTarget(unsigned int src,
                                  const int srcBox[4],
                                  unsigned int dstColor,
                                  unsigned int dstDepth,
                                  const int dstBox[4],
                                  int linear)
{
    QEacpR_BindTarget(dstColor, dstDepth);

    if (!backend.frame)
        return;

    const Texture* source = nullptr;

    if (src == 0)
        source = ensureTarget() ? backend.target.get() : nullptr;
    else if (src < backend.textures.size())
        source = backend.textures[src].texture.get();

    BoundTarget target;

    // a pass cannot sample what it renders into
    if (!source || !boundTarget(target) || source == target.texture)
        return;

    if (!beginPass(false, nullptr, false) || backend.scissorEmpty)
        return;

    const int filter = linear ? 1 : 0;

    if (!backend.copyPrograms[filter])
        backend.copyPrograms[filter] = std::make_unique<CopyProgram>(linear != 0);

    if (!backend.copyLibraries[filter])
        backend.copyLibraries[filter].emplace(Device::shared(), backend.copyPrograms[filter]->source());

    auto& pipeline = backend.copyPipelines[filter | (target.signature << 4)];

    if (!pipeline)
    {
        auto descriptor = RenderPipelineDescriptor {};
        descriptor.library = &*backend.copyLibraries[filter];
        descriptor.vertexLayout = backend.copyPrograms[filter]->vertexLayout();
        descriptor.colorFormat = target.format;
        descriptor.sampleCount = target.samples;
        descriptor.depth = true;
        descriptor.depthCompare = CompareFunction::Always;
        descriptor.depthWrite = false;

        pipeline = std::make_unique<RenderPipeline>(Device::shared(), descriptor);

        if (!pipeline->isValid())
        {
            pipeline.reset();
            return;
        }
    }

    // The destination box in clip space straight from GL's window coordinates
    // (clip y is up in both); the source box in eacp's texture coordinates,
    // whose t = 0 is the target's top row, GL's last. Boxes may run backwards
    // (a mirrored blit): the corners are taken as they come.
    const float sw = (float) source->width();
    const float sh = (float) source->height();
    const float dw = (float) target.width;
    const float dh = (float) target.height;

    const float x0 = 2.f * dstBox[0] / dw - 1.f;
    const float y0 = 2.f * dstBox[1] / dh - 1.f;
    const float x1 = 2.f * dstBox[2] / dw - 1.f;
    const float y1 = 2.f * dstBox[3] / dh - 1.f;

    const float s0 = srcBox[0] / sw;
    const float t0 = 1.f - srcBox[1] / sh;
    const float s1 = srcBox[2] / sw;
    const float t1 = 1.f - srcBox[3] / sh;

    const BlitVertex quad[6] = {
        {{x0, y0}, {s0, t0}},
        {{x1, y0}, {s1, t0}},
        {{x1, y1}, {s1, t1}},
        {{x0, y0}, {s0, t0}},
        {{x1, y1}, {s1, t1}},
        {{x0, y1}, {s0, t1}},
    };

    auto& program = *backend.copyPrograms[filter];
    program.image = *source;

    // glBlitFramebuffer ignores the viewport; the scissor still cuts it
    backend.pass->setViewport(Graphics::Rect {0.f, 0.f, dw, dh}, 0.f, 1.f);
    backend.pass->setPipeline(*pipeline);
    backend.pass->setVertexBuffer(backend.vertexStream->write(quad, sizeof(quad)));
    program.bindTextures(*backend.pass);
    backend.pass->draw(6);

    applyViewport();
}

extern "C" void QEacpR_CopyDepth(unsigned int src, unsigned int dstColor, unsigned int dstDepth)
{
    if (!backend.frame)
        return;

    const unsigned int wasColor = backend.boundColor;
    const unsigned int wasDepth = backend.boundDepth;
    const int wasFace = backend.boundFace; // 5f-B

    const Texture* source = nullptr;

    if (src == 0)
        source = ensureTarget() ? backend.target.get() : nullptr;
    else if (auto* slot = targetSlot(src))
        source = slot->texture.get();

    QEacpR_BindTarget(dstColor, dstDepth);

    BoundTarget target;

    if (!source || !source->hasSampleableDepth() || !boundTarget(target))
    {
        rebindTarget(wasColor, wasDepth, wasFace);
        return;
    }

    // the source's plane was drawn by a pass that has ended (the bind ended
    // it), and must not be the plane this pass writes
    const Texture* written = target.depthTexture ? target.depthTexture : target.texture;

    if (source == written || source->width() != target.width || source->height() != target.height)
    {
        rebindTarget(wasColor, wasDepth, wasFace);
        return;
    }

    if (!backend.depthCopyProgram)
        backend.depthCopyProgram = std::make_unique<DepthCopyProgram>();

    if (!backend.depthCopyLibrary)
        backend.depthCopyLibrary.emplace(Device::shared(), backend.depthCopyProgram->source());

    auto& pipeline = backend.depthCopyPipelines[target.signature];

    if (!pipeline)
    {
        auto descriptor = RenderPipelineDescriptor {};
        descriptor.library = &*backend.depthCopyLibrary;
        descriptor.vertexLayout = backend.depthCopyProgram->vertexLayout();
        descriptor.colorFormat = target.format;
        descriptor.sampleCount = target.samples;
        descriptor.colorWriteMask.red = false;
        descriptor.colorWriteMask.green = false;
        descriptor.colorWriteMask.blue = false;
        descriptor.colorWriteMask.alpha = false;
        descriptor.depth = true;
        descriptor.depthCompare = CompareFunction::Always;
        descriptor.depthWrite = true;

        pipeline = std::make_unique<RenderPipeline>(Device::shared(), descriptor);

        if (!pipeline->isValid())
            pipeline.reset();
    }

    // every texel is written, so the plane is cleared on the way in rather
    // than loaded
    *target.depthValid = false;

    if (!pipeline || !beginPass(false, nullptr, true))
    {
        rebindTarget(wasColor, wasDepth, wasFace);
        return;
    }

    const BlitVertex quad[6] = {
        {{-1.f, -1.f}, {0.f, 1.f}},
        {{1.f, -1.f}, {1.f, 1.f}},
        {{1.f, 1.f}, {1.f, 0.f}},
        {{-1.f, -1.f}, {0.f, 1.f}},
        {{1.f, 1.f}, {1.f, 0.f}},
        {{-1.f, 1.f}, {0.f, 0.f}},
    };

    auto& program = *backend.depthCopyProgram;
    program.plane = *source;

    // the whole plane: neither the viewport nor the scissor cuts it
    backend.pass->setViewport(
        Graphics::Rect {0.f, 0.f, (float) target.width, (float) target.height}, 0.f, 1.f);
    backend.pass->clearScissorRect();
    backend.pass->setPipeline(*pipeline);
    backend.pass->setVertexBuffer(backend.vertexStream->write(quad, sizeof(quad)));
    program.bindTextures(*backend.pass);
    backend.pass->draw(6);

    applyViewport();
    applyScissor();

    rebindTarget(wasColor, wasDepth, wasFace);
}

namespace
{
// A pipeline drawing DownsampleProgram into `format`, with a depth plane
// attached (a cube made with depth: the pass takes the face's plane at the
// level it draws) that it neither tests nor writes.
RenderPipeline* downsamplePipeline(PixelFormat format, bool depth)
{
    if (!backend.downsampleProgram)
        backend.downsampleProgram = std::make_unique<DownsampleProgram>();

    if (!backend.downsampleLibrary)
        backend.downsampleLibrary.emplace(Device::shared(), backend.downsampleProgram->source());

    const int key = static_cast<int>(format) * 2 + (depth ? 1 : 0);
    auto& pipeline = backend.downsamplePipelines[key];

    if (!pipeline)
    {
        auto descriptor = RenderPipelineDescriptor {};
        descriptor.library = &*backend.downsampleLibrary;
        descriptor.vertexLayout = backend.downsampleProgram->vertexLayout();
        descriptor.colorFormat = format;
        descriptor.sampleCount = 1;
        descriptor.depth = depth;
        descriptor.depthCompare = DepthCompare::Always;
        descriptor.depthWrite = false;

        pipeline = std::make_unique<RenderPipeline>(Device::shared(), descriptor);

        if (!pipeline->isValid())
            pipeline.reset();
    }

    return pipeline.get();
}

// A single-level texture of `format` and this size, for a copy of one level
// to be sampled while the next is drawn
const Texture* mipScratch(TextureFormat format, int width, int height)
{
    const auto key = (static_cast<std::uint64_t>(format) << 40)
                     | (static_cast<std::uint64_t>(width) << 20) | static_cast<std::uint64_t>(height);
    auto& scratch = backend.mipScratch[key];

    if (!scratch)
    {
        auto descriptor = TextureDescriptor {};
        descriptor.width = width;
        descriptor.height = height;
        descriptor.format = format;
        descriptor.renderTarget = true;

        scratch = std::make_unique<Texture>(Device::shared(), descriptor, nullptr);

        if (!scratch->isValid())
            scratch.reset();
    }

    return scratch.get();
}

/*
Frame::generateMipmaps where the device has none for the format (WebGPU has
none at all): each level of each face drawn from the one above it, in order
with the frame's passes. A pass cannot sample the texture it draws into (a
level of it included, the sampled view being every level), so level N - 1 is
first copied into a scratch texture of its size, and DownsampleProgram draws
that over level N (a ColorTarget at that level and face). The texture is a
render target for it: QEacpR_TextureDefineFormat makes it one on such a device,
and a cube always is one. No pass may be open.
*/
void generateMipsByPasses(TextureSlot& slot)
{
    auto& texture = *slot.texture;
    const auto format = texture.format();
    const bool depth = slot.cube && slot.cubeDepth;
    auto* pipeline = downsamplePipeline(pixelFormatFor(format), depth);

    if (!pipeline || !texture.isRenderTarget())
        return;

    // the whole of the target: clip y = +1 is the level's row 0, as t = 0 is
    // the copy's
    static const BlitVertex quad[6] = {
        {{-1.f, 1.f}, {0.f, 0.f}},
        {{-1.f, -1.f}, {0.f, 1.f}},
        {{1.f, -1.f}, {1.f, 1.f}},
        {{-1.f, 1.f}, {0.f, 0.f}},
        {{1.f, -1.f}, {1.f, 1.f}},
        {{1.f, 1.f}, {1.f, 0.f}},
    };

    auto& program = *backend.downsampleProgram;
    auto* frame = backend.frame;
    const int faces = slot.cube ? 6 : 1;
    const int levels = std::min(slot.levels, texture.mipLevels());

    for (int face = 0; face < faces; face++)
    {
        for (int level = 1; level < levels; level++)
        {
            const int width = std::max(texture.width() >> (level - 1), 1);
            const int height = std::max(texture.height() >> (level - 1), 1);
            const auto* scratch = mipScratch(format, width, height);

            if (!scratch)
                return;

            auto region = TextureCopyRegion {};
            region.sourceLevel = level - 1;
            region.sourceSlice = face;
            region.size = TextureExtent {width, height, 1};
            frame->copy(texture, *scratch, region);

            const ColorTarget target[1] = {{&texture, Graphics::Color::black(), false, level, face, 1}};
            auto descriptor = RenderPassDescriptor {};
            descriptor.depthAction = DepthAction::Clear;

            auto pass = frame->beginMultiTargetPass(target, descriptor);
            program.image = *scratch;
            pass.setPipeline(*pipeline);
            pass.setVertexBuffer(backend.vertexStream->write(quad, sizeof(quad)));
            program.bindTextures(pass);
            pass.draw(6);
            pass.end();
        }
    }
}

// whether this texture's chain is generateMipsByPasses's to build
bool mipsByPasses(const Texture& texture)
{
    return !Device::shared().supportsMipGeneration(texture.format());
}

// what QEacpR_GenerateMipmaps was asked for with no frame open
void buildPendingMips()
{
    auto pending = std::move(backend.pendingMips);
    backend.pendingMips.clear();

    for (auto id : pending)
        if (id < backend.textures.size() && backend.textures[id].texture
            && backend.textures[id].levels > 1)
            generateMipsByPasses(backend.textures[id]);
}
} // namespace

extern "C" void QEacpR_GenerateMipmaps(unsigned int id)
{
    if (id >= backend.textures.size() || !backend.textures[id].texture
        || backend.textures[id].levels < 2)
        return;

    auto& texture = *backend.textures[id].texture;

    // blocks have no average: a DDS's chain is the file's
    if (isCompressedFormat(texture.format()))
        return;

    if (mipsByPasses(texture))
    {
        if (!backend.frame)
        {
            // drawn as the next frame begins, before anything samples it
            if (std::find(backend.pendingMips.begin(), backend.pendingMips.end(), id)
                == backend.pendingMips.end())
                backend.pendingMips.push_back(id);
            return;
        }

        endPass();
        generateMipsByPasses(backend.textures[id]);
        return;
    }

    if (backend.frame)
    {
        // in order with the uploads, which go onto the frame's recording
        endPass();
        backend.frame->generateMipmaps(texture);
        return;
    }

    // no frame (a step without one, G21): a command buffer of its own
    auto commands = Device::shared().makeCommandBuffer();
    commands.generateMipmaps(texture);
    commands.commit();
}

extern "C" int QEacpR_MaxSamples(void)
{
    for (int samples = 8; samples > 1; samples /= 2)
        if (Device::shared().supportsSampleCount(samples))
            return samples;

    return 0;
}

extern "C" int QEacpR_SupportedSamples(int requested)
{
    const int most = QEacpR_MaxSamples();

    if (requested < 2 || most < 2)
        return 0;

    for (int samples = std::min(requested, most); samples > 1; samples--)
        if (Device::shared().supportsSampleCount(samples))
            return samples;

    for (int samples = requested + 1; samples <= most; samples++)
        if (Device::shared().supportsSampleCount(samples))
            return samples;

    return 0;
}

extern "C" void QEacpR_SetGamma(const unsigned char red[256],
                                const unsigned char green[256],
                                const unsigned char blue[256])
{
    if (!backend.gammaRamp)
        return;

    std::uint8_t ramp[256 * 4];

    for (int i = 0; i < 256; i++)
    {
        ramp[i * 4 + 0] = red[i];
        ramp[i * 4 + 1] = green[i];
        ramp[i * 4 + 2] = blue[i];
        ramp[i * 4 + 3] = 255;
    }

    backend.gammaRamp->update(ramp);
}

extern "C" void QEacpR_SetViewport(int x, int y, int width, int height)
{
    backend.viewport = GLRect {x, y, width, height, true};
    applyViewport();
}

extern "C" void QEacpR_SetScissor(int x, int y, int width, int height)
{
    backend.scissor = GLRect {x, y, width, height, true};
    applyScissor();
}

extern "C" void QEacpR_SetDepthRange(float zNear, float zFar)
{
    backend.depthNear = zNear;
    backend.depthFar = zFar;
    applyViewport();
}

extern "C" void QEacpR_Clear(int color, int depth, const float rgba[4], float depthValue)
{
    BoundTarget target;

    if (!backend.frame || !boundTarget(target))
        return;

    if (scissorCoversTarget())
    {
        // the pass's own load action; a pass already open is closed for it
        endPass();
        beginPass(color != 0, rgba, depth != 0);
        return;
    }

    if (beginPass(false, nullptr, false))
        clearQuad(color != 0, depth != 0, rgba, depthValue);
}

extern "C" void QEacpR_Draw(const qeacpDraw_t* draw)
{
    if (!backend.frame || draw->numIndices <= 0)
        return;

    if (draw->program < 0 || draw->program >= QEACP_PROGRAM_COUNT)
        return;

    const StaticGeometry* geometry = nullptr;

    if (draw->geometry)
    {
        auto found = backend.geometry.find(draw->geometry);

        if (found == backend.geometry.end() || !found->second.vertices || !found->second.indices)
            return;

        geometry = &found->second;
    }
    else if (draw->reuseStream)
    {
        if (backend.streamedSerial != backend.streamSerial || !backend.streamedVertices.isValid())
            return;
    }
    else
    {
        // whatever happens to this draw, the stream is no longer the
        // previous one's to reuse
        backend.streamedSerial = 0;

        if (!draw->numVertices || !draw->vertices || !draw->indices)
            return;
    }

    // 5c: a GPU-animated draw is static geometry with its side buffer (and its
    // bones); without them its shader would read nothing
    {
        int vertexBit = 0, boneBit = 0;

        if (draw->program == QEACP_PROGRAM_GENERIC)
            vertexBit = QEACP_GENERIC_VERTEXANIM, boneBit = QEACP_GENERIC_BONEANIM;
        else if (draw->program == QEACP_PROGRAM_LIGHTALL)
            vertexBit = QEACP_LIGHTALL_VERTEXANIM, boneBit = QEACP_LIGHTALL_BONEANIM;
        else if (draw->program == QEACP_PROGRAM_FOGPASS)
            vertexBit = QEACP_FOG_VERTEXANIM, boneBit = QEACP_FOG_BONEANIM;

        if (!animationReady(*draw, geometry, vertexBit, boneBit))
            return;
    }

    if (!beginPass(false, nullptr, false))
        return;

    // streamed first, before anything can drop the draw, so the stages after
    // it that reuse the stream find this draw's geometry and not an older one
    if (!geometry && !draw->reuseStream)
    {
        backend.streamedVertices = backend.vertexStream->write(
            draw->vertices, (std::int64_t) sizeof(qeacpVertex_t) * draw->numVertices);
        backend.streamedIndices = backend.indexStream->write(
            draw->indices, (std::int64_t) sizeof(std::uint32_t) * draw->numIndices);
        backend.streamedSerial = backend.streamSerial;
    }

    BoundTarget target;

    if (backend.scissorEmpty || !boundTarget(target))
        return;

    auto& variant = variantFor(draw->program, draw->variant, draw->sampling);

    if (!variant.library->isValid())
        return;

    const auto* pipeline = pipelineFor(*draw, variant, target);

    if (!pipeline)
        return;

    auto& diffuse = textureFor(draw->textures[QEACP_TEXTURE_DIFFUSE]);

    // a pass cannot sample the target it renders into (GL's feedback loop is
    // undefined too); none of the engine's draws asks for it
    if (&diffuse == target.texture)
        return;

    switch (draw->program)
    {
        case QEACP_PROGRAM_GENERIC:
        {
            auto& program = static_cast<GenericProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw->mvp);
            program.baseColor = asFloat4(draw->baseColor);
            program.vertColor = asFloat4(draw->vertColor);
            program.texMatrix01 = asFloat4x4(&draw->texMatrix[0][0]);
            program.texMatrix23 = asFloat4x4(&draw->texMatrix[4][0]);
            program.tcGen = asFloat4(draw->tcGen);
            program.tcGenVector0 = asFloat4(draw->tcGenVector0);
            program.tcGenVector1 = asFloat4(draw->tcGenVector1);
            program.localViewOrigin = asFloat4(draw->localViewOrigin);
            program.alphaTest = asFloat4(draw->alphaTest);
            program.deform = asFloat4(draw->deform);
            program.deformParams = asFloat4(draw->deformParams);
            program.rgbaGen = asFloat4(draw->rgbaGen);
            program.ambientLight = asFloat4(draw->ambientLight);
            program.directedLight = asFloat4(draw->directedLight);
            program.modelLightDir = asFloat4(draw->modelLightDir);
            program.fogDistance = asFloat4(draw->fogDistance);
            program.fogDepth = asFloat4(draw->fogDepth);
            program.fogColorMask = asFloat4(draw->fogColorMask);
            program.image = diffuse;
            bindAnimation(
                program, *draw, geometry, QEACP_GENERIC_VERTEXANIM, QEACP_GENERIC_BONEANIM);
            break;
        }

        case QEACP_PROGRAM_FLARE:
        {
            if (!backend.flareState[backend.flareCurrent])
                return;

            auto& program = static_cast<FlareProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw->mvp);
            program.baseColor = asFloat4(draw->baseColor);
            program.vertColor = asFloat4(draw->vertColor);
            program.texMatrix01 = asFloat4x4(&draw->texMatrix[0][0]);
            program.texMatrix23 = asFloat4x4(&draw->texMatrix[4][0]);
            program.alphaTest = asFloat4(draw->alphaTest);
            program.flare = asFloat4(draw->flare);
            program.image = diffuse;
            program.state = *backend.flareState[backend.flareCurrent];
            break;
        }

        case QEACP_PROGRAM_LIGHTALL:
        {
            auto& program = static_cast<LightAllProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw->mvp);
            program.modelMatrix = asFloat4x4(draw->modelMatrix);
            program.baseColor = asFloat4(draw->baseColor);
            program.vertColor = asFloat4(draw->vertColor);
            program.texMatrix01 = asFloat4x4(&draw->texMatrix[0][0]);
            program.texMatrix23 = asFloat4x4(&draw->texMatrix[4][0]);
            program.tcGen = asFloat4(draw->tcGen);
            program.tcGenVector0 = asFloat4(draw->tcGenVector0);
            program.tcGenVector1 = asFloat4(draw->tcGenVector1);
            program.localViewOrigin = asFloat4(draw->localViewOrigin);
            program.viewOrigin = asFloat4(draw->viewOrigin);
            program.alphaTest = asFloat4(draw->alphaTest);
            program.lightOrigin = asFloat4(draw->lightOrigin);
            program.lightInfo = asFloat4(draw->lightInfo);
            program.ambientLight = asFloat4(draw->ambientLight);
            program.directedLight = asFloat4(draw->directedLight);
            program.normalScale = asFloat4(draw->normalScale);
            program.specularScale = asFloat4(draw->specularScale);
            program.enableTextures = asFloat4(draw->enableTextures);
            program.diffuseMap = diffuse;
            program.lightMap = textureFor(draw->textures[QEACP_TEXTURE_LIGHTMAP]);
            program.normalMap = textureFor(draw->textures[QEACP_TEXTURE_NORMAL]);
            program.deluxeMap = textureFor(draw->textures[QEACP_TEXTURE_DELUXE]);
            program.specularMap = textureFor(draw->textures[QEACP_TEXTURE_SPECULAR]);
            program.primaryLightOrigin = asFloat4(draw->primaryLightOrigin);
            program.primaryLightColor = asFloat4(draw->primaryLightColor);
            program.primaryLightAmbient = asFloat4(draw->primaryLightAmbient);
            program.fbufScale = asFloat4(draw->fbufScale);
            {
                auto& mask = textureFor(draw->textures[QEACP_TEXTURE_SHADOWMAP]);

                // the mask is not the target this draws into (GL's feedback loop)
                if (&mask == target.texture)
                    return;

                program.shadowMask = mask;
            }

            // 5f-B: the environment cube where the variant reads it, a black one
            // elsewhere (bound as the other unread members are)
            {
                const bool reads = (draw->variant & QEACP_LIGHTALL_CUBEMAP) != 0;
                auto& cube = cubeFor(reads ? draw->cubeTexture : 0);

                // not the cube this draws into
                if (&cube == target.texture)
                    return;

                program.cubeMap = cube;
                program.cubeMapInfo = asFloat4(draw->cubeMapInfo);
            }

            bindAnimation(
                program, *draw, geometry, QEACP_LIGHTALL_VERTEXANIM, QEACP_LIGHTALL_BONEANIM);
            break;
        }

        case QEACP_PROGRAM_FOGPASS:
        {
            auto& program = static_cast<FogPassProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw->mvp);
            program.deform = asFloat4(draw->deform);
            program.deformParams = asFloat4(draw->deformParams);
            program.fogDistance = asFloat4(draw->fogDistance);
            program.fogDepth = asFloat4(draw->fogDepth);
            program.color = asFloat4(draw->color);
            bindAnimation(program, *draw, geometry, QEACP_FOG_VERTEXANIM, QEACP_FOG_BONEANIM);
            break;
        }

        case QEACP_PROGRAM_DLIGHT:
        {
            auto& program = static_cast<DlightProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw->mvp);
            program.deform = asFloat4(draw->deform);
            program.deformParams = asFloat4(draw->deformParams);
            program.color = asFloat4(draw->color);
            program.dlightInfo = asFloat4(draw->dlightInfo);
            program.alphaTest = asFloat4(draw->alphaTest);
            program.image = diffuse;
            break;
        }

        case QEACP_PROGRAM_TONEMAP:
        {
            auto& program = static_cast<ToneMapProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw->mvp);
            program.colorScale = asFloat4(draw->color);
            program.texFlip = asFloat4(draw->texFlip);
            program.autoExposure = asFloat4(draw->autoExposureMinMax);
            program.tone = asFloat4(draw->toneMinAvgMaxLinear);
            program.target = Array<float, 4> {(float) target.height, 0.f, 0.f, 0.f};
            program.image = diffuse;
            program.levels = textureFor(draw->textures[QEACP_TEXTURE_LIGHTMAP]);
            break;
        }

        case QEACP_PROGRAM_CALCLEVELS:
        {
            auto& program = static_cast<CalcLevelsProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw->mvp);
            program.texFlip = asFloat4(draw->texFlip);
            program.invTexRes = asFloat4(draw->invTexRes);
            program.image = diffuse;
            break;
        }

        case QEACP_PROGRAM_SHADOWMASK:
        {
            auto& program = static_cast<ShadowMaskProgram&>(*variant.program);

            // the planes it samples: each a sampleable target's, none the one
            // drawn into; a cascade the variant does not read stays unbound
            Uniform<TextureDepth2D>* planes[QEACP_DEPTH_COUNT] = {&program.screenDepth,
                                                                  &program.shadowMap1,
                                                                  &program.shadowMap2,
                                                                  &program.shadowMap3,
                                                                  &program.shadowMap4};
            const int needed = (draw->variant & QEACP_SHADOWMASK_CASCADE) ? QEACP_DEPTH_COUNT : 2;

            for (int k = 0; k < QEACP_DEPTH_COUNT; k++)
            {
                const Texture* plane = nullptr;

                if (auto* slot = targetSlot(draw->depthTextures[k]))
                    plane = slot->texture.get();

                if (k >= needed)
                {
                    // bindTextures binds every member that holds a target
                    planes[k]->value = nullptr;
                    continue;
                }

                if (!plane || !plane->hasSampleableDepth() || plane == target.texture)
                    return;

                *planes[k] = *plane;
            }

            program.shadowMvp1 = asFloat4x4(draw->shadowMvp[0]);
            program.shadowMvp2 = asFloat4x4(draw->shadowMvp[1]);
            program.shadowMvp3 = asFloat4x4(draw->shadowMvp[2]);
            program.shadowMvp4 = asFloat4x4(draw->shadowMvp[3]);
            program.viewOrigin = asFloat4(draw->viewOrigin);
            program.viewForward = asFloat4(draw->viewForward);
            program.viewLeft = asFloat4(draw->viewLeft);
            program.viewUp = asFloat4(draw->viewUp);
            program.viewInfo = asFloat4(draw->viewInfo);
            program.shadowInfo = asFloat4(draw->shadowInfo);
            break;
        }

        // 5f-A
        case QEACP_PROGRAM_DEPTHBLUR:
        case QEACP_PROGRAM_SSAO:
        case QEACP_PROGRAM_PSHADOW:
        case QEACP_PROGRAM_BOKEH:
        case QEACP_PROGRAM_GREYSCALE:
            if (!bindEffect(*draw, variant, target, diffuse))
                return;
            break;

        default:
        {
            // 5f-A: texturecolor reading a depth image
            if (draw->variant & QEACP_TEXTURECOLOR_DEPTH)
            {
                if (!bindEffect(*draw, variant, target, diffuse))
                    return;
                break;
            }

            auto& program = static_cast<TextureColorProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw->mvp);
            program.color = asFloat4(draw->color);
            program.texFlip = asFloat4(draw->texFlip);
            program.image = diffuse;
            break;
        }
    }

    auto& pass = *backend.pass;

    pass.setPipeline(*pipeline);
    pass.setUniforms(*variant.program);
    variant.program->bindTextures(pass);
    variant.program->bindBuffers(pass); // 5c: the animation's, where bound

    if (geometry)
    {
        pass.setVertexBuffer(*geometry->vertices);
        pass.drawIndexed(*geometry->indices,
                         draw->numIndices,
                         draw->indexSize == 2 ? IndexFormat::UInt16 : IndexFormat::UInt32,
                         draw->firstIndex);
    }
    else
    {
        pass.setVertexBuffer(backend.streamedVertices);
        pass.drawIndexed(backend.streamedIndices, draw->numIndices, IndexFormat::UInt32);
    }

    backend.draws++;
}

extern "C" void QEacpR_GeometryDefine(unsigned int id,
                                      const qeacpVertex_t* vertices,
                                      int numVertices,
                                      const void* indices,
                                      int indexBytes)
{
    QEacpR_GeometryDelete(id);

    if (!vertices || numVertices <= 0 || !indices || indexBytes <= 0)
        return;

    auto& geometry = backend.geometry[id];
    const auto vertexBytes = (std::int64_t) sizeof(qeacpVertex_t) * numVertices;

    geometry.vertices = std::make_unique<Buffer>(
        Device::shared(), vertices, vertexBytes, BufferUsage::Vertex, BufferStorage::Device);
    geometry.indices = std::make_unique<Buffer>(
        Device::shared(), indices, (std::int64_t) indexBytes, BufferUsage::Index, BufferStorage::Device);
    geometry.bytes = vertexBytes + indexBytes;

    if (!geometry.vertices->isValid() || !geometry.indices->isValid())
    {
        backend.geometry.erase(id);
        return;
    }

    backend.staticBytes += geometry.bytes;
}

extern "C" void QEacpR_GeometryDelete(unsigned int id)
{
    auto found = backend.geometry.find(id);

    if (found == backend.geometry.end())
        return;

    backend.staticBytes -= found->second.bytes;
    backend.geometry.erase(found);
}

extern "C" unsigned int QEacpR_StreamSerial(void)
{
    return backend.streamSerial;
}

extern "C" void QEacpR_Submit(void)
{
    endPass();

    if (backend.frame)
        backend.frame->flush();
}

extern "C" int QEacpR_SupportsReadback(void)
{
    return Device::shared().supportsReadback() ? 1 : 0;
}

extern "C" int QEacpR_ReadPixels(int x, int y, int width, int height, void* rgba)
{
    BoundTarget target;

    if (!backend.frame || width <= 0 || height <= 0 || !boundTarget(target))
        return 0;

    // the Web's frame: eacp would leave the bytes as they were
    if (!QEacpR_SupportsReadback())
        return 0;

    if (x < 0 || y < 0 || x + width > target.width || y + height > target.height)
        return 0;

    QEacpR_Submit();

    const int format =
        backend.boundColor == 0 ? -1 : backend.textures[backend.boundColor].format;
    const int texelBytes = format == QEACP_FORMAT_RGBA16F ? 8 : 4;

    // a 2D target's eacp row 0 is GL's top row; a cube face's is GL's texel
    // row 0 (draws into a face are flipped to make it so), which is the first
    // row GL reads out of a face (exportCubemaps)
    const bool face = target.slice >= 0;

    std::vector<std::uint8_t> texels((std::size_t) width * height * texelBytes);

    if (face)
    {
        auto region = TextureRegion {};
        region.slice = target.slice;
        region.origin = TextureOrigin {x, y, 0};
        region.size = TextureExtent {width, height, 1};
        region.bytesPerRow = width * texelBytes;
        target.texture->readSubresource(region, texels.data());
    }
    else
    {
        target.texture->read(toTarget(GLRect {x, y, width, height, true}, target.height),
                             texels.data(),
                             width * texelBytes);
    }

    // glReadPixels of a float or normalised colour into bytes: clamped, scaled
    // and rounded
    auto toByte = [](float value)
    {
        value = value < 0.f ? 0.f : (value > 1.f ? 1.f : value);
        return (std::uint8_t) std::lround(value * 255.f);
    };

    // eacp's rows top-down, GL's bottom-up (a face's both from texel row 0),
    // in RGBA
    auto* out = static_cast<std::uint8_t*>(rgba);

    for (int row = 0; row < height; row++)
    {
        const int srcRow = face ? row : height - 1 - row;
        const auto* src = texels.data() + (std::size_t) srcRow * width * texelBytes;
        auto* dst = out + (std::size_t) row * width * 4;

        for (int i = 0; i < width; i++)
        {
            switch (format)
            {
                case -1: // the frame target, BGRA8
                    dst[i * 4 + 0] = src[i * 4 + 2];
                    dst[i * 4 + 1] = src[i * 4 + 1];
                    dst[i * 4 + 2] = src[i * 4 + 0];
                    dst[i * 4 + 3] = src[i * 4 + 3];
                    break;

                case QEACP_FORMAT_RGBA16F:
                {
                    std::uint16_t half[4];
                    std::memcpy(half, src + i * 8, sizeof(half));

                    for (int k = 0; k < 4; k++)
                        dst[i * 4 + k] = toByte(eacp::GPU::halfToFloat(half[k]));
                    break;
                }

                case QEACP_FORMAT_R32F:
                {
                    float value;
                    std::memcpy(&value, src + i * 4, sizeof(value));
                    dst[i * 4 + 0] = toByte(value);
                    dst[i * 4 + 1] = dst[i * 4 + 2] = 0;
                    dst[i * 4 + 3] = 255;
                    break;
                }

                default:
                    std::memcpy(dst + i * 4, src + i * 4, 4);
                    break;
            }
        }
    }

    return 1;
}

/*
-----------------------------------------------------------------------------
5c: GPU animation's side buffers and the flares' occlusion queries
-----------------------------------------------------------------------------
*/

extern "C" void QEacpR_GeometryDefineExtra(unsigned int id, const float* data, int numFloats)
{
    auto found = backend.geometry.find(id);

    if (found == backend.geometry.end())
        return;

    auto& geometry = found->second;

    if (geometry.extra)
    {
        geometry.bytes -= geometry.extra->size();
        backend.staticBytes -= geometry.extra->size();
        geometry.extra.reset();
    }

    if (!data || numFloats <= 0)
        return;

    const auto bytes = (std::int64_t) sizeof(float) * numFloats;

    geometry.extra = std::make_unique<Buffer>(
        Device::shared(), data, bytes, BufferUsage::Storage, BufferStorage::Device);

    if (!geometry.extra->isValid())
    {
        geometry.extra.reset();
        return;
    }

    geometry.bytes += bytes;
    backend.staticBytes += bytes;
}

namespace
{
// A depth probe: the clear quad at the probe's depth, tested LEQUAL against
// what the frame drew, writing nothing. The scissor makes it one pixel. One
// per bound-target kind (5d: the HDR renderFbo, multisampled or not).
const RenderPipeline* probePipeline(const BoundTarget& target)
{
    auto& slot = backend.probePipelines[target.signature];

    if (slot)
        return slot.get();

    if (!backend.clearProgram)
        backend.clearProgram = std::make_unique<ClearProgram>();

    if (!backend.clearLibrary)
        backend.clearLibrary.emplace(Device::shared(), backend.clearProgram->source());

    auto descriptor = RenderPipelineDescriptor {};
    descriptor.library = &*backend.clearLibrary;
    descriptor.vertexLayout = backend.clearProgram->vertexLayout();
    descriptor.colorFormat = target.format;
    descriptor.sampleCount = target.samples;
    descriptor.colorWriteMask = ColorWriteMask::none();
    descriptor.depth = true;
    descriptor.depthCompare = CompareFunction::LessEqual;
    descriptor.depthWrite = false;

    auto pipeline = std::make_unique<RenderPipeline>(Device::shared(), descriptor);

    if (!pipeline->isValid())
        return nullptr;

    slot = std::move(pipeline);
    return slot.get();
}
} // namespace

// glReadPixels of one depth texel per flare, as occlusion queries: a pass of
// its own names the query set, each probe is a query, and the frame is
// submitted and waited for so the answer is this frame's (GL's readback
// waits too, once per flare; this waits once per view).
extern "C" int QEacpR_TestDepths(int count, const int* xy, const float* depths, int* visible)
{
    // the bound target's depth (5d: tr.renderFbo's when HDR or MSAA is on,
    // a multisampled plane counting samples as GL's resolved read would not)
    BoundTarget target;

    // 5f-B: not into a cube face (a flare in a cubemap view): the engine reads
    // the depth back instead, which answers "visible"
    if (count <= 0 || !backend.frame || !boundTarget(target) || !*target.depthValid
        || target.slice >= 0)
        return 0;

    if (!Device::shared().supportsOcclusionQueries())
        return 0;

    if (!backend.queries || backend.queries->size() < count)
    {
        backend.queries = std::make_unique<OcclusionQueries>(Device::shared(), count < 256 ? 256 : count);

        if (!backend.queries->isValid())
        {
            backend.queries.reset();
            return 0;
        }
    }

    const auto* pipeline = probePipeline(target);

    if (!pipeline)
        return 0;

    endPass();

    auto descriptor = RenderPassDescriptor {};
    descriptor.clear = false;
    descriptor.depthAction = DepthAction::Resume;
    descriptor.depthTarget.texture = target.depthTexture;
    descriptor.occlusionQueries = backend.queries.get();
    descriptor.label = "renderergl2 flare probes";

    auto pass = backend.frame->beginPass(*target.texture, descriptor);

    static const ClearVertex quad[6] = {
        {{-1.f, 1.f}}, {{-1.f, -1.f}}, {{1.f, -1.f}}, {{-1.f, 1.f}}, {{1.f, -1.f}}, {{1.f, 1.f}}};

    const auto vertices = backend.vertexStream->write(quad, sizeof(quad));
    auto& program = *backend.clearProgram;

    pass.clearViewport();
    pass.setPipeline(*pipeline);
    pass.setVertexBuffer(vertices);

    for (int i = 0; i < count; i++)
    {
        const int x = xy[i * 2 + 0];
        const int y = xy[i * 2 + 1];

        // off the target there is no depth to test; GL reads nothing there
        // either, so the flare is hidden
        if (x < 0 || y < 0 || x >= target.width || y >= target.height)
            continue;

        program.color = Array<float, 4> {0.f, 0.f, 0.f, 0.f};
        program.depth = Array<float, 4> {depths[i], 0.f, 0.f, 0.f};

        pass.setScissorRect(toTarget(GLRect {x, y, 1, 1, true}, target.height));
        pass.setUniforms(program);
        pass.beginOcclusionQuery(i, OcclusionMode::SampleCount);
        pass.draw(6);
        pass.endOcclusionQuery();
    }

    pass.end();
    backend.frame->flush();

    backend.queryResults.assign((std::size_t) count, 0);
    backend.queries->read(backend.queryResults);

    for (int i = 0; i < count; i++)
    {
        const int x = xy[i * 2 + 0];
        const int y = xy[i * 2 + 1];
        const bool inside = x >= 0 && y >= 0 && x < target.width && y < target.height;

        visible[i] = inside && backend.queryResults[(std::size_t) i] != 0;
    }

    return 1;
}

extern "C" int QEacpR_TestFlaresOnGpu(int count,
                                      const int* slots,
                                      const int* xy,
                                      const float* depths,
                                      const float* steps,
                                      const int* resets,
                                      float startStep)
{
    constexpr int stateWidth = 256;
    BoundTarget target;

    // as QEacpR_TestDepths: not into a cube face; and the plane is sampled,
    // so it is one sampleable, single-sampled plane
    if (count <= 0 || count > stateWidth || !backend.frame || !boundTarget(target)
        || !*target.depthValid || target.slice >= 0 || target.samples > 1)
        return 0;

    const auto* plane = target.depthTexture ? target.depthTexture : target.texture;

    if (!plane || !plane->hasSampleableDepth())
        return 0;

    for (auto& state : backend.flareState)
    {
        if (state)
            continue;

        auto descriptor = TextureDescriptor {};
        descriptor.width = stateWidth;
        descriptor.height = 1;
        descriptor.format = TextureFormat::RGBA16Float;
        descriptor.renderTarget = true;

        state = std::make_unique<Texture>(Device::shared(), descriptor, nullptr);

        if (!state->isValid())
        {
            state.reset();
            return 0;
        }
    }

    if (!backend.flareTestProgram)
        backend.flareTestProgram = std::make_unique<FlareTestProgram>();

    if (!backend.flareTestLibrary)
        backend.flareTestLibrary.emplace(Device::shared(), backend.flareTestProgram->source());

    if (!backend.flareTestPipeline)
    {
        auto descriptor = RenderPipelineDescriptor {};
        descriptor.library = &*backend.flareTestLibrary;
        descriptor.vertexLayout = backend.flareTestProgram->vertexLayout();
        descriptor.colorFormat = pixelFormatFor(TextureFormat::RGBA16Float);
        descriptor.sampleCount = 1;

        backend.flareTestPipeline = std::make_unique<RenderPipeline>(Device::shared(), descriptor);

        if (!backend.flareTestPipeline->isValid())
        {
            backend.flareTestPipeline.reset();
            return 0;
        }
    }

    // one quad over each tested slot's texel
    std::vector<FlareTestVertex> vertices;
    vertices.reserve((std::size_t) count * 6);

    for (int i = 0; i < count; i++)
    {
        const int slot = slots[i];
        const int x = xy[i * 2 + 0];
        const int y = xy[i * 2 + 1];

        if (slot < 0 || slot >= stateWidth)
            continue;

        // off the target there is no depth to test: hidden, as there
        const bool inside = x >= 0 && y >= 0 && x < target.width && y < target.height;
        const float left = (float) slot / stateWidth * 2.f - 1.f;
        const float right = (float) (slot + 1) / stateWidth * 2.f - 1.f;
        const float probe[4] = {inside ? (float) x : 0.f,
                                inside ? (float) (target.height - 1 - y) : 0.f,
                                depths[i],
                                inside ? 1.f : 0.f};
        const float fade[4] = {steps[i], resets[i] ? 1.f : 0.f, (float) slot, startStep};
        const float corners[6][2] = {
            {left, 1.f}, {left, -1.f}, {right, -1.f}, {left, 1.f}, {right, -1.f}, {right, 1.f}};

        for (const auto& corner : corners)
        {
            auto vertex = FlareTestVertex {};
            std::memcpy(vertex.xy, corner, sizeof(vertex.xy));
            std::memcpy(vertex.probe, probe, sizeof(probe));
            std::memcpy(vertex.fade, fade, sizeof(fade));
            vertices.push_back(vertex);
        }
    }

    if (vertices.empty())
        return 1;

    endPass();

    // the slots not tested keep their intensity
    const auto& from = *backend.flareState[backend.flareCurrent];
    const auto& into = *backend.flareState[1 - backend.flareCurrent];
    backend.frame->copy(from, into);

    auto descriptor = RenderPassDescriptor {};
    descriptor.clear = false;
    descriptor.label = "renderergl2 flare visibility";

    auto pass = backend.frame->beginPass(into, descriptor);
    auto& program = *backend.flareTestProgram;
    program.depthPlane = *plane;
    program.state = from;

    pass.setPipeline(*backend.flareTestPipeline);
    pass.setVertexBuffer(backend.vertexStream->write(
        vertices.data(), (std::int64_t) (vertices.size() * sizeof(FlareTestVertex))));
    program.bindTextures(pass);
    pass.draw((int) vertices.size());
    pass.end();

    backend.flareCurrent = 1 - backend.flareCurrent;
    return 1;
}

extern "C" void QEacpR_GetStats(int* draws, int* pipelines, int* programs, int* staticKiB)
{
    *draws = backend.draws;
    *pipelines = backend.pipelinesBuilt;
    *programs = backend.programsBuilt;
    *staticKiB = (int) (backend.staticBytes / 1024);
}

/*
-----------------------------------------------------------------------------
5f-A: GL's occlusion queries (the sun rays' visibility). Begin ends the open
pass, so that the next pass - the one the sun's quad opens - names the
query's set and counts into it; End ends that pass. The result is read the
frame after, as GL reads it, and waits for the frame that wrote it.
-----------------------------------------------------------------------------
*/

extern "C" int QEacpR_SupportsOcclusionQueries(void)
{
    return Device::shared().supportsOcclusionQueries() ? 1 : 0;
}

extern "C" void QEacpR_BeginQuery(unsigned int id)
{
    if (id == 0)
        return;

    endPass();

    auto& queries = backend.glQueries[id];

    if (!queries)
        queries = std::make_unique<OcclusionQueries>(Device::shared(), 1);

    backend.glQueryRecorded[id] = false;
    backend.pendingQuery = queries->isValid() ? id : 0;
}

extern "C" void QEacpR_EndQuery(void)
{
    if (backend.queryOpen)
        endPass();

    backend.pendingQuery = 0;
}

extern "C" unsigned int QEacpR_QueryResult(unsigned int id)
{
    auto found = backend.glQueries.find(id);

    // a query whose last Begin..End drew nothing counted nothing
    if (found == backend.glQueries.end() || !found->second || !backend.glQueryRecorded[id])
        return 0;

    const auto samples = found->second->result(0);

    return samples > 0xffffffffu ? 0xffffffffu : (unsigned int) samples;
}

extern "C" void QEacpR_DeleteQuery(unsigned int id)
{
    if (backend.pendingQuery == id)
        backend.pendingQuery = 0;

    backend.glQueries.erase(id);
    backend.glQueryRecorded.erase(id);
}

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
//     polygon offset and colour mask. The target's format, sample count and
//     depth plane are fixed, so they are not in the key.

#include "RendererEacp.h"
#include "EacpShaders.h"
#include "tr_eacp_bridge.h"

#include <eacp/GPU/GPU.h>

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

    // by programKey: program, variant bits, sampling
    std::unordered_map<std::uint32_t, ProgramVariant> programs;
    std::unordered_map<std::uint64_t, std::unique_ptr<RenderPipeline>> pipelines;

    std::unordered_map<unsigned int, StaticGeometry> geometry;
    std::int64_t staticBytes = 0;

    // the last streamed draw's ranges, for reuseStream
    BufferRange streamedVertices;
    BufferRange streamedIndices;
    unsigned int streamSerial = 1;
    unsigned int streamedSerial = 0;

    std::unique_ptr<ClearProgram> clearProgram;
    std::optional<ShaderLibrary> clearLibrary;
    std::unique_ptr<RenderPipeline> clearPipelines[4]; // bit 0 colour, bit 1 depth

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
    std::unique_ptr<RenderPipeline> probePipeline;
    std::vector<std::uint64_t> queryResults;
};

Backend backend;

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
        case QEACP_PROGRAM_GENERIC: return variant & 0x1f;
        case QEACP_PROGRAM_LIGHTALL: return variant & 0x1fff;
        case QEACP_PROGRAM_FOGPASS:
            return variant & (QEACP_FOG_DEFORM | QEACP_FOG_VERTEXANIM | QEACP_FOG_BONEANIM);
        case QEACP_PROGRAM_DLIGHT: return variant & QEACP_DLIGHT_DEFORM;
        default: return 0;
    }
}

// fogpass samples nothing, so it has one variant per bit set, not four
int samplingBitsFor(int program, int sampling)
{
    return program == QEACP_PROGRAM_FOGPASS ? 0 : (sampling & 3);
}

std::uint32_t programKey(int program, int variant, int sampling)
{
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
            case QEACP_PROGRAM_LIGHTALL:
                variant.program = std::make_unique<LightAllProgram>(bits, sampling);
                break;
            case QEACP_PROGRAM_FOGPASS:
                variant.program = std::make_unique<FogPassProgram>(bits);
                break;
            case QEACP_PROGRAM_DLIGHT:
                variant.program = std::make_unique<DlightProgram>(bits, sampling);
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

std::uint64_t pipelineKey(const qeacpDraw_t& draw)
{
    const std::uint32_t bits = draw.stateBits
                               & (QEACP_GLS_SRCBLEND_BITS | QEACP_GLS_DSTBLEND_BITS
                                  | QEACP_GLS_DEPTHMASK_TRUE | QEACP_GLS_DEPTHTEST_DISABLE
                                  | QEACP_GLS_DEPTHFUNC_EQUAL | QEACP_GLS_DEPTHFUNC_GREATER);

    // bits 0-18: GLS_*; 20-22 program; 23-24 sampling; 25-26 cull; 27 polygon
    // offset; 28-31 colour mask; 32-47 the program's variant bits
    std::uint64_t key = bits;
    key |= (std::uint64_t) (draw.program & 0x7) << 20;
    key |= (std::uint64_t) samplingBitsFor(draw.program, draw.sampling) << 23;
    key |= (std::uint64_t) (draw.cull & 0x3) << 25;
    key |= (std::uint64_t) (draw.polygonOffset ? 1 : 0) << 27;
    key |= (std::uint64_t) (draw.colorMask & 0xf) << 28;
    key |= (std::uint64_t) (variantBitsFor(draw.program, draw.variant) & 0xffff) << 32;
    return key;
}

const RenderPipeline* pipelineFor(const qeacpDraw_t& draw, ProgramVariant& variant)
{
    const auto key = pipelineKey(draw);
    auto found = backend.pipelines.find(key);

    if (found != backend.pipelines.end())
        return found->second.get();

    auto descriptor = RenderPipelineDescriptor {};
    descriptor.library = &*variant.library;
    descriptor.vertexLayout = variant.program->vertexLayout();
    descriptor.topology = PrimitiveTopology::Triangles;
    descriptor.colorFormat = PixelFormat::BGRA8Unorm;
    descriptor.sampleCount = 1;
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

    descriptor.frontFace = Winding::CounterClockwise;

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

// GL's rectangle (origin bottom-left) as eacp's (origin top-left)
Graphics::Rect toTarget(const GLRect& rect)
{
    return Graphics::Rect {(float) rect.x,
                           (float) (backend.targetHeight - (rect.y + rect.h)),
                           (float) rect.w,
                           (float) rect.h};
}

void applyViewport()
{
    if (!backend.pass)
        return;

    const auto& v = backend.viewport;

    // eacp ignores a viewport outside the target rather than clamping it;
    // the engine's never are, but an unset one is the whole target
    if (!v.set || v.x < 0 || v.y < 0 || v.w <= 0 || v.h <= 0
        || v.x + v.w > backend.targetWidth || v.y + v.h > backend.targetHeight)
    {
        backend.pass->setViewport(
            Graphics::Rect {0.f, 0.f, (float) backend.targetWidth, (float) backend.targetHeight},
            backend.depthNear,
            backend.depthFar);
        return;
    }

    backend.pass->setViewport(toTarget(v), backend.depthNear, backend.depthFar);
}

void applyScissor()
{
    if (!backend.pass)
        return;

    if (!backend.scissor.set)
        backend.pass->clearScissorRect();
    else
        backend.pass->setScissorRect(toTarget(backend.scissor));
}

void endPass()
{
    if (backend.pass)
    {
        backend.pass->end();
        backend.pass.reset();
    }
}

bool beginPass(bool clearColor, const float* color, bool clearDepth)
{
    if (backend.pass)
        return true;

    if (!backend.frame || !ensureTarget())
        return false;

    auto descriptor = RenderPassDescriptor {};

    if (backend.targetNeedsClear)
    {
        // a new target's contents are undefined; GL's back buffer starts black
        descriptor.clear = true;
        descriptor.clearColor = Graphics::Color {0.f, 0.f, 0.f, 1.f};
        clearDepth = true;
        backend.targetNeedsClear = false;
    }
    else
    {
        descriptor.clear = clearColor;
    }

    if (clearColor && color)
        descriptor.clearColor = Graphics::Color {color[0], color[1], color[2], color[3]};

    descriptor.clearDepth = 1.f;
    descriptor.depthAction =
        (clearDepth || !backend.depthValid) ? DepthAction::Keep : DepthAction::Resume;
    descriptor.label = "renderergl2";

    backend.pass.reset(new RenderPass(backend.frame->beginPass(*backend.target, descriptor)));
    backend.depthValid = true;

    applyViewport();
    applyScissor();
    return true;
}

bool scissorCoversTarget()
{
    const auto& s = backend.scissor;

    return !s.set
           || (s.x <= 0 && s.y <= 0 && s.x + s.w >= backend.targetWidth
               && s.y + s.h >= backend.targetHeight);
}

void clearQuad(bool color, bool depth, const float rgba[4], float depthValue)
{
    const int variant = (color ? 1 : 0) | (depth ? 2 : 0);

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
        descriptor.colorFormat = PixelFormat::BGRA8Unorm;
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
    if (id < backend.textures.size() && backend.textures[id].texture)
        return *backend.textures[id].texture;

    return *backend.white;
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
}

extern "C" const char* QEacpR_DeviceName(void)
{
    static std::string name;

    name = "eacp: " + Device::shared().name();
    return name.c_str();
}

extern "C" int QEacpR_MaxTextureSize(void)
{
    // D3D12's and Metal's 2D limit on every device eacp runs on
    return 16384;
}

extern "C" void QEacpR_SetTargetSize(int width, int height)
{
    backend.wantedWidth = width;
    backend.wantedHeight = height;
}

extern "C" void QEacpR_TextureDefine(unsigned int id, int width, int height, int levels)
{
    if (id >= backend.textures.size())
        backend.textures.resize(id + 64);

    auto descriptor = TextureDescriptor {};
    descriptor.width = width;
    descriptor.height = height;
    descriptor.format = TextureFormat::RGBA8Unorm;
    descriptor.mipLevels = levels > 1 ? levels : 0;

    auto& slot = backend.textures[id];

    // The engine uploads every level itself (RHI_TexSubImage per level, the
    // CPU's mips). With mipLevels the pixel-pointer constructor refuses null
    // pixels (a chain only the CPU fills, and none given), so a mipmapped
    // texture is made from no subresources: every level left to the uploads.
    if (levels > 1)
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
}

extern "C" void QEacpR_TextureDelete(unsigned int id)
{
    if (id < backend.textures.size())
        backend.textures[id].texture.reset();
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
    if (!backend.frame || !ensureTarget())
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

    auto& variant = variantFor(draw->program, draw->variant, draw->sampling);

    if (!variant.library->isValid())
        return;

    const auto* pipeline = pipelineFor(*draw, variant);

    if (!pipeline)
        return;

    auto& diffuse = textureFor(draw->textures[QEACP_TEXTURE_DIFFUSE]);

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

        default:
        {
            auto& program = static_cast<TextureColorProgram&>(*variant.program);

            program.modelViewProjection = asFloat4x4(draw->mvp);
            program.color = asFloat4(draw->color);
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

extern "C" int QEacpR_ReadPixels(int x, int y, int width, int height, void* rgba)
{
    if (!backend.frame || !backend.target || width <= 0 || height <= 0)
        return 0;

    if (x < 0 || y < 0 || x + width > backend.targetWidth || y + height > backend.targetHeight)
        return 0;

    QEacpR_Submit();

    std::vector<std::uint8_t> bgra((std::size_t) width * height * 4);
    backend.target->read(toTarget(GLRect {x, y, width, height, true}), bgra.data(), width * 4);

    // eacp's rows top-down in BGRA, GL's bottom-up in RGBA
    auto* out = static_cast<std::uint8_t*>(rgba);

    for (int row = 0; row < height; row++)
    {
        const auto* src = bgra.data() + (std::size_t) (height - 1 - row) * width * 4;
        auto* dst = out + (std::size_t) row * width * 4;

        for (int i = 0; i < width; i++)
        {
            dst[i * 4 + 0] = src[i * 4 + 2];
            dst[i * 4 + 1] = src[i * 4 + 1];
            dst[i * 4 + 2] = src[i * 4 + 0];
            dst[i * 4 + 3] = src[i * 4 + 3];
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
// what the frame drew, writing nothing. The scissor makes it one pixel.
const RenderPipeline* probePipeline()
{
    if (backend.probePipeline)
        return backend.probePipeline.get();

    if (!backend.clearProgram)
        backend.clearProgram = std::make_unique<ClearProgram>();

    if (!backend.clearLibrary)
        backend.clearLibrary.emplace(Device::shared(), backend.clearProgram->source());

    auto descriptor = RenderPipelineDescriptor {};
    descriptor.library = &*backend.clearLibrary;
    descriptor.vertexLayout = backend.clearProgram->vertexLayout();
    descriptor.colorFormat = PixelFormat::BGRA8Unorm;
    descriptor.colorWriteMask = ColorWriteMask::none();
    descriptor.depth = true;
    descriptor.depthCompare = CompareFunction::LessEqual;
    descriptor.depthWrite = false;

    auto pipeline = std::make_unique<RenderPipeline>(Device::shared(), descriptor);

    if (!pipeline->isValid())
        return nullptr;

    backend.probePipeline = std::move(pipeline);
    return backend.probePipeline.get();
}
} // namespace

// glReadPixels of one depth texel per flare, as occlusion queries: a pass of
// its own names the query set, each probe is a query, and the frame is
// submitted and waited for so the answer is this frame's (GL's readback
// waits too, once per flare; this waits once per view).
extern "C" int QEacpR_TestDepths(int count, const int* xy, const float* depths, int* visible)
{
    if (count <= 0 || !backend.frame || !backend.target || !backend.depthValid)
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

    const auto* pipeline = probePipeline();

    if (!pipeline)
        return 0;

    endPass();

    auto descriptor = RenderPassDescriptor {};
    descriptor.clear = false;
    descriptor.depthAction = DepthAction::Resume;
    descriptor.occlusionQueries = backend.queries.get();
    descriptor.label = "renderergl2 flare probes";

    auto pass = backend.frame->beginPass(*backend.target, descriptor);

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
        if (x < 0 || y < 0 || x >= backend.targetWidth || y >= backend.targetHeight)
            continue;

        program.color = Array<float, 4> {0.f, 0.f, 0.f, 0.f};
        program.depth = Array<float, 4> {depths[i], 0.f, 0.f, 0.f};

        pass.setScissorRect(toTarget(GLRect {x, y, 1, 1, true}));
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
        const bool inside = x >= 0 && y >= 0 && x < backend.targetWidth && y < backend.targetHeight;

        visible[i] = inside && backend.queryResults[(std::size_t) i] != 0;
    }

    return 1;
}

extern "C" void QEacpR_GetStats(int* draws, int* pipelines, int* programs, int* staticKiB)
{
    *draws = backend.draws;
    *pipelines = backend.pipelinesBuilt;
    *programs = backend.programsBuilt;
    *staticKiB = (int) (backend.staticBytes / 1024);
}

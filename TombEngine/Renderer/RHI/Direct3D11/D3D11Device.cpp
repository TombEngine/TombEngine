#include "framework.h"
#include "Renderer/RHI/Direct3D11/D3D11Device.h"

#ifdef SDL_PLATFORM_WIN32

#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "Renderer/RHI/MemoryTracker.h"
#include "Specific/trutils.h"

using Microsoft::WRL::ComPtr;

// Direct3D 11 backend on the immediate context: commands execute as they are recorded, the single command buffer
// is reused every frame and Submit presents. Shaders are DXBC from FXC. Bindings use the register of each slot:
// texture slot N is tN and sN, storage buffers follow the textures in the t range, uniform slot N is bN, and compute
// read-write resources are u0 onwards. Uniforms go to a ring bound by offset (D3D11.1) or to one buffer per slot.
// Fences are event queries, GPU timings come from timestamp queries, and presentation runs on any thread.

namespace TEN::Renderer::RHI::Direct3D11
{
    constexpr auto UNIFORM_BUFFER_SIZE    = 16384;           // Largest uniform push; also the size of each slot buffer.
    constexpr auto UNIFORM_RING_SIZE      = 4 * 1024 * 1024; // Uniform pushes of the D3D11.1 path; wraps with a discard.
    constexpr auto UNIFORM_RING_ALIGNMENT = 256;             // Constant buffer offsets are multiples of 16 constants.
    constexpr auto SHADER_STAGE_COUNT     = 3;               // Vertex, pixel and compute, indexed by ShaderStage.
    constexpr auto SWAPCHAIN_BUFFER_COUNT = 2;
    constexpr auto MAX_SRV_SLOTS          = 32;              // Shader resource slots unbound when a pass begins.

    // Maps RHI pixel formats to DXGI. Depth formats map to their DSV format; unsupported values give UNKNOWN.
    static DXGI_FORMAT ToDXGI(PixelFormat format)
    {
        switch (format)
        {
        case PixelFormat::R8Unorm:        return DXGI_FORMAT_R8_UNORM;
        case PixelFormat::RG8Unorm:       return DXGI_FORMAT_R8G8_UNORM;
        case PixelFormat::RGBA8Unorm:     return DXGI_FORMAT_R8G8B8A8_UNORM;
        case PixelFormat::RGBA8UnormSrgb: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        case PixelFormat::BGRA8Unorm:     return DXGI_FORMAT_B8G8R8A8_UNORM;
        case PixelFormat::BGRA8UnormSrgb: return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        case PixelFormat::R16Float:       return DXGI_FORMAT_R16_FLOAT;
        case PixelFormat::RG16Float:      return DXGI_FORMAT_R16G16_FLOAT;
        case PixelFormat::RGBA16Float:    return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case PixelFormat::R32Float:       return DXGI_FORMAT_R32_FLOAT;
        case PixelFormat::RG32Float:      return DXGI_FORMAT_R32G32_FLOAT;
        case PixelFormat::RGBA32Float:    return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case PixelFormat::R11G11B10Float: return DXGI_FORMAT_R11G11B10_FLOAT;
        case PixelFormat::R32Uint:        return DXGI_FORMAT_R32_UINT;
        case PixelFormat::BC1Unorm:       return DXGI_FORMAT_BC1_UNORM;
        case PixelFormat::BC2Unorm:       return DXGI_FORMAT_BC2_UNORM;
        case PixelFormat::BC3Unorm:       return DXGI_FORMAT_BC3_UNORM;
        case PixelFormat::BC4Unorm:       return DXGI_FORMAT_BC4_UNORM;
        case PixelFormat::BC5Unorm:       return DXGI_FORMAT_BC5_UNORM;
        case PixelFormat::BC7Unorm:       return DXGI_FORMAT_BC7_UNORM;
        case PixelFormat::D16Unorm:       return DXGI_FORMAT_D16_UNORM;
        case PixelFormat::D24UnormS8Uint: return DXGI_FORMAT_D24_UNORM_S8_UINT;
        case PixelFormat::D32FloatS8Uint: return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        case PixelFormat::D32Float:       return DXGI_FORMAT_D32_FLOAT;
        default:                          return DXGI_FORMAT_UNKNOWN;
        }
    }

    // Sampled depth textures need a typeless resource with separate DSV and SRV formats.
    static DXGI_FORMAT ToDXGIResourceFormat(PixelFormat format, bool isSampled)
    {
        if (!isSampled)
            return ToDXGI(format);

        switch (format)
        {
        case PixelFormat::D16Unorm:       return DXGI_FORMAT_R16_TYPELESS;
        case PixelFormat::D24UnormS8Uint: return DXGI_FORMAT_R24G8_TYPELESS;
        case PixelFormat::D32FloatS8Uint: return DXGI_FORMAT_R32G8X24_TYPELESS;
        case PixelFormat::D32Float:       return DXGI_FORMAT_R32_TYPELESS;
        default:                          return ToDXGI(format);
        }
    }

    // Format of the shader resource view. Depth formats are read through the single-channel view of the typeless resource
    // created by ToDXGIResourceFormat; color formats are viewed as they are.
    static DXGI_FORMAT ToDXGIShaderResourceFormat(PixelFormat format)
    {
        switch (format)
        {
        case PixelFormat::D16Unorm:       return DXGI_FORMAT_R16_UNORM;
        case PixelFormat::D24UnormS8Uint: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        case PixelFormat::D32FloatS8Uint: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
        case PixelFormat::D32Float:       return DXGI_FORMAT_R32_FLOAT;
        default:                          return ToDXGI(format);
        }
    }

    // Vertex attribute formats. UByte4 is an integer attribute (UINT), the Norm variants are converted to float by the input assembler.
    static DXGI_FORMAT ToDXGI(VertexElementFormat format)
    {
        switch (format)
        {
        case VertexElementFormat::Float:      return DXGI_FORMAT_R32_FLOAT;
        case VertexElementFormat::Float2:     return DXGI_FORMAT_R32G32_FLOAT;
        case VertexElementFormat::Float3:     return DXGI_FORMAT_R32G32B32_FLOAT;
        case VertexElementFormat::Float4:     return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case VertexElementFormat::UByte4:     return DXGI_FORMAT_R8G8B8A8_UINT;
        case VertexElementFormat::UByte4Norm: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case VertexElementFormat::Byte4Norm:  return DXGI_FORMAT_R8G8B8A8_SNORM;
        case VertexElementFormat::Short2Norm: return DXGI_FORMAT_R16G16_SNORM;
        case VertexElementFormat::UShort2Norm: return DXGI_FORMAT_R16G16_UNORM;
        case VertexElementFormat::Short4Norm: return DXGI_FORMAT_R16G16B16A16_SNORM;
        case VertexElementFormat::Half2:      return DXGI_FORMAT_R16G16_FLOAT;
        case VertexElementFormat::Half4:      return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case VertexElementFormat::UInt:       return DXGI_FORMAT_R32_UINT;
        default:                              return DXGI_FORMAT_UNKNOWN;
        }
    }

    static D3D11_COMPARISON_FUNC ToD3D11(CompareOp op)
    {
        switch (op)
        {
        case CompareOp::Never:          return D3D11_COMPARISON_NEVER;
        case CompareOp::Less:           return D3D11_COMPARISON_LESS;
        case CompareOp::Equal:          return D3D11_COMPARISON_EQUAL;
        case CompareOp::LessOrEqual:    return D3D11_COMPARISON_LESS_EQUAL;
        case CompareOp::Greater:        return D3D11_COMPARISON_GREATER;
        case CompareOp::NotEqual:       return D3D11_COMPARISON_NOT_EQUAL;
        case CompareOp::GreaterOrEqual: return D3D11_COMPARISON_GREATER_EQUAL;
        default:                        return D3D11_COMPARISON_ALWAYS;
        }
    }

    // Only the stencil operations the RHI exposes; anything else keeps the stored value.
    static D3D11_STENCIL_OP ToD3D11(StencilOp op)
    {
        switch (op)
        {
        case StencilOp::Zero:    return D3D11_STENCIL_OP_ZERO;
        case StencilOp::Replace: return D3D11_STENCIL_OP_REPLACE;
        default:                 return D3D11_STENCIL_OP_KEEP;
        }
    }

    // Color blend factors; unknown values fall back to One.
    static D3D11_BLEND ToD3D11(BlendFactor factor)
    {
        switch (factor)
        {
        case BlendFactor::Zero:             return D3D11_BLEND_ZERO;
        case BlendFactor::One:              return D3D11_BLEND_ONE;
        case BlendFactor::SrcColor:         return D3D11_BLEND_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor: return D3D11_BLEND_INV_SRC_COLOR;
        case BlendFactor::DstColor:         return D3D11_BLEND_DEST_COLOR;
        case BlendFactor::OneMinusDstColor: return D3D11_BLEND_INV_DEST_COLOR;
        case BlendFactor::SrcAlpha:         return D3D11_BLEND_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha: return D3D11_BLEND_INV_SRC_ALPHA;
        case BlendFactor::DstAlpha:         return D3D11_BLEND_DEST_ALPHA;
        case BlendFactor::OneMinusDstAlpha: return D3D11_BLEND_INV_DEST_ALPHA;
        default:                            return D3D11_BLEND_ONE;
        }
    }

    // Alpha blend factors cannot reference color channels in D3D11.
    static D3D11_BLEND ToD3D11Alpha(BlendFactor factor)
    {
        switch (factor)
        {
        case BlendFactor::SrcColor:         return D3D11_BLEND_SRC_ALPHA;
        case BlendFactor::OneMinusSrcColor: return D3D11_BLEND_INV_SRC_ALPHA;
        case BlendFactor::DstColor:         return D3D11_BLEND_DEST_ALPHA;
        case BlendFactor::OneMinusDstColor: return D3D11_BLEND_INV_DEST_ALPHA;
        default:                            return ToD3D11(factor);
        }
    }

    static D3D11_BLEND_OP ToD3D11(BlendOp op)
    {
        switch (op)
        {
        case BlendOp::Subtract:        return D3D11_BLEND_OP_SUBTRACT;
        case BlendOp::ReverseSubtract: return D3D11_BLEND_OP_REV_SUBTRACT;
        case BlendOp::Min:             return D3D11_BLEND_OP_MIN;
        case BlendOp::Max:             return D3D11_BLEND_OP_MAX;
        default:                       return D3D11_BLEND_OP_ADD;
        }
    }

    static D3D11_TEXTURE_ADDRESS_MODE ToD3D11(AddressMode mode)
    {
        switch (mode)
        {
        case AddressMode::MirroredRepeat: return D3D11_TEXTURE_ADDRESS_MIRROR;
        case AddressMode::ClampToEdge:    return D3D11_TEXTURE_ADDRESS_CLAMP;
        default:                          return D3D11_TEXTURE_ADDRESS_WRAP;
        }
    }

    // Unknown primitive types fall back to a triangle list.
    static D3D11_PRIMITIVE_TOPOLOGY ToD3D11(PrimitiveType type)
    {
        switch (type)
        {
        case PrimitiveType::TriangleStrip: return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
        case PrimitiveType::LineList:      return D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
        case PrimitiveType::LineStrip:     return D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP;
        case PrimitiveType::PointList:     return D3D11_PRIMITIVE_TOPOLOGY_POINTLIST;
        default:                           return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        }
    }

    // Builds the D3D11_FILTER bits: 0x1 linear mip, 0x4 linear magnification, 0x10 linear minification, 0x80 comparison.
    static D3D11_FILTER ToD3D11Filter(const SamplerDesc& desc)
    {
        if (desc.MaxAnisotropy > 1)
            return desc.EnableCompare ? D3D11_FILTER_COMPARISON_ANISOTROPIC : D3D11_FILTER_ANISOTROPIC;

        int filter = 0;
        if (desc.MipFilter == Filter::Linear)
            filter |= 0x1;

        if (desc.MagFilter == Filter::Linear)
            filter |= 0x4;

        if (desc.MinFilter == Filter::Linear)
            filter |= 0x10;

        if (desc.EnableCompare)
            filter |= 0x80;

        return (D3D11_FILTER)filter;
    }

    // Names a resource for graphics debuggers and the debug layer; a no-op for empty names.
    static void SetDebugName(ID3D11DeviceChild* object, const std::string& name)
    {
        if (object != nullptr && !name.empty())
            object->SetPrivateData(WKPDID_D3DDebugObjectName, (UINT)name.size(), name.c_str());
    }

    // Buffer with optional views: Srv for storage reads in shaders, Uav when compute shaders write it.
    class D3D11Buffer : public IBuffer
    {
    public:
        ComPtr<ID3D11Buffer>              Handle     = nullptr;
        ComPtr<ID3D11ShaderResourceView>  Srv        = nullptr;
        ComPtr<ID3D11UnorderedAccessView> Uav        = nullptr;
        int                               Size       = 0;
        unsigned int                      Usage      = 0;
        MemoryAllocation                  Allocation = {};

        int          GetSize() const override { return Size; }
        unsigned int GetUsage() const override { return Usage; }
    };

    // Texture resource of any dimension. Srv is only created for sampled textures and Uav for compute writes.
    class D3D11Texture : public ITexture
    {
    public:
        ComPtr<ID3D11Resource>            Handle     = nullptr;
        ComPtr<ID3D11ShaderResourceView>  Srv        = nullptr;
        ComPtr<ID3D11UnorderedAccessView> Uav        = nullptr;
        TextureDesc                       Desc       = {};
        MemoryAllocation                  Allocation = {};

        // Views for each (mip, layer) used as a target, created on first use.
        std::unordered_map<int, ComPtr<ID3D11RenderTargetView>> Rtvs = {};
        std::unordered_map<int, ComPtr<ID3D11DepthStencilView>> Dsvs = {};

        const TextureDesc& GetDesc() const override { return Desc; }
    };

    class D3D11Sampler : public ISampler
    {
    public:
        ComPtr<ID3D11SamplerState> Handle = nullptr;
    };

    // Only the object matching Desc.Stage is created. The bytecode is kept because input layouts are validated against the vertex shader signature.
    class D3D11Shader : public IShader
    {
    public:
        ComPtr<ID3D11VertexShader>  VertexShader  = nullptr;
        ComPtr<ID3D11PixelShader>   PixelShader   = nullptr;
        ComPtr<ID3D11ComputeShader> ComputeShader = nullptr;
        std::vector<unsigned char>  Bytecode      = {};
        ShaderDesc                  Desc          = {};

        const ShaderDesc& GetDesc() const override { return Desc; }
    };

    // D3D11 has no monolithic pipeline object: this bundles the shaders and state objects, applied together by D3D11RenderPass::BindPipeline.
    class D3D11GraphicsPipeline : public IGraphicsPipeline
    {
    public:
        ComPtr<ID3D11VertexShader>      VertexShader = nullptr;
        ComPtr<ID3D11PixelShader>       PixelShader  = nullptr;
        ComPtr<ID3D11InputLayout>       InputLayout  = nullptr;
        ComPtr<ID3D11BlendState>        BlendState   = nullptr;
        ComPtr<ID3D11RasterizerState>   Rasterizer   = nullptr;
        ComPtr<ID3D11DepthStencilState> DepthStencil = nullptr;
        D3D11_PRIMITIVE_TOPOLOGY        Topology     = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        UINT                            StencilReference = 0;
        PrimitiveType                   Primitive    = PrimitiveType::TriangleList;
        int                             VertexStrides[MAX_VERTEX_BUFFERS] = {};

        // Storage buffers follow sampled and storage textures in the t register range.
        int VertexStorageBufferBase = 0;
        int PixelStorageBufferBase  = 0;
    };

    // Compute shader plus the first t register used by its storage buffers.
    class D3D11ComputePipeline : public IComputePipeline
    {
    public:
        ComPtr<ID3D11ComputeShader> Shader            = nullptr;
        int                         StorageBufferBase = 0;
    };

    // D3D11 copies upload data at call time, so a transfer buffer is plain CPU memory. A download lands in a staging
    // texture first and is copied into the memory when the buffer is mapped, so it does not wait for the GPU earlier.
    class D3D11TransferBuffer : public ITransferBuffer
    {
    public:
        std::vector<unsigned char> Data           = {};
        ComPtr<ID3D11Texture2D>    Staging        = nullptr;
        int                        StagingOffset  = 0;
        int                        StagingHeight  = 0;
        int                        StagingRowSize = 0;
        MemoryAllocation           Allocation     = {};

        int GetSize() const override { return (int)Data.size(); }
    };

    // An event query ended after the submitted work; it reports completion once the GPU reaches it.
    class D3D11Fence : public IFence
    {
    public:
        ComPtr<ID3D11Query> Query = nullptr;
    };

    // Null-tolerant accessors: a null binding unbinds the slot, which is how unused slots are cleared.
    static ID3D11ShaderResourceView* GetSrv(ITexture* texture)
    {
        return (texture != nullptr) ? ((D3D11Texture*)texture)->Srv.Get() : nullptr;
    }

    static ID3D11ShaderResourceView* GetSrv(IBuffer* buffer)
    {
        return (buffer != nullptr) ? ((D3D11Buffer*)buffer)->Srv.Get() : nullptr;
    }

    static ID3D11SamplerState* GetHandle(ISampler* sampler)
    {
        return (sampler != nullptr) ? ((D3D11Sampler*)sampler)->Handle.Get() : nullptr;
    }

    // Texture and sampler of a binding share the same register index (tN and sN).
    static void GetSamplerBindings(const TextureSamplerBinding* bindings, int count, ID3D11ShaderResourceView** views, ID3D11SamplerState** samplers)
    {
        for (int i = 0; i < count; i++)
        {
            views[i] = GetSrv(bindings[i].Texture);
            samplers[i] = GetHandle(bindings[i].Sampler);
        }
    }

    static void GetStorageBufferViews(IBuffer* const* buffers, int count, ID3D11ShaderResourceView** views)
    {
        for (int i = 0; i < count; i++)
            views[i] = GetSrv(buffers[i]);
    }

    class D3D11CommandBuffer;

    // Timestamp queries around the outermost debug group (the frame) and the groups directly inside it. Each slot of
    // the ring owns a disjoint query covering all its timestamp pairs. Results are read when the slot comes round
    // again, without stalling; results not ready by then are dropped.
    class D3D11GpuProfiler
    {
    private:
        static constexpr int FRAME_LATENCY = 16; // Slots per outermost group; the renderer opens two per frame (scene and frame finish).
        static constexpr int SCOPES_MAX    = 32;

        struct Scope
        {
            std::string         Name  = {};
            ComPtr<ID3D11Query> Begin = nullptr;
            ComPtr<ID3D11Query> End   = nullptr;
        };

        struct Frame
        {
            ComPtr<ID3D11Query> Disjoint   = nullptr;
            Scope               Scopes[SCOPES_MAX] = {};
            int                 ScopeCount = 0;
            bool                IsPending  = false;
        };

        ID3D11Device*        _device       = nullptr;
        ID3D11DeviceContext* _context      = nullptr;
        Frame                _frames[FRAME_LATENCY] = {};
        int                  _frameIndex   = 0;
        int                  _openScopes[2] = { -1, -1 };
        std::vector<GpuTiming> _totals     = {};
        bool                 _isFrameTimed = false;

        // Creation failure is not checked; the profiler is a debugging aid.
        ComPtr<ID3D11Query> CreateQuery(D3D11_QUERY type)
        {
            auto desc = D3D11_QUERY_DESC{ type, 0 };
            auto query = ComPtr<ID3D11Query>{};
            _device->CreateQuery(&desc, query.GetAddressOf());
            return query;
        }

        // Sums samples per scope name; Consume() turns the sums into averages.
        void Accumulate(const std::string& name, float milliseconds)
        {
            for (auto& total : _totals)
            {
                if (total.Name == name)
                {
                    total.Milliseconds += milliseconds;
                    total.Samples++;
                    return;
                }
            }

            _totals.push_back(GpuTiming{ name, milliseconds, 1 });
        }

        // Reads the timestamps of a finished frame. A disjoint frame (clock change) or results not ready yet are dropped.
        void Resolve(Frame& frame)
        {
            frame.IsPending = false;

            auto disjoint = D3D11_QUERY_DATA_TIMESTAMP_DISJOINT{};
            if (_context->GetData(frame.Disjoint.Get(), &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK || disjoint.Disjoint)
                return;

            for (int i = 0; i < frame.ScopeCount; i++)
            {
                UINT64 begin = 0;
                UINT64 end = 0;
                if (_context->GetData(frame.Scopes[i].Begin.Get(), &begin, sizeof(begin), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
                    _context->GetData(frame.Scopes[i].End.Get(), &end, sizeof(end), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
                {
                    return;
                }

                // A scope whose end query was not issued in this frame still holds an older timestamp.
                if (end < begin)
                    continue;

                Accumulate(frame.Scopes[i].Name, (float)((double)(end - begin) * 1000.0 / (double)disjoint.Frequency));
            }
        }

        // Level 0 is the outermost group, level 1 the groups directly inside it. Queries are created lazily and reused.
        void BeginScope(Frame& frame, int level, const char* name)
        {
            if (frame.ScopeCount >= SCOPES_MAX)
                return;

            auto& scope = frame.Scopes[frame.ScopeCount];
            if (scope.Begin == nullptr)
            {
                scope.Begin = CreateQuery(D3D11_QUERY_TIMESTAMP);
                scope.End = CreateQuery(D3D11_QUERY_TIMESTAMP);
            }

            scope.Name = name;
            _context->End(scope.Begin.Get());
            _openScopes[level] = frame.ScopeCount++;
        }

        void EndScope(Frame& frame, int level)
        {
            if (_openScopes[level] >= 0)
                _context->End(frame.Scopes[_openScopes[level]].End.Get());

            _openScopes[level] = -1;
        }

    public:
        bool IsEnabled = true; // Applies from the next outermost group.

        void Initialize(ID3D11Device* device, ID3D11DeviceContext* context)
        {
            _device = device;
            _context = context;
            for (auto& frame : _frames)
                frame.Disjoint = CreateQuery(D3D11_QUERY_TIMESTAMP_DISJOINT);
        }

        // Depth 1 is the outermost group: it starts a new slot, resolving the group left there FRAME_LATENCY outermost groups earlier.
        void OnPushGroup(int depth, const char* name)
        {
            if (depth == 1)
                _isFrameTimed = IsEnabled;

            if (_device == nullptr || depth > 2 || !_isFrameTimed)
                return;

            auto& frame = _frames[_frameIndex];
            if (depth == 1)
            {
                if (frame.IsPending)
                    Resolve(frame);

                frame.ScopeCount = 0;
                _context->Begin(frame.Disjoint.Get());
            }

            BeginScope(frame, depth - 1, name);
        }

        void OnPopGroup(int depth)
        {
            if (_device == nullptr || depth > 2 || !_isFrameTimed)
                return;

            auto& frame = _frames[_frameIndex];
            EndScope(frame, depth - 1);

            if (depth == 1)
            {
                _context->End(frame.Disjoint.Get());
                frame.IsPending = true;
                _frameIndex = (_frameIndex + 1) % FRAME_LATENCY;
            }
        }

        // Returns the average time per scope since the last call and resets the accumulators.
        std::vector<GpuTiming> Consume()
        {
            auto result = std::move(_totals);
            _totals.clear();
            for (auto& timing : result)
                timing.Milliseconds /= (float)std::max(timing.Samples, 1);

            return result;
        }
    };

    // Render pass on the immediate context. State is applied immediately; only the vertex buffers and the current pipeline are cached here.
    class D3D11RenderPass : public IRenderPass
    {
    public:
        ID3D11DeviceContext*  Context  = nullptr;
        D3D11GraphicsPipeline* Pipeline = nullptr;
        CommandCounters*      Counters = nullptr;

        // Strides belong to the pipeline: as on SDL GPU, vertex buffers may be bound before it, so they are kept
        // and bound again with the strides of each new pipeline.
        ID3D11Buffer* VertexBuffers[MAX_VERTEX_BUFFERS]       = {};
        UINT          VertexBufferOffsets[MAX_VERTEX_BUFFERS] = {};
        int           VertexBufferCount                       = 0;

        // A new pass starts with no pipeline or vertex buffers bound.
        void Reset()
        {
            Pipeline = nullptr;
            VertexBufferCount = 0;
        }

        // Redundant binds are skipped. The blend factor is the default (null) and the sample mask is all ones, since the RHI has no blend constants.
        void BindPipeline(IGraphicsPipeline* pipeline) override
        {
            auto* dxPipeline = (D3D11GraphicsPipeline*)pipeline;
            if (dxPipeline == Pipeline)
                return;

            Counters->PipelineBinds++;
            Pipeline = dxPipeline;
            Context->IASetInputLayout(dxPipeline->InputLayout.Get());
            Context->IASetPrimitiveTopology(dxPipeline->Topology);
            Context->VSSetShader(dxPipeline->VertexShader.Get(), nullptr, 0);
            Context->PSSetShader(dxPipeline->PixelShader.Get(), nullptr, 0);
            Context->OMSetBlendState(dxPipeline->BlendState.Get(), nullptr, 0xFFFFFFFF);
            Context->OMSetDepthStencilState(dxPipeline->DepthStencil.Get(), dxPipeline->StencilReference);
            Context->RSSetState(dxPipeline->Rasterizer.Get());
            ApplyVertexBuffers(0, VertexBufferCount);
        }

        void SetViewport(const Viewport& viewport) override
        {
            auto d3dViewport = D3D11_VIEWPORT{ viewport.X, viewport.Y, viewport.Width, viewport.Height, viewport.MinDepth, viewport.MaxDepth };
            Context->RSSetViewports(1, &d3dViewport);
        }

        // The scissor test is always enabled in the rasterizer state, so the full target rectangle is set at pass start.
        void SetScissor(const ScissorRect& scissor) override
        {
            auto rect = D3D11_RECT{ scissor.X, scissor.Y, scissor.X + scissor.Width, scissor.Y + scissor.Height };
            Context->RSSetScissorRects(1, &rect);
        }

        void BindVertexBuffers(int firstSlot, const BufferBinding* bindings, int count) override
        {
            for (int i = 0; i < count; i++)
            {
                VertexBuffers[firstSlot + i] = ((D3D11Buffer*)bindings[i].Buffer)->Handle.Get();
                VertexBufferOffsets[firstSlot + i] = bindings[i].Offset;
            }

            VertexBufferCount = std::max(VertexBufferCount, firstSlot + count);
            Counters->VertexBufferBinds += count;
            ApplyVertexBuffers(firstSlot, count);
        }

        void ApplyVertexBuffers(int firstSlot, int count)
        {
            if (count <= 0)
                return;

            UINT strides[MAX_VERTEX_BUFFERS] = {};
            for (int i = 0; i < count; i++)
                strides[i] = (Pipeline != nullptr) ? Pipeline->VertexStrides[firstSlot + i] : 0;

            Context->IASetVertexBuffers(firstSlot, count, &VertexBuffers[firstSlot], strides, &VertexBufferOffsets[firstSlot]);
        }

        void BindIndexBuffer(const BufferBinding& binding, IndexSize indexSize) override
        {
            auto format = (indexSize == IndexSize::Bits16) ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
            Context->IASetIndexBuffer(((D3D11Buffer*)binding.Buffer)->Handle.Get(), format, binding.Offset);
            Counters->IndexBufferBinds++;
        }

        void BindVertexSamplers(int firstSlot, const TextureSamplerBinding* bindings, int count) override
        {
            ID3D11ShaderResourceView* views[MAX_SAMPLER_SLOTS];
            ID3D11SamplerState* samplers[MAX_SAMPLER_SLOTS];
            GetSamplerBindings(bindings, count, views, samplers);

            Context->VSSetShaderResources(firstSlot, count, views);
            Context->VSSetSamplers(firstSlot, count, samplers);
            Counters->TextureBinds += count;
        }

        // Storage buffers are SRVs placed after the textures of the shader, hence the base register of the pipeline.
        void BindVertexStorageBuffers(int firstSlot, IBuffer* const* buffers, int count) override
        {
            ID3D11ShaderResourceView* views[MAX_STORAGE_SLOTS];
            GetStorageBufferViews(buffers, count, views);

            int base = (Pipeline != nullptr) ? Pipeline->VertexStorageBufferBase : 0;
            Context->VSSetShaderResources(base + firstSlot, count, views);
            Counters->StorageBufferBinds += count;
        }

        void BindPixelSamplers(int firstSlot, const TextureSamplerBinding* bindings, int count) override
        {
            ID3D11ShaderResourceView* views[MAX_SAMPLER_SLOTS];
            ID3D11SamplerState* samplers[MAX_SAMPLER_SLOTS];
            GetSamplerBindings(bindings, count, views, samplers);

            Context->PSSetShaderResources(firstSlot, count, views);
            Context->PSSetSamplers(firstSlot, count, samplers);
            Counters->TextureBinds += count;
        }

        void BindPixelStorageBuffers(int firstSlot, IBuffer* const* buffers, int count) override
        {
            ID3D11ShaderResourceView* views[MAX_STORAGE_SLOTS];
            GetStorageBufferViews(buffers, count, views);

            int base = (Pipeline != nullptr) ? Pipeline->PixelStorageBufferBase : 0;
            Context->PSSetShaderResources(base + firstSlot, count, views);
            Counters->StorageBufferBinds += count;
        }

        void Draw(int vertexCount, int instanceCount, int firstVertex, int firstInstance) override
        {
            Context->DrawInstanced(vertexCount, instanceCount, firstVertex, firstInstance);
            Counters->AddDraw((Pipeline != nullptr) ? Pipeline->Primitive : PrimitiveType::TriangleList, vertexCount, instanceCount, false);
        }

        void DrawIndexed(int indexCount, int instanceCount, int firstIndex, int vertexOffset, int firstInstance) override
        {
            Context->DrawIndexedInstanced(indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
            Counters->AddDraw((Pipeline != nullptr) ? Pipeline->Primitive : PrimitiveType::TriangleList, indexCount, instanceCount, true);
        }
    };

    // Copy pass. Uploads use UpdateSubresource, so the data is consumed immediately and the transfer buffer can be reused at once.
    class D3D11CopyPass : public ICopyPass
    {
    public:
        ID3D11Device*        Device  = nullptr;
        ID3D11DeviceContext* Context = nullptr;
        CommandCounters*     Counters = nullptr;

        // UpdateSubresource copies the data at call time and the driver keeps resources in use intact, so cycle is not needed.
        void UploadToBuffer(ITransferBuffer* source, int sourceOffset, IBuffer* destination, int destinationOffset, int size, bool cycle) override
        {
            const auto& data = ((D3D11TransferBuffer*)source)->Data;
            auto box = D3D11_BOX{ (UINT)destinationOffset, 0, 0, (UINT)(destinationOffset + size), 1, 1 };
            Context->UpdateSubresource(((D3D11Buffer*)destination)->Handle.Get(), 0, &box, data.data() + sourceOffset, 0, 0);
            Counters->Uploads++;
            Counters->UploadBytes += size;
        }

        // Pitches are computed in blocks for compressed formats. For 3D textures the layer is a depth slice, so the array slice is 0.
        void UploadToTexture(const TextureTransferInfo& source, const TextureRegion& destination, bool cycle) override
        {
            auto* texture = (D3D11Texture*)destination.Texture;
            const auto& desc = texture->Desc;
            const auto& data = ((D3D11TransferBuffer*)source.TransferBuffer)->Data;

            int pixelsPerRow = (source.PixelsPerRow > 0) ? source.PixelsPerRow : destination.Width;
            int rowsPerLayer = (source.RowsPerLayer > 0) ? source.RowsPerLayer : destination.Height;
            int blockDimension = GetFormatBlockDimension(desc.Format);
            int rowPitch = ((pixelsPerRow + blockDimension - 1) / blockDimension) * GetFormatBlockSize(desc.Format);
            int depthPitch = rowPitch * ((rowsPerLayer + blockDimension - 1) / blockDimension);

            bool is3D = (desc.Type == TextureType::Texture3D);
            int arraySlice = is3D ? 0 : destination.Layer;
            int subresource = D3D11CalcSubresource(destination.MipLevel, arraySlice, desc.MipLevels);
            // Block compressed mips smaller than a block still cover a whole block.
            int alignedWidth = ((destination.Width + blockDimension - 1) / blockDimension) * blockDimension;
            int alignedHeight = ((destination.Height + blockDimension - 1) / blockDimension) * blockDimension;
            auto box = D3D11_BOX{ (UINT)destination.X, (UINT)destination.Y, (UINT)destination.Z,
                (UINT)(destination.X + alignedWidth), (UINT)(destination.Y + alignedHeight), (UINT)(destination.Z + destination.Depth) };

            Context->UpdateSubresource(texture->Handle.Get(), subresource, &box, data.data() + source.Offset, rowPitch, depthPitch);
            Counters->Uploads++;
        }

        // GPU to GPU region copy; formats and sample counts must be compatible, as D3D11 requires.
        void CopyTexture(const TextureRegion& source, const TextureRegion& destination) override
        {
            auto* sourceTexture = (D3D11Texture*)source.Texture;
            auto* destinationTexture = (D3D11Texture*)destination.Texture;

            int sourceSubresource = D3D11CalcSubresource(source.MipLevel, source.Layer, sourceTexture->Desc.MipLevels);
            int destinationSubresource = D3D11CalcSubresource(destination.MipLevel, destination.Layer, destinationTexture->Desc.MipLevels);
            auto box = D3D11_BOX{ (UINT)source.X, (UINT)source.Y, (UINT)source.Z,
                (UINT)(source.X + source.Width), (UINT)(source.Y + source.Height), (UINT)(source.Z + source.Depth) };

            Context->CopySubresourceRegion(destinationTexture->Handle.Get(), destinationSubresource, destination.X, destination.Y, destination.Z,
                sourceTexture->Handle.Get(), sourceSubresource, &box);
        }

        // Readback through a staging copy, read into the transfer buffer when it is mapped (see ReadStaging).
        void DownloadFromTexture(const TextureRegion& source, const TextureTransferInfo& destination) override
        {
            auto* texture = (D3D11Texture*)source.Texture;
            const auto& desc = texture->Desc;
            auto* transferBuffer = (D3D11TransferBuffer*)destination.TransferBuffer;

            auto stagingDesc = D3D11_TEXTURE2D_DESC{};
            stagingDesc.Width = source.Width;
            stagingDesc.Height = source.Height;
            stagingDesc.MipLevels = 1;
            stagingDesc.ArraySize = 1;
            stagingDesc.Format = ToDXGIShaderResourceFormat(desc.Format);
            stagingDesc.SampleDesc.Count = 1;
            stagingDesc.Usage = D3D11_USAGE_STAGING;
            stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

            ComPtr<ID3D11Texture2D> staging;
            if (FAILED(Device->CreateTexture2D(&stagingDesc, nullptr, staging.GetAddressOf())))
            {
                TENLog("D3D11: cannot create staging texture for readback.", LogLevel::Error);
                return;
            }

            int subresource = D3D11CalcSubresource(source.MipLevel, source.Layer, desc.MipLevels);
            auto box = D3D11_BOX{ (UINT)source.X, (UINT)source.Y, 0, (UINT)(source.X + source.Width), (UINT)(source.Y + source.Height), 1 };
            Context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, texture->Handle.Get(), subresource, &box);

            transferBuffer->Staging = staging;
            transferBuffer->StagingOffset = destination.Offset;
            transferBuffer->StagingHeight = source.Height;
            transferBuffer->StagingRowSize = GetTextureDataSize(desc.Format, source.Width, 1, 1);
        }
    };

    // Compute pass. UAVs are bound at pass begin (see BeginComputePass) and removed at the end.
    class D3D11ComputePass : public IComputePass
    {
    public:
        ID3D11DeviceContext* Context  = nullptr;
        D3D11ComputePipeline* Pipeline = nullptr;
        CommandCounters*     Counters = nullptr;

        void BindPipeline(IComputePipeline* pipeline) override
        {
            Pipeline = (D3D11ComputePipeline*)pipeline;
            Context->CSSetShader(Pipeline->Shader.Get(), nullptr, 0);
        }

        void BindSamplers(int firstSlot, const TextureSamplerBinding* bindings, int count) override
        {
            ID3D11ShaderResourceView* views[MAX_SAMPLER_SLOTS];
            ID3D11SamplerState* samplers[MAX_SAMPLER_SLOTS];
            GetSamplerBindings(bindings, count, views, samplers);

            Context->CSSetShaderResources(firstSlot, count, views);
            Context->CSSetSamplers(firstSlot, count, samplers);
        }

        void BindStorageBuffers(int firstSlot, IBuffer* const* buffers, int count) override
        {
            ID3D11ShaderResourceView* views[MAX_STORAGE_SLOTS];
            GetStorageBufferViews(buffers, count, views);

            int base = (Pipeline != nullptr) ? Pipeline->StorageBufferBase : 0;
            Context->CSSetShaderResources(base + firstSlot, count, views);
        }

        void Dispatch(int groupCountX, int groupCountY, int groupCountZ) override
        {
            Context->Dispatch(groupCountX, groupCountY, groupCountZ);
            Counters->Dispatches++;
        }
    };

    class D3D11Device;

    // The only command buffer of the device: commands go straight to the immediate context.
    // Hazard rule: a resource cannot be bound as SRV and as RTV or UAV at once, so passes clear their SRV slots when they begin or end.
    class D3D11CommandBuffer : public ICommandBuffer
    {
    public:
        D3D11Device*                          Owner      = nullptr;
        ID3D11Device*                        Device     = nullptr;
        ID3D11DeviceContext*                 Context    = nullptr;
        ComPtr<ID3DUserDefinedAnnotation>    Annotation = nullptr;
        ComPtr<ID3D11Buffer>                UniformBuffers[SHADER_STAGE_COUNT][MAX_UNIFORM_SLOTS] = {}; // Per stage and slot, path without D3D11.1.

        // D3D11.1 path, when the driver supports it: one ring of all uniform pushes, bound by range. The last data
        // of every slot is kept, so the slots in use are written again when the ring wraps.
        ComPtr<ID3D11DeviceContext1>         Context1          = nullptr;
        ComPtr<ID3D11Buffer>                 UniformRing       = nullptr;
        int                                  UniformRingOffset = 0;
        std::vector<unsigned char>           LastUniforms[SHADER_STAGE_COUNT][MAX_UNIFORM_SLOTS] = {};
        D3D11RenderPass                       RenderPass  = {};
        D3D11CopyPass                         CopyPass    = {};
        D3D11ComputePass                      ComputePass = {};
        bool                                 HasSwapchainTexture = false;
        bool                                 IsRenderPassOpen    = false; // SDL GPU rules: no copy or compute pass inside a render pass.
        int                                  NumComputeUavs = 0;
        int                                  DebugGroupDepth = 0;
        D3D11GpuProfiler                      Profiler = {};

        ITexture* AcquireSwapchainTexture() override;
        void      Submit() override;
        std::unique_ptr<IFence> SubmitWithFence() override;

        // Clears are done on the views when the load op asks for it. The viewport size comes from the last color target, or from the depth target when there are no color targets.
        IRenderPass* BeginRenderPass(const ColorTargetInfo* colorTargets, int colorTargetCount, const DepthTargetInfo* depthTarget) override
        {
            // Unbind every shader resource first, so a texture written by this pass is not still bound as input.
            ID3D11ShaderResourceView* nullViews[MAX_SRV_SLOTS] = {};
            Context->VSSetShaderResources(0, MAX_SRV_SLOTS, nullViews);
            Context->PSSetShaderResources(0, MAX_SRV_SLOTS, nullViews);

            ID3D11RenderTargetView* rtvs[MAX_COLOR_TARGETS] = {};
            int width = 0;
            int height = 0;

            for (int i = 0; i < colorTargetCount; i++)
            {
                const auto& target = colorTargets[i];
                rtvs[i] = GetRenderTargetView((D3D11Texture*)target.Texture, target.MipLevel, target.Layer);

                if (target.Load == LoadOp::Clear)
                    Context->ClearRenderTargetView(rtvs[i], target.ClearColor);

                const auto& desc = target.Texture->GetDesc();
                width = std::max(1, desc.Width >> target.MipLevel);
                height = std::max(1, desc.Height >> target.MipLevel);
            }

            ID3D11DepthStencilView* dsv = nullptr;
            if (depthTarget != nullptr)
            {
                dsv = GetDepthStencilView((D3D11Texture*)depthTarget->Texture, depthTarget->Layer);
                if (depthTarget->Load == LoadOp::Clear)
                    Context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, depthTarget->ClearDepth, depthTarget->ClearStencil);

                if (colorTargetCount == 0)
                {
                    width = depthTarget->Texture->GetDesc().Width;
                    height = depthTarget->Texture->GetDesc().Height;
                }
            }

            // Targets are bound after the clears so a clear never needs a rebind.
            Context->OMSetRenderTargets(colorTargetCount, rtvs, dsv);

            // Match SDL GPU, which resets viewport and scissor to the full target at pass start.
            auto viewport = D3D11_VIEWPORT{ 0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f };
            auto scissor = D3D11_RECT{ 0, 0, width, height };
            Context->RSSetViewports(1, &viewport);
            Context->RSSetScissorRects(1, &scissor);

            IsRenderPassOpen = true;
            RenderPass.Context = Context;
            RenderPass.Counters = &Counters;
            Counters.RenderPasses++;
            RenderPass.Reset();
            return &RenderPass;
        }

        // Unbinds the targets so the textures can be sampled by later passes.
        void EndRenderPass() override
        {
            IsRenderPassOpen = false;
            Context->OMSetRenderTargets(0, nullptr, nullptr);
            RenderPass.Reset();
        }

        ICopyPass* BeginCopyPass() override
        {
            if (IsRenderPassOpen)
                TENLog("D3D11: copy pass begun inside a render pass.", LogLevel::Error);

            CopyPass.Device = Device;
            CopyPass.Context = Context;
            CopyPass.Counters = &Counters;
            Counters.CopyPasses++;
            return &CopyPass;
        }

        void EndCopyPass() override {}

        // The UAV slot count is remembered so EndComputePass clears exactly the ones set.
        IComputePass* BeginComputePass(const ComputePassDesc& desc) override
        {
            if (IsRenderPassOpen)
                TENLog("D3D11: compute pass begun inside a render pass.", LogLevel::Error);

            // Read-write textures take u0 onwards and read-write buffers follow them.
            ID3D11UnorderedAccessView* uavs[MAX_STORAGE_SLOTS * 2] = {};
            int count = 0;

            for (int i = 0; i < desc.NumRWTextures; i++)
                uavs[count++] = ((D3D11Texture*)desc.RWTextures[i])->Uav.Get();

            for (int i = 0; i < desc.NumRWBuffers; i++)
                uavs[count++] = ((D3D11Buffer*)desc.RWBuffers[i])->Uav.Get();

            Context->CSSetUnorderedAccessViews(0, count, uavs, nullptr);
            NumComputeUavs = count;

            ComputePass.Context = Context;
            ComputePass.Counters = &Counters;
            Counters.ComputePasses++;
            ComputePass.Pipeline = nullptr;
            return &ComputePass;
        }

        // Unbinds the outputs, so later passes can read them as shader resources.
        void EndComputePass() override
        {
            ID3D11UnorderedAccessView* nullUavs[MAX_STORAGE_SLOTS * 2] = {};
            Context->CSSetUnorderedAccessViews(0, NumComputeUavs, nullUavs, nullptr);

            ID3D11ShaderResourceView* nullViews[MAX_SRV_SLOTS] = {};
            Context->CSSetShaderResources(0, MAX_SRV_SLOTS, nullViews);
            NumComputeUavs = 0;
        }

        // Uniform data is copied at call time. Pushes bigger than the fixed buffer are rejected and logged.
        void PushUniforms(ShaderStage stage, int slot, const void* data, int size) override
        {
            Counters.UniformPushes++;
            Counters.UniformBytes += size;
            if (size > UNIFORM_BUFFER_SIZE)
            {
                TENLog("D3D11: uniform push of " + std::to_string(size) + " bytes exceeds the uniform buffer size.", LogLevel::Error);
                return;
            }

            if (UniformRing != nullptr)
                PushRingUniforms(stage, slot, data, size);
            else
                PushSlotUniforms(stage, slot, data, size);
        }

        // Size reserved in the ring: rounded up to the offset alignment, at least one alignment unit.
        static int GetRingUniformSize(int size)
        {
            int alignedSize = (size + UNIFORM_RING_ALIGNMENT - 1) / UNIFORM_RING_ALIGNMENT * UNIFORM_RING_ALIGNMENT;
            return std::max(alignedSize, UNIFORM_RING_ALIGNMENT);
        }

        // D3D11.1 path: the data goes to the next aligned range of the ring, mapped without overwriting the ranges the
        // GPU may still read, and only that range is bound. No buffer is renamed per push.
        void PushRingUniforms(ShaderStage stage, int slot, const void* data, int size)
        {
            auto& lastData = LastUniforms[(int)stage][slot];
            lastData.assign((const unsigned char*)data, (const unsigned char*)data + size);

            if ((UniformRingOffset + GetRingUniformSize(size)) > UNIFORM_RING_SIZE)
            {
                RewriteRingUniforms();
                return;
            }

            auto mapped = D3D11_MAPPED_SUBRESOURCE{};
            if (FAILED(Context->Map(UniformRing.Get(), 0, D3D11_MAP_WRITE_NO_OVERWRITE, 0, &mapped)))
                return;

            int offset = WriteRingUniforms(mapped, data, size);
            Context->Unmap(UniformRing.Get(), 0);
            BindRingUniforms(stage, slot, offset, size);
        }

        // Discarding renames the ring, so the ranges of all bound slots point to the old contents. Every slot is
        // written again at the start of the new ring and bound to its new range.
        void RewriteRingUniforms()
        {
            auto mapped = D3D11_MAPPED_SUBRESOURCE{};
            if (FAILED(Context->Map(UniformRing.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
                return;

            UniformRingOffset = 0;
            int offsets[SHADER_STAGE_COUNT][MAX_UNIFORM_SLOTS] = {};
            for (int stage = 0; stage < SHADER_STAGE_COUNT; stage++)
            {
                for (int slot = 0; slot < MAX_UNIFORM_SLOTS; slot++)
                {
                    const auto& lastData = LastUniforms[stage][slot];
                    if (!lastData.empty())
                        offsets[stage][slot] = WriteRingUniforms(mapped, lastData.data(), (int)lastData.size());
                }
            }

            Context->Unmap(UniformRing.Get(), 0);

            for (int stage = 0; stage < SHADER_STAGE_COUNT; stage++)
            {
                for (int slot = 0; slot < MAX_UNIFORM_SLOTS; slot++)
                {
                    const auto& lastData = LastUniforms[stage][slot];
                    if (!lastData.empty())
                        BindRingUniforms((ShaderStage)stage, slot, offsets[stage][slot], (int)lastData.size());
                }
            }
        }

        // Copies into the mapped ring at the current offset and returns that offset. The caller must have checked the space.
        int WriteRingUniforms(const D3D11_MAPPED_SUBRESOURCE& mapped, const void* data, int size)
        {
            int offset = UniformRingOffset;
            memcpy((unsigned char*)mapped.pData + offset, data, size);
            UniformRingOffset += GetRingUniformSize(size);
            return offset;
        }

        // The *SetConstantBuffers1 calls take the offset and size in units of 16 byte constants.
        void BindRingUniforms(ShaderStage stage, int slot, int offset, int size)
        {
            auto* handle = UniformRing.Get();
            auto firstConstant = (UINT)(offset / 16);
            auto constantCount = (UINT)(GetRingUniformSize(size) / 16);
            switch (stage)
            {
            case ShaderStage::Vertex:
                Context1->VSSetConstantBuffers1(slot, 1, &handle, &firstConstant, &constantCount);
                break;

            case ShaderStage::Pixel:
                Context1->PSSetConstantBuffers1(slot, 1, &handle, &firstConstant, &constantCount);
                break;

            case ShaderStage::Compute:
                Context1->CSSetConstantBuffers1(slot, 1, &handle, &firstConstant, &constantCount);
                break;
            }
        }

        // Path without the D3D11.1 options: one buffer per stage and slot, discarded on every push.
        void PushSlotUniforms(ShaderStage stage, int slot, const void* data, int size)
        {
            auto& buffer = UniformBuffers[(int)stage][slot];
            auto mapped = D3D11_MAPPED_SUBRESOURCE{};
            if (FAILED(Context->Map(buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
                return;

            memcpy(mapped.pData, data, size);
            Context->Unmap(buffer.Get(), 0);

            auto* handle = buffer.Get();
            switch (stage)
            {
            case ShaderStage::Vertex:
                Context->VSSetConstantBuffers(slot, 1, &handle);
                break;

            case ShaderStage::Pixel:
                Context->PSSetConstantBuffers(slot, 1, &handle);
                break;

            case ShaderStage::Compute:
                Context->CSSetConstantBuffers(slot, 1, &handle);
                break;
            }
        }

        // Same-size copy only; the scene renderer keeps its offscreen target at swapchain size.
        // Implemented as a copy of mip 0 and layer 0, so it also needs matching formats.
        void BlitTexture(ITexture* source, ITexture* destination) override
        {
            const auto& sourceDesc = source->GetDesc();
            const auto& destinationDesc = destination->GetDesc();
            if (sourceDesc.Width != destinationDesc.Width || sourceDesc.Height != destinationDesc.Height)
                return;

            Context->CopySubresourceRegion(((D3D11Texture*)destination)->Handle.Get(), 0, 0, 0, 0, ((D3D11Texture*)source)->Handle.Get(), 0, nullptr);
            Counters.Blits++;
        }

        // Feeds both the graphics debugger markers and the GPU profiler, which tracks the nesting depth.
        void PushDebugGroup(const char* name) override
        {
            if (Annotation != nullptr)
                Annotation->BeginEvent(TEN::Utils::ToWString(name).c_str());

            Profiler.OnPushGroup(++DebugGroupDepth, name);
        }

        void PopDebugGroup() override
        {
            if (Annotation != nullptr)
                Annotation->EndEvent();

            Profiler.OnPopGroup(DebugGroupDepth--);
        }

        void InsertDebugLabel(const char* name) override
        {
            if (Annotation != nullptr)
                Annotation->SetMarker(TEN::Utils::ToWString(name).c_str());
        }

    private:
        // Packs the mip level in the upper 16 bits and the layer in the lower ones.
        // Views are cached per texture and live as long as the texture.
        static int GetViewKey(int mipLevel, int layer)
        {
            return (mipLevel << 16) | layer;
        }

        // Returns the cached view of one mip and layer, creating it on first use. For 3D textures the layer selects a depth slice.
        ID3D11RenderTargetView* GetRenderTargetView(D3D11Texture* texture, int mipLevel, int layer)
        {
            int key = GetViewKey(mipLevel, layer);
            auto it = texture->Rtvs.find(key);
            if (it != texture->Rtvs.end())
                return it->second.Get();

            const auto& desc = texture->Desc;
            auto viewDesc = D3D11_RENDER_TARGET_VIEW_DESC{};
            viewDesc.Format = ToDXGI(desc.Format);

            if (desc.Type == TextureType::Texture2D)
            {
                viewDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
                viewDesc.Texture2D.MipSlice = mipLevel;
            }
            else if (desc.Type == TextureType::Texture3D)
            {
                viewDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE3D;
                viewDesc.Texture3D.MipSlice = mipLevel;
                viewDesc.Texture3D.FirstWSlice = layer;
                viewDesc.Texture3D.WSize = 1;
            }
            else
            {
                viewDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
                viewDesc.Texture2DArray.MipSlice = mipLevel;
                viewDesc.Texture2DArray.FirstArraySlice = layer;
                viewDesc.Texture2DArray.ArraySize = 1;
            }

            ComPtr<ID3D11RenderTargetView> view;
            Device->CreateRenderTargetView(texture->Handle.Get(), &viewDesc, view.GetAddressOf());
            texture->Rtvs[key] = view;
            return view.Get();
        }

        // The view uses the depth format even when the resource is typeless for sampling. Depth targets are always mip 0.
        ID3D11DepthStencilView* GetDepthStencilView(D3D11Texture* texture, int layer)
        {
            int key = GetViewKey(0, layer);
            auto it = texture->Dsvs.find(key);
            if (it != texture->Dsvs.end())
                return it->second.Get();

            const auto& desc = texture->Desc;
            auto viewDesc = D3D11_DEPTH_STENCIL_VIEW_DESC{};
            viewDesc.Format = ToDXGI(desc.Format);

            if (desc.Type == TextureType::Texture2D)
            {
                viewDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
            }
            else
            {
                viewDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
                viewDesc.Texture2DArray.FirstArraySlice = layer;
                viewDesc.Texture2DArray.ArraySize = 1;
            }

            ComPtr<ID3D11DepthStencilView> view;
            Device->CreateDepthStencilView(texture->Handle.Get(), &viewDesc, view.GetAddressOf());
            texture->Dsvs[key] = view;
            return view.Get();
        }
    };

    // Owns the device, the immediate context and the flip model swapchain of the window.
    class D3D11Device : public IDevice
    {
    private:
        ComPtr<ID3D11Device>        _device    = nullptr;
        ComPtr<ID3D11DeviceContext> _context   = nullptr;
        ComPtr<IDXGISwapChain1>     _swapChain = nullptr;
        SDL_Window*                 _window    = nullptr;
        int                         _syncInterval = 1;
        bool                        _isTearingSupported = false; // Lets presents without vertical sync exceed the refresh rate in a window.
        std::string                 _adapterName  = {};

        D3D11Texture       _swapchainTexture = {};
        D3D11CommandBuffer _commandBuffer    = {};

        // Debug layer messages, forwarded to the log once per message ID.
        ComPtr<ID3D11InfoQueue>  _infoQueue      = nullptr;
        std::unordered_set<int>  _loggedMessages = {};

    public:
        D3D11Device(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context, ComPtr<IDXGISwapChain1> swapChain, SDL_Window* window, const std::string& adapterName, bool isTearingSupported) :
            _device(device),
            _context(context),
            _swapChain(swapChain),
            _window(window),
            _isTearingSupported(isTearingSupported),
            _adapterName(adapterName)
        {
            _commandBuffer.Owner = this;
            _commandBuffer.Device = device.Get();
            _commandBuffer.Context = context.Get();
            _commandBuffer.Profiler.Initialize(device.Get(), context.Get());
            context.As(&_commandBuffer.Annotation);
            device.As(&_infoQueue);

            auto uniformDesc = D3D11_BUFFER_DESC{};
            uniformDesc.ByteWidth = UNIFORM_BUFFER_SIZE;
            uniformDesc.Usage = D3D11_USAGE_DYNAMIC;
            uniformDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            uniformDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

            for (int stage = 0; stage < SHADER_STAGE_COUNT; stage++)
            {
                for (int slot = 0; slot < MAX_UNIFORM_SLOTS; slot++)
                    device->CreateBuffer(&uniformDesc, nullptr, _commandBuffer.UniformBuffers[stage][slot].GetAddressOf());
            }

            CreateUniformRing(device.Get(), context);
            UpdateSwapchainTexture();
        }

        // Clearing the state releases the bindings so the resources can be destroyed.
        ~D3D11Device() override
        {
            _context->ClearState();
            _context->Flush();
        }

        // Constant buffer offsets and no-overwrite maps of dynamic constant buffers are D3D11.1 driver options, also
        // available on feature level 11_0 hardware. The environment variable TEN_D3D11_SLOT_UNIFORMS forces the path
        // with one buffer per slot, to compare both.
        void CreateUniformRing(ID3D11Device* device, const ComPtr<ID3D11DeviceContext>& context)
        {
            auto options = D3D11_FEATURE_DATA_D3D11_OPTIONS{};
            bool isSupported = SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof(options))) &&
                               options.ConstantBufferOffsetting && options.MapNoOverwriteOnDynamicConstantBuffer &&
                               SUCCEEDED(context.As(&_commandBuffer.Context1));
            bool isForcedOff = (SDL_getenv("TEN_D3D11_SLOT_UNIFORMS") != nullptr);

            if (isSupported && !isForcedOff)
            {
                auto desc = D3D11_BUFFER_DESC{};
                desc.ByteWidth = UNIFORM_RING_SIZE;
                desc.Usage = D3D11_USAGE_DYNAMIC;
                desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

                // The first push finds the ring full, so its first map discards.
                if (SUCCEEDED(device->CreateBuffer(&desc, nullptr, _commandBuffer.UniformRing.GetAddressOf())))
                    _commandBuffer.UniformRingOffset = UNIFORM_RING_SIZE;
            }

            if (_commandBuffer.UniformRing != nullptr)
                TENLog("D3D11: uniform data in a ring bound by offset (D3D11.1).", LogLevel::Info);
            else if (isSupported)
                TENLog("D3D11: uniform data in one buffer per slot (forced).", LogLevel::Info);
            else
                TENLog("D3D11: uniform data in one buffer per slot, the D3D11.1 options are not available.", LogLevel::Info);
        }

        // Wraps the current back buffer; with the flip model, buffer 0 is always the one to render into.
        void UpdateSwapchainTexture()
        {
            ComPtr<ID3D11Texture2D> backBuffer;
            _swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.GetAddressOf()));

            auto backBufferDesc = D3D11_TEXTURE2D_DESC{};
            backBuffer->GetDesc(&backBufferDesc);

            _swapchainTexture.Handle = backBuffer;
            _swapchainTexture.Rtvs.clear();
            _swapchainTexture.Desc.Width = backBufferDesc.Width;
            _swapchainTexture.Desc.Height = backBufferDesc.Height;
            _swapchainTexture.Desc.Format = PixelFormat::BGRA8Unorm;
            _swapchainTexture.Desc.Usage = TextureUsage::ColorTarget;
            _swapchainTexture.Desc.Name = "Swapchain";
        }

        ITexture* GetSwapchainTexture()
        {
            return &_swapchainTexture;
        }

        void SetGpuTimingEnabled(bool enabled) override
        {
            _commandBuffer.Profiler.IsEnabled = enabled;
        }

        std::vector<GpuTiming> ConsumeGpuTimings() override
        {
            return _commandBuffer.Profiler.Consume();
        }

        // Tearing is only requested without vertical sync, and only if the swapchain was created with the tearing flag.
        void Present()
        {
            _swapChain->Present(_syncInterval, (_syncInterval == 0 && _isTearingSupported) ? DXGI_PRESENT_ALLOW_TEARING : 0);
        }

        // Logs new warnings and errors of the debug layer, called on every submission.
        void FlushDebugMessages()
        {
            if (_infoQueue == nullptr)
                return;

            auto count = _infoQueue->GetNumStoredMessages();
            for (UINT64 i = 0; i < count; i++)
            {
                SIZE_T size = 0;
                _infoQueue->GetMessage(i, nullptr, &size);

                auto buffer = std::vector<unsigned char>(size);
                auto* message = (D3D11_MESSAGE*)buffer.data();
                if (FAILED(_infoQueue->GetMessage(i, message, &size)) || message->Severity > D3D11_MESSAGE_SEVERITY_WARNING)
                    continue;

                if (!_loggedMessages.insert((int)message->ID).second)
                    continue;

                auto level = (message->Severity == D3D11_MESSAGE_SEVERITY_WARNING) ? LogLevel::Warning : LogLevel::Error;
                TENLog("D3D11 debug layer: " + std::string(message->pDescription), level);
            }

            _infoQueue->ClearStoredMessages();
        }

        GraphicsApi GetBackend() const override
        {
            return GraphicsApi::Direct3D11;
        }

        ShaderFormat GetShaderFormat() const override
        {
            return ShaderFormat::Dxbc;
        }

        std::string GetDeviceName() const override
        {
            return _adapterName + " (direct3d11)";
        }

        // Storage buffers become structured buffers with a shader resource view, and an unordered access view when
        // compute shaders write them.
        std::unique_ptr<IBuffer> CreateBuffer(const BufferDesc& desc) override
        {
            auto bufferDesc = D3D11_BUFFER_DESC{};
            bufferDesc.ByteWidth = desc.Size;
            bufferDesc.Usage = D3D11_USAGE_DEFAULT;

            if (desc.Usage & BufferUsage::Vertex)
                bufferDesc.BindFlags |= D3D11_BIND_VERTEX_BUFFER;

            if (desc.Usage & BufferUsage::Index)
                bufferDesc.BindFlags |= D3D11_BIND_INDEX_BUFFER;

            bool isStorage = (desc.Usage & (BufferUsage::GraphicsStorageRead | BufferUsage::ComputeStorageRead)) != 0;
            bool isWritable = (desc.Usage & BufferUsage::ComputeStorageWrite) != 0;

            if (isStorage)
                bufferDesc.BindFlags |= D3D11_BIND_SHADER_RESOURCE;

            if (isWritable)
                bufferDesc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;

            if ((isStorage || isWritable) && desc.Stride > 0)
            {
                bufferDesc.MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
                bufferDesc.StructureByteStride = desc.Stride;
            }

            if (desc.Usage & BufferUsage::Indirect)
                bufferDesc.MiscFlags |= D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS;

            auto buffer = std::make_unique<D3D11Buffer>();
            if (FAILED(_device->CreateBuffer(&bufferDesc, nullptr, buffer->Handle.GetAddressOf())))
            {
                TENLog("D3D11: cannot create buffer " + desc.Name, LogLevel::Error);
                return nullptr;
            }

            if (isStorage)
                _device->CreateShaderResourceView(buffer->Handle.Get(), nullptr, buffer->Srv.GetAddressOf());

            if (isWritable)
                _device->CreateUnorderedAccessView(buffer->Handle.Get(), nullptr, buffer->Uav.GetAddressOf());

            SetDebugName(buffer->Handle.Get(), desc.Name);
            buffer->Size = desc.Size;
            buffer->Usage = desc.Usage;
            buffer->Allocation = MemoryAllocation(MemoryCategory::Buffer, desc.Size);
            return buffer;
        }

        // Depth textures that are also sampled use a typeless resource with separate DSV and SRV formats.
        std::unique_ptr<ITexture> CreateTexture(const TextureDesc& desc) override
        {
            bool isDepth = IsDepthFormat(desc.Format);
            bool isSampled = (desc.Usage & TextureUsage::Sampler) != 0;
            bool isTarget = (desc.Usage & TextureUsage::ColorTarget) != 0;

            unsigned int bindFlags = 0;
            if (isSampled)
                bindFlags |= D3D11_BIND_SHADER_RESOURCE;

            if (isTarget)
                bindFlags |= D3D11_BIND_RENDER_TARGET;

            if (desc.Usage & TextureUsage::DepthStencilTarget)
                bindFlags |= D3D11_BIND_DEPTH_STENCIL;

            if (desc.Usage & TextureUsage::ComputeStorageWrite)
                bindFlags |= D3D11_BIND_UNORDERED_ACCESS;

            // Mip generation in D3D11 needs a render target texture with the dedicated flag.
            unsigned int miscFlags = (isTarget && isSampled && desc.MipLevels > 1) ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
            auto format = ToDXGIResourceFormat(desc.Format, isDepth && isSampled);

            auto texture = std::make_unique<D3D11Texture>();
            texture->Desc = desc;

            // Create the resource and describe its shader resource view by texture type.
            auto srvDesc = D3D11_SHADER_RESOURCE_VIEW_DESC{};
            srvDesc.Format = ToDXGIShaderResourceFormat(desc.Format);

            HRESULT result = E_FAIL;
            if (desc.Type == TextureType::Texture3D)
            {
                auto textureDesc = D3D11_TEXTURE3D_DESC{};
                textureDesc.Width = desc.Width;
                textureDesc.Height = desc.Height;
                textureDesc.Depth = desc.DepthOrLayers;
                textureDesc.MipLevels = desc.MipLevels;
                textureDesc.Format = format;
                textureDesc.Usage = D3D11_USAGE_DEFAULT;
                textureDesc.BindFlags = bindFlags;
                textureDesc.MiscFlags = miscFlags;

                ComPtr<ID3D11Texture3D> texture3D;
                result = _device->CreateTexture3D(&textureDesc, nullptr, texture3D.GetAddressOf());
                texture->Handle = texture3D;

                srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
                srvDesc.Texture3D.MipLevels = desc.MipLevels;
            }
            else
            {
                bool isCube = (desc.Type == TextureType::TextureCube);

                auto textureDesc = D3D11_TEXTURE2D_DESC{};
                textureDesc.Width = desc.Width;
                textureDesc.Height = desc.Height;
                textureDesc.MipLevels = desc.MipLevels;
                textureDesc.ArraySize = isCube ? 6 : desc.DepthOrLayers;
                textureDesc.Format = format;
                textureDesc.SampleDesc.Count = desc.SampleCount;
                textureDesc.Usage = D3D11_USAGE_DEFAULT;
                textureDesc.BindFlags = bindFlags;
                textureDesc.MiscFlags = miscFlags | (isCube ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0);

                ComPtr<ID3D11Texture2D> texture2D;
                result = _device->CreateTexture2D(&textureDesc, nullptr, texture2D.GetAddressOf());
                texture->Handle = texture2D;

                if (isCube)
                {
                    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
                    srvDesc.TextureCube.MipLevels = desc.MipLevels;
                }
                else if (desc.Type == TextureType::Texture2DArray)
                {
                    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
                    srvDesc.Texture2DArray.MipLevels = desc.MipLevels;
                    srvDesc.Texture2DArray.ArraySize = desc.DepthOrLayers;
                }
                else
                {
                    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                    srvDesc.Texture2D.MipLevels = desc.MipLevels;
                }
            }

            if (FAILED(result))
            {
                TENLog("D3D11: cannot create texture " + desc.Name, LogLevel::Error);
                return nullptr;
            }

            if (isSampled)
                _device->CreateShaderResourceView(texture->Handle.Get(), &srvDesc, texture->Srv.GetAddressOf());

            if (desc.Usage & TextureUsage::ComputeStorageWrite)
                _device->CreateUnorderedAccessView(texture->Handle.Get(), nullptr, texture->Uav.GetAddressOf());

            SetDebugName(texture->Handle.Get(), desc.Name);
            texture->Allocation = MemoryAllocation(GetTextureMemoryCategory(desc), GetTextureMemorySize(desc));
            return texture;
        }

        // Anisotropy overrides the min, mag and mip filters, as D3D11 has a dedicated filter for it.
        std::unique_ptr<ISampler> CreateSampler(const SamplerDesc& desc) override
        {
            auto samplerDesc = D3D11_SAMPLER_DESC{};
            samplerDesc.Filter = ToD3D11Filter(desc);
            samplerDesc.AddressU = ToD3D11(desc.AddressU);
            samplerDesc.AddressV = ToD3D11(desc.AddressV);
            samplerDesc.AddressW = ToD3D11(desc.AddressW);
            samplerDesc.MipLODBias = desc.MipLodBias;
            samplerDesc.MaxAnisotropy = std::max(1, desc.MaxAnisotropy);
            samplerDesc.ComparisonFunc = desc.EnableCompare ? ToD3D11(desc.Compare) : D3D11_COMPARISON_NEVER;
            samplerDesc.MinLOD = desc.MinLod;
            samplerDesc.MaxLOD = desc.MaxLod;

            auto sampler = std::make_unique<D3D11Sampler>();
            if (FAILED(_device->CreateSamplerState(&samplerDesc, sampler->Handle.GetAddressOf())))
            {
                TENLog("D3D11: cannot create sampler " + desc.Name, LogLevel::Error);
                return nullptr;
            }

            SetDebugName(sampler->Handle.Get(), desc.Name);
            return sampler;
        }

        // The code is copied, so the caller can free its buffer.
        std::unique_ptr<IShader> CreateShader(const ShaderDesc& desc) override
        {
            auto shader = std::make_unique<D3D11Shader>();
            shader->Desc = desc;
            shader->Bytecode.assign(desc.Code, desc.Code + desc.CodeSize);
            shader->Desc.Code = shader->Bytecode.data();

            HRESULT result = E_FAIL;
            switch (desc.Stage)
            {
            case ShaderStage::Vertex:
                result = _device->CreateVertexShader(desc.Code, desc.CodeSize, nullptr, shader->VertexShader.GetAddressOf());
                SetDebugName(shader->VertexShader.Get(), desc.Name);
                break;

            case ShaderStage::Pixel:
                result = _device->CreatePixelShader(desc.Code, desc.CodeSize, nullptr, shader->PixelShader.GetAddressOf());
                SetDebugName(shader->PixelShader.Get(), desc.Name);
                break;

            case ShaderStage::Compute:
                result = _device->CreateComputeShader(desc.Code, desc.CodeSize, nullptr, shader->ComputeShader.GetAddressOf());
                SetDebugName(shader->ComputeShader.Get(), desc.Name);
                break;
            }

            if (FAILED(result))
            {
                TENLog("D3D11: cannot create shader " + desc.Name, LogLevel::Error);
                return nullptr;
            }

            return shader;
        }

        // Builds all state objects once; binding a pipeline later is just a set of context calls.
        std::unique_ptr<IGraphicsPipeline> CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) override
        {
            auto* vertexShader = (D3D11Shader*)desc.VertexShader;
            auto* pixelShader = (D3D11Shader*)desc.PixelShader;

            auto pipeline = std::make_unique<D3D11GraphicsPipeline>();
            pipeline->VertexShader = vertexShader->VertexShader;
            pipeline->PixelShader = pixelShader->PixelShader;
            pipeline->Topology = ToD3D11(desc.Primitive);
            pipeline->Primitive = desc.Primitive;
            pipeline->VertexStorageBufferBase = vertexShader->Desc.NumSamplers + vertexShader->Desc.NumStorageTextures;
            pipeline->PixelStorageBufferBase = pixelShader->Desc.NumSamplers + pixelShader->Desc.NumStorageTextures;

            // Input layout: every attribute uses semantic TEXCOORD<Location>, matching TEN_LOCATION in the shaders.
            for (int i = 0; i < desc.Layout.NumBuffers; i++)
                pipeline->VertexStrides[desc.Layout.Buffers[i].Slot] = desc.Layout.Buffers[i].Stride;

            if (desc.Layout.NumAttributes > 0)
            {
                // Per-instance attributes advance once per instance; the step rate is 1 for them.
                D3D11_INPUT_ELEMENT_DESC elements[MAX_VERTEX_ATTRIBUTES] = {};
                for (int i = 0; i < desc.Layout.NumAttributes; i++)
                {
                    const auto& attribute = desc.Layout.Attributes[i];
                    auto rate = VertexInputRate::Vertex;
                    for (int j = 0; j < desc.Layout.NumBuffers; j++)
                    {
                        if (desc.Layout.Buffers[j].Slot == attribute.BufferSlot)
                            rate = desc.Layout.Buffers[j].Rate;
                    }

                    elements[i].SemanticName = "TEXCOORD";
                    elements[i].SemanticIndex = attribute.Location;
                    elements[i].Format = ToDXGI(attribute.Format);
                    elements[i].InputSlot = attribute.BufferSlot;
                    elements[i].AlignedByteOffset = attribute.Offset;
                    elements[i].InputSlotClass = (rate == VertexInputRate::Instance) ? D3D11_INPUT_PER_INSTANCE_DATA : D3D11_INPUT_PER_VERTEX_DATA;
                    elements[i].InstanceDataStepRate = (rate == VertexInputRate::Instance) ? 1 : 0;
                }

                if (FAILED(_device->CreateInputLayout(elements, desc.Layout.NumAttributes, vertexShader->Bytecode.data(), vertexShader->Bytecode.size(), pipeline->InputLayout.GetAddressOf())))
                {
                    TENLog("D3D11: cannot create input layout for pipeline " + desc.Name, LogLevel::Error);
                    return nullptr;
                }
            }

            // Fixed function state objects: blend, rasterizer, then depth and stencil.
            auto blendDesc = D3D11_BLEND_DESC{};
            blendDesc.IndependentBlendEnable = desc.NumColorTargets > 1;
            for (int i = 0; i < desc.NumColorTargets; i++)
            {
                const auto& blend = desc.ColorTargets[i].Blend;
                auto& target = blendDesc.RenderTarget[i];
                target.BlendEnable = blend.EnableBlend;
                target.SrcBlend = ToD3D11(blend.SrcColor);
                target.DestBlend = ToD3D11(blend.DstColor);
                target.BlendOp = ToD3D11(blend.ColorOp);
                target.SrcBlendAlpha = ToD3D11Alpha(blend.SrcAlpha);
                target.DestBlendAlpha = ToD3D11Alpha(blend.DstAlpha);
                target.BlendOpAlpha = ToD3D11(blend.AlphaOp);
                target.RenderTargetWriteMask = (UINT8)blend.WriteMask;
            }

            _device->CreateBlendState(&blendDesc, pipeline->BlendState.GetAddressOf());

            auto rasterizerDesc = D3D11_RASTERIZER_DESC{};
            rasterizerDesc.FillMode = (desc.Rasterizer.Fill == FillMode::Wireframe) ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
            rasterizerDesc.CullMode = (desc.Rasterizer.Cull == CullMode::None) ? D3D11_CULL_NONE : ((desc.Rasterizer.Cull == CullMode::Front) ? D3D11_CULL_FRONT : D3D11_CULL_BACK);
            rasterizerDesc.FrontCounterClockwise = (desc.Rasterizer.Front == FrontFace::CounterClockwise);
            // D3D11 takes an integer bias in depth buffer units, so the constant is truncated; the clamp and slope factor stay floats.
            rasterizerDesc.DepthBias = desc.Rasterizer.EnableDepthBias ? (INT)desc.Rasterizer.DepthBiasConstant : 0;
            rasterizerDesc.DepthBiasClamp = desc.Rasterizer.EnableDepthBias ? desc.Rasterizer.DepthBiasClamp : 0.0f;
            rasterizerDesc.SlopeScaledDepthBias = desc.Rasterizer.EnableDepthBias ? desc.Rasterizer.DepthBiasSlope : 0.0f;
            rasterizerDesc.DepthClipEnable = desc.Rasterizer.EnableDepthClip;
            // Always on; passes set a full target scissor at their start, so an unset scissor never clips.
            rasterizerDesc.ScissorEnable = true;
            rasterizerDesc.MultisampleEnable = desc.SampleCount > 1;

            _device->CreateRasterizerState(&rasterizerDesc, pipeline->Rasterizer.GetAddressOf());

            auto depthDesc = D3D11_DEPTH_STENCIL_DESC{};
            depthDesc.DepthEnable = desc.DepthStencil.EnableDepthTest && desc.DepthFormat != PixelFormat::Unknown;
            depthDesc.DepthWriteMask = desc.DepthStencil.EnableDepthWrite ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
            depthDesc.DepthFunc = ToD3D11(desc.DepthStencil.DepthCompare);

            const auto& depthStencil = desc.DepthStencil;
            // Stencil is only enabled when the depth format has a stencil plane; both faces share the same operations.
            depthDesc.StencilEnable = depthStencil.EnableStencilTest && HasStencil(desc.DepthFormat);
            depthDesc.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
            depthDesc.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
            depthDesc.FrontFace = { D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, ToD3D11(depthStencil.StencilPassOp), ToD3D11(depthStencil.StencilCompare) };
            depthDesc.BackFace = depthDesc.FrontFace;
            pipeline->StencilReference = depthStencil.StencilReference;

            _device->CreateDepthStencilState(&depthDesc, pipeline->DepthStencil.GetAddressOf());
            return pipeline;
        }

        std::unique_ptr<IComputePipeline> CreateComputePipeline(const ComputePipelineDesc& desc) override
        {
            auto* shader = (D3D11Shader*)desc.Shader;

            auto pipeline = std::make_unique<D3D11ComputePipeline>();
            pipeline->Shader = shader->ComputeShader;
            pipeline->StorageBufferBase = shader->Desc.NumSamplers + shader->Desc.NumStorageTextures;
            return pipeline;
        }

        std::unique_ptr<ITransferBuffer> CreateTransferBuffer(TransferBufferUsage usage, int size) override
        {
            auto buffer = std::make_unique<D3D11TransferBuffer>();
            buffer->Data.resize(size);
            buffer->Allocation = MemoryAllocation(MemoryCategory::TransferBuffer, size);
            return buffer;
        }

        // Transfer buffers are system memory, so cycle is not needed. A pending download is read back first, which
        // may block until the GPU copy has finished.
        void* MapTransferBuffer(ITransferBuffer* buffer, bool cycle) override
        {
            auto* transferBuffer = (D3D11TransferBuffer*)buffer;
            if (transferBuffer->Staging != nullptr)
                ReadStaging(*transferBuffer);

            return transferBuffer->Data.data();
        }

        // Waits for the download only if it has not completed yet.
        void ReadStaging(D3D11TransferBuffer& transferBuffer)
        {
            auto mapped = D3D11_MAPPED_SUBRESOURCE{};
            if (SUCCEEDED(_context->Map(transferBuffer.Staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
            {
                auto& data = transferBuffer.Data;
                int rowSize = transferBuffer.StagingRowSize;
                for (int y = 0; y < transferBuffer.StagingHeight; y++)
                {
                    int offset = transferBuffer.StagingOffset + (y * rowSize);
                    if (offset + rowSize > (int)data.size())
                        break;

                    memcpy(data.data() + offset, (unsigned char*)mapped.pData + (y * mapped.RowPitch), rowSize);
                }

                _context->Unmap(transferBuffer.Staging.Get(), 0);
            }

            transferBuffer.Staging = nullptr;
        }

        void UnmapTransferBuffer(ITransferBuffer* buffer) override {}

        // Requires a texture created with the generate-mips flag (sampled render target with several mips).
        void GenerateMipmaps(ICommandBuffer* commandBuffer, ITexture* texture) override
        {
            auto* srv = ((D3D11Texture*)texture)->Srv.Get();
            if (srv != nullptr)
                _context->GenerateMips(srv);
        }

        ICommandBuffer* AcquireCommandBuffer() override
        {
            _commandBuffer.ResetCounters();
            return &_commandBuffer;
        }

        PixelFormat GetSwapchainFormat() const override
        {
            return PixelFormat::BGRA8Unorm;
        }

        // Any mode other than Vsync presents with sync interval 0, tearing when the system allows it.
        void SetPresentMode(PresentMode mode) override
        {
            _syncInterval = (mode == PresentMode::Vsync) ? 1 : 0;
        }

        // Every reference to the back buffers must be released before ResizeBuffers.
        // Passing zero buffer count and UNKNOWN format keeps the current ones.
        void ResizeSwapchain(int width, int height) override
        {
            _context->OMSetRenderTargets(0, nullptr, nullptr);
            _swapchainTexture.Handle.Reset();
            _swapchainTexture.Rtvs.clear();

            if (FAILED(_swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, _isTearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0)))
                TENLog("D3D11: swapchain resize failed.", LogLevel::Error);

            UpdateSwapchainTexture();
        }

        // Flush only submits the queued commands to the driver; it does not wait for the GPU to finish.
        void WaitIdle() override
        {
            _context->Flush();
        }

        // A null fence counts as signaled. GetData runs without the do-not-flush flag, so polling also pushes the commands to the GPU.
        bool IsFenceSignaled(IFence* fence) override
        {
            return (fence == nullptr) || (_context->GetData(((D3D11Fence*)fence)->Query.Get(), nullptr, 0, 0) == S_OK);
        }

        // D3D11 has no blocking wait on queries, so the thread polls and yields.
        void WaitForFence(IFence* fence) override
        {
            while (!IsFenceSignaled(fence))
                SDL_Delay(0);
        }

        // Compute storage write support is not checked here.
        bool SupportsTextureFormat(PixelFormat format, TextureType type, unsigned int usage) const override
        {
            UINT support = 0;
            if (FAILED(_device->CheckFormatSupport(ToDXGI(format), &support)))
                return false;

            if ((usage & TextureUsage::Sampler) && !(support & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE))
                return false;

            if ((usage & TextureUsage::ColorTarget) && !(support & D3D11_FORMAT_SUPPORT_RENDER_TARGET))
                return false;

            if ((usage & TextureUsage::DepthStencilTarget) && !(support & D3D11_FORMAT_SUPPORT_DEPTH_STENCIL))
                return false;

            return true;
        }

        // DXGI presents from any thread, unlike the SDL GPU swapchain.
        bool RequiresWindowThreadPresent() const override
        {
            return false;
        }
    };

    // Defined out of line because the command buffer methods need the complete D3D11Device type.
    ITexture* D3D11CommandBuffer::AcquireSwapchainTexture()
    {
        HasSwapchainTexture = true;
        return Owner->GetSwapchainTexture();
    }

    // Commands already went to the context, so submission only presents, which may wait for vertical sync.
    void D3D11CommandBuffer::Submit()
    {
        Owner->FlushDebugMessages();

        if (HasSwapchainTexture)
            Owner->Present();

        HasSwapchainTexture = false;
    }

    // The event query is ended after the present, so it signals when the GPU consumed all earlier commands.
    std::unique_ptr<IFence> D3D11CommandBuffer::SubmitWithFence()
    {
        Submit();

        auto fence = std::make_unique<D3D11Fence>();
        auto desc = D3D11_QUERY_DESC{ D3D11_QUERY_EVENT, 0 };
        if (FAILED(Device->CreateQuery(&desc, fence->Query.GetAddressOf())))
            return nullptr;

        Context->End(fence->Query.Get());
        return fence;
    }

    // Same policy as SDL GPU: the high performance adapter on hybrid graphics systems unless low power is requested;
    // the runtime default when the preference query is not available.
    static ComPtr<IDXGIAdapter1> GetPreferredAdapter(bool preferLowPower)
    {
        ComPtr<IDXGIFactory6> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()))))
            return nullptr;

        ComPtr<IDXGIAdapter1> adapter;
        auto preference = preferLowPower ? DXGI_GPU_PREFERENCE_MINIMUM_POWER : DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE;
        if (FAILED(factory->EnumAdapterByGpuPreference(0, preference, IID_PPV_ARGS(adapter.GetAddressOf()))))
            return nullptr;

        return adapter;
    }

    // Creates the device on the preferred adapter (feature level 11_1 or 11_0) and a flip model swapchain on the window.
    std::unique_ptr<IDevice> CreateD3D11Device(SDL_Window* window, bool debugMode, bool preferLowPower)
    {
        auto props = SDL_GetWindowProperties(window);
        auto hwnd = (HWND)SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
        if (hwnd == nullptr)
            return nullptr;

        UINT flags = debugMode ? D3D11_CREATE_DEVICE_DEBUG : 0;
        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };

        auto preferredAdapter = GetPreferredAdapter(preferLowPower);
        auto* adapterToUse = preferredAdapter.Get();
        auto driverType = (adapterToUse != nullptr) ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;

        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        auto result = D3D11CreateDevice(adapterToUse, driverType, nullptr, flags, levels, 2, D3D11_SDK_VERSION, device.GetAddressOf(), nullptr, context.GetAddressOf());

        // The debug layer is optional; retry without it when the SDK layers are not installed.
        if (FAILED(result) && debugMode)
            result = D3D11CreateDevice(adapterToUse, driverType, nullptr, 0, levels, 2, D3D11_SDK_VERSION, device.GetAddressOf(), nullptr, context.GetAddressOf());

        if (FAILED(result))
        {
            TENLog("D3D11: cannot create device.", LogLevel::Error);
            return nullptr;
        }

        // The factory that created the adapter creates the swapchain.
        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        device.As(&dxgiDevice);
        dxgiDevice->GetAdapter(adapter.GetAddressOf());
        adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()));

        auto adapterDesc = DXGI_ADAPTER_DESC{};
        adapter->GetDesc(&adapterDesc);
        auto adapterName = TEN::Utils::ToString(adapterDesc.Description);

        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(window, &width, &height);

        auto swapChainDesc = DXGI_SWAP_CHAIN_DESC1{};
        swapChainDesc.Width = width;
        swapChainDesc.Height = height;
        swapChainDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        swapChainDesc.SampleDesc.Count = 1;
        swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        swapChainDesc.BufferCount = SWAPCHAIN_BUFFER_COUNT;

        // The flip model needs tearing support to present faster than the refresh rate in a window.
        bool isTearingSupported = false;
        ComPtr<IDXGIFactory5> factory5;
        if (SUCCEEDED(factory.As(&factory5)))
        {
            BOOL allowTearing = FALSE;
            isTearingSupported = SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof(allowTearing))) && allowTearing;
        }

        swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        swapChainDesc.Flags = isTearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

        ComPtr<IDXGISwapChain1> swapChain;
        if (FAILED(factory->CreateSwapChainForHwnd(device.Get(), hwnd, &swapChainDesc, nullptr, nullptr, swapChain.GetAddressOf())))
        {
            TENLog("D3D11: cannot create swapchain.", LogLevel::Error);
            return nullptr;
        }

        // Disables the default Alt+Enter fullscreen toggle of DXGI.
        factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

        auto rhiDevice = std::make_unique<D3D11Device>(device, context, swapChain, window, adapterName, isTearingSupported);
        TENLog("D3D11 RHI device created: " + rhiDevice->GetDeviceName(), LogLevel::Info);
        return rhiDevice;
    }
}

#else

namespace TEN::Renderer::RHI::Direct3D11
{
    std::unique_ptr<IDevice> CreateD3D11Device(SDL_Window* window, bool debugMode, bool preferLowPower)
    {
        return nullptr;
    }
}

#endif

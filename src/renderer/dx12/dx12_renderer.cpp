#include "dx12_renderer.hpp"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <climits>
#include <cstring>
#include <iomanip>
#include <limits>
#include <sstream>
#include <utility>

namespace whiskey {
namespace {
using Microsoft::WRL::ComPtr;
constexpr UINT kBuffers = 2;
constexpr DXGI_FORMAT kTargetFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT kInputFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
constexpr DWORD kWaitTimeout = 5000;

bool checked(HRESULT hr, const char* operation, std::string& error) {
    if (SUCCEEDED(hr)) return true;
    std::ostringstream s;
    s << operation << " failed (HRESULT 0x" << std::hex
      << static_cast<unsigned long>(hr) << ')';
    error = s.str();
    return false;
}

D3D12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE type) {
    D3D12_HEAP_PROPERTIES p{};
    p.Type = type;
    p.CreationNodeMask = 1;
    p.VisibleNodeMask = 1;
    return p;
}

D3D12_RESOURCE_DESC buffer(UINT64 size) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = size;
    d.Height = 1;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}

D3D12_RESOURCE_BARRIER transition(ID3D12Resource* resource,
                                  D3D12_RESOURCE_STATES before,
                                  D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = resource;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    return b;
}

constexpr char kShader[] = R"hlsl(
Texture2D<float4> sourceImage : register(t0);
SamplerState linearClamp : register(s0);
cbuffer Controls : register(b0) {
    float sharpen;
    float contrast;
    float saturation;
    float bypass;
};

struct VSOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOutput vs(uint id : SV_VertexID) {
    VSOutput o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.position = float4(o.uv.x * 2.0 - 1.0, 1.0 - o.uv.y * 2.0, 0.0, 1.0);
    return o;
}

float4 ps(VSOutput i) : SV_Target {
    float3 c = sourceImage.Sample(linearClamp, i.uv).rgb;
    if (bypass > 0.5) return float4(c, 1.0);

    uint w, h;
    sourceImage.GetDimensions(w, h);
    float2 d = 1.0 / float2(w, h);
    if (sharpen > 0.001) {
        float3 a = sourceImage.Sample(linearClamp, i.uv - float2(d.x, 0)).rgb;
        float3 b = sourceImage.Sample(linearClamp, i.uv + float2(d.x, 0)).rgb;
        float3 e = sourceImage.Sample(linearClamp, i.uv - float2(0, d.y)).rgb;
        float3 f = sourceImage.Sample(linearClamp, i.uv + float2(0, d.y)).rgb;
        float3 lo = min(c, min(min(a,b), min(e,f)));
        float3 hi = max(c, max(max(a,b), max(e,f)));
        float3 highFreq = c - (a+b+e+f) * 0.25;
        float strength = saturate(sharpen) * 0.8;
        c = clamp(c + highFreq * strength, lo, hi);
    }
    c = (c - 0.5) * contrast + 0.5;
    float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
    c = lerp(luma.xxx, c, saturation);
    return float4(saturate(c), 1.0);
}
)hlsl";

bool compile_shader(const char* entry, const char* profile,
                    ComPtr<ID3DBlob>& code, std::string& error) {
    ComPtr<ID3DBlob> diagnostics;
    HRESULT hr = D3DCompile(kShader, sizeof(kShader) - 1, "Whiskey fullscreen",
                            nullptr, nullptr, entry, profile,
                            D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
                            0, &code, &diagnostics);
    if (checked(hr, "D3DCompile", error)) return true;
    if (diagnostics)
        error.append(": ").append(static_cast<const char*>(diagnostics->GetBufferPointer()),
                                  diagnostics->GetBufferSize());
    return false;
}
} // namespace

struct Dx12Renderer::Impl {
    HWND window{};
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGISwapChain3> swap;
    ComPtr<ID3D12DescriptorHeap> rtvs;
    ComPtr<ID3D12DescriptorHeap> srvs;
    std::array<ComPtr<ID3D12Resource>, kBuffers> targets;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pso;
    ComPtr<ID3D12Fence> fence;
    HANDLE fence_event{};
    HANDLE latency_event{};
    UINT64 fence_value{};
    UINT64 timestamp_frequency{};
    ComPtr<ID3D12QueryHeap> queries;
    ComPtr<ID3D12Resource> query_result;
    ComPtr<ID3D12Resource> source;
    ComPtr<ID3D12Resource> upload;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
    UINT64 upload_size{};
    UINT source_width{}, source_height{};
    UINT target_width{}, target_height{};
    UINT rtv_stride{};
    bool initialized{}, source_ready{};
    double gpu_time{};
    std::wstring adapter_description;

    ~Impl() {
        // If a renderer error occurred after command submission, try to drain
        // before releasing resources; stop waiting if the GPU is no longer responsive.
        if (queue && fence && fence_event) {
            std::string ignored;
            wait_gpu(ignored);
        }
        if (latency_event) CloseHandle(latency_event);
        if (fence_event) CloseHandle(fence_event);
    }

    bool wait_gpu(std::string& e) {
        if (!checked(queue->Signal(fence.Get(), ++fence_value), "Signal", e))
            return false;
        const UINT64 completed = fence->GetCompletedValue();
        if (completed == std::numeric_limits<UINT64>::max()) {
            e = "GPU fence invalid (device removed)";
            return false;
        }
        if (completed < fence_value) {
            if (!checked(fence->SetEventOnCompletion(fence_value, fence_event),
                         "SetEventOnCompletion", e)) return false;
            if (WaitForSingleObject(fence_event, kWaitTimeout) != WAIT_OBJECT_0) {
                e = "Timed out waiting for graphics queue";
                return false;
            }
        }
        return true;
    }

    bool create_pipeline(std::string& e) {
        D3D12_DESCRIPTOR_RANGE range{};
        range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors = 1;
        range.BaseShaderRegister = 0;
        range.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable.NumDescriptorRanges = 1;
        params[0].DescriptorTable.pDescriptorRanges = &range;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants.ShaderRegister = 0;
        params[1].Constants.Num32BitValues = 4;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxAnisotropy = 1;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rd{};
        rd.NumParameters = 2;
        rd.pParameters = params;
        rd.NumStaticSamplers = 1;
        rd.pStaticSamplers = &sampler;
        rd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        ComPtr<ID3DBlob> serialized, diagnostic;
        if (!checked(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1,
                                                 &serialized, &diagnostic),
                     "D3D12SerializeRootSignature", e)) {
            if (diagnostic) e.append(": ").append(
                static_cast<const char*>(diagnostic->GetBufferPointer()), diagnostic->GetBufferSize());
            return false;
        }
        if (!checked(device->CreateRootSignature(0, serialized->GetBufferPointer(),
                                                 serialized->GetBufferSize(), IID_PPV_ARGS(&root)),
                     "CreateRootSignature", e)) return false;

        ComPtr<ID3DBlob> vs, ps;
        if (!compile_shader("vs", "vs_5_0", vs, e) ||
            !compile_shader("ps", "ps_5_0", ps, e)) return false;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
        p.pRootSignature = root.Get();
        p.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        p.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        p.SampleMask = UINT_MAX;
        p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        p.RasterizerState.DepthClipEnable = TRUE;
        for (auto& blend : p.BlendState.RenderTarget) {
            blend.SrcBlend = D3D12_BLEND_ONE;
            blend.DestBlend = D3D12_BLEND_ZERO;
            blend.BlendOp = D3D12_BLEND_OP_ADD;
            blend.SrcBlendAlpha = D3D12_BLEND_ONE;
            blend.DestBlendAlpha = D3D12_BLEND_ZERO;
            blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            blend.LogicOp = D3D12_LOGIC_OP_NOOP;
            blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        }
        p.DepthStencilState.DepthEnable = FALSE;
        p.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        p.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        p.DepthStencilState.StencilEnable = FALSE;
        p.DepthStencilState.FrontFace = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP,
            D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};
        p.DepthStencilState.BackFace = p.DepthStencilState.FrontFace;
        p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        p.NumRenderTargets = 1;
        p.RTVFormats[0] = kTargetFormat;
        p.SampleDesc.Count = 1;
        return checked(device->CreateGraphicsPipelineState(&p, IID_PPV_ARGS(&pso)),
                       "CreateGraphicsPipelineState", e);
    }

    bool create_targets(std::string& e) {
        auto handle = rtvs->GetCPUDescriptorHandleForHeapStart();
        for (UINT i = 0; i < kBuffers; ++i) {
            if (!checked(swap->GetBuffer(i, IID_PPV_ARGS(&targets[i])),
                         "GetBuffer", e)) return false;
            device->CreateRenderTargetView(targets[i].Get(), nullptr, handle);
            handle.ptr += rtv_stride;
        }
        return true;
    }

    bool init(HWND h, std::string& e) {
        window = h;
        if (!IsWindow(h)) { e = "Invalid render window"; return false; }
        if (!checked(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1", e))
            return false;

        // Prefer a high-performance adapter when DXGI 1.6 is available.
        ComPtr<IDXGIFactory6> factory6;
        factory.As(&factory6);
        for (UINT i = 0; ; ++i) {
            ComPtr<IDXGIAdapter1> candidate;
            const HRESULT hr = factory6
                ? factory6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                       IID_PPV_ARGS(&candidate))
                : factory->EnumAdapters1(i, &candidate);
            if (FAILED(hr)) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (FAILED(candidate->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
                continue;
            if (SUCCEEDED(D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_11_0,
                                             IID_PPV_ARGS(&device)))) {
                adapter = std::move(candidate);
                adapter_description = desc.Description;
                break;
            }
        }
        if (!device) {
            if (!checked(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)), "EnumWarpAdapter", e) ||
                !checked(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                           IID_PPV_ARGS(&device)), "D3D12CreateDevice (WARP)", e))
                return false;
            adapter_description = L"Microsoft WARP (software)";
        }

        D3D12_COMMAND_QUEUE_DESC q{};
        q.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (!checked(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)), "CreateCommandQueue", e) ||
            !checked(device->CreateCommandAllocator(q.Type, IID_PPV_ARGS(&allocator)),
                     "CreateCommandAllocator", e)) return false;

        if (!create_pipeline(e) ||
            !checked(device->CreateCommandList(0, q.Type, allocator.Get(), pso.Get(),
                                               IID_PPV_ARGS(&list)), "CreateCommandList", e) ||
            !checked(list->Close(), "Close command list", e) ||
            !checked(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)),
                     "CreateFence", e)) return false;
        fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!fence_event) { e = "CreateEvent for graphics fence failed"; return false; }

        RECT rect{};
        if (!GetClientRect(h, &rect)) { e = "GetClientRect failed"; return false; }
        target_width = static_cast<UINT>(std::max<LONG>(rect.right - rect.left, 1));
        target_height = static_cast<UINT>(std::max<LONG>(rect.bottom - rect.top, 1));
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = target_width;
        sd.Height = target_height;
        sd.Format = kTargetFormat;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = kBuffers;
        sd.Scaling = DXGI_SCALING_STRETCH;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        sd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        ComPtr<IDXGISwapChain1> sc1;
        HRESULT hr = factory->CreateSwapChainForHwnd(queue.Get(), h, &sd, nullptr, nullptr, &sc1);
        if (FAILED(hr)) {
            // The latency waitable object is optional for the first MVP.
            sd.Flags = 0;
            hr = factory->CreateSwapChainForHwnd(queue.Get(), h, &sd, nullptr, nullptr, &sc1);
        }
        if (!checked(hr, "CreateSwapChainForHwnd", e) ||
            !checked(sc1.As(&swap), "Query IDXGISwapChain3", e)) return false;
        factory->MakeWindowAssociation(h, DXGI_MWA_NO_ALT_ENTER);
        if (sd.Flags && SUCCEEDED(swap->SetMaximumFrameLatency(1)))
            latency_event = swap->GetFrameLatencyWaitableObject();
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hd.NumDescriptors = kBuffers;
        if (!checked(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvs)),
                     "Create RTV heap", e)) return false;
        rtv_stride = device->GetDescriptorHandleIncrementSize(hd.Type);

        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hd.NumDescriptors = 1;
        hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (!checked(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&srvs)),
                     "Create shader descriptor heap", e) || !create_targets(e))
            return false;

        // Timings are optional: do not fail startup when the driver cannot expose them.
        if (SUCCEEDED(queue->GetTimestampFrequency(&timestamp_frequency)) && timestamp_frequency) {
            D3D12_QUERY_HEAP_DESC qh{};
            qh.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
            qh.Count = 2;
            auto props = heap(D3D12_HEAP_TYPE_READBACK);
            auto bd = buffer(2 * sizeof(UINT64));
            if (FAILED(device->CreateQueryHeap(&qh, IID_PPV_ARGS(&queries))) ||
                FAILED(device->CreateCommittedResource(&props, D3D12_HEAP_FLAG_NONE, &bd,
                     D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&query_result)))) {
                queries.Reset();
                query_result.Reset();
                timestamp_frequency = 0;
            }
        }
        initialized = true;
        return true;
    }

    bool ensure_source(UINT w, UINT h, std::string& e) {
        if (source && upload && w == source_width && h == source_height) return true;
        // The previous frame has been fence-waited, so it is safe to replace the SRV.
        D3D12_RESOURCE_DESC td{};
        td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width = w;
        td.Height = h;
        td.DepthOrArraySize = 1;
        td.MipLevels = 1;
        td.Format = kInputFormat;
        td.SampleDesc.Count = 1;
        td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        ComPtr<ID3D12Resource> texture, staging;
        auto props = heap(D3D12_HEAP_TYPE_DEFAULT);
        if (!checked(device->CreateCommittedResource(&props, D3D12_HEAP_FLAG_NONE, &td,
                         D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture)),
                     "Create input texture", e)) return false;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
        UINT64 bytes{};
        device->GetCopyableFootprints(&td, 0, 1, 0, &fp, nullptr, nullptr, &bytes);
        props = heap(D3D12_HEAP_TYPE_UPLOAD);
        const auto bd = buffer(bytes);
        if (!checked(device->CreateCommittedResource(&props, D3D12_HEAP_FLAG_NONE, &bd,
                      D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging)),
                     "Create upload buffer", e)) return false;
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = kInputFormat;
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(texture.Get(), &view, srvs->GetCPUDescriptorHandleForHeapStart());
        source = std::move(texture);
        upload = std::move(staging);
        layout = fp;
        upload_size = bytes;
        source_width = w;
        source_height = h;
        source_ready = false;
        return true;
    }

    bool draw(const Frame& f, float sharpen, float contrast, float saturation,
              bool bypass, std::string& e) {
        if (!initialized) { e = "DX12 renderer not initialized"; return false; }
        if (!f.width || !f.height || f.width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
            f.height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
            static_cast<UINT64>(f.width) * f.height * 4 != f.bgra.size()) {
            e = "Invalid BGRA frame dimensions or buffer size";
            return false;
        }
        if (latency_event && WaitForSingleObject(latency_event, kWaitTimeout) != WAIT_OBJECT_0) {
            e = "DXGI frame latency wait timed out (window minimized/occluded or GPU stalled)";
            return false;
        }
        if (!ensure_source(f.width, f.height, e)) return false;

        void* mapped{};
        const D3D12_RANGE no_read{0, 0};
        if (!checked(upload->Map(0, &no_read, &mapped), "Map upload buffer", e)) return false;
        auto* dst = static_cast<unsigned char*>(mapped) + layout.Offset;
        const size_t row_bytes = static_cast<size_t>(f.width) * 4;
        for (UINT y = 0; y < f.height; ++y)
            std::memcpy(dst + static_cast<size_t>(y) * layout.Footprint.RowPitch,
                        f.bgra.data() + static_cast<size_t>(y) * row_bytes, row_bytes);
        const D3D12_RANGE written{static_cast<SIZE_T>(layout.Offset),
                                  static_cast<SIZE_T>(upload_size)};
        upload->Unmap(0, &written);
        if (!checked(allocator->Reset(), "Reset allocator", e) ||
            !checked(list->Reset(allocator.Get(), pso.Get()), "Reset command list", e))
            return false;

        if (queries) list->EndQuery(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
        if (source_ready) {
            auto b = transition(source.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                D3D12_RESOURCE_STATE_COPY_DEST);
            list->ResourceBarrier(1, &b);
        }
        D3D12_TEXTURE_COPY_LOCATION loc_src{}, loc_dst{};
        loc_src.pResource = upload.Get();
        loc_src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        loc_src.PlacedFootprint = layout;
        loc_dst.pResource = source.Get();
        loc_dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&loc_dst, 0, 0, 0, &loc_src, nullptr);
        const UINT index = swap->GetCurrentBackBufferIndex();
        D3D12_RESOURCE_BARRIER barriers[] = {
            transition(source.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
            transition(targets[index].Get(), D3D12_RESOURCE_STATE_PRESENT,
                       D3D12_RESOURCE_STATE_RENDER_TARGET)
        };
        list->ResourceBarrier(2, barriers);

        auto rtv = rtvs->GetCPUDescriptorHandleForHeapStart();
        rtv.ptr += static_cast<SIZE_T>(index) * rtv_stride;
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        // Preserve the console image aspect ratio, with black letterboxing when needed.
        constexpr float black[4]{0, 0, 0, 1};
        list->ClearRenderTargetView(rtv, black, 0, nullptr);
        const float tw = static_cast<float>(target_width), th = static_cast<float>(target_height);
        const float ratio = std::min(tw / f.width, th / f.height);
        const float vw = static_cast<float>(f.width) * ratio;
        const float vh = static_cast<float>(f.height) * ratio;
        const D3D12_VIEWPORT viewport{(tw - vw) * 0.5f, (th - vh) * 0.5f, vw, vh, 0, 1};
        const D3D12_RECT scissor{0, 0, static_cast<LONG>(target_width), static_cast<LONG>(target_height)};
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        ID3D12DescriptorHeap* heaps[]{srvs.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetGraphicsRootSignature(root.Get());
        list->SetGraphicsRootDescriptorTable(0, srvs->GetGPUDescriptorHandleForHeapStart());
        auto bounded = [](float x, float fallback, float low, float high) {
            return std::clamp(std::isfinite(x) ? x : fallback, low, high);
        };
        const float values[]{bounded(sharpen, 0.0f, 0.0f, 1.0f),
                             bounded(contrast, 1.0f, 0.0f, 2.0f),
                             bounded(saturation, 1.0f, 0.0f, 2.0f),
                             bypass ? 1.0f : 0.0f};
        list->SetGraphicsRoot32BitConstants(1, 4, values, 0);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3, 1, 0, 0);
        auto present = transition(targets[index].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                                  D3D12_RESOURCE_STATE_PRESENT);
        list->ResourceBarrier(1, &present);
        if (queries) {
            list->EndQuery(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
            list->ResolveQueryData(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, 2,
                                   query_result.Get(), 0);
        }
        if (!checked(list->Close(), "Close draw command list", e)) return false;
        ID3D12CommandList* commands[]{list.Get()};
        queue->ExecuteCommandLists(1, commands);
        source_ready = true;
        const HRESULT presented = swap->Present(1, 0);
        if (!wait_gpu(e)) { initialized = false; return false; }
        if (!checked(presented, "Present", e)) return false;
        if (queries) {
            void* raw{};
            const D3D12_RANGE read{0, 2 * sizeof(UINT64)};
            if (SUCCEEDED(query_result->Map(0, &read, &raw))) {
                const auto* stamps = static_cast<const UINT64*>(raw);
                gpu_time = stamps[1] >= stamps[0] ? 1000.0 * (stamps[1] - stamps[0]) /
                    static_cast<double>(timestamp_frequency) : 0.0;
                query_result->Unmap(0, &no_read);
            }
        }
        return true;
    }

    bool change_size(UINT w, UINT h, std::string& e) {
        if (!initialized || !w || !h || (w == target_width && h == target_height)) return true;
        if (!wait_gpu(e)) { initialized = false; return false; }
        DXGI_SWAP_CHAIN_DESC1 desc{};
        if (!checked(swap->GetDesc1(&desc), "Get swap chain description", e)) return false;
        for (auto& t : targets) t.Reset();
        if (!checked(swap->ResizeBuffers(kBuffers, w, h, kTargetFormat, desc.Flags),
                     "ResizeBuffers", e)) {
            // The original buffers may still be valid after a failed resize.
            std::string ignored;
            if (!create_targets(ignored)) initialized = false;
            return false;
        }
        target_width = w;
        target_height = h;
        if (!create_targets(e)) {
            initialized = false;
            return false;
        }
        return true;
    }
};

Dx12Renderer::Dx12Renderer() = default;
Dx12Renderer::~Dx12Renderer() = default;

bool Dx12Renderer::initialize(HWND window, std::string& error) {
    error.clear();
    impl_.reset();
    auto instance = std::make_unique<Impl>();
    if (!instance->init(window, error)) return false;
    impl_ = std::move(instance);
    return true;
}
bool Dx12Renderer::render(const Frame& frame, float sharpen, float contrast,
                          float saturation, bool bypass, std::string& error) {
    error.clear();
    if (!impl_) { error = "DX12 renderer not initialized"; return false; }
    return impl_->draw(frame, sharpen, contrast, saturation, bypass, error);
}
bool Dx12Renderer::resize(std::uint32_t width, std::uint32_t height, std::string& error) {
    error.clear();
    if (!impl_) { error = "DX12 renderer not initialized"; return false; }
    return impl_->change_size(width, height, error);
}
double Dx12Renderer::gpu_ms() const { return impl_ ? impl_->gpu_time : 0.0; }
std::wstring Dx12Renderer::adapter_name() const {
    return impl_ ? impl_->adapter_description : std::wstring{};
}

} // namespace whiskey

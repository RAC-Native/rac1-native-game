// The Direct3D 12 renderer's core (docs/d3d12-plan.md; the layer's design: runtime/d3d12/d3d12_internal.h): the device, the
// swapchain, the frames, the fence and the deferred destroys, the resources and their states, the descriptor heaps, the rings,
// and the rac1::vk API (in rac1::vk::d3d12). The Vulkan commands the modules record are in d3d12_commands.cpp.
#include <runtime/d3d12/d3d12_internal.h>
#include <d3d12_shaders.h>
#include <profiler/host_profiler.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <imgui.h>
#include <backends/imgui_impl_dx12.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <set>
#include <tuple>

namespace rac1::d3d12 {

namespace {

constexpr uint32_t kSrvHeapSize = 1u << 19;   // (the shader-visible CBV/SRV/UAV heap: a ring of the draws' tables)
constexpr uint32_t kSrvReserved = 16;         // (its first ones: ImGui's font)
constexpr uint32_t kSamplerHeapSize = 2048;   // (the shader-visible sampler heap: cached tables)
constexpr uint32_t kRtvHeapSize = 4096;
constexpr uint32_t kDsvHeapSize = 1024;
constexpr uint32_t kScratchViews = 64;        // (render target / depth views used once, at record time)
constexpr uint64_t kUploadRingSize = 96ull << 20;  // (the per-frame data: vertices, uniforms, uploads)
constexpr uint64_t kBatchChunk = 8ull << 20;
constexpr uint64_t kBatchMaxBytes = 128ull << 20;
constexpr uint32_t kSwapBuffers = 3;

int env_int(const char* name, int def) {
    const char* e = std::getenv(name);
    return e != nullptr ? std::atoi(e) : def;
}

// A ring whose parts are freed when the GPU is past the submits that used them (the fence values marked at each submit)
struct FencedRing {
    uint64_t size = 0, head = 0, tail = 0;  // (head, tail: positions that only grow; the ring's offset is pos % size)
    std::deque<std::pair<uint64_t, uint64_t>> marks;  // (fence value, head when it was submitted)
    // `n` in a row; ~0 when there is no room until the GPU frees some
    uint64_t alloc(uint64_t n, uint64_t align) {
        uint64_t pos = (head + align - 1) / align * align;
        if (pos % size + n > size) pos = (pos / size + 1) * size;  // (not across the end: from the start)
        if (pos + n - tail > size) return ~0ull;
        head = pos + n;
        return pos % size;
    }
    void mark(uint64_t value) { marks.emplace_back(value, head); }
    void release(uint64_t completed) {
        while (!marks.empty() && marks.front().first <= completed) {
            tail = marks.front().second;
            marks.pop_front();
        }
    }
};

struct CpuHeap {
    ID3D12DescriptorHeap* heap = nullptr;
    uint32_t inc = 0;
    std::vector<uint32_t> free_list;
    uint32_t next = 0, cap = 0;
    void init(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t n) {
        D3D12_DESCRIPTOR_HEAP_DESC d{};
        d.Type = type;
        d.NumDescriptors = n;
        device()->CreateDescriptorHeap(&d, IID_PPV_ARGS(&heap));
        inc = device()->GetDescriptorHandleIncrementSize(type);
        cap = n;
    }
    int alloc() {
        if (!free_list.empty()) {
            const uint32_t i = free_list.back();
            free_list.pop_back();
            return static_cast<int>(i);
        }
        if (next >= cap) return -1;
        return static_cast<int>(next++);
    }
    void free(int i) {
        if (i >= 0) free_list.push_back(static_cast<uint32_t>(i));
    }
    D3D12_CPU_DESCRIPTOR_HANDLE at(uint32_t i) const {
        D3D12_CPU_DESCRIPTOR_HANDLE h = heap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(i) * inc;
        return h;
    }
};

struct SamplerKey {
    VkFilter min_f, mag_f;
    VkSamplerAddressMode ws, wt;
    bool compare;
    VkCompareOp op;
    int aniso_x10;
    VkSamplerMipmapMode mm;
    int max_lod_x100;
    auto tie() const { return std::tie(min_f, mag_f, ws, wt, compare, op, aniso_x10, mm, max_lod_x100); }
    bool operator==(const SamplerKey& o) const { return tie() == o.tie(); }
};

struct Fixup {  // (a copy into a buffer the CPU reads, by rows of another pitch: made when the GPU is past it)
    uint64_t value;
    Res* stage;
    uint64_t stage_off;
    uint32_t pitch, row_bytes, rows;
    Res* dst;
    uint64_t dst_off;
};

}  // namespace

struct Ctx {
    bool active = false, headless = false, vsync = true, tearing = false, force_fifo = false;
    GLFWwindow* window = nullptr;
    HWND hwnd = nullptr;
    IDXGIFactory6* factory = nullptr;
    IDXGIAdapter1* adapter = nullptr;
    ID3D12Device5* dev = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fence_event = nullptr;
    uint64_t fence_next = 1;
    bool lost = false;
    std::string adapter_name;

    IDXGISwapChain3* swap = nullptr;
    HANDLE swap_wait = nullptr;
    uint32_t swap_w = 0, swap_h = 0;
    ID3D12Resource* backbuf[kSwapBuffers] = {};
    int bb_rtv[kSwapBuffers] = {-1, -1, -1};
    bool swap_dirty = false;
    DXGI_FORMAT swap_fmt = DXGI_FORMAT_B8G8R8A8_UNORM;

    struct Frame {
        ID3D12CommandAllocator* alloc = nullptr;
        uint64_t value = 0;
        std::vector<std::unique_ptr<DescSet>> sets;  // (alloc_descriptor_set's: freed when the slot comes round again)
    } frames[kFramesInFlight];
    ID3D12GraphicsCommandList4* flist = nullptr;
    uint32_t frame_idx = 0;
    uint64_t frame_num = 0;
    bool in_frame = false;
    double last_fence_ms = 0.0;

    struct BatchAlloc {
        ID3D12CommandAllocator* alloc = nullptr;
        uint64_t value = 0;
    };
    std::vector<BatchAlloc> batch_allocs;
    ID3D12GraphicsCommandList4* blist = nullptr;
    bool batch_open = false;
    size_t batch_cur = 0;
    std::vector<Res*> batch_stage;
    uint64_t batch_stage_off = 0, batch_bytes = 0;

    ID3D12DescriptorHeap* srv_heap = nullptr;
    uint32_t srv_inc = 0;
    FencedRing srv_ring;
    ID3D12DescriptorHeap* samp_heap = nullptr;
    uint32_t samp_inc = 0;
    uint32_t samp_tables = 0;  // (the next free one)
    std::vector<std::pair<std::vector<uint32_t>, uint32_t>> samp_cache;
    CpuHeap samp_cpu, rtv, dsv, scratch_rtv, scratch_dsv;
    uint32_t scratch_rtv_next = 0, scratch_dsv_next = 0;

    Res* ring = nullptr;
    FencedRing up_ring;
    std::deque<std::pair<uint64_t, std::function<void()>>> dead;
    std::vector<Fixup> fixups;
    std::vector<D3D12_RESOURCE_BARRIER> barriers;

    GpuImage main_color{}, main_depth{}, scaled_color{}, scaled_depth{};
    bool scaled_active = false;
    std::vector<RenderTarget> stack;
    bool rendering = false;
    int vp[4] = {0, 0, 1, 1};
    float vp_min = 0.0f, vp_max = 1.0f;
    bool sc_en = false;
    int sc[4] = {0, 0, 1, 1};

    std::vector<std::pair<SamplerKey, Sampler*>> samplers;
    Sampler* null_samp = nullptr;
    GpuImage white{}, white_array{}, black_uint{}, d2d{}, darray{}, dcube{};
    std::vector<void (*)()> shutdown_cbs;

    vk::InitFailure fail = vk::InitFailure::kNone;
    std::string fail_text;
    void (*lost_hook)(const char*) = nullptr;

    bool imgui = false;
    ImDrawData* imgui_data = nullptr;
    uint64_t ts_freq = 1;
    // the frame extrapolation's GPU time per frame (two timestamps per frame slot)
    bool frame_timing = false;
    ID3D12QueryHeap* frame_qh = nullptr;
    Res* frame_qrb = nullptr;
    bool frame_ts[kFramesInFlight] = {};
    uint64_t frame_ts_num[kFramesInFlight] = {};
    double last_gpu_ms = -1.0;
    bool present_feedback = false;
    std::vector<UINT> present_pending;
    std::vector<std::chrono::steady_clock::time_point> present_shown;
    uint64_t last_gpu_frame = 0;
    // what the device can do
    bool has_rt = false, has_vrs = false;
    D3D12_RESOURCE_BINDING_TIER binding_tier = D3D12_RESOURCE_BINDING_TIER_1;
    ID3D12InfoQueue* info = nullptr;
};

Ctx* g = nullptr;

namespace {

Ctx g_storage;

void report_info_queue() {
    if (g->info == nullptr) return;
    const UINT64 n = g->info->GetNumStoredMessages();
    for (UINT64 i = 0; i < n; ++i) {
        SIZE_T len = 0;
        g->info->GetMessage(i, nullptr, &len);
        std::vector<char> buf(len);
        auto* m = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
        if (g->info->GetMessage(i, m, &len) == S_OK)
            std::fprintf(stderr, "[d3d12 debug] %s: %s\n",
                         m->Severity <= D3D12_MESSAGE_SEVERITY_ERROR ? "error" : m->Severity == D3D12_MESSAGE_SEVERITY_WARNING ? "warning" : "info",
                         m->pDescription);
    }
    g->info->ClearStoredMessages();
}

// orig: (host) the device removed: said once, with its reason and DRED's last operations and page fault
void check_removed(HRESULT hr, const char* where) {
    if (SUCCEEDED(hr) && hr != DXGI_ERROR_DEVICE_REMOVED) return;
    if (hr != DXGI_ERROR_DEVICE_REMOVED && hr != DXGI_ERROR_DEVICE_RESET && hr != DXGI_ERROR_DEVICE_HUNG) return;
    if (g->lost) return;
    g->lost = true;
    const HRESULT why = g->dev != nullptr ? g->dev->GetDeviceRemovedReason() : hr;
    std::fprintf(stderr, "[d3d12] the GPU stopped (device removed, 0x%08lx; reason 0x%08lx) at %s\n", static_cast<unsigned long>(hr),
                 static_cast<unsigned long>(why), where);
    report_info_queue();
    ID3D12DeviceRemovedExtendedData* dred = nullptr;
    if (g->dev != nullptr && SUCCEEDED(g->dev->QueryInterface(IID_PPV_ARGS(&dred)))) {
        D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT bc{};
        if (SUCCEEDED(dred->GetAutoBreadcrumbsOutput(&bc))) {
            for (const D3D12_AUTO_BREADCRUMB_NODE* n = bc.pHeadAutoBreadcrumbNode; n != nullptr; n = n->pNext) {
                const UINT done = n->pLastBreadcrumbValue != nullptr ? *n->pLastBreadcrumbValue : 0;
                if (done >= n->BreadcrumbCount) continue;  // (a list that finished)
                std::fprintf(stderr, "[d3d12] DRED: a list stopped after %u of %u operations", done, n->BreadcrumbCount);
                if (done < n->BreadcrumbCount) std::fprintf(stderr, ", the next one op %d", static_cast<int>(n->pCommandHistory[done]));
                std::fprintf(stderr, "\n");
            }
        }
        D3D12_DRED_PAGE_FAULT_OUTPUT pf{};
        if (SUCCEEDED(dred->GetPageFaultAllocationOutput(&pf)) && pf.PageFaultVA != 0)
            std::fprintf(stderr, "[d3d12] DRED: page fault at GPU address 0x%llx\n", static_cast<unsigned long long>(pf.PageFaultVA));
        dred->Release();
    }
    if (g->lost_hook != nullptr) g->lost_hook(where);
}

uint64_t completed() { return g->fence != nullptr ? g->fence->GetCompletedValue() : ~0ull; }

void run_completed() {
    const uint64_t c = completed();
    g->srv_ring.release(c);
    g->up_ring.release(c);
    for (size_t i = 0; i < g->fixups.size();) {
        Fixup& f = g->fixups[i];
        if (f.value > c) {
            ++i;
            continue;
        }
        const auto* src = static_cast<const uint8_t*>(f.stage->mapped) + f.stage_off;
        auto* dst = static_cast<uint8_t*>(f.dst->mapped) + f.dst_off;
        for (uint32_t r = 0; r < f.rows; ++r) std::memcpy(dst + static_cast<size_t>(r) * f.row_bytes, src + static_cast<size_t>(r) * f.pitch, f.row_bytes);
        g->fixups.erase(g->fixups.begin() + static_cast<std::ptrdiff_t>(i));
    }
    // (after the fixups: their staging buffers are among the dead)
    while (!g->dead.empty() && g->dead.front().first <= c) {
        auto fn = std::move(g->dead.front().second);
        g->dead.pop_front();
        fn();
    }
}

// orig: (host) the queue's work so far signalled: its value (the rings' parts and the deferred destroys wait for it)
uint64_t signal() {
    const uint64_t v = g->fence_next++;
    check_removed(g->queue->Signal(g->fence, v), "Signal");
    g->srv_ring.mark(v);
    g->up_ring.mark(v);
    return v;
}

void wait_value(uint64_t v) {
    if (g->fence == nullptr || g->lost) return;
    if (g->fence->GetCompletedValue() < v) {
        g->fence->SetEventOnCompletion(v, g->fence_event);
        if (WaitForSingleObject(g->fence_event, 10000) == WAIT_TIMEOUT) {
            check_removed(g->dev->GetDeviceRemovedReason(), "a fence wait of 10 s");
            if (!g->lost) WaitForSingleObject(g->fence_event, INFINITE);
        }
    }
    run_completed();
}

void execute(ID3D12GraphicsCommandList4* l) {
    check_removed(l->Close(), "Close");
    ID3D12CommandList* lists[] = {l};
    g->queue->ExecuteCommandLists(1, lists);
}

void set_heaps(ID3D12GraphicsCommandList4* l) {
    ID3D12DescriptorHeap* heaps[] = {g->srv_heap, g->samp_heap};
    l->SetDescriptorHeaps(2, heaps);
}

// ---- the upload batch: the copies asked for between frames, run at the next frame's start (vk_context.cpp's) ----
ID3D12GraphicsCommandList4* batch_list() {
    if (!g->batch_open) {
        size_t k = 0;
        for (; k < g->batch_allocs.size(); ++k)
            if (g->batch_allocs[k].value <= completed()) break;
        if (k == g->batch_allocs.size()) {
            Ctx::BatchAlloc a;
            g->dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a.alloc));
            g->batch_allocs.push_back(a);
        }
        g->batch_allocs[k].alloc->Reset();
        g->blist->Reset(g->batch_allocs[k].alloc, nullptr);
        set_heaps(g->blist);
        reset_draw_state();
        g->batch_cur = k;
        g->batch_open = true;
        g->batch_bytes = 0;
    }
    return g->blist;
}

void batch_submit(bool wait) {
    if (!g->batch_open) return;
    g->batch_open = false;
    flush_barriers(g->blist);
    execute(g->blist);
    const uint64_t v = signal();
    g->batch_allocs[g->batch_cur].value = v;
    std::vector<Res*> stage = std::move(g->batch_stage);
    g->batch_stage.clear();
    g->batch_stage_off = 0;
    g->batch_bytes = 0;
    for (Res* r : stage) retire_res(r);
    if (wait) wait_value(v);
}

vk::RingAlloc batch_stage(uint64_t bytes, uint64_t align) {
    if (g->batch_open && g->batch_bytes + bytes > kBatchMaxBytes && g->batch_bytes > 0) batch_submit(true);
    batch_list();
    const uint64_t off = (g->batch_stage_off + align - 1) / align * align;
    if (g->batch_stage.empty() || off + bytes > g->batch_stage.back()->size) {
        Res* r = create_buffer_res(std::max(bytes, kBatchChunk), true, false, "staging");
        if (r == nullptr) return vk::RingAlloc{};
        g->batch_stage.push_back(r);
        g->batch_stage_off = bytes;
        g->batch_bytes += bytes;
        return vk::RingAlloc{reinterpret_cast<VkBuffer>(r), 0, r->mapped};
    }
    g->batch_stage_off = off + bytes;
    g->batch_bytes += bytes;
    Res* r = g->batch_stage.back();
    return vk::RingAlloc{reinterpret_cast<VkBuffer>(r), off, static_cast<uint8_t*>(r->mapped) + off};
}

// the list that records now: the frame's inside a frame, the upload batch's between frames
ID3D12GraphicsCommandList4* current_list() { return g->in_frame ? g->flist : batch_list(); }

// staging for a copy: the frame's ring inside a frame (with D3D12's 512-byte placement alignment), the batch's chunks between frames
vk::RingAlloc stage_alloc(uint64_t bytes) {
    if (!g->in_frame) return batch_stage(bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
    return vk::d3d12::alloc_ring(bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
}

}  // namespace

// ==== shared with the other files ====
ID3D12Device5* device() { return g->dev; }
bool in_frame() { return g->in_frame; }
VkCommandBuffer frame_token() { return reinterpret_cast<VkCommandBuffer>(uintptr_t{0x1001}); }
VkCommandBuffer batch_token() { return reinterpret_cast<VkCommandBuffer>(uintptr_t{0x1002}); }
ID3D12GraphicsCommandList4* list_of(VkCommandBuffer cb) {
    if (cb == batch_token()) return batch_list();
    if (cb == frame_token() && g->in_frame) return g->flist;
    return current_list();
}

void log_once(const char* key, const char* fmt, ...) {
    static std::set<std::string> said;
    if (!said.insert(key).second) return;
    va_list ap;
    va_start(ap, fmt);
    std::fprintf(stderr, "[d3d12] ");
    std::vfprintf(stderr, fmt, ap);
    std::fprintf(stderr, "\n");
    va_end(ap);
}

DXGI_FORMAT dxgi_format(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_R8G8B8A8_UINT: return DXGI_FORMAT_R8G8B8A8_UINT;
    case VK_FORMAT_B8G8R8A8_UNORM: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_R8_UNORM: return DXGI_FORMAT_R8_UNORM;
    case VK_FORMAT_R8G8_UNORM: return DXGI_FORMAT_R8G8_UNORM;
    case VK_FORMAT_R16G16B16A16_SFLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case VK_FORMAT_R16G16B16A16_SINT: return DXGI_FORMAT_R16G16B16A16_SINT;
    case VK_FORMAT_R16G16_SINT: return DXGI_FORMAT_R16G16_SINT;
    case VK_FORMAT_R16G16_SFLOAT: return DXGI_FORMAT_R16G16_FLOAT;
    case VK_FORMAT_R16_SFLOAT: return DXGI_FORMAT_R16_FLOAT;
    case VK_FORMAT_R32_SFLOAT: return DXGI_FORMAT_R32_FLOAT;
    case VK_FORMAT_R32_UINT: return DXGI_FORMAT_R32_UINT;
    case VK_FORMAT_R32G32_SFLOAT: return DXGI_FORMAT_R32G32_FLOAT;
    case VK_FORMAT_R32G32_UINT: return DXGI_FORMAT_R32G32_UINT;
    case VK_FORMAT_R32G32B32_SFLOAT: return DXGI_FORMAT_R32G32B32_FLOAT;
    case VK_FORMAT_R32G32B32A32_SFLOAT: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case VK_FORMAT_R32G32B32A32_UINT: return DXGI_FORMAT_R32G32B32A32_UINT;
    case VK_FORMAT_D32_SFLOAT: return DXGI_FORMAT_D32_FLOAT;
    case VK_FORMAT_D16_UNORM: return DXGI_FORMAT_D16_UNORM;
    case VK_FORMAT_D32_SFLOAT_S8_UINT: return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    case VK_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_D24_UNORM_S8_UINT;
    case VK_FORMAT_R8G8B8A8_SNORM: return DXGI_FORMAT_R8G8B8A8_SNORM;
    case VK_FORMAT_R16G16_UNORM: return DXGI_FORMAT_R16G16_UNORM;
    case VK_FORMAT_R16G16B16A16_UNORM: return DXGI_FORMAT_R16G16B16A16_UNORM;
    case VK_FORMAT_R16_UINT: return DXGI_FORMAT_R16_UINT;
    case VK_FORMAT_R8_UINT: return DXGI_FORMAT_R8_UINT;
    case VK_FORMAT_R32G32B32_UINT: return DXGI_FORMAT_R32G32B32_UINT;
    case VK_FORMAT_R32_SINT: return DXGI_FORMAT_R32_SINT;
    case VK_FORMAT_R16G16B16A16_UINT: return DXGI_FORMAT_R16G16B16A16_UINT;
    case VK_FORMAT_R8G8_UINT: return DXGI_FORMAT_R8G8_UINT;
    case VK_FORMAT_R16G16_UINT: return DXGI_FORMAT_R16G16_UINT;
    case VK_FORMAT_R8G8B8A8_SINT: return DXGI_FORMAT_R8G8B8A8_SINT;
    case VK_FORMAT_R16G16B16A16_SNORM: return DXGI_FORMAT_R16G16B16A16_SNORM;
    case VK_FORMAT_R16G16_SNORM: return DXGI_FORMAT_R16G16_SNORM;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32: return DXGI_FORMAT_R11G11B10_FLOAT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

DXGI_FORMAT dxgi_resource_format(VkFormat f) {
    switch (f) {
    case VK_FORMAT_D32_SFLOAT: return DXGI_FORMAT_R32_TYPELESS;
    case VK_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_TYPELESS;
    case VK_FORMAT_D32_SFLOAT_S8_UINT: return DXGI_FORMAT_R32G8X24_TYPELESS;
    case VK_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24G8_TYPELESS;
    default: return dxgi_format(f);
    }
}

uint32_t format_bytes(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8_UNORM:
    case VK_FORMAT_R8_UINT: return 1;
    case VK_FORMAT_R8G8_UNORM:
    case VK_FORMAT_R8G8_UINT:
    case VK_FORMAT_R16_SFLOAT:
    case VK_FORMAT_R16_UINT:
    case VK_FORMAT_D16_UNORM: return 2;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
    case VK_FORMAT_R16G16B16A16_SINT:
    case VK_FORMAT_R16G16B16A16_UINT:
    case VK_FORMAT_R16G16B16A16_UNORM:
    case VK_FORMAT_R16G16B16A16_SNORM:
    case VK_FORMAT_R32G32_SFLOAT:
    case VK_FORMAT_R32G32_UINT: return 8;
    case VK_FORMAT_R32G32B32_SFLOAT:
    case VK_FORMAT_R32G32B32_UINT: return 12;
    case VK_FORMAT_R32G32B32A32_SFLOAT:
    case VK_FORMAT_R32G32B32A32_UINT: return 16;
    default: return 4;
    }
}

namespace {
bool is_depth(VkFormat f) {
    return f == VK_FORMAT_D32_SFLOAT || f == VK_FORMAT_D16_UNORM || f == VK_FORMAT_D32_SFLOAT_S8_UINT || f == VK_FORMAT_D24_UNORM_S8_UINT;
}
bool has_stencil(VkFormat f) { return f == VK_FORMAT_D32_SFLOAT_S8_UINT || f == VK_FORMAT_D24_UNORM_S8_UINT; }
}  // namespace

namespace {
extern std::map<uint64_t, Res*> g_by_va;
std::set<Res*> g_live;  // (the profiler's memory view: every resource made and not yet freed)
// (PIX, the debug layer: a resource named by its use)
void name_res(Res* r) {
    wchar_t w[96] = {};
    for (size_t i = 0; i + 1 < std::size(w) && r->use[i] != 0; ++i) w[i] = static_cast<wchar_t>(static_cast<unsigned char>(r->use[i]));
    r->r->SetName(w);
}
}  // namespace
Res* create_buffer_res(uint64_t size, bool cpu, bool readback, const char* use, bool accel) {
    if (size == 0) return nullptr;
    size = (size + 255) & ~uint64_t{255};  // (a uniform buffer view's size: a multiple of 256)
    D3D12_HEAP_PROPERTIES hp{};
    if (cpu) {
        // (system memory the GPU reads and writes too: a custom heap, so it can be a copy's destination and a UAV)
        hp = g->dev->GetCustomHeapProperties(0, readback ? D3D12_HEAP_TYPE_READBACK : D3D12_HEAP_TYPE_UPLOAD);
    } else {
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    }
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = size;
    d.Height = 1;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto* r = new Res{};
    const D3D12_RESOURCE_STATES initial = accel ? D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE : D3D12_RESOURCE_STATE_COMMON;
    if (FAILED(g->dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, initial, nullptr, IID_PPV_ARGS(&r->r)))) {
        delete r;
        log_once("buffer-fail", "a buffer of %llu bytes could not be made", static_cast<unsigned long long>(size));
        return nullptr;
    }
    r->buffer = true;
    r->cpu = cpu;
    r->size = size;
    r->va = r->r->GetGPUVirtualAddress();
    r->st.assign(1, initial);
    r->fixed = accel;
    g_by_va[r->va] = r;
    g_live.insert(r);
    r->use = use;
    name_res(r);
    if (cpu) {
        D3D12_RANGE none{0, 0};
        r->r->Map(0, readback ? nullptr : &none, &r->mapped);
    }
    return r;
}

Res* create_image_res(uint32_t w, uint32_t h, VkFormat fmt, uint32_t layers, uint32_t mips, bool cube, VkImageUsageFlags usage, const char* use) {
    (void)cube;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w;
    d.Height = h;
    d.DepthOrArraySize = static_cast<UINT16>(layers);
    d.MipLevels = static_cast<UINT16>(mips);
    d.Format = dxgi_resource_format(fmt);
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    const bool depth = is_depth(fmt);
    if (depth) {
        d.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    } else {
        // (every colour image can be drawn into: the blits and the clears draw / clear through a render target view)
        D3D12_FEATURE_DATA_FORMAT_SUPPORT fs{d.Format, {}, {}};
        if (SUCCEEDED(g->dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof fs)) &&
            (fs.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) != 0)
            d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        (void)usage;
    }
    if (d.Format == DXGI_FORMAT_UNKNOWN) {
        log_once(("fmt" + std::to_string(fmt)).c_str(), "an image of Vulkan format %d, which the layer does not map", static_cast<int>(fmt));
        return nullptr;
    }
    auto* r = new Res{};
    if (FAILED(g->dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&r->r)))) {
        delete r;
        log_once("image-fail", "an image of %ux%u (format %d) could not be made", w, h, static_cast<int>(fmt));
        return nullptr;
    }
    r->buffer = false;
    r->vkfmt = fmt;
    r->fmt = d.Format;
    r->w = w;
    r->h = h;
    r->layers = layers;
    r->mips = mips;
    r->depth = depth;
    r->stencil = has_stencil(fmt);
    r->planes = r->stencil ? 2 : 1;
    r->st.assign(r->sub_count(), D3D12_RESOURCE_STATE_COMMON);
    r->use = use;
    name_res(r);
    g_live.insert(r);
    return r;
}

void retire(std::function<void()> fn) {
    if (g == nullptr || !g->active || g->fence == nullptr) {
        fn();
        return;
    }
    g->dead.emplace_back(g->fence_next, std::move(fn));
}

namespace {
std::map<uint64_t, Res*> g_by_va;  // (the buffers by their GPU address)
}  // namespace

Res* buffer_at(uint64_t va) {
    auto it = g_by_va.upper_bound(va);
    if (it == g_by_va.begin()) return nullptr;
    --it;
    return va < it->first + it->second->size ? it->second : nullptr;
}

void retire_res(Res* r) {
    if (r == nullptr) return;
    if (r->buffer) g_by_va.erase(r->va);
    g_live.erase(r);
    retire([r] {
        if (r->r != nullptr) r->r->Release();
        delete r;
    });
}

void retire_view(View* v) {
    if (v == nullptr) return;
    retire([v] {
        if (v->rtv >= 0) g->rtv.free(v->rtv);
        if (v->dsv >= 0) g->dsv.free(v->dsv);
        delete v;
    });
}

// ---- states ----
namespace {
constexpr D3D12_RESOURCE_STATES kReadStates =
    D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT | D3D12_RESOURCE_STATE_COPY_SOURCE |
    D3D12_RESOURCE_STATE_DEPTH_READ;
bool read_only(D3D12_RESOURCE_STATES s) { return s != D3D12_RESOURCE_STATE_COMMON && (s & ~kReadStates) == 0; }

// the state a subresource in `cur` goes to for `s` (two reads: both kept, no barrier back later); `cur` itself when no barrier is needed
D3D12_RESOURCE_STATES target_state(D3D12_RESOURCE_STATES cur, D3D12_RESOURCE_STATES s) {
    if (cur == s) return cur;
    if (read_only(cur) && read_only(s)) return (cur & s) == s ? cur : (cur | s);
    return s;
}

void barrier(Res* r, UINT sub, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r->r;
    b.Transition.Subresource = sub;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    g->barriers.push_back(b);
}
}  // namespace

// The states: a resource whose subresources are all in one state (`uniform`, the state in st[0]) is checked and moved whole, in
// one barrier; the first use of one of its subresources alone gives each its own entry, until a whole use brings them together
void use(ID3D12GraphicsCommandList4* l, Res* r, D3D12_RESOURCE_STATES s, int sub) {
    (void)l;
    if (r == nullptr || r->r == nullptr || r->fixed) return;
    if (r->buffer || r->uniform) {
        const D3D12_RESOURCE_STATES want = target_state(r->st[0], s);
        if (want == r->st[0]) return;
        if (r->buffer || sub < 0 || r->sub_count() == 1) {
            barrier(r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, r->st[0], want);
            r->st[0] = want;
            return;
        }
        std::fill(r->st.begin() + 1, r->st.end(), r->st[0]);  // (one subresource alone: each its own state from now)
        r->uniform = false;
    }
    if (sub >= 0) {
        D3D12_RESOURCE_STATES& cur = r->st[static_cast<uint32_t>(sub)];
        const D3D12_RESOURCE_STATES want = target_state(cur, s);
        if (want != cur) {
            barrier(r, static_cast<UINT>(sub), cur, want);
            cur = want;
        }
        return;
    }
    bool same = true;
    for (uint32_t i = 0; i < r->sub_count(); ++i) {
        D3D12_RESOURCE_STATES& cur = r->st[i];
        const D3D12_RESOURCE_STATES want = target_state(cur, s);
        if (want != cur) {
            barrier(r, i, cur, want);
            cur = want;
        }
        if (r->st[i] != r->st[0]) same = false;
    }
    r->uniform = same;
}

void flush_barriers(ID3D12GraphicsCommandList4* l) {
    if (g->barriers.empty()) return;
    l->ResourceBarrier(static_cast<UINT>(g->barriers.size()), g->barriers.data());
    g->barriers.clear();
}

void uav_barrier(ID3D12GraphicsCommandList4* l) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    b.UAV.pResource = nullptr;
    g->barriers.push_back(b);
    flush_barriers(l);
}

// ---- descriptors ----
uint32_t descriptor_size() { return g->srv_inc; }

void alloc_descriptors(uint32_t n, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
    uint64_t at = g->srv_ring.alloc(n, 1);
    if (at == ~0ull) {  // (the ring full: the work so far submitted and waited for)
        log_once("srv-ring-full", "the descriptor ring was full: the frame's work so far waited for");
        vk::d3d12::flush_cmd();
        if (!g->in_frame) batch_submit(true);
        wait_value(g->fence_next - 1);
        at = g->srv_ring.alloc(n, 1);
    }
    const uint64_t idx = kSrvReserved + at;
    D3D12_CPU_DESCRIPTOR_HANDLE c = g->srv_heap->GetCPUDescriptorHandleForHeapStart();
    D3D12_GPU_DESCRIPTOR_HANDLE gg = g->srv_heap->GetGPUDescriptorHandleForHeapStart();
    c.ptr += static_cast<SIZE_T>(idx) * g->srv_inc;
    gg.ptr += idx * g->srv_inc;
    *cpu = c;
    *gpu = gg;
}

D3D12_GPU_DESCRIPTOR_HANDLE sampler_table(const std::vector<Sampler*>& samps) {
    std::vector<uint32_t> key;
    key.reserve(samps.size());
    for (Sampler* s : samps) key.push_back(s != nullptr ? s->id : g->null_samp->id);
    uint32_t start = ~0u;
    for (const auto& [k, at] : g->samp_cache)
        if (k == key) {
            start = at;
            break;
        }
    if (start == ~0u) {
        if (g->samp_tables + key.size() > kSamplerHeapSize) {
            log_once("samp-heap-full", "the sampler heap is full: tables reused from its start");
            g->samp_tables = 0;
            g->samp_cache.clear();
        }
        start = g->samp_tables;
        g->samp_tables += static_cast<uint32_t>(key.size());
        for (size_t i = 0; i < key.size(); ++i) {
            D3D12_CPU_DESCRIPTOR_HANDLE dst = g->samp_heap->GetCPUDescriptorHandleForHeapStart();
            dst.ptr += static_cast<SIZE_T>(start + i) * g->samp_inc;
            g->dev->CopyDescriptorsSimple(1, dst, g->samp_cpu.at(key[i]), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        }
        g->samp_cache.emplace_back(key, start);
    }
    D3D12_GPU_DESCRIPTOR_HANDLE h = g->samp_heap->GetGPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<UINT64>(start) * g->samp_inc;
    return h;
}

Sampler* null_sampler() { return g->null_samp; }

namespace {
D3D12_RENDER_TARGET_VIEW_DESC rtv_desc(Res* r, uint32_t mip, uint32_t layer) {
    D3D12_RENDER_TARGET_VIEW_DESC d{};
    d.Format = dxgi_format(r->vkfmt);
    if (r->layers > 1) {
        d.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
        d.Texture2DArray.MipSlice = mip;
        d.Texture2DArray.FirstArraySlice = layer;
        d.Texture2DArray.ArraySize = 1;
    } else {
        d.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        d.Texture2D.MipSlice = mip;
    }
    return d;
}
D3D12_DEPTH_STENCIL_VIEW_DESC dsv_desc(Res* r, uint32_t mip, uint32_t layer, bool read_only_depth) {
    D3D12_DEPTH_STENCIL_VIEW_DESC d{};
    d.Format = dxgi_format(r->vkfmt);
    if (read_only_depth) d.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH | (r->stencil ? D3D12_DSV_FLAG_READ_ONLY_STENCIL : D3D12_DSV_FLAG_NONE);
    if (r->layers > 1) {
        d.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        d.Texture2DArray.MipSlice = mip;
        d.Texture2DArray.FirstArraySlice = layer;
        d.Texture2DArray.ArraySize = 1;
    } else {
        d.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        d.Texture2D.MipSlice = mip;
    }
    return d;
}
}  // namespace

D3D12_CPU_DESCRIPTOR_HANDLE rtv_of(View* v) {
    if (v->rtv < 0) {
        v->rtv = g->rtv.alloc();
        const D3D12_RENDER_TARGET_VIEW_DESC d = rtv_desc(v->res, v->base_mip, v->base_layer);
        g->dev->CreateRenderTargetView(v->res->r, &d, g->rtv.at(static_cast<uint32_t>(v->rtv)));
    }
    return g->rtv.at(static_cast<uint32_t>(v->rtv));
}

D3D12_CPU_DESCRIPTOR_HANDLE dsv_of(View* v, bool read_only_depth) {
    if (read_only_depth) {
        const D3D12_DEPTH_STENCIL_VIEW_DESC d = dsv_desc(v->res, v->base_mip, v->base_layer, true);
        const D3D12_CPU_DESCRIPTOR_HANDLE h = g->scratch_dsv.at(g->scratch_dsv_next++ % kScratchViews);
        g->dev->CreateDepthStencilView(v->res->r, &d, h);
        return h;
    }
    if (v->dsv < 0) {
        v->dsv = g->dsv.alloc();
        const D3D12_DEPTH_STENCIL_VIEW_DESC d = dsv_desc(v->res, v->base_mip, v->base_layer, false);
        g->dev->CreateDepthStencilView(v->res->r, &d, g->dsv.at(static_cast<uint32_t>(v->dsv)));
    }
    return g->dsv.at(static_cast<uint32_t>(v->dsv));
}

D3D12_CPU_DESCRIPTOR_HANDLE scratch_rtv(Res* r, uint32_t mip, uint32_t layer) {
    const D3D12_RENDER_TARGET_VIEW_DESC d = rtv_desc(r, mip, layer);
    const D3D12_CPU_DESCRIPTOR_HANDLE h = g->scratch_rtv.at(g->scratch_rtv_next++ % kScratchViews);
    g->dev->CreateRenderTargetView(r->r, &d, h);
    return h;
}

D3D12_CPU_DESCRIPTOR_HANDLE scratch_dsv(Res* r, uint32_t mip, uint32_t layer) {
    const D3D12_DEPTH_STENCIL_VIEW_DESC d = dsv_desc(r, mip, layer, false);
    const D3D12_CPU_DESCRIPTOR_HANDLE h = g->scratch_dsv.at(g->scratch_dsv_next++ % kScratchViews);
    g->dev->CreateDepthStencilView(r->r, &d, h);
    return h;
}

// ==== the current target (vk_context.cpp's begin_rendering_internal, on Direct3D 12) ====
namespace {

View* view_of(VkImageView v) { return reinterpret_cast<View*>(v); }

void apply_viewport_and_scissor(ID3D12GraphicsCommandList4* l) {
    if (g->stack.empty()) return;
    const RenderTarget& rt = g->stack.back();
    D3D12_VIEWPORT vp{};
    vp.TopLeftX = static_cast<float>(g->vp[0]);
    vp.TopLeftY = static_cast<float>(g->vp[1]);
    vp.Width = static_cast<float>(std::max(1, g->vp[2]));
    vp.Height = static_cast<float>(std::max(1, g->vp[3]));
    vp.MinDepth = g->vp_min;
    vp.MaxDepth = g->vp_max;
    l->RSSetViewports(1, &vp);
    D3D12_RECT sc{};
    if (g->sc_en) {
        const int x0 = std::clamp(g->sc[0], 0, static_cast<int>(rt.width));
        const int y0 = std::clamp(g->sc[1], 0, static_cast<int>(rt.height));
        sc.left = x0;
        sc.top = y0;
        sc.right = std::clamp(g->sc[0] + std::max(0, g->sc[2]), x0, static_cast<int>(rt.width));
        sc.bottom = std::clamp(g->sc[1] + std::max(0, g->sc[3]), y0, static_cast<int>(rt.height));
    } else {
        sc.right = static_cast<LONG>(rt.width);
        sc.bottom = static_cast<LONG>(rt.height);
    }
    l->RSSetScissorRects(1, &sc);
}

// the target's views: its colour, and its depth-and-stencil (the stencil's image when it has no depth view)
View* target_depth(const RenderTarget& rt) {
    if (rt.depth_view != VK_NULL_HANDLE) return view_of(rt.depth_view);
    if (rt.stencil_view != VK_NULL_HANDLE) return view_of(rt.stencil_view);
    return nullptr;
}

void target_states(ID3D12GraphicsCommandList4* l, const RenderTarget& rt) {
    if (View* c = rt.color_view != VK_NULL_HANDLE ? view_of(rt.color_view) : nullptr)
        use(l, c->res, D3D12_RESOURCE_STATE_RENDER_TARGET, static_cast<int>(c->res->sub(c->base_mip, c->base_layer, 0)));
    if (View* d = target_depth(rt)) {
        for (uint32_t p = 0; p < d->res->planes; ++p)
            use(l, d->res, D3D12_RESOURCE_STATE_DEPTH_WRITE, static_cast<int>(d->res->sub(d->base_mip, d->base_layer, p)));
    }
}

void begin_rendering(const RenderTarget& rt, bool clear_color, const float rgba[4], bool clear_depth, float depth_val, bool clear_stencil,
                     uint32_t stencil_val) {
    ID3D12GraphicsCommandList4* l = g->flist;
    target_states(l, rt);
    flush_barriers(l);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{}, dsv{};
    View* c = rt.color_view != VK_NULL_HANDLE ? view_of(rt.color_view) : nullptr;
    View* d = target_depth(rt);
    if (c != nullptr) rtv = rtv_of(c);
    if (d != nullptr) dsv = dsv_of(d);
    l->OMSetRenderTargets(c != nullptr ? 1 : 0, c != nullptr ? &rtv : nullptr, FALSE, d != nullptr ? &dsv : nullptr);
    if (clear_color && c != nullptr) {
        const float zero[4] = {0, 0, 0, 0};
        l->ClearRenderTargetView(rtv, rgba != nullptr ? rgba : zero, 0, nullptr);
    }
    D3D12_CLEAR_FLAGS cf = static_cast<D3D12_CLEAR_FLAGS>(0);
    if (clear_depth && rt.depth_view != VK_NULL_HANDLE) cf |= D3D12_CLEAR_FLAG_DEPTH;
    if (clear_stencil && rt.stencil_view != VK_NULL_HANDLE && d != nullptr && d->res->stencil) cf |= D3D12_CLEAR_FLAG_STENCIL;
    if (cf != 0 && d != nullptr) l->ClearDepthStencilView(dsv, cf, depth_val, static_cast<UINT8>(stencil_val), 0, nullptr);
    g->rendering = true;
    apply_viewport_and_scissor(l);
    blend_constants_reset();
}

void ensure_main_targets(int w, int h) {
    w = std::max(1, w);
    h = std::max(1, h);
    if (g->main_color.image != VK_NULL_HANDLE && g->main_color.width == static_cast<uint32_t>(w) && g->main_color.height == static_cast<uint32_t>(h))
        return;
    vk::d3d12::destroy_image(g->main_color);
    vk::d3d12::destroy_image(g->main_depth);
    vk::d3d12::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_R8G8B8A8_UNORM,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, g->main_color);
    vk::d3d12::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_D32_SFLOAT_S8_UINT,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, g->main_depth);
}

// ---- the swapchain ----
void release_backbuffers() {
    for (uint32_t i = 0; i < kSwapBuffers; ++i) {
        if (g->backbuf[i] != nullptr) g->backbuf[i]->Release();
        g->backbuf[i] = nullptr;
        if (g->bb_rtv[i] >= 0) g->rtv.free(g->bb_rtv[i]);
        g->bb_rtv[i] = -1;
    }
}

void acquire_backbuffers() {
    for (uint32_t i = 0; i < kSwapBuffers; ++i) {
        g->swap->GetBuffer(i, IID_PPV_ARGS(&g->backbuf[i]));
        g->bb_rtv[i] = g->rtv.alloc();
        g->dev->CreateRenderTargetView(g->backbuf[i], nullptr, g->rtv.at(static_cast<uint32_t>(g->bb_rtv[i])));
    }
}

bool create_swapchain(int w, int h) {
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = static_cast<UINT>(w);
    sd.Height = static_cast<UINT>(h);
    sd.Format = g->swap_fmt;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = kSwapBuffers;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.Scaling = DXGI_SCALING_NONE;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (g->tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
    IDXGISwapChain1* sc1 = nullptr;
    if (FAILED(g->factory->CreateSwapChainForHwnd(g->queue, g->hwnd, &sd, nullptr, nullptr, &sc1))) {
        sd.Scaling = DXGI_SCALING_STRETCH;
        if (FAILED(g->factory->CreateSwapChainForHwnd(g->queue, g->hwnd, &sd, nullptr, nullptr, &sc1))) return false;
    }
    sc1->QueryInterface(IID_PPV_ARGS(&g->swap));
    sc1->Release();
    g->factory->MakeWindowAssociation(g->hwnd, DXGI_MWA_NO_ALT_ENTER);
    g->swap->SetMaximumFrameLatency(kFramesInFlight);
    g->swap_wait = g->swap->GetFrameLatencyWaitableObject();
    g->swap_w = static_cast<uint32_t>(w);
    g->swap_h = static_cast<uint32_t>(h);
    acquire_backbuffers();
    return true;
}

void resize_swapchain(int w, int h) {
    vk::d3d12::wait_idle();
    release_backbuffers();
    DXGI_SWAP_CHAIN_DESC1 sd{};
    g->swap->GetDesc1(&sd);
    check_removed(g->swap->ResizeBuffers(kSwapBuffers, static_cast<UINT>(w), static_cast<UINT>(h), g->swap_fmt, sd.Flags), "ResizeBuffers");
    g->swap_w = static_cast<uint32_t>(w);
    g->swap_h = static_cast<uint32_t>(h);
    acquire_backbuffers();
    g->swap_dirty = false;
}

void create_fallback_textures() {
    using namespace vk::d3d12;
    create_image(1, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, g->white);
    create_image(1, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, g->white_array, 1, 0,
                 VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    create_image(1, 1, VK_FORMAT_R32G32B32A32_UINT, VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, g->black_uint);
    create_image(4, 4, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, g->d2d);
    create_image(4, 4, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT,
                 g->darray, 3, 0, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    create_image(4, 4, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT,
                 g->dcube, 6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT, VK_IMAGE_VIEW_TYPE_CUBE_ARRAY);
    const uint32_t white = 0xFFFFFFFFu;
    const uint32_t zero[4] = {0, 0, 0, 0};
    upload_image_2d(g->white, &white, 4);
    upload_image_2d(g->white_array, &white, 4);
    upload_image_2d(g->black_uint, zero, 16);
    ID3D12GraphicsCommandList4* l = batch_list();
    for (GpuImage* d : {&g->d2d, &g->darray, &g->dcube}) {
        Res* r = reinterpret_cast<Res*>(d->image);
        use(l, r, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        flush_barriers(l);
        for (uint32_t layer = 0; layer < r->layers; ++layer)
            l->ClearDepthStencilView(scratch_dsv(r, 0, layer), D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    }
    batch_submit(true);
}

// orig: (host) testing: RAC1_D3D12_FAIL=<word>[,<word>...] (as RAC1_VK_FAIL): device (no device passes), lost (a removed device at the 120th frame)
bool fake_failure(const char* word) {
    const char* e = std::getenv("RAC1_D3D12_FAIL");
    if (e == nullptr) return false;
    const std::string s = std::string(",") + e + ",";
    return s.find(std::string(",") + word + ",") != std::string::npos;
}

bool fail(vk::InitFailure why, std::string text) {
    g->fail = why;
    g->fail_text = std::move(text);
    std::fprintf(stderr, "[d3d12] %s\n", g->fail_text.c_str());
    return false;
}

// orig: (host) can this device run the renderer: what is missing, empty when nothing
std::string check_device(ID3D12Device5* dev) {
    std::string miss;
    auto need = [&](bool ok, const char* what) {
        if (!ok) miss += (miss.empty() ? "" : ", ") + std::string(what);
    };
    D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_6};
    need(SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof sm)) && sm.HighestShaderModel >= D3D_SHADER_MODEL_6_6,
         "shader model 6.6");
    D3D12_FEATURE_DATA_D3D12_OPTIONS o{};
    dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &o, sizeof o);
    need(o.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_2, "resource binding tier 2");
    D3D12_FEATURE_DATA_D3D12_OPTIONS1 o1{};
    dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, &o1, sizeof o1);
    need(o1.WaveOps != FALSE, "wave operations");
    need(o1.Int64ShaderOps != FALSE, "64-bit integers in shaders");
    D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3{};
    dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS3, &o3, sizeof o3);
    need(o3.BarycentricsSupported != FALSE, "barycentrics (the flat inputs from the last vertex)");
    return miss;
}

}  // namespace

}  // namespace rac1::d3d12

// ==================== the rac1::vk API on Direct3D 12 ====================
namespace rac1::vk::d3d12 {

using namespace rac1::d3d12;

bool init(GLFWwindow* window, bool vsync, bool headless) {
    if (g != nullptr && g->active) return true;
    g = &g_storage;
    g->fail = InitFailure::kNone;
    g->fail_text.clear();
    if (!rac1::d3d12::shaders::kAvailable) return fail(InitFailure::kNoShaders, "the build has no Direct3D 12 shaders (no dxc when it was built)");
    g->window = window;
    g->headless = headless;
    g->vsync = vsync;
    if (!headless && window != nullptr) g->hwnd = glfwGetWin32Window(window);

    const int dbg = env_int("RAC1_D3D12_DEBUG", 0);
    UINT factory_flags = 0;
    if (dbg > 0) {
        ID3D12Debug* d = nullptr;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&d)))) {
            d->EnableDebugLayer();
            if (dbg >= 2) {
                ID3D12Debug1* d1 = nullptr;
                if (SUCCEEDED(d->QueryInterface(IID_PPV_ARGS(&d1)))) {
                    d1->SetEnableGPUBasedValidation(TRUE);
                    d1->Release();
                }
            }
            d->Release();
            factory_flags |= DXGI_CREATE_FACTORY_DEBUG;
            std::printf("[d3d12] the debug layer is on%s\n", dbg >= 2 ? ", with GPU-based validation" : "");
        } else {
            std::fprintf(stderr, "[d3d12] RAC1_D3D12_DEBUG: no debug layer (Windows' optional feature \"Graphics Tools\")\n");
        }
    }
    if (env_int("RAC1_PIX", 0) != 0) {  // (PIX's GPU captures: its capturer loaded before the device is made; the newest PIX installed)
        std::string found;
        if (const char* pf = std::getenv("ProgramFiles")) {
            WIN32_FIND_DATAA fd{};
            const std::string base = std::string(pf) + "\\Microsoft PIX\\";
            HANDLE h = FindFirstFileA((base + "*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    const std::string dir = fd.cFileName;
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && dir != "." && dir != ".." &&
                        GetFileAttributesA((base + dir + "\\WinPixGpuCapturer.dll").c_str()) != INVALID_FILE_ATTRIBUTES && dir > found)
                        found = dir;
                } while (FindNextFileA(h, &fd));
                FindClose(h);
            }
            if (!found.empty()) found = base + found + "\\WinPixGpuCapturer.dll";
        }
        if (!found.empty() && LoadLibraryA(found.c_str()) != nullptr) std::printf("[d3d12] RAC1_PIX: %s loaded\n", found.c_str());
        else std::fprintf(stderr, "[d3d12] RAC1_PIX: no PIX found (Program Files\\Microsoft PIX)\n");
    }
    if (env_int("RAC1_D3D12_DRED", 1) != 0) {  // (what the GPU did last when it stops: its operations and a page fault's address)
        ID3D12DeviceRemovedExtendedDataSettings* ds = nullptr;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&ds)))) {
            ds->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
            ds->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
            ds->Release();
        }
    }
    if (FAILED(CreateDXGIFactory2(factory_flags, IID_PPV_ARGS(&g->factory)))) return fail(InitFailure::kNoDriver, "no DXGI factory");
    BOOL tearing = FALSE;
    g->factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof tearing);
    g->tearing = tearing != FALSE;

    // the adapters, the high-performance one first (a laptop's discrete GPU); WARP only when asked (RAC1_D3D12_WARP=1, testing)
    const bool warp = env_int("RAC1_D3D12_WARP", 0) != 0;
    std::string why_not;
    for (UINT i = 0; g->dev == nullptr; ++i) {
        IDXGIAdapter1* a = nullptr;
        if (warp) {
            if (i > 0 || FAILED(g->factory->EnumWarpAdapter(IID_PPV_ARGS(&a)))) break;
        } else if (g->factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        DXGI_ADAPTER_DESC1 ad{};
        a->GetDesc1(&ad);
        char name[128] = {};
        WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, name, sizeof name - 1, nullptr, nullptr);
        if ((ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 && !warp) {
            a->Release();
            continue;
        }
        ID3D12Device5* dev = nullptr;
        if (FAILED(D3D12CreateDevice(a, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)))) {
            std::printf("[d3d12] %s: no Direct3D 12 at feature level 12_0\n", name);
            a->Release();
            continue;
        }
        std::string miss = check_device(dev);
        if (fake_failure("device")) miss = "RAC1_D3D12_FAIL=device, a test";
        if (!miss.empty()) {
            std::printf("[d3d12] %s cannot run the Direct3D 12 renderer: missing %s\n", name, miss.c_str());
            why_not = std::string(name) + " lacks " + miss;
            dev->Release();
            a->Release();
            continue;
        }
        g->dev = dev;
        g->adapter = a;
        g->adapter_name = name;
        LARGE_INTEGER umd{};
        a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd);
        std::printf("[d3d12] %s, driver %u.%u.%u.%u, %llu MB of video memory\n", name, HIWORD(umd.HighPart), LOWORD(umd.HighPart),
                    HIWORD(umd.LowPart), LOWORD(umd.LowPart), static_cast<unsigned long long>(ad.DedicatedVideoMemory >> 20));
    }
    if (g->dev == nullptr) {
        vk::d3d12::shutdown();
        return fail(why_not.empty() ? InitFailure::kNoDevice : InitFailure::kMissing,
                    why_not.empty() ? "no graphics device with Direct3D 12" : why_not);
    }
    if (dbg > 0 && SUCCEEDED(g->dev->QueryInterface(IID_PPV_ARGS(&g->info)))) {
        g->info->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
        D3D12_MESSAGE_ID deny[] = {D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE,
                                   D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE};
        D3D12_INFO_QUEUE_FILTER f{};
        f.DenyList.NumIDs = static_cast<UINT>(std::size(deny));
        f.DenyList.pIDList = deny;
        g->info->AddStorageFilterEntries(&f);
    }
    D3D12_FEATURE_DATA_D3D12_OPTIONS o{};
    g->dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &o, sizeof o);
    g->binding_tier = o.ResourceBindingTier;
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5{};
    g->dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof o5);
    D3D12_FEATURE_DATA_D3D12_OPTIONS6 o6{};
    g->dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &o6, sizeof o6);
    g->has_vrs = o6.VariableShadingRateTier >= D3D12_VARIABLE_SHADING_RATE_TIER_1;
    // (Water Reflections' RT values: DXR 1.1's inline ray queries, the texture array indexed non-uniformly; RAC1_RT=0: never)
    g->has_rt = env_int("RAC1_RT", 1) != 0 && rt_supported(g->dev);
    (void)o5;

    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    g->dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&g->queue));
    g->queue->GetTimestampFrequency(&g->ts_freq);
    g->dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g->fence));
    g->fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    for (auto& f : g->frames) g->dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.alloc));
    g->dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g->frames[0].alloc, nullptr, IID_PPV_ARGS(&g->flist));
    g->flist->Close();
    g->dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g->frames[0].alloc, nullptr, IID_PPV_ARGS(&g->blist));
    g->blist->Close();

    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = kSrvHeapSize;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(g->dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g->srv_heap)))) return fail(InitFailure::kOther, "no shader-visible descriptor heap");
    g->srv_inc = g->dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    g->srv_ring.size = kSrvHeapSize - kSrvReserved;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    hd.NumDescriptors = kSamplerHeapSize;
    g->dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g->samp_heap));
    g->samp_inc = g->dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
    g->samp_cpu.init(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, kSamplerHeapSize);
    g->rtv.init(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kRtvHeapSize);
    g->dsv.init(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kDsvHeapSize);
    g->scratch_rtv.init(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kScratchViews);
    g->scratch_dsv.init(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kScratchViews);

    g->active = true;
    g->ring = create_buffer_res(kUploadRingSize, true, true, "frame ring (vertices, uniforms, uploads)");  // (cached system memory: the indirect draws' commands are read back from it by the CPU, slow from write-combined memory)
    g->up_ring.size = g->ring->size;
    g->null_samp = reinterpret_cast<Sampler*>(get_sampler(VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                                          VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE));
    install_commands();
    install_rt_commands();
    prof_install(true);

    if (!headless && g->hwnd != nullptr) {
        int w = 0, h = 0;
        glfwGetFramebufferSize(window, &w, &h);
        if (!create_swapchain(std::max(1, w), std::max(1, h))) {
            vk::d3d12::shutdown();
            return fail(InitFailure::kOther, "the window's swapchain could not be made");
        }
    }
    create_fallback_textures();
    std::printf("[d3d12] ready: %s%s, binding tier %d, variable rate shading %s, ray queries %s\n", headless ? "headless" : "a window",
                g->tearing ? " (tearing allowed)" : "", static_cast<int>(g->binding_tier), g->has_vrs ? "yes" : "no", g->has_rt ? "yes" : "no");
    return true;
}

InitFailure init_failure() { return g != nullptr ? g->fail : InitFailure::kNone; }
const std::string& init_failure_text() {
    static const std::string none;
    return g != nullptr ? g->fail_text : none;
}
void set_device_lost_hook(void (*fn)(const char* where)) {
    if (g == nullptr) g = &g_storage;
    g->lost_hook = fn;
}

void shutdown() {
    if (g == nullptr) return;
    if (g->dev != nullptr && g->queue != nullptr) {
        batch_submit(true);
        wait_idle();
        for (auto fn : g->shutdown_cbs)
            if (fn != nullptr) fn();
        g->shutdown_cbs.clear();
        prof_install(false);
        if (g->imgui) {
            ImGui_ImplDX12_Shutdown();
            g->imgui = false;
        }
        for (GpuImage* im : {&g->white, &g->white_array, &g->black_uint, &g->d2d, &g->darray, &g->dcube, &g->main_color, &g->main_depth,
                             &g->scaled_color, &g->scaled_depth})
            destroy_image(*im);
        retire_res(g->ring);
        g->ring = nullptr;
        retire_res(g->frame_qrb);
        g->frame_qrb = nullptr;
        wait_idle();
        run_completed();
        release_backbuffers();
    }
    for (auto& [k, s] : g->samplers) delete s;
    g->samplers.clear();
    g->samp_cache.clear();
    auto rel = [](auto*& p) {
        if (p != nullptr) p->Release();
        p = nullptr;
    };
    rel(g->frame_qh);
    rel(g->swap);
    for (auto& f : g->frames) {
        rel(f.alloc);
        f.sets.clear();
    }
    for (auto& b : g->batch_allocs) rel(b.alloc);
    g->batch_allocs.clear();
    rel(g->flist);
    rel(g->blist);
    rel(g->srv_heap);
    rel(g->samp_heap);
    rel(g->samp_cpu.heap);
    rel(g->rtv.heap);
    rel(g->dsv.heap);
    rel(g->scratch_rtv.heap);
    rel(g->scratch_dsv.heap);
    rel(g->fence);
    rel(g->queue);
    rel(g->info);
    rel(g->dev);
    rel(g->adapter);
    rel(g->factory);
    if (g->fence_event != nullptr) CloseHandle(g->fence_event);
    g->fence_event = nullptr;
    const InitFailure f = g->fail;
    const std::string ft = g->fail_text;
    auto* hook = g->lost_hook;
    *g = Ctx{};
    g->fail = f;
    g->fail_text = ft;
    g->lost_hook = hook;
}

bool is_active() { return g != nullptr && g->active; }

void wait_idle() {
    if (g == nullptr || g->queue == nullptr) return;
    batch_submit(false);
    wait_value(signal());
}

void set_vsync(bool vsync) {
    if (g != nullptr) g->vsync = vsync;
}

void set_frame_timing(bool on) {
    if (g != nullptr) g->frame_timing = on;
}
double last_frame_gpu_ms(uint64_t* frame) {
    if (frame != nullptr) *frame = g != nullptr ? g->last_gpu_frame : 0;
    return g != nullptr ? g->last_gpu_ms : -1.0;
}
double last_fence_wait_ms() { return g != nullptr ? g->last_fence_ms : 0.0; }
void set_force_fifo(bool on) {
    if (g != nullptr) g->force_fifo = on;
}
// The presents' feedback (the frame extrapolation's): each present's number (IDXGISwapChain::GetLastPresentCount after it), and
// from DXGI's frame statistics the last one shown and the vblank's time (QPC, the steady clock's own on Windows) when it was
bool present_feedback_supported() { return g != nullptr && g->swap != nullptr; }
void set_present_feedback(bool on) {
    if (g == nullptr) return;
    g->present_feedback = on;
    if (!on) g->present_pending.clear();
}
void poll_presents() {
    if (g == nullptr || !g->present_feedback || g->swap == nullptr || g->present_pending.empty()) return;
    DXGI_FRAME_STATISTICS st{};
    if (FAILED(g->swap->GetFrameStatistics(&st))) return;  // (none yet, or disjoint: asked again next time)
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    const auto shown = std::chrono::steady_clock::time_point(std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::duration<double>(static_cast<double>(st.SyncQPCTime.QuadPart) / static_cast<double>(f.QuadPart))));
    size_t done = 0;
    while (done < g->present_pending.size() && g->present_pending[done] <= st.PresentCount) {
        g->present_shown.push_back(shown);
        ++done;
    }
    g->present_pending.erase(g->present_pending.begin(), g->present_pending.begin() + static_cast<std::ptrdiff_t>(done));
    if (g->present_pending.size() > 64) g->present_pending.erase(g->present_pending.begin(), g->present_pending.end() - 64);
}
void take_present_times(std::vector<std::chrono::steady_clock::time_point>& out) {
    if (g == nullptr) return;
    out.insert(out.end(), g->present_shown.begin(), g->present_shown.end());
    g->present_shown.clear();
}

void begin_frame(int win_w, int win_h, float r, float gg, float b, float a) {
    if (!is_active()) return;
    if (g->in_frame) end_frame();
    win_w = std::max(1, win_w);
    win_h = std::max(1, win_h);
    auto& f = g->frames[g->frame_idx];
    {
        RAC1_PROF_ZONE(kPresent);
        const auto t0 = std::chrono::steady_clock::now();
        if (g->swap_wait != nullptr) WaitForSingleObjectEx(g->swap_wait, 1000, TRUE);
        wait_value(f.value);
        g->last_fence_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    if (g->frame_ts[g->frame_idx] && g->frame_qrb != nullptr) {
        g->frame_ts[g->frame_idx] = false;
        const auto* ts = static_cast<const uint64_t*>(g->frame_qrb->mapped) + g->frame_idx * 2;
        g->last_gpu_ms = static_cast<double>(ts[1] - ts[0]) * 1000.0 / static_cast<double>(g->ts_freq);
        g->last_gpu_frame = g->frame_ts_num[g->frame_idx];
    }
    run_completed();
    f.sets.clear();
    batch_submit(false);  // (the uploads made since the last frame: before this frame's commands, no wait)

    if (g->swap != nullptr) {
        int fw = 0, fh = 0;
        glfwGetFramebufferSize(g->window, &fw, &fh);
        if (fw > 0 && fh > 0 && (static_cast<uint32_t>(fw) != g->swap_w || static_cast<uint32_t>(fh) != g->swap_h || g->swap_dirty))
            resize_swapchain(fw, fh);
    }
    ensure_main_targets(win_w, win_h);

    f.alloc->Reset();
    g->flist->Reset(f.alloc, nullptr);
    set_heaps(g->flist);
    reset_draw_state();
    g->in_frame = true;
    prof_begin_frame();
    g->rendering = false;
    g->imgui_data = nullptr;
    g->scaled_active = false;
    if (g->frame_timing) {
        if (g->frame_qh == nullptr) {
            D3D12_QUERY_HEAP_DESC qd{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2 * kFramesInFlight, 0};
            g->dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&g->frame_qh));
            g->frame_qrb = create_buffer_res(16 * kFramesInFlight, true, true, "timestamps");
        }
        if (g->frame_qh != nullptr) {
            g->flist->EndQuery(g->frame_qh, D3D12_QUERY_TYPE_TIMESTAMP, g->frame_idx * 2);
            g->frame_ts[g->frame_idx] = true;
            g->frame_ts_num[g->frame_idx] = g->frame_num;
        }
    }

    RenderTarget main_rt{};
    main_rt.color_view = g->main_color.view;
    main_rt.color_format = g->main_color.format;
    main_rt.depth_view = g->main_depth.view;
    main_rt.depth_format = g->main_depth.format;
    main_rt.stencil_view = g->main_depth.view;
    main_rt.width = g->main_color.width;
    main_rt.height = g->main_color.height;
    g->stack.clear();
    g->stack.push_back(main_rt);
    g->vp[0] = g->vp[1] = 0;
    g->vp[2] = win_w;
    g->vp[3] = win_h;
    g->vp_min = 0.0f;
    g->vp_max = 1.0f;
    g->sc_en = false;
    const float rgba[4] = {r, gg, b, a};
    begin_rendering(main_rt, true, rgba, true, 1.0f, true, 0);
}

void render_imgui(ImDrawData* draw_data) {
    if (is_active() && g->in_frame) g->imgui_data = draw_data;  // (drawn onto the swapchain's image at the present)
}

void end_frame() {
    if (!is_active() || !g->in_frame) return;
    ID3D12GraphicsCommandList4* l = g->flist;
    UINT bb = 0;
    if (g->swap != nullptr) {
        bb = g->swap->GetCurrentBackBufferIndex();
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = g->backbuf[bb];
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        g->barriers.push_back(b);
        Res* mc = reinterpret_cast<Res*>(g->main_color.image);
        // the frame (row 0 its bottom, OpenGL's way) flipped onto the window (row 0 its top), stretched to its size
        blit(l, mc, 0, 0, 0, static_cast<int>(mc->h), static_cast<int>(mc->w), 0, g->rtv.at(static_cast<uint32_t>(g->bb_rtv[bb])), g->swap_fmt,
             false, g->swap_w, g->swap_h, 0, 0, static_cast<int>(g->swap_w), static_cast<int>(g->swap_h), false);
        if (g->imgui_data != nullptr && g->imgui) {
            const D3D12_CPU_DESCRIPTOR_HANDLE rtv = g->rtv.at(static_cast<uint32_t>(g->bb_rtv[bb]));
            l->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            set_heaps(l);
            ImGui_ImplDX12_RenderDrawData(g->imgui_data, l);
        }
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        g->barriers.push_back(b);
        flush_barriers(l);
    }
    if (g->frame_ts[g->frame_idx] && g->frame_qh != nullptr) {
        l->EndQuery(g->frame_qh, D3D12_QUERY_TYPE_TIMESTAMP, g->frame_idx * 2 + 1);
        l->ResolveQueryData(g->frame_qh, D3D12_QUERY_TYPE_TIMESTAMP, g->frame_idx * 2, 2, g->frame_qrb->r, g->frame_idx * 16);
    }
    flush_barriers(l);
    execute(l);
    if (g->swap != nullptr) {
        const bool sync = g->vsync || g->force_fifo;
        const HRESULT hr = g->swap->Present(sync ? 1 : 0, !sync && g->tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
        check_removed(hr, "Present");
        UINT count = 0;
        if (g->present_feedback && SUCCEEDED(hr) && SUCCEEDED(g->swap->GetLastPresentCount(&count))) g->present_pending.push_back(count);
    }
    g->frames[g->frame_idx].value = signal();
    if (g->frame_num == 120 && fake_failure("lost")) check_removed(DXGI_ERROR_DEVICE_REMOVED, "RAC1_D3D12_FAIL=lost, a test");
    report_info_queue();
    g->in_frame = false;
    g->rendering = false;
    g->frame_idx = (g->frame_idx + 1) % kFramesInFlight;
    ++g->frame_num;
}

void flush_cmd() {
    if (!is_active() || !g->in_frame) return;
    flush_barriers(g->flist);
    execute(g->flist);
    wait_value(signal());
    auto& f = g->frames[g->frame_idx];
    // (the list begun again on the same allocator: its commands so far have run)
    f.alloc->Reset();
    g->flist->Reset(f.alloc, nullptr);
    set_heaps(g->flist);
    reset_draw_state();
    g->rendering = false;
}

void submit_immediate(const std::function<void(VkCommandBuffer)>& fn) {
    if (!is_active()) return;
    if (g->in_frame) {
        fn(frame_token());
        flush_cmd();
        return;
    }
    batch_list();
    fn(batch_token());
    batch_submit(true);
}

double timed_submit(const std::function<void(VkCommandBuffer)>& record) {
    if (!is_active()) return -1.0;
    ID3D12QueryHeap* qh = nullptr;
    D3D12_QUERY_HEAP_DESC qd{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2, 0};
    g->dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&qh));
    Res* rb = create_buffer_res(16, true, true, "timestamps");
    auto fn = [&](VkCommandBuffer cb) {
        ID3D12GraphicsCommandList4* l = list_of(cb);
        if (qh != nullptr) l->EndQuery(qh, D3D12_QUERY_TYPE_TIMESTAMP, 0);
        record(cb);
        if (qh != nullptr) {
            l->EndQuery(qh, D3D12_QUERY_TYPE_TIMESTAMP, 1);
            l->ResolveQueryData(qh, D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, rb->r, 0);
        }
    };
    if (g->in_frame) {
        flush_cmd();
        fn(frame_token());
        flush_cmd();
    } else {
        submit_immediate(fn);
    }
    double ms = -1.0;
    if (qh != nullptr && rb != nullptr && !g->lost) {
        const auto* ts = static_cast<const uint64_t*>(rb->mapped);
        ms = static_cast<double>(ts[1] - ts[0]) * 1000.0 / static_cast<double>(g->ts_freq);
    }
    if (qh != nullptr) retire([qh] { qh->Release(); });
    retire_res(rb);
    return ms;
}

// the tfrag compute shader's doubles: done with 64-bit integers here (tools/gen_d3d12_shaders.py), on every device
bool has_float64() { return true; }
bool float64_slow() { return false; }
bool rt_enabled() { return g != nullptr && g->has_rt; }
bool has_shading_rate() { return g != nullptr && g->has_vrs; }
uint32_t as_scratch_alignment() { return D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT; }
VkDeviceAddress buffer_address(VkBuffer b) { return b != VK_NULL_HANDLE ? reinterpret_cast<Res*>(b)->va : 0; }

VkInstance instance() { return reinterpret_cast<VkInstance>(uintptr_t{0x2001}); }
VkPhysicalDevice physical_device() { return reinterpret_cast<VkPhysicalDevice>(uintptr_t{0x2002}); }
VkDevice device() { return is_active() ? reinterpret_cast<VkDevice>(uintptr_t{0x2003}) : VK_NULL_HANDLE; }
uint32_t graphics_queue_family() { return 0; }
VkQueue graphics_queue() { return reinterpret_cast<VkQueue>(uintptr_t{0x2004}); }
VkCommandBuffer cmd() { return is_active() && g->in_frame ? frame_token() : VK_NULL_HANDLE; }
VkDescriptorPool imgui_descriptor_pool() { return VK_NULL_HANDLE; }
VkFormat color_format() { return VK_FORMAT_R8G8B8A8_UNORM; }
VkFormat swapchain_format() { return VK_FORMAT_B8G8R8A8_UNORM; }
VkFormat depth_stencil_format() { return VK_FORMAT_D32_SFLOAT_S8_UINT; }
uint32_t frame_index() { return g != nullptr ? g->frame_idx : 0; }
uint64_t frame_number() { return g != nullptr ? g->frame_num : 0; }
int main_width() { return static_cast<int>(g->main_color.width); }
int main_height() { return static_cast<int>(g->main_color.height); }
int current_target_width() { return g->stack.empty() ? main_width() : static_cast<int>(g->stack.back().width); }
int current_target_height() { return g->stack.empty() ? main_height() : static_cast<int>(g->stack.back().height); }
const RenderTarget& current_target() {
    static const RenderTarget kEmpty{};
    return g->stack.empty() ? kEmpty : g->stack.back();
}
GpuImage& main_color_image() { return g->main_color; }
GpuImage& main_depth_image() { return g->main_depth; }
GpuImage& active_color_image() { return g->scaled_active ? g->scaled_color : g->main_color; }
GpuImage& active_depth_image() { return g->scaled_active ? g->scaled_depth : g->main_depth; }
bool scaled_scene_active() { return g->scaled_active; }

void scaled_scene_begin(int, int, int bw, int bh) {
    bw = std::max(1, bw);
    bh = std::max(1, bh);
    if (g->scaled_color.image == VK_NULL_HANDLE || g->scaled_color.width != static_cast<uint32_t>(bw) || g->scaled_color.height != static_cast<uint32_t>(bh)) {
        destroy_image(g->scaled_color);
        destroy_image(g->scaled_depth);
        create_image(static_cast<uint32_t>(bw), static_cast<uint32_t>(bh), VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, g->scaled_color);
        create_image(static_cast<uint32_t>(bw), static_cast<uint32_t>(bh), VK_FORMAT_D32_SFLOAT_S8_UINT,
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                     g->scaled_depth);
    }
    RenderTarget rt{};
    rt.color_view = g->scaled_color.view;
    rt.color_format = g->scaled_color.format;
    rt.depth_view = g->scaled_depth.view;
    rt.depth_format = g->scaled_depth.format;
    rt.stencil_view = g->scaled_depth.view;
    rt.width = g->scaled_color.width;
    rt.height = g->scaled_color.height;
    g->scaled_active = true;
    const float clear_col[4] = {0.02f, 0.02f, 0.04f, 1.0f};
    set_viewport(0, 0, bw, bh);
    push_target(rt, true, clear_col, true, 1.0f, true, 0);
}

void scaled_scene_end(int win_w, int win_h) {
    if (!g->scaled_active) return;
    pop_target();
    g->scaled_active = false;
    const int sw = static_cast<int>(g->scaled_color.width), sh = static_cast<int>(g->scaled_color.height);
    blit_image(g->scaled_color, 0, 0, sw, sh, g->main_color, 0, 0, win_w, win_h, VK_FILTER_LINEAR);
    blit_image(g->scaled_depth, 0, 0, sw, sh, g->main_depth, 0, 0, win_w, win_h, VK_FILTER_NEAREST,
               VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
    set_viewport(0, 0, win_w, win_h);
}

void push_target(const RenderTarget& rt, bool clear_color, const float rgba[4], bool clear_depth, float depth_val, bool clear_stencil,
                 uint32_t stencil_val) {
    g->rendering = false;
    g->stack.push_back(rt);
    if (clear_color || clear_depth || clear_stencil) begin_rendering(rt, clear_color, rgba, clear_depth, depth_val, clear_stencil, stencil_val);
}

void pop_target() {
    g->rendering = false;
    // testing: RAC1_D3D12_DUMP=<frame> - each target popped in that frame written to d3d12_target_<n>.ppm (its colour, layer and
    // level of its view, rows as they are in memory: OpenGL's bottom row first)
    static const long long dump = std::getenv("RAC1_D3D12_DUMP") != nullptr ? std::atoll(std::getenv("RAC1_D3D12_DUMP")) : -1;
    if (dump >= 0 && static_cast<long long>(g->frame_num) == dump && g->stack.size() > 1 && g->stack.back().color_view != VK_NULL_HANDLE) {
        static int n = 0;
        const View* v = reinterpret_cast<const View*>(g->stack.back().color_view);
        Res* r = v->res;
        const uint32_t w = std::max(1u, r->w >> v->base_mip), h = std::max(1u, r->h >> v->base_mip), bpp = format_bytes(r->vkfmt);
        const uint32_t pitch = (w * bpp + 255) & ~255u;
        Res* rb = create_buffer_res(static_cast<uint64_t>(pitch) * h, true, true, "staging, readbacks");
        const uint32_t sub = r->sub(v->base_mip, v->base_layer, 0);
        use(g->flist, r, D3D12_RESOURCE_STATE_COPY_SOURCE, static_cast<int>(sub));
        use(g->flist, rb, D3D12_RESOURCE_STATE_COPY_DEST);
        flush_barriers(g->flist);
        D3D12_TEXTURE_COPY_LOCATION d{rb->r, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}}, s{r->r, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
        s.SubresourceIndex = sub;
        d.PlacedFootprint.Footprint = {dxgi_format(r->vkfmt), w, h, 1, pitch};
        g->flist->CopyTextureRegion(&d, 0, 0, 0, &s, nullptr);
        flush_cmd();
        char path[64];
        std::snprintf(path, sizeof path, "d3d12_target_%d.ppm", n++);
        if (FILE* f = std::fopen(path, "wb")) {
            std::fprintf(f, "P6\n%u %u\n255\n", w, h);
            for (uint32_t y = 0; y < h; ++y)
                for (uint32_t x = 0; x < w; ++x) {
                    const uint8_t* p = static_cast<const uint8_t*>(rb->mapped) + static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * bpp;
                    const uint8_t rgb[3] = {p[0], bpp > 1 ? p[1] : p[0], bpp > 2 ? p[2] : p[0]};
                    std::fwrite(rgb, 1, 3, f);
                }
            std::fclose(f);
            std::printf("[d3d12] RAC1_D3D12_DUMP: %s (%ux%u, format %d)\n", path, w, h, static_cast<int>(r->vkfmt));
        }
        retire_res(rb);
    }
    if (g->stack.size() > 1) g->stack.pop_back();
}

void ensure_rendering() {
    if (!g->in_frame || g->stack.empty()) return;
    if (!g->rendering) begin_rendering(g->stack.back(), false, nullptr, false, 1.0f, false, 0);
    else target_states(g->flist, g->stack.back());  // (a draw's own reads may have moved one of them: put back)
}

void end_rendering() {
    if (g != nullptr) g->rendering = false;
}

void set_viewport(int x, int y, int w, int h, float min_depth, float max_depth) {
    g->vp[0] = x;
    g->vp[1] = y;
    g->vp[2] = std::max(1, w);
    g->vp[3] = std::max(1, h);
    g->vp_min = min_depth;
    g->vp_max = max_depth;
    if (g->rendering) apply_viewport_and_scissor(g->flist);
}

void get_viewport(int out_vp[4]) {
    for (int i = 0; i < 4; ++i) out_vp[i] = g->vp[i];
}

void set_scissor(bool enable, int x, int y, int w, int h) {
    g->sc_en = enable;
    if (enable) {
        g->sc[0] = x;
        g->sc[1] = y;
        g->sc[2] = std::max(0, w);
        g->sc[3] = std::max(0, h);
    }
    if (g->rendering) apply_viewport_and_scissor(g->flist);
}

void clear_attachments(bool color, const float rgba[4], bool depth, float depth_val, bool stencil, uint32_t stencil_val) {
    if (!g->in_frame || g->stack.empty()) return;
    ensure_rendering();
    const RenderTarget& rt = g->stack.back();
    flush_barriers(g->flist);
    if (color && rt.color_view != VK_NULL_HANDLE) {
        const float zero[4] = {0, 0, 0, 0};
        g->flist->ClearRenderTargetView(rtv_of(view_of(rt.color_view)), rgba != nullptr ? rgba : zero, 0, nullptr);
    }
    View* d = target_depth(rt);
    D3D12_CLEAR_FLAGS cf = static_cast<D3D12_CLEAR_FLAGS>(0);
    if (depth && rt.depth_view != VK_NULL_HANDLE) cf |= D3D12_CLEAR_FLAG_DEPTH;
    if (stencil && rt.stencil_view != VK_NULL_HANDLE && d != nullptr && d->res->stencil) cf |= D3D12_CLEAR_FLAG_STENCIL;
    if (cf != 0 && d != nullptr) g->flist->ClearDepthStencilView(dsv_of(d), cf, depth_val, static_cast<UINT8>(stencil_val), 0, nullptr);
}

uint32_t find_memory_type(uint32_t, VkMemoryPropertyFlags) { return 0; }
VkMemoryPropertyFlags readback_memory_flags() {
    return VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
}

bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, GpuBuffer& out, bool map) {
    destroy_buffer(out);
    if (size == 0) return false;
    const bool cpu = (props & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
    // (a buffer the GPU writes and the CPU reads: cached system memory, as readback_memory_flags asks; also a copy's destination)
    const bool readback = cpu && ((props & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0 ||
                                  (usage & ~(VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) == 0);
    const bool accel = (usage & VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR) != 0;
    Res* r = create_buffer_res(size, cpu && !accel, readback, accel ? "ray tracing: acceleration structures" : cpu ? "buffers in system memory" : "buffers (meshes, tables)",
                               accel);
    if (r == nullptr) return false;
    out.buffer = reinterpret_cast<VkBuffer>(r);
    out.memory = VK_NULL_HANDLE;
    out.size = size;
    out.mapped = map && cpu ? r->mapped : nullptr;
    return true;
}

void destroy_buffer(GpuBuffer& buf) {
    if (buf.buffer == VK_NULL_HANDLE) return;
    retire_res(reinterpret_cast<Res*>(buf.buffer));
    buf = GpuBuffer{};
}

// (inside a frame, the GPU may still use it: retired as destroy_buffer, which frees it once the GPU is past this point; between
// frames the work so far is waited for and it is freed now - vk_context.cpp's meaning, without its danger)
void destroy_buffer_now(GpuBuffer& buf) {
    if (buf.buffer == VK_NULL_HANDLE) return;
    if (g->in_frame) {
        if (std::getenv("RAC1_D3D12_DEBUG") != nullptr) log_once("destroy-now-in-frame", "destroy_buffer_now inside a frame: retired instead");
        destroy_buffer(buf);
        return;
    }
    destroy_buffer(buf);
    wait_idle();
}

// (the static data - meshes, the tfrags' tables -: in video memory, copied there through the staging; the modules never write
// these buffers again, so unlike Vulkan's they are not mapped)
bool upload_buffer(GpuBuffer& dst, const void* data, VkDeviceSize size, VkBufferUsageFlags usage) {
    if (size == 0 || data == nullptr) return false;
    if (!create_buffer(size, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, dst, false)) return false;
    const RingAlloc st = stage_alloc(size);
    if (st.ptr == nullptr) return false;
    std::memcpy(st.ptr, data, static_cast<size_t>(size));
    ID3D12GraphicsCommandList4* l = current_list();
    Res* d = reinterpret_cast<Res*>(dst.buffer);
    Res* s = reinterpret_cast<Res*>(st.buffer);
    use(l, s, D3D12_RESOURCE_STATE_COPY_SOURCE);
    use(l, d, D3D12_RESOURCE_STATE_COPY_DEST);
    flush_barriers(l);
    l->CopyBufferRegion(d->r, 0, s->r, st.offset, size);
    g->rendering = false;
    return true;
}

RingAlloc alloc_ring(VkDeviceSize size, VkDeviceSize alignment) {
    size = std::max<VkDeviceSize>(size, 16);
    alignment = std::max<VkDeviceSize>(alignment, 16);
    uint64_t at = g->up_ring.alloc(size, alignment);
    if (at == ~0ull && size <= g->up_ring.size / 4) {  // (the ring full: the work so far submitted and waited for)
        log_once("ring-full", "the frame ring was full: the work so far waited for");
        if (g->in_frame) flush_cmd();
        else batch_submit(true);
        wait_value(g->fence_next - 1);
        at = g->up_ring.alloc(size, alignment);
    }
    if (at == ~0ull) {  // (larger than the ring: a buffer of its own, freed after this point's work)
        Res* r = create_buffer_res(size, true, false, "frame ring overflow");
        if (r == nullptr) return RingAlloc{};
        retire_res(r);
        return RingAlloc{reinterpret_cast<VkBuffer>(r), 0, r->mapped};
    }
    return RingAlloc{reinterpret_cast<VkBuffer>(g->ring), at, static_cast<uint8_t*>(g->ring->mapped) + at};
}

bool create_image(uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, GpuImage& out, uint32_t layers,
                  VkImageCreateFlags flags, VkImageViewType view_type, uint32_t mip_levels) {
    destroy_image(out);
    if (w == 0 || h == 0) return false;
    mip_levels = std::max(1u, mip_levels);
    Res* r = create_image_res(w, h, format, layers, mip_levels, (flags & VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) != 0, usage,
                              (usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) ? "depth buffers, shadow maps"
                              : (usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)       ? "colour targets (frame, effects)"
                                                                                    : "textures");
    if (r == nullptr) return false;
    auto* v = new View{};
    v->res = r;
    v->type = view_type;
    v->fmt = format;
    v->aspect = aspect;
    v->mips = mip_levels;
    v->layers = layers;
    out.image = reinterpret_cast<VkImage>(r);
    out.memory = VK_NULL_HANDLE;
    out.view = reinterpret_cast<VkImageView>(v);
    out.depth_view = VK_NULL_HANDLE;
    if (r->depth && r->stencil) {
        auto* dv = new View{*v};
        dv->aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        dv->rtv = dv->dsv = -1;
        out.depth_view = reinterpret_cast<VkImageView>(dv);
    }
    out.width = w;
    out.height = h;
    out.layers = layers;
    out.mip_levels = mip_levels;
    out.format = format;
    out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    out.aspect = aspect;
    return true;
}

void destroy_image(GpuImage& img) {
    if (img.image == VK_NULL_HANDLE && img.view == VK_NULL_HANDLE) return;
    retire_view(reinterpret_cast<View*>(img.view));
    retire_view(reinterpret_cast<View*>(img.depth_view));
    retire_res(reinterpret_cast<Res*>(img.image));
    img = GpuImage{};
}

void destroy_image_now(GpuImage& img) {
    const bool between = g != nullptr && !g->in_frame;
    destroy_image(img);
    if (between) wait_idle();
}

void transition_image(VkCommandBuffer, GpuImage& img, VkImageLayout new_layout) { img.layout = new_layout; }

void upload_image_2d(GpuImage& img, const void* data, size_t byte_size, int x, int y, int w, int h, int row_length, uint32_t layer, uint32_t mip_level) {
    if (img.image == VK_NULL_HANDLE || data == nullptr || byte_size == 0) return;
    Res* r = reinterpret_cast<Res*>(img.image);
    const uint32_t uw = w > 0 ? static_cast<uint32_t>(w) : std::max(1u, r->w >> mip_level);
    const uint32_t uh = h > 0 ? static_cast<uint32_t>(h) : std::max(1u, r->h >> mip_level);
    const uint32_t bpp = format_bytes(r->vkfmt);
    const uint32_t src_pitch = (row_length > 0 ? static_cast<uint32_t>(row_length) : uw) * bpp;
    const uint32_t row_bytes = uw * bpp;
    const uint32_t pitch = (row_bytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1u);
    const uint64_t need = static_cast<uint64_t>(pitch) * uh;
    if (static_cast<uint64_t>(src_pitch) * (uh - 1) + row_bytes > byte_size) return;
    const RingAlloc st = stage_alloc(need);
    if (st.ptr == nullptr) return;
    for (uint32_t row = 0; row < uh; ++row)
        std::memcpy(static_cast<uint8_t*>(st.ptr) + static_cast<size_t>(row) * pitch, static_cast<const uint8_t*>(data) + static_cast<size_t>(row) * src_pitch,
                    row_bytes);
    ID3D12GraphicsCommandList4* l = current_list();
    const uint32_t sub = r->sub(mip_level, layer, 0);
    use(l, r, D3D12_RESOURCE_STATE_COPY_DEST, static_cast<int>(sub));
    Res* sres = reinterpret_cast<Res*>(st.buffer);
    use(l, sres, D3D12_RESOURCE_STATE_COPY_SOURCE);
    flush_barriers(l);
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = r->r;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.SubresourceIndex = sub;
    src.pResource = sres->r;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint.Offset = st.offset;
    src.PlacedFootprint.Footprint.Format = dxgi_format(r->vkfmt);
    src.PlacedFootprint.Footprint.Width = uw;
    src.PlacedFootprint.Footprint.Height = uh;
    src.PlacedFootprint.Footprint.Depth = 1;
    src.PlacedFootprint.Footprint.RowPitch = pitch;
    l->CopyTextureRegion(&dst, static_cast<UINT>(x), static_cast<UINT>(y), 0, &src, nullptr);
    img.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    g->rendering = false;
}

void blit_image(GpuImage& src, int sx0, int sy0, int sx1, int sy1, GpuImage& dst, int dx0, int dy0, int dx1, int dy1, VkFilter filter,
                VkImageAspectFlags aspect, VkImageLayout dst_final_layout) {
    if (src.image == VK_NULL_HANDLE || dst.image == VK_NULL_HANDLE) return;
    Res* s = reinterpret_cast<Res*>(src.image);
    Res* d = reinterpret_cast<Res*>(dst.image);
    ID3D12GraphicsCommandList4* l = current_list();
    const bool depth = (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
    if (depth && (aspect & VK_IMAGE_ASPECT_STENCIL_BIT) != 0 && sx1 - sx0 == dx1 - dx0 && sy1 - sy0 == dy1 - dy0 && s->w == d->w && s->h == d->h &&
        sx0 == 0 && sy0 == 0 && dx0 == 0 && dy0 == 0 && static_cast<uint32_t>(sx1) == s->w && static_cast<uint32_t>(sy1) == s->h) {
        use(l, s, D3D12_RESOURCE_STATE_COPY_SOURCE);  // (the same size: a copy, the stencil with it)
        use(l, d, D3D12_RESOURCE_STATE_COPY_DEST);
        flush_barriers(l);
        l->CopyResource(d->r, s->r);
    } else if (depth) {
        if ((aspect & VK_IMAGE_ASPECT_STENCIL_BIT) != 0) log_once("blit-stencil", "a scaled depth-and-stencil blit: the depth alone (the stencil is not scaled)");
        blit(l, s, 0, 0, sx0, sy0, sx1, sy1, scratch_dsv(d, 0, 0), DXGI_FORMAT_UNKNOWN, true, d->w, d->h, dx0, dy0, dx1, dy1, false);
    } else {
        blit(l, s, 0, 0, sx0, sy0, sx1, sy1, scratch_rtv(d, 0, 0), dxgi_format(d->vkfmt), false, d->w, d->h, dx0, dy0, dx1, dy1,
             filter == VK_FILTER_LINEAR);
    }
    dst.layout = dst_final_layout;
    g->rendering = false;
}

void read_image_rgba(GpuImage& src, int w, int h, void* out_rgba) {
    if (src.image == VK_NULL_HANDLE || w <= 0 || h <= 0 || out_rgba == nullptr) return;
    Res* r = reinterpret_cast<Res*>(src.image);
    const uint32_t uw = std::min(static_cast<uint32_t>(w), r->w), uh = std::min(static_cast<uint32_t>(h), r->h);
    const uint32_t pitch = (uw * 4 + 255) & ~255u;
    Res* rb = create_buffer_res(static_cast<uint64_t>(pitch) * uh, true, true, "staging, readbacks");
    if (rb == nullptr) return;
    auto record = [&](VkCommandBuffer cb) {
        ID3D12GraphicsCommandList4* l = list_of(cb);
        use(l, r, D3D12_RESOURCE_STATE_COPY_SOURCE, 0);
        use(l, rb, D3D12_RESOURCE_STATE_COPY_DEST);
        flush_barriers(l);
        D3D12_TEXTURE_COPY_LOCATION d{}, s{};
        s.pResource = r->r;
        s.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        s.SubresourceIndex = 0;
        d.pResource = rb->r;
        d.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        d.PlacedFootprint.Footprint = {dxgi_format(r->vkfmt), uw, uh, 1, pitch};
        D3D12_BOX box{0, 0, 0, uw, uh, 1};
        l->CopyTextureRegion(&d, 0, 0, 0, &s, &box);
    };
    submit_immediate(record);
    for (uint32_t y = 0; y < uh; ++y)
        std::memcpy(static_cast<uint8_t*>(out_rgba) + static_cast<size_t>(y) * static_cast<size_t>(w) * 4,
                    static_cast<const uint8_t*>(rb->mapped) + static_cast<size_t>(y) * pitch, static_cast<size_t>(uw) * 4);
    retire_res(rb);
    g->rendering = false;
}

void copy_image(GpuImage& src, int sx, int sy, GpuImage& dst, int dx, int dy, int w, int h, VkImageAspectFlags aspect, VkImageLayout src_final,
                VkImageLayout dst_final) {
    if (src.image == VK_NULL_HANDLE || dst.image == VK_NULL_HANDLE || w <= 0 || h <= 0) return;
    Res* s = reinterpret_cast<Res*>(src.image);
    Res* d = reinterpret_cast<Res*>(dst.image);
    ID3D12GraphicsCommandList4* l = current_list();
    use(l, s, D3D12_RESOURCE_STATE_COPY_SOURCE);
    use(l, d, D3D12_RESOURCE_STATE_COPY_DEST);
    flush_barriers(l);
    if (s->depth) {
        // (Direct3D 12 copies a depth-and-stencil image's subresources whole)
        if (sx != 0 || sy != 0 || dx != 0 || dy != 0 || static_cast<uint32_t>(w) != s->w || static_cast<uint32_t>(h) != s->h || s->w != d->w || s->h != d->h)
            log_once("copy-depth-part", "a part of a depth image copied: the whole image instead");
        for (uint32_t p = 0; p < s->planes; ++p) {
            const bool want = p == 0 ? (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0 : (aspect & VK_IMAGE_ASPECT_STENCIL_BIT) != 0;
            if (!want || p >= d->planes) continue;
            D3D12_TEXTURE_COPY_LOCATION a{d->r, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, b{s->r, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            a.SubresourceIndex = d->sub(0, 0, p);
            b.SubresourceIndex = s->sub(0, 0, p);
            l->CopyTextureRegion(&a, 0, 0, 0, &b, nullptr);
        }
    } else {
        D3D12_TEXTURE_COPY_LOCATION a{d->r, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, b{s->r, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
        a.SubresourceIndex = 0;
        b.SubresourceIndex = 0;
        D3D12_BOX box{static_cast<UINT>(sx), static_cast<UINT>(sy), 0, static_cast<UINT>(sx + w), static_cast<UINT>(sy + h), 1};
        l->CopyTextureRegion(&a, static_cast<UINT>(dx), static_cast<UINT>(dy), 0, &b, &box);
    }
    src.layout = src_final;
    dst.layout = dst_final;
    g->rendering = false;
}

void save_ppm(const char* path, int w, int h) {
    if (w <= 0 || h <= 0) return;
    std::vector<uint8_t> px(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    read_image_rgba(g->main_color, w, h, px.data());
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; --y)
        for (int x = 0; x < w; ++x) std::fwrite(&px[(static_cast<size_t>(y) * w + x) * 4], 1, 3, f);
    std::fclose(f);
}

namespace {
D3D12_TEXTURE_ADDRESS_MODE address(VkSamplerAddressMode m) {
    switch (m) {
    case VK_SAMPLER_ADDRESS_MODE_REPEAT: return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    case VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT: return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
    case VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER: return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    case VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE: return D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE;
    default: return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    }
}
}  // namespace

VkSampler get_sampler(VkFilter min_filter, VkFilter mag_filter, VkSamplerAddressMode wrap_s, VkSamplerAddressMode wrap_t, bool compare,
                      VkCompareOp compare_op, float max_anisotropy, VkSamplerMipmapMode mipmap_mode, float max_lod) {
    const SamplerKey key{min_filter, mag_filter, wrap_s, wrap_t, compare, compare_op,
                         max_anisotropy > 1.0f ? static_cast<int>(max_anisotropy * 10.0f) : 10, mipmap_mode, static_cast<int>(max_lod * 100.0f)};
    for (const auto& [k, s] : g->samplers)
        if (k == key) return reinterpret_cast<VkSampler>(s);
    auto* s = new Sampler{};
    D3D12_SAMPLER_DESC& d = s->desc;
    const bool aniso = max_anisotropy > 1.0f;
    if (aniso) {
        d.Filter = compare ? D3D12_FILTER_COMPARISON_ANISOTROPIC : D3D12_FILTER_ANISOTROPIC;
        d.MaxAnisotropy = static_cast<UINT>(std::min(16.0f, max_anisotropy));
    } else {
        const int minb = min_filter == VK_FILTER_LINEAR ? 1 : 0, magb = mag_filter == VK_FILTER_LINEAR ? 1 : 0,
                  mipb = mipmap_mode == VK_SAMPLER_MIPMAP_MODE_LINEAR ? 1 : 0;
        d.Filter = static_cast<D3D12_FILTER>((minb << 4) | (magb << 2) | mipb | (compare ? 0x80 : 0));
        d.MaxAnisotropy = 1;
    }
    d.AddressU = address(wrap_s);
    d.AddressV = address(wrap_t);
    d.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    d.ComparisonFunc = compare ? compare_func(compare_op) : D3D12_COMPARISON_FUNC_NEVER;
    d.BorderColor[0] = d.BorderColor[1] = d.BorderColor[2] = d.BorderColor[3] = 1.0f;
    d.MinLOD = 0.0f;
    d.MaxLOD = max_lod;
    const int at = g->samp_cpu.alloc();
    if (at < 0) {
        log_once("samplers-full", "more than %u samplers", kSamplerHeapSize);
        delete s;
        return reinterpret_cast<VkSampler>(g->null_samp);
    }
    s->id = static_cast<uint32_t>(at);
    g->dev->CreateSampler(&d, g->samp_cpu.at(s->id));
    g->samplers.emplace_back(key, s);
    return reinterpret_cast<VkSampler>(s);
}

VkDescriptorSet alloc_descriptor_set(VkDescriptorSetLayout layout) {
    auto s = std::make_unique<DescSet>();
    s->layout = reinterpret_cast<const SetLayout*>(layout);
    auto* h = s.get();
    const uint32_t slot = g->in_frame ? g->frame_idx : (g->frame_idx + kFramesInFlight - 1) % kFramesInFlight;
    g->frames[slot].sets.push_back(std::move(s));
    return reinterpret_cast<VkDescriptorSet>(h);
}

VkShaderModule create_shader_module(const uint32_t* code, size_t) {
    const ShaderInfo* s = shader_of(code);
    if (s == nullptr) std::fprintf(stderr, "[d3d12] a shader module of no known shader\n");
    return reinterpret_cast<VkShaderModule>(const_cast<ShaderInfo*>(s));
}

VkPipeline create_graphics_pipeline(const GraphicsPipelineDesc& desc) {
    auto* p = new Pipe{};
    p->desc = desc;
    p->vs = reinterpret_cast<const ShaderInfo*>(desc.vs);
    p->fs = reinterpret_cast<const ShaderInfo*>(desc.fs);
    p->rs = root_sig_for(p->vs, p->fs);
    for (const VkVertexInputBindingDescription& b : desc.vertex_bindings)
        if (b.binding < 16) p->strides[b.binding] = b.stride;
    return reinterpret_cast<VkPipeline>(p);
}

VkPipeline create_compute_pipeline(VkPipelineLayout, VkShaderModule cs) {
    auto* p = new Pipe{};
    p->compute = true;
    p->cs = reinterpret_cast<const ShaderInfo*>(cs);
    p->rs = root_sig_for(p->cs, nullptr);
    if (p->cs != nullptr && p->rs != nullptr) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC d{};
        d.pRootSignature = p->rs->rs;
        d.CS = {p->cs->dxil, p->cs->dxil_size};
        if (FAILED(g->dev->CreateComputePipelineState(&d, IID_PPV_ARGS(&p->cpso))))
            std::fprintf(stderr, "[d3d12] the compute pipeline of %s could not be made\n", p->cs->name);
    }
    return reinterpret_cast<VkPipeline>(p);
}

const GpuImage& white_texture() { return g->white; }
const GpuImage& white_texture_array() { return g->white_array; }
const GpuImage& black_uint_texture() { return g->black_uint; }
const GpuImage& dummy_depth_2d() { return g->d2d; }
const GpuImage& dummy_depth_array() { return g->darray; }
const GpuImage& dummy_depth_cube_array() { return g->dcube; }

void register_shutdown_callback(void (*fn)()) {
    if (fn == nullptr) return;
    for (auto e : g->shutdown_cbs)
        if (e == fn) return;
    g->shutdown_cbs.push_back(fn);
}

}  // namespace rac1::vk::d3d12

// ==== ImGui (the debug menu): drawn onto the swapchain's image at the present ====
namespace rac1::d3d12 {

// ==== the profiler's GPU side (prof::GpuApi): timestamps per frame slot, the device's memory, the allocations by use ====
namespace {

struct Prof {
    ID3D12QueryHeap* heap = nullptr;
    Res* rb = nullptr;
    int per_slot = 0, slots = 0;
    std::vector<uint64_t> slot_value;  // (the fence value after which a slot's timestamps are read back)
    std::vector<uint32_t> pending;     // (asked for between frames: written at the next frame's start)
    std::vector<uint8_t> late;
} g_prof;

bool prof_alloc(int slots, int per_slot) {
    if (g == nullptr || g->dev == nullptr) return false;
    if (g_prof.heap != nullptr) return true;
    D3D12_QUERY_HEAP_DESC qd{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, static_cast<UINT>(slots * per_slot), 0};
    if (FAILED(g->dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&g_prof.heap)))) return false;
    g_prof.rb = create_buffer_res(8ull * slots * per_slot, true, true, "timestamps");
    g_prof.per_slot = per_slot;
    g_prof.slots = slots;
    g_prof.slot_value.assign(static_cast<size_t>(slots), ~0ull);
    g_prof.late.assign(static_cast<size_t>(slots * per_slot), 0);
    return g_prof.rb != nullptr;
}
void prof_slot_reset(int slot) {
    if (g_prof.heap == nullptr) return;
    const uint32_t first = static_cast<uint32_t>(slot * g_prof.per_slot);
    std::erase_if(g_prof.pending, [&](uint32_t q) { return q >= first && q < first + static_cast<uint32_t>(g_prof.per_slot); });
    g_prof.slot_value[static_cast<size_t>(slot)] = ~0ull;
}
void prof_put(ID3D12GraphicsCommandList4* l, uint32_t id) {
    l->EndQuery(g_prof.heap, D3D12_QUERY_TYPE_TIMESTAMP, id);
    l->ResolveQueryData(g_prof.heap, D3D12_QUERY_TYPE_TIMESTAMP, id, 1, g_prof.rb->r, 8ull * id);
}
void prof_write(int slot, int q) {
    if (g_prof.heap == nullptr) return;
    const uint32_t id = static_cast<uint32_t>(slot * g_prof.per_slot + q);
    const bool now = g->in_frame;
    if (now) prof_put(g->flist, id);
    else g_prof.pending.push_back(id);
    g_prof.late[id] = now ? 0 : 1;
    g_prof.slot_value[static_cast<size_t>(slot)] = g->fence_next;  // (the submit that carries it, or a later one)
}
bool prof_read(int slot, int n, uint64_t* ns) {
    if (g_prof.heap == nullptr || n <= 0) return false;
    const uint64_t v = g_prof.slot_value[static_cast<size_t>(slot)];
    if (v == ~0ull || completed() < v) return false;
    const uint32_t first = static_cast<uint32_t>(slot * g_prof.per_slot);
    const auto* t = static_cast<const uint64_t*>(g_prof.rb->mapped) + first;
    bool in_frame_seen = false;
    for (int i = 0; i < n; ++i) {
        const bool late = g_prof.late[first + static_cast<uint32_t>(i)] != 0;
        ns[i] = !(late && in_frame_seen) ? static_cast<uint64_t>(static_cast<double>(t[i]) * 1.0e9 / static_cast<double>(g->ts_freq))
                                         : (i > 0 ? ns[i - 1] : 0);
        if (!late) in_frame_seen = true;
    }
    return true;
}
double prof_now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}
void prof_resources(prof::Resources* r) {
    r->api = "Direct3D 12";
    r->gl_renderer = g->adapter_name;
    r->gl_vendor = "Direct3D 12";
    r->vk_budget = false;
    IDXGIAdapter3* a3 = nullptr;
    if (g->adapter != nullptr && SUCCEEDED(g->adapter->QueryInterface(IID_PPV_ARGS(&a3)))) {
        DXGI_QUERY_VIDEO_MEMORY_INFO mi{};
        if (SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mi))) {
            DXGI_ADAPTER_DESC1 ad{};
            g->adapter->GetDesc1(&ad);
            r->vk_heap_size = ad.DedicatedVideoMemory;
            r->vk_heap_budget = mi.Budget;
            r->vk_heap_usage = mi.CurrentUsage;
            r->vk_budget = true;
        }
        a3->Release();
    }
}
void prof_scan(std::vector<prof::GlOwnerRow>* out) {
    std::map<std::string, prof::GlOwnerRow> rows;
    for (Res* x : g_live) {
        prof::GlOwnerRow& row = rows[x->use];
        row.owner = x->use;
        const D3D12_RESOURCE_DESC d = x->r->GetDesc();
        const uint64_t bytes = x->buffer ? x->size : g->dev->GetResourceAllocationInfo(0, 1, &d).SizeInBytes;
        if (x->buffer) {
            ++row.buffers;
            row.buf_bytes += bytes;
        } else {
            ++row.textures;
            row.tex_bytes += bytes;
        }
    }
    for (auto& [k, row] : rows) out->push_back(std::move(row));
    std::sort(out->begin(), out->end(), [](const prof::GlOwnerRow& a, const prof::GlOwnerRow& b) { return a.tex_bytes + a.buf_bytes > b.tex_bytes + b.buf_bytes; });
}
const prof::GpuApi kProfApi = {"Direct3D 12", prof_alloc, prof_slot_reset, prof_write, prof_read, prof_now_ms, prof_resources, prof_scan};

}  // namespace

void prof_begin_frame() {
    if (g_prof.heap == nullptr) return;
    for (uint32_t id : g_prof.pending) prof_put(g->flist, id);
    g_prof.pending.clear();
}
void prof_install(bool on) {
    if (on) {
        prof::set_gpu_api(&kProfApi);
        return;
    }
    prof::set_gpu_api(nullptr);
    if (g_prof.heap != nullptr) g_prof.heap->Release();
    g_prof.heap = nullptr;
    if (g_prof.rb != nullptr) retire_res(g_prof.rb);
    g_prof = Prof{};
}



void begin_target_on(ID3D12GraphicsCommandList4*) { g->rendering = false; }

void add_fixup_impl(Res* stage, uint64_t stage_off, uint32_t pitch, uint32_t row_bytes, uint32_t rows, Res* dst, uint64_t dst_off) {
    g->fixups.push_back(Fixup{g->fence_next, stage, stage_off, pitch, row_bytes, rows, dst, dst_off});
    retire_res(stage);  // (freed with the same fence value, after the fixup: run_completed makes the fixups first)
}

// orig: (host) the debug menu's ImGui on Direct3D 12 (src/_devtools/dev_menu.cpp)
bool imgui_init() {
    if (g == nullptr || !g->active || g->swap == nullptr) return false;
    D3D12_CPU_DESCRIPTOR_HANDLE c = g->srv_heap->GetCPUDescriptorHandleForHeapStart();
    D3D12_GPU_DESCRIPTOR_HANDLE gg = g->srv_heap->GetGPUDescriptorHandleForHeapStart();
    g->imgui = ImGui_ImplDX12_Init(g->dev, kFramesInFlight, g->swap_fmt, g->srv_heap, c, gg);
    return g->imgui;
}
void imgui_shutdown() {
    if (g != nullptr && g->imgui) {
        vk::d3d12::wait_idle();
        ImGui_ImplDX12_Shutdown();
        g->imgui = false;
    }
}
void imgui_new_frame() {
    if (g != nullptr && g->imgui) ImGui_ImplDX12_NewFrame();
}

}  // namespace rac1::d3d12

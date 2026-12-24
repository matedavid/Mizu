#include "dx12_device.h"

#include <algorithm>
#include <cstring>

#include "base/debug/assert.h"
#include "base/debug/logging.h"
#include "render_core/allocators/gpu_allocator.h"

#include "dx12_acceleration_structure.h"
#include "dx12_buffer_resource.h"
#include "dx12_command_buffer.h"
#include "dx12_context.h"
#include "dx12_gpu_heap.h"
#include "dx12_image_resource.h"
#include "dx12_pipeline.h"
#include "dx12_root_signature.h"
#include "dx12_shader.h"
#include "dx12_swapchain.h"
#include "dx12_synchronization.h"
#include "mizu_render_core_dx12_module.h"

#if MIZU_DX12_VALIDATIONS_ENABLED

// pix3.h pulls additional Win32 headers that still rely on near/far being defined.
#define near
#define far

#include <pix3.h>

#undef near
#undef far

#endif

namespace Mizu::Dx12
{

static constexpr uint32_t NUM_BINDLESS_DESCRIPTORS = 400'000;

#if MIZU_DX12_VALIDATIONS_ENABLED

static bool s_pix_gpu_capturer_loaded = false;

static void d3d12_validation_message_callback(
    D3D12_MESSAGE_CATEGORY /*category*/,
    D3D12_MESSAGE_SEVERITY severity,
    D3D12_MESSAGE_ID id,
    LPCSTR pDescription,
    void* /*pContext*/)
{
    // Newer versions of the sdk have replaced the call to CheckFeatureSupport to CheckFeatureSupport1, which is not
    // available on older versions. The WinPixGpuCapturer.dll uses the deprecated ID3D12Device::CheckFeatureSupport, so
    // ignore this specific message while the WinPixGpuCapturer.dll is loaded.
    // See Dx12Device::check_feature_support.
    if (s_pix_gpu_capturer_loaded && id == D3D12_MESSAGE_ID_DEPRECATED_API
        && strstr(pDescription, "ID3D12Device::CheckFeatureSupport is superseded") != nullptr)
    {
        return;
    }

    switch (severity)
    {
    case D3D12_MESSAGE_SEVERITY_CORRUPTION:
    case D3D12_MESSAGE_SEVERITY_ERROR:
        MIZU_LOG_ERROR("[D3D12 Validation]: {}", pDescription);
        break;
    case D3D12_MESSAGE_SEVERITY_WARNING:
        MIZU_LOG_WARNING("[D3D12 Validation]: {}", pDescription);
        break;
    case D3D12_MESSAGE_SEVERITY_INFO:
    case D3D12_MESSAGE_SEVERITY_MESSAGE:
        MIZU_LOG_INFO("[D3D12 Validation]: {}", pDescription);
        break;
    }
}

#endif

Dx12Device::Dx12Device([[maybe_unused]] const DeviceCreationDescription& desc)
{
    MIZU_ASSERT(
        std::holds_alternative<Dx12SpecificConfiguration>(desc.specific_config),
        "specific_config is not Dx12SpecificConfiguration");

#if MIZU_DX12_VALIDATIONS_ENABLED
    Dx12Context.validations_enabled = desc.validations_enabled;
#else
    Dx12Context.validations_enabled = false;
#endif

    // Load d3d12 agility sdk
#if defined(MIZU_RENDER_CORE_DX12_AGILITY_SDK_VERSION) && defined(MIZU_RENDER_CORE_DX12_AGILITY_SDK_PATH)
    ID3D12SDKConfiguration1* sdk_configuration = nullptr;
    if (SUCCEEDED(D3D12GetInterface(CLSID_D3D12SDKConfiguration, IID_PPV_ARGS(&sdk_configuration))))
    {
        if (SUCCEEDED(sdk_configuration->SetSDKVersion(
                MIZU_RENDER_CORE_DX12_AGILITY_SDK_VERSION, MIZU_RENDER_CORE_DX12_AGILITY_SDK_PATH)))
        {
            m_loaded_sdk_version = MIZU_RENDER_CORE_DX12_AGILITY_SDK_VERSION;
        }
        else
        {
            MIZU_LOG_WARNING("Failed to set Agility SDK version/path; falling back to the system D3D12 runtime.");
        }
        sdk_configuration->Release();
    }
    else
    {
        MIZU_LOG_WARNING("Failed to query ID3D12SDKConfiguration1; falling back to the system D3D12 runtime.");
    }
#endif

    // Create Factory
    uint32_t dxgi_factory_flags = 0;

#if MIZU_DX12_VALIDATIONS_ENABLED
    if (Dx12Context.validations_enabled)
    {
        s_pix_gpu_capturer_loaded = PIXLoadLatestWinPixGpuCapturerLibrary() != nullptr;
        if (!s_pix_gpu_capturer_loaded)
        {
            MIZU_LOG_WARNING(
                "Failed to load WinPixGpuCapturer.dll. If you intend to use PIX for GPU capture, ensure that the DLL "
                "is present and matches the version of pix3.h being used.");
        }

        ID3D12Debug* debug_controller;
        DX12_CHECK(D3D12GetDebugInterface(IID_PPV_ARGS(&debug_controller)));

        DX12_CHECK(debug_controller->QueryInterface(IID_PPV_ARGS(&Dx12Context.debug_controller)));
        Dx12Context.debug_controller->EnableDebugLayer();
        Dx12Context.debug_controller->SetEnableGPUBasedValidation(true);
        Dx12Context.debug_controller->SetEnableSynchronizedCommandQueueValidation(false);

        dxgi_factory_flags |= DXGI_CREATE_FACTORY_DEBUG;

        debug_controller->Release();
    }
#endif

    DX12_CHECK(CreateDXGIFactory2(dxgi_factory_flags, IID_PPV_ARGS(&Dx12Context.factory)));

    // Select adapter
    DX12_CHECK(DXCoreCreateAdapterFactory(&m_factory));

    constexpr int32_t DISCRETE_GPU_SCORE = 40;

    IDXGIAdapter1* best_adapter = nullptr;
    int32_t best_adapter_score = -1;

    IDXGIAdapter1* tmp_adapter;
    for (uint32_t i = 0; Dx12Context.factory->EnumAdapters1(i, &tmp_adapter) != DXGI_ERROR_NOT_FOUND; ++i)
    {
        DXGI_ADAPTER_DESC1 tmp_adapter_desc;
        tmp_adapter->GetDesc1(&tmp_adapter_desc);

        if (tmp_adapter_desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
        {
            // Don't select software adapter
            tmp_adapter->Release();
            continue;
        }

        // Check to see if the adapter supports Direct3D 12
        if (!DX12_CHECK_RESULT(D3D12CreateDevice(tmp_adapter, D3D_FEATURE_LEVEL_12_0, _uuidof(ID3D12Device), nullptr)))
        {
            tmp_adapter->Release();
            continue;
        }

        IDXCoreAdapter* core_adapter;
        if (!DX12_CHECK_RESULT(m_factory->GetAdapterByLuid(tmp_adapter_desc.AdapterLuid, &core_adapter)))
        {
            tmp_adapter->Release();
            continue;
        }

        bool is_integrated_gpu = false;
        DX12_CHECK(core_adapter->GetProperty(DXCoreAdapterProperty::IsIntegrated, &is_integrated_gpu));
        core_adapter->Release();

        int32_t adapter_score = 0;

        if (!is_integrated_gpu)
        {
            adapter_score += DISCRETE_GPU_SCORE;
        }

        if (adapter_score > best_adapter_score)
        {
            if (best_adapter != nullptr)
                best_adapter->Release();

            best_adapter_score = adapter_score;
            best_adapter = tmp_adapter;
        }
        else
        {
            tmp_adapter->Release();
        }
    }

    MIZU_VERIFY(best_adapter != nullptr, "Failed to find suitable adapter");

    // Create Device
    m_adapter = best_adapter;

    const bool device_created =
        DX12_CHECK_RESULT(D3D12CreateDevice(m_adapter, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&m_device)));
    MIZU_VERIFY(device_created, "Failed to create D3D12 device");

    Dx12Context.device = this;

    m_resources = std::make_unique<Dx12Resources>(m_retire_queue);

#if MIZU_DX12_VALIDATIONS_ENABLED
    if (Dx12Context.validations_enabled)
    {
        DX12_CHECK(Dx12Context.device->handle()->QueryInterface(&Dx12Context.debug_device));

        Dx12Context.device->handle()->QueryInterface(IID_PPV_ARGS(&Dx12Context.debug_info_queue));
        DWORD cookie = 0;
        DX12_CHECK(Dx12Context.debug_info_queue->RegisterMessageCallback(
            d3d12_validation_message_callback, D3D12_MESSAGE_CALLBACK_FLAG_NONE, nullptr, &cookie));

        // Disable specific validation messages

        D3D12_MESSAGE_SEVERITY suppress_severities[] = {
            D3D12_MESSAGE_SEVERITY_INFO,
        };

        D3D12_MESSAGE_ID disabled_messages[] = {
            D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE,
            D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE,
        };

        D3D12_INFO_QUEUE_FILTER filter{};
        filter.DenyList.NumSeverities = _countof(suppress_severities);
        filter.DenyList.pSeverityList = suppress_severities;
        filter.DenyList.NumIDs = _countof(disabled_messages);
        filter.DenyList.pIDList = disabled_messages;

        Dx12Context.debug_info_queue->PushStorageFilter(&filter);
    }
#endif

    const uint32_t num_transient_persistent_descriptors = 500 + 150 + 100 + 100 + 50;

    Dx12DescriptorManagerDescription descriptor_manager_desc{};
    descriptor_manager_desc.num_transient_descriptors = num_transient_persistent_descriptors;
    descriptor_manager_desc.num_persistent_descriptors = num_transient_persistent_descriptors;
    descriptor_manager_desc.num_bindless_descriptors = NUM_BINDLESS_DESCRIPTORS;
    descriptor_manager_desc.num_transient_pools = desc.frames_in_flight;
    Dx12Context.descriptor_manager = std::make_unique<Dx12DescriptorManager>(descriptor_manager_desc);

    static constexpr uint32_t RTV_DSV_SAMPLER_DESCRIPTOR_COUNT = 1000;
    Dx12Context.rtv_heap = std::make_unique<Dx12FreeListCpuDescriptorHeap>(
        RTV_DSV_SAMPLER_DESCRIPTOR_COUNT, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    Dx12Context.dsv_heap = std::make_unique<Dx12FreeListCpuDescriptorHeap>(
        RTV_DSV_SAMPLER_DESCRIPTOR_COUNT, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    Dx12Context.sampler_heap = std::make_unique<Dx12FreeListCpuDescriptorHeap>(
        RTV_DSV_SAMPLER_DESCRIPTOR_COUNT, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);

    Dx12Context.descriptor_set_layout_cache = std::make_unique<Dx12DescriptorSetLayoutCache>();
    Dx12Context.pipeline_layout_cache = std::make_unique<Dx12PipelineLayoutCache>();

    Dx12Context.frames_in_flight = desc.frames_in_flight;
    Dx12Context.current_frame_in_flight_idx = 0;

    create_queues();
    create_per_thread_command_info();
    retrieve_device_capabilities();
}

Dx12Device::~Dx12Device()
{
    // NOTE: Order of destruction matters

    wait_idle();

    m_retire_queue.flush({});

    m_default_allocator.reset();

    Dx12Context.pipeline_layout_cache.reset();
    Dx12Context.descriptor_set_layout_cache.reset();

    Dx12Context.sampler_heap.reset();
    Dx12Context.dsv_heap.reset();
    Dx12Context.rtv_heap.reset();
    Dx12Context.descriptor_manager.reset();

    m_graphics_queue = nullptr;
    m_compute_queue = nullptr;
    m_transfer_queue = nullptr;
    m_queues.clear();

    // Needed because the objects destroyed after the first flush add more functions to the RetireQueue
    // e.g. the default allocator retires its heaps and the queues retire their fences
    m_retire_queue.flush({});

    m_resources.reset();

    const auto release_command_info_type = [](ThreadCommandInfo::Type& type) {
        while (!type.available_command_buffers.empty())
        {
            ID3D12GraphicsCommandList7* cmd_list = type.available_command_buffers.top();
            type.available_command_buffers.pop();
            cmd_list->Release();
        }

        for (ID3D12CommandAllocator* alloc : type.command_allocators)
        {
            if (alloc)
                alloc->Release();
        }
    };

    for (ThreadCommandInfo& info : m_per_thread_command_info)
    {
        release_command_info_type(info.graphics);
        release_command_info_type(info.compute);
        release_command_info_type(info.transfer);
    }

    m_device->Release();
    m_adapter->Release();
    m_factory->Release();

#if MIZU_DX12_VALIDATIONS_ENABLED
    if (Dx12Context.debug_info_queue)
        Dx12Context.debug_info_queue->Release();
    if (Dx12Context.debug_controller)
        Dx12Context.debug_controller->Release();
    if (Dx12Context.debug_device)
        Dx12Context.debug_device->Release();
#endif

    Dx12Context.factory->Release();

#if MIZU_DX12_VALIDATIONS_ENABLED
    IDXGIDebug1* dxgi_debug = nullptr;
    if (DX12_CHECK_RESULT(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgi_debug))))
    {
        dxgi_debug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_DETAIL);
        dxgi_debug->Release();
    }
#endif
}

bool Dx12Device::is_queue_available(CommandBufferType type) const
{
    switch (type)
    {
    case CommandBufferType::Graphics:
        return true;
    case CommandBufferType::Compute:
        return m_compute_queue != m_graphics_queue;
    case CommandBufferType::Transfer:
        return m_transfer_queue != m_graphics_queue;
    }
}

Dx12Queue& Dx12Device::get_native_queue(CommandBufferType type) const
{
    switch (type)
    {
    case CommandBufferType::Graphics:
        return *m_graphics_queue;
    case CommandBufferType::Compute:
        return *m_compute_queue;
    case CommandBufferType::Transfer:
        return *m_transfer_queue;
    }

    MIZU_UNREACHABLE("Invalid CommandBufferType");
}

Queue& Dx12Device::get_queue(CommandBufferType type) const
{
    return get_native_queue(type);
}

ID3D12GraphicsCommandList7* Dx12Device::allocate_command_list(CommandBufferType type, uint32_t frame_in_flight_idx)
{
    ThreadCommandInfo::Type& thread_info = get_thread_command_info(std::this_thread::get_id(), type);
    MIZU_ASSERT(!thread_info.command_allocators.empty(), "Could not select command allocator");

    if (!thread_info.available_command_buffers.empty())
    {
        ID3D12GraphicsCommandList7* command_list = thread_info.available_command_buffers.top();
        thread_info.available_command_buffers.pop();
        thread_info.command_buffers_in_usage++;

        return command_list;
    }

    D3D12_COMMAND_LIST_TYPE allocator_type = D3D12_COMMAND_LIST_TYPE_NONE;

    switch (type)
    {
    case CommandBufferType::Graphics:
        allocator_type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        break;
    case CommandBufferType::Compute:
        allocator_type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
        break;
    case CommandBufferType::Transfer:
        allocator_type = D3D12_COMMAND_LIST_TYPE_COPY;
        break;
    }

    ID3D12GraphicsCommandList7* command_list;
    DX12_CHECK(m_device->CreateCommandList(
        0, allocator_type, thread_info.command_allocators[frame_in_flight_idx], nullptr, IID_PPV_ARGS(&command_list)));
    command_list->Close();

    thread_info.command_buffers_in_usage++;

    return command_list;
}

void Dx12Device::free_command_list(ID3D12GraphicsCommandList7* command_list, CommandBufferType type)
{
    const std::thread::id thread_id = std::this_thread::get_id();

    ThreadCommandInfo::Type& thread_info = get_thread_command_info(thread_id, type);
    MIZU_ASSERT(!thread_info.command_allocators.empty(), "Could not select command allocator");

    MIZU_ASSERT(command_list != nullptr, "command_list can't be nullptr");

    thread_info.available_command_buffers.push(command_list);
    thread_info.command_buffers_in_usage--;

    if (thread_info.command_buffers_in_usage == 0)
    {
        const std::lock_guard lock(m_assign_thread_info_mutex);

        const auto it = m_thread_to_command_info_map.find(thread_id);
        m_available_per_thread_command_info_idx.push(it->second);
        m_thread_to_command_info_map.erase(it);
    }
}

void Dx12Device::create_per_thread_command_info()
{
    const uint32_t num_threads = std::thread::hardware_concurrency();
    m_per_thread_command_info.reserve(num_threads);

    for (uint32_t i = 0; i < num_threads; ++i)
    {
        m_per_thread_command_info.push_back(create_thread_command_info());
        m_available_per_thread_command_info_idx.push(num_threads - i - 1);
    }
}

Dx12Device::ThreadCommandInfo Dx12Device::create_thread_command_info()
{
    constexpr uint32_t STARTING_COMMAND_BUFFER_COUNT = 5;

    const auto create_type = [&](D3D12_COMMAND_LIST_TYPE type) -> ThreadCommandInfo::Type {
        ThreadCommandInfo::Type command_info{};

        command_info.command_allocators.resize(Dx12Context.frames_in_flight);
        for (uint32_t i = 0; i < Dx12Context.frames_in_flight; ++i)
        {
            DX12_CHECK(m_device->CreateCommandAllocator(type, IID_PPV_ARGS(&command_info.command_allocators[i])));
        }

        for (uint32_t i = 0; i < STARTING_COMMAND_BUFFER_COUNT; ++i)
        {
            ID3D12GraphicsCommandList7* command_list;
            DX12_CHECK(m_device->CreateCommandList(
                0, type, command_info.command_allocators[0], nullptr, IID_PPV_ARGS(&command_list)));
            command_list->Close();
            command_info.available_command_buffers.push(command_list);
        }

        // Reset the allocator used for initial command list creation just in case.
        DX12_CHECK(command_info.command_allocators[0]->Reset());

        command_info.command_buffers_in_usage = 0;

        return command_info;
    };

    ThreadCommandInfo info{};
    info.graphics = create_type(D3D12_COMMAND_LIST_TYPE_DIRECT);
    info.compute = create_type(D3D12_COMMAND_LIST_TYPE_COMPUTE);
    info.transfer = create_type(D3D12_COMMAND_LIST_TYPE_COPY);

    return info;
}

Dx12Device::ThreadCommandInfo::Type& Dx12Device::get_thread_command_info(std::thread::id id, CommandBufferType type)
{
    auto it = m_thread_to_command_info_map.find(id);
    if (it == m_thread_to_command_info_map.end())
    {
        const std::lock_guard lock(m_assign_thread_info_mutex);

        if (m_available_per_thread_command_info_idx.empty())
        {
            m_per_thread_command_info.push_back(create_thread_command_info());
            m_available_per_thread_command_info_idx.push(static_cast<uint32_t>(m_per_thread_command_info.size() - 1));
        }

        const uint32_t next_idx = m_available_per_thread_command_info_idx.top();
        m_available_per_thread_command_info_idx.pop();

        it = m_thread_to_command_info_map.insert({id, next_idx}).first;
    }

    ThreadCommandInfo& info = m_per_thread_command_info[it->second];
    return info.get_type(type);
}

ID3D12CommandAllocator* Dx12Device::get_thread_command_allocator(CommandBufferType type, uint32_t frame_in_flight_idx)
{
    ThreadCommandInfo::Type& thread_info = get_thread_command_info(std::this_thread::get_id(), type);
    return thread_info.command_allocators[frame_in_flight_idx];
}

void Dx12Device::create_queues()
{
    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue_desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;

    // Graphics queue
    {
        queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;

        ID3D12CommandQueue* queue;
        DX12_CHECK(m_device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue)));
        queue->SetName(L"GraphicsQueue");

        m_graphics_queue = m_queues.emplace_back(std::make_unique<Dx12Queue>(queue, CommandBufferType::Graphics)).get();
    }

    // Compute queue
    {
        queue_desc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;

        ID3D12CommandQueue* queue;
        if (!DX12_CHECK_RESULT(m_device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue))))
        {
            m_compute_queue = m_graphics_queue;
        }
        else
        {
            queue->SetName(L"ComputeQueue");
            m_compute_queue =
                m_queues.emplace_back(std::make_unique<Dx12Queue>(queue, CommandBufferType::Compute)).get();
        }
    }

    // Transfer queue
    {
        queue_desc.Type = D3D12_COMMAND_LIST_TYPE_COPY;

        ID3D12CommandQueue* queue;
        if (!DX12_CHECK_RESULT(m_device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue))))
        {
            m_transfer_queue = m_graphics_queue;
        }
        else
        {
            queue->SetName(L"TransferQueue");
            m_transfer_queue =
                m_queues.emplace_back(std::make_unique<Dx12Queue>(queue, CommandBufferType::Transfer)).get();
        }
    }
}

HRESULT Dx12Device::check_feature_support(D3D12_FEATURE feature, void* data, UINT data_size) const
{
    // CheckFeatureSupport has been replaced by CheckFeatureSupport1, which is only available on newer versions of the
    // D3D12 runtime. Use it if available, otherwise fall back to the old call.
    // https://devblogs.microsoft.com/directx/agilitysdk-1-620-retail-and-1-722-preview/#d3d12-features

    ID3D12Device16* device16 = nullptr;
    if (m_loaded_sdk_version != 0 && SUCCEEDED(m_device->QueryInterface(IID_PPV_ARGS(&device16))))
    {
        const HRESULT result = device16->CheckFeatureSupport1(feature, data, data_size, m_loaded_sdk_version);
        device16->Release();
        return result;
    }

    return m_device->CheckFeatureSupport(feature, data, data_size);
}

void Dx12Device::retrieve_device_capabilities()
{
    DXGI_ADAPTER_DESC1 adapter_desc;
    DX12_CHECK(m_adapter->GetDesc1(&adapter_desc));

    std::wstring wname(adapter_desc.Description);
    const int32_t size_needed = WideCharToMultiByte(CP_UTF8, 0, wname.c_str(), -1, nullptr, 0, nullptr, nullptr);

    std::string name(size_needed, 0);
    WideCharToMultiByte(CP_UTF8, 0, wname.c_str(), -1, &name[0], size_needed, nullptr, nullptr);

    DX12_CHECK(check_feature_support(D3D12_FEATURE_D3D12_OPTIONS, m_feature_data_options));

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5{};
    DX12_CHECK(check_feature_support(D3D12_FEATURE_D3D12_OPTIONS5, options5));

    uint64_t sparse_address_space_size = 0;

    D3D12_FEATURE_DATA_GPU_VIRTUAL_ADDRESS_SUPPORT virtual_address_support{};
    if (DX12_CHECK_RESULT(check_feature_support(D3D12_FEATURE_GPU_VIRTUAL_ADDRESS_SUPPORT, virtual_address_support)))
    {
        const uint32_t address_bits = (std::min)(virtual_address_support.MaxGPUVirtualAddressBitsPerProcess, 63u);
        sparse_address_space_size = 1ull << address_bits;
    }

    const D3D12_TILED_RESOURCES_TIER tiled_resources_tier = m_feature_data_options.TiledResourcesTier;

    m_properties = DeviceProperties{
        .name = name,
        // Depth clamping is core functionality, every D3D12 device supports it
        .depth_clamp = true,
        .async_compute = m_compute_queue != m_graphics_queue,
        .async_transfer = m_transfer_queue != m_graphics_queue,
        .max_bindless_descriptors = NUM_BINDLESS_DESCRIPTORS,
        .alignments =
            DeviceAlignments{
                .min_constant_buffer_offset = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT,
                .min_raw_buffer_offset = D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT,
                .min_texture_row_pitch = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT,
                .min_texture_data_placement = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT,
            },
        .ray_tracing =
            RayTracingProperties{
                .supported = options5.RaytracingTier != D3D12_RAYTRACING_TIER_NOT_SUPPORTED,
                .acceleration_structure_instance_size = sizeof(D3D12_RAYTRACING_INSTANCE_DESC),
            },
        .sparse =
            SparseResourcesProperties{
                .buffers = tiled_resources_tier >= D3D12_TILED_RESOURCES_TIER_1,
                .images = tiled_resources_tier >= D3D12_TILED_RESOURCES_TIER_1,
                .non_resident_strict = tiled_resources_tier >= D3D12_TILED_RESOURCES_TIER_2,
                .address_space_size = sparse_address_space_size,
            },
    };
}

//
// Operations
//

void Dx12Device::prepare_frame(uint32_t frame_in_flight_idx)
{
    Dx12Context.current_frame_in_flight_idx = frame_in_flight_idx;

    for (ThreadCommandInfo& info : m_per_thread_command_info)
    {
        info.graphics.command_allocators[frame_in_flight_idx]->Reset();
        info.compute.command_allocators[frame_in_flight_idx]->Reset();
        info.transfer.command_allocators[frame_in_flight_idx]->Reset();
    }

    m_resources->transient_descriptors.reset();
    Dx12Context.descriptor_manager->reset_transient(Dx12Context.current_frame_in_flight_idx);

    for (const std::unique_ptr<Dx12Queue>& queue : m_queues)
    {
        queue->collect_profiling_data();
    }
}

void Dx12Device::wait_idle() const
{
    for (const std::unique_ptr<Dx12Queue>& queue : m_queues)
    {
        queue->wait_idle();
    }
}

//
// Creation functions
//

std::shared_ptr<BufferResource> Dx12Device::create_buffer(
    const BufferDescription& desc,
    const MemoryPlacement& placement) const
{
    return std::make_shared<Dx12BufferResource>(desc, placement);
}

std::shared_ptr<ImageResource> Dx12Device::create_image(const ImageDescription& desc, const MemoryPlacement& placement)
    const
{
    return std::make_shared<Dx12ImageResource>(desc, placement);
}

std::shared_ptr<BufferResource> Dx12Device::create_sparse_buffer(const BufferDescription& desc) const
{
    return std::make_shared<Dx12BufferResource>(desc, Dx12BufferResource::Sparse);
}

std::shared_ptr<ImageResource> Dx12Device::create_sparse_image(const ImageDescription& desc) const
{
    return std::make_shared<Dx12ImageResource>(desc, Dx12ImageResource::Sparse);
}

AccelerationStructureHandle Dx12Device::create_acceleration_structure(const AccelerationStructureDescription& desc)
{
    return m_resources->acceleration_structures.create(desc);
}

std::shared_ptr<CommandBuffer> Dx12Device::create_command_buffer(CommandBufferType type) const
{
    return std::make_shared<Dx12CommandBuffer>(type);
}

ShaderHandle Dx12Device::create_shader(const ShaderDescription& desc)
{
    return m_resources->shaders.create(desc);
}

SamplerHandle Dx12Device::create_sampler(const SamplerStateDescription& desc)
{
    return m_resources->samplers.create(desc);
}

PipelineHandle Dx12Device::create_pipeline(const GraphicsPipelineDescription& desc)
{
    return m_resources->pipelines.create(desc);
}

PipelineHandle Dx12Device::create_pipeline(const ComputePipelineDescription& desc)
{
    return m_resources->pipelines.create(desc);
}

PipelineHandle Dx12Device::create_pipeline(const RayTracingPipelineDescription& desc)
{
    return m_resources->pipelines.create(desc);
}

DescriptorSetLayoutHandle Dx12Device::create_descriptor_set_layout(const DescriptorSetLayoutDescription& desc) const
{
    return Dx12Context.descriptor_set_layout_cache->create(desc);
}

PipelineLayoutHandle Dx12Device::create_pipeline_layout(const PipelineLayoutDescription& desc) const
{
    return Dx12Context.pipeline_layout_cache->create(desc);
}

DescriptorSetHandle Dx12Device::allocate_descriptor_set(
    DescriptorSetLayoutHandle layout,
    DescriptorSetAllocationType type,
    uint32_t variable_count)
{
    Dx12DescriptorManager& manager = *Dx12Context.descriptor_manager;

    switch (type)
    {
    case DescriptorSetAllocationType::Transient:
        return m_resources->transient_descriptors.create(manager.allocate_transient(layout), manager, type);
    case DescriptorSetAllocationType::Persistent:
        return m_resources->descriptors.create(manager.allocate_persistent(layout), manager, type);
    case DescriptorSetAllocationType::Bindless:
        return m_resources->descriptors.create(manager.allocate_bindless(layout, variable_count), manager, type);
    }
}

FenceHandle Dx12Device::create_fence(uint64_t initial_value)
{
    return m_resources->fences.create(initial_value);
}

SwapchainHandle Dx12Device::create_swapchain(const SwapchainDescription& desc)
{
    return m_resources->swapchains.create(desc);
}

GpuHeapHandle Dx12Device::create_gpu_heap(const GpuHeapDescription& desc)
{
    return m_resources->gpu_heaps.create(desc);
}

//
// Memory
//

MemoryRequirements Dx12Device::get_buffer_memory_requirements(const BufferDescription& desc) const
{
    return get_dx12_buffer_memory_requirements(desc);
}

MemoryRequirements Dx12Device::get_image_memory_requirements(const ImageDescription& desc) const
{
    return get_dx12_image_memory_requirements(desc);
}

std::optional<MemoryTypeId> Dx12Device::find_memory_type(const MemoryRequirements& reqs, HeapDomain) const
{
    if (m_feature_data_options.ResourceHeapTier == D3D12_RESOURCE_HEAP_TIER_2)
        return MEMORY_TYPE_BITS_ALL;

    switch (reqs.memory_type_bits)
    {
    case MEMORY_TYPE_BITS_BUFFER:
    case MEMORY_TYPE_BITS_TEXTURE:
    case MEMORY_TYPE_BITS_RT_DS_TEXTURE:
        return reqs.memory_type_bits;
    default:
        return std::nullopt;
    }
}

} // namespace Mizu::Dx12

extern "C" MIZU_RENDER_CORE_DX12_API Mizu::Device* create_rhi_device(const Mizu::DeviceCreationDescription& desc)
{
    return new Mizu::Dx12::Dx12Device{desc};
}

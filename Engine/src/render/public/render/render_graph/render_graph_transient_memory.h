#pragma once

#include <cstdint>
#include <string>

#include "render_core/rhi/gpu_heap.h"
#include "render_core/rhi/memory.h"

#include "mizu_render_module.h"

namespace Mizu
{

class MIZU_RENDER_API RenderGraphTransientMemory
{
  public:
    RenderGraphTransientMemory(std::string name = "RenderGraphTransientMemory");

    RenderGraphTransientMemory(const RenderGraphTransientMemory&) = delete;
    RenderGraphTransientMemory& operator=(const RenderGraphTransientMemory&) = delete;

    bool needs_recreate(MemoryTypeId memory_type, uint64_t size) const;
    void recreate(MemoryTypeId memory_type, uint64_t size);

    GpuHeapHandle get_heap() const { return m_heap; }

  private:
    std::string m_name;
    UniqueHandle<GpuHeap> m_heap;
};

} // namespace Mizu

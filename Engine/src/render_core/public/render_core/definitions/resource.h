#pragma once

#include <cstdint>

namespace Mizu
{

enum class CommandBufferType
{
    Graphics,
    Compute,
    Transfer,
};

enum class IndexBufferFormat : uint8_t
{
    UInt16,
    UInt32,
};

enum class ResourceSharingMode
{
    Exclusive,
    Concurrent,
};

enum class ResourceTransitionMode
{
    Normal,
    Release,
    Acquire,
};

} // namespace Mizu

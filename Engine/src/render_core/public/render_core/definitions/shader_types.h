#pragma once

#include <glm/glm.hpp>
#include <string>
#include <variant>
#include <vector>

#include "base/debug/assert.h"

namespace Mizu
{

class ShaderPrimitiveType
{
  public:
    enum Type
    {
        Bool,

        Half,
        Half2,
        Half3,
        Half4,

        Float,
        Float2,
        Float3,
        Float4,

        Float3x3,
        Float4x4,

        Double,

        UInt,
        UInt2,
        UInt3,
        UInt4,

        ULong,
    };

    ShaderPrimitiveType() : m_type(Float) {}
    ShaderPrimitiveType(Type type) : m_type(type) {}

    operator Type() const { return m_type; }

    static uint32_t num_components(ShaderPrimitiveType type)
    {
        switch (type)
        {
        case Bool:
            return 1;

        case Half:
            return 1;
        case Half2:
            return 2;
        case Half3:
            return 3;
        case Half4:
            return 4;

        case Float:
            return 1;
        case Float2:
            return 2;
        case Float3:
            return 3;
        case Float4:
            return 4;
        case Float3x3:
            return 3 * 3;
        case Float4x4:
            return 4 * 4;

        case Double:
            return 1;

        case UInt:
            return 1;
        case UInt2:
            return 2;
        case UInt3:
            return 3;
        case UInt4:
            return 4;

        case ULong:
            return 1;
        }

        MIZU_UNREACHABLE("Invalid ShaderPrimitiveType");
    }

    uint32_t num_components() const { return num_components(*this); }

    static uint32_t size(ShaderPrimitiveType type)
    {
        switch (type)
        {
        case Bool:
            return sizeof(bool);

        case Half:
            return sizeof(float) / 2;
        case Half2:
            return sizeof(float) / 2 * 2;
        case Half3:
            return sizeof(float) / 2 * 3;
        case Half4:
            return sizeof(float) / 2 * 4;

        case Float:
            return sizeof(float);
        case Float2:
            return sizeof(glm::vec2);
        case Float3:
            return sizeof(glm::vec3);
        case Float4:
            return sizeof(glm::vec4);
        case Float3x3:
            return sizeof(glm::mat3);
        case Float4x4:
            return sizeof(glm::mat4);

        case Double:
            return sizeof(double);

        case UInt:
            return sizeof(uint32_t);
        case UInt2:
            return sizeof(glm::uvec2);
        case UInt3:
            return sizeof(glm::uvec3);
        case UInt4:
            return sizeof(glm::uvec4);

        case ULong:
            return sizeof(uint64_t);
        }

        MIZU_UNREACHABLE("Invalid ShaderPrimitiveType");
    }

    uint32_t size() const { return size(*this); }

    static uint32_t padded_size(ShaderPrimitiveType type)
    {
        switch (type)
        {
        case Bool:
            return 4;

        case Half:
            return sizeof(float) / 2 * 2; // padded to 4 bytes (16-bit * 2)
        case Half2:
        case Half3:
        case Half4:
            return sizeof(float) / 2 * 4; // padded to 8 bytes (16-bit * 4)

        case Float:
            return sizeof(float);
        case Float2:
        case Float3:
        case Float4:
            return sizeof(glm::vec4);
        case Float3x3:
        case Float4x4:
            return sizeof(glm::mat4);

        case Double:
            return sizeof(double);

        case UInt:
            return sizeof(uint32_t);
        case UInt2:
        case UInt3:
        case UInt4:
            return sizeof(glm::uvec4);

        case ULong:
            return sizeof(uint64_t);
        }

        MIZU_UNREACHABLE("Invalid ShaderPrimitiveType");
    }

    uint32_t padded_size() const { return padded_size(*this); }

    static bool is_scalar(ShaderPrimitiveType type)
    {
        switch (type.m_type)
        {
        case Bool:
        case Half:
        case Float:
        case Double:
        case UInt:
        case ULong:
            return true;
        case Half2:
        case Half3:
        case Half4:
        case Float2:
        case Float3:
        case Float4:
        case Float3x3:
        case Float4x4:
        case UInt2:
        case UInt3:
        case UInt4:
            return false;
        }

        MIZU_UNREACHABLE("Invalid ShaderPrimitiveType");
    }

    bool is_scalar() const { return is_scalar(*this); }

    explicit operator std::string_view() const
    {
        switch (m_type)
        {
        case Bool:
            return "Bool";
        case Half:
            return "Half";
        case Half2:
            return "Half2";
        case Half3:
            return "Half3";
        case Half4:
            return "Half4";
        case Float:
            return "Float";
        case Float2:
            return "Float2";
        case Float3:
            return "Float3";
        case Float4:
            return "Float4";
        case Float3x3:
            return "Float3x3";
        case Float4x4:
            return "Float4x4";
        case Double:
            return "Double";
        case UInt:
            return "UInt";
        case UInt2:
            return "UInt2";
        case UInt3:
            return "UInt3";
        case UInt4:
            return "UInt4";
        case ULong:
            return "ULong";
        }

        MIZU_UNREACHABLE("Invalid ShaderPrimitiveType");
    }

    std::string_view as_string() const { return std::string_view(*this); }

  private:
    Type m_type;
};

struct ShaderPrimitive
{
    std::string name;
    ShaderPrimitiveType type;
};

struct ShaderInputOutput
{
    ShaderPrimitive primitive;
    uint32_t location;
    std::string semantic_name;
    uint32_t semantic_index;
};

struct ShaderBindingInfo
{
    uint32_t set;
    uint32_t binding;
};

enum class ShaderResourceAccessType
{
    ReadOnly,
    ReadWrite,
};

enum class ShaderResourceType
{
    TextureSrv,
    TextureUav,
    StructuredBufferSrv,
    StructuredBufferUav,
    ByteAddressBufferSrv,
    ByteAddressBufferUav,
    ConstantBuffer,
    AccelerationStructure,
    SamplerState,
    PushConstant,
};

struct ShaderResourceTexture
{
    ShaderResourceAccessType access;
};

struct ShaderResourceTextureCube
{
};

struct ShaderResourceConstantBuffer
{
    std::vector<ShaderPrimitive> members;
    size_t total_size;
};

struct ShaderResourceStructuredBuffer
{
    ShaderResourceAccessType access;
};

struct ShaderResourceByteAddressBuffer
{
    ShaderResourceAccessType access;
};

struct ShaderResourceSamplerState
{
};

struct ShaderResourceAccelerationStructure
{
};

using ShaderResourceT = std::variant<
    ShaderResourceTexture,
    ShaderResourceTextureCube,
    ShaderResourceConstantBuffer,
    ShaderResourceStructuredBuffer,
    ShaderResourceByteAddressBuffer,
    ShaderResourceSamplerState,
    ShaderResourceAccelerationStructure>;

struct ShaderResource
{
    std::string name;
    ShaderBindingInfo binding_info;
    uint32_t count; // == 0 means no number of elements was specified
    ShaderResourceT value;

    ShaderResourceType get_type() const
    {
        if (const auto* texture = std::get_if<ShaderResourceTexture>(&value))
        {
            return texture->access == ShaderResourceAccessType::ReadOnly ? ShaderResourceType::TextureSrv
                                                                         : ShaderResourceType::TextureUav;
        }
        else if (std::holds_alternative<ShaderResourceTextureCube>(value))
        {
            return ShaderResourceType::TextureSrv;
        }
        else if (std::holds_alternative<ShaderResourceConstantBuffer>(value))
        {
            return ShaderResourceType::ConstantBuffer;
        }
        else if (const auto* structured_buffer = std::get_if<ShaderResourceStructuredBuffer>(&value))
        {
            return structured_buffer->access == ShaderResourceAccessType::ReadOnly
                       ? ShaderResourceType::StructuredBufferSrv
                       : ShaderResourceType::StructuredBufferUav;
        }
        else if (const auto* byte_address_buffer = std::get_if<ShaderResourceByteAddressBuffer>(&value))
        {
            return byte_address_buffer->access == ShaderResourceAccessType::ReadOnly
                       ? ShaderResourceType::ByteAddressBufferSrv
                       : ShaderResourceType::ByteAddressBufferUav;
        }
        else if (std::holds_alternative<ShaderResourceSamplerState>(value))
        {
            return ShaderResourceType::SamplerState;
        }
        else if (std::holds_alternative<ShaderResourceAccelerationStructure>(value))
        {
            return ShaderResourceType::AccelerationStructure;
        }

        MIZU_UNREACHABLE("Invalid ShaderResourceT");
        return ShaderResourceType::TextureSrv;
    }
};

struct ShaderPushConstant
{
    std::string name;
    uint32_t size;
    ShaderBindingInfo binding_info;
};

enum class ShaderBytecodeTarget
{
    Dxil,
    Spirv,
};

} // namespace Mizu
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "render_core/definitions/shader_types.h"

#include "mizu_shader_module.h"

namespace Mizu
{

class MIZU_SHADER_API ShaderReflection
{
  public:
    ShaderReflection() = default;

    static ShaderReflection parse(std::span<const uint8_t> data);
    std::vector<uint8_t> dump() const;

    void add_input(ShaderInputOutput input);
    void add_output(ShaderInputOutput output);
    void add_resource(ShaderResource resource);
    void add_push_constant(ShaderPushConstant push_constant);

    std::span<const ShaderInputOutput> get_inputs() const { return m_inputs; }
    std::span<const ShaderInputOutput> get_outputs() const { return m_outputs; }

    std::span<const ShaderResource> get_resources() const { return m_resources; }
    std::span<const ShaderPushConstant> get_push_constants() const { return m_push_constants; }

  private:
    std::vector<ShaderInputOutput> m_inputs{};
    std::vector<ShaderInputOutput> m_outputs{};
    std::vector<ShaderResource> m_resources{};
    std::vector<ShaderPushConstant> m_push_constants{};
};

} // namespace Mizu
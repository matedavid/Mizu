#include "shader/shader_reflection.h"

#include <nlohmann/json.hpp>

#include "base/debug/logging.h"

namespace Mizu
{

namespace
{

class IShaderReflectionBackend
{
  public:
    virtual ~IShaderReflectionBackend() = default;

    virtual ShaderReflection parse(std::span<const uint8_t> data) const = 0;
    virtual std::vector<uint8_t> dump(const ShaderReflection& reflection) const = 0;
};

class JsonShaderReflectionBackend : public IShaderReflectionBackend
{
  public:
    ShaderReflection parse(std::span<const uint8_t> data) const override
    {
        ShaderReflection reflection{};

        const nlohmann::json json_data = nlohmann::json::parse(data);
        parse_parameters(json_data["parameters"], reflection);
        parse_push_constants(json_data["push_constants"], reflection);
        parse_inputs_outputs(json_data["inputs"], true, reflection);
        parse_inputs_outputs(json_data["outputs"], false, reflection);

        return reflection;
    }

    std::vector<uint8_t> dump(const ShaderReflection& reflection) const override
    {
        nlohmann::json output_json;

        constexpr const char* RESOURCE_TYPE_KEY = "resource_type";
        constexpr const char* ACCESS_TYPE_KEY = "access_type";
        constexpr const char* BINDING_INFO_KEY = "binding_info";

        nlohmann::json json_parameters;
        for (const ShaderResource& resource : reflection.get_resources())
        {
            nlohmann::json json_parameter;
            json_parameter["name"] = resource.name;

            json_parameter[BINDING_INFO_KEY] = {
                {"set", resource.binding_info.set},
                {"binding", resource.binding_info.binding},
            };

            json_parameter["count"] = resource.count;

            if (std::holds_alternative<ShaderResourceTexture>(resource.value))
            {
                const ShaderResourceTexture& texture = std::get<ShaderResourceTexture>(resource.value);

                json_parameter[RESOURCE_TYPE_KEY] = "texture";
                json_parameter[ACCESS_TYPE_KEY] = static_cast<uint32_t>(texture.access);
            }
            else if (std::holds_alternative<ShaderResourceTextureCube>(resource.value))
            {
                json_parameter[RESOURCE_TYPE_KEY] = "texture_cube";
            }
            else if (std::holds_alternative<ShaderResourceStructuredBuffer>(resource.value))
            {
                const ShaderResourceStructuredBuffer& structured_buffer =
                    std::get<ShaderResourceStructuredBuffer>(resource.value);

                json_parameter[RESOURCE_TYPE_KEY] = "structured_buffer";
                json_parameter[ACCESS_TYPE_KEY] = static_cast<uint32_t>(structured_buffer.access);
            }
            else if (std::holds_alternative<ShaderResourceByteAddressBuffer>(resource.value))
            {
                const ShaderResourceByteAddressBuffer& structured_buffer =
                    std::get<ShaderResourceByteAddressBuffer>(resource.value);

                json_parameter[RESOURCE_TYPE_KEY] = "byte_address_buffer";
                json_parameter[ACCESS_TYPE_KEY] = static_cast<uint32_t>(structured_buffer.access);
            }
            else if (std::holds_alternative<ShaderResourceConstantBuffer>(resource.value))
            {
                const ShaderResourceConstantBuffer& constant_buffer =
                    std::get<ShaderResourceConstantBuffer>(resource.value);

                json_parameter[RESOURCE_TYPE_KEY] = "constant_buffer";
                json_parameter["total_size"] = constant_buffer.total_size;

                nlohmann::json json_members;
                for (const ShaderPrimitive& member : constant_buffer.members)
                {
                    nlohmann::json json_member;
                    json_member["name"] = member.name;
                    json_member["type"] = static_cast<uint32_t>(member.type);

                    json_members.push_back(json_member);
                }

                json_parameter["members"] = json_members;
            }
            else if (std::holds_alternative<ShaderResourceSamplerState>(resource.value))
            {
                json_parameter[RESOURCE_TYPE_KEY] = "sampler_state";
            }
            else if (std::holds_alternative<ShaderResourceAccelerationStructure>(resource.value))
            {
                json_parameter[RESOURCE_TYPE_KEY] = "acceleration_structure";
            }
            else
            {
                MIZU_UNREACHABLE("Not implemented or invalid type");
            }

            json_parameters.push_back(json_parameter);
        }

        nlohmann::json json_push_constants;
        for (const ShaderPushConstant& constant : reflection.get_push_constants())
        {
            nlohmann::json json_push_constant;

            json_push_constant["name"] = constant.name;
            json_push_constant["binding_info"] = {
                {"set", constant.binding_info.set},
                {"binding", constant.binding_info.binding},
            };
            json_push_constant["size"] = constant.size;

            json_push_constants.push_back(json_push_constant);
        }

        nlohmann::json json_inputs;
        for (const ShaderInputOutput& input : reflection.get_inputs())
        {
            nlohmann::json json_input;

            json_input["semantic_name"] = input.semantic_name;
            json_input["semantic_index"] = input.semantic_index;
            json_input["location"] = input.location;
            json_input["primitive"] = {
                {"name", input.primitive.name}, {"type", static_cast<uint32_t>(input.primitive.type)}};

            json_inputs.push_back(json_input);
        }

        nlohmann::json json_outputs;
        for (const ShaderInputOutput& output : reflection.get_outputs())
        {
            nlohmann::json json_output;

            json_output["semantic_name"] = output.semantic_name;
            json_output["semantic_index"] = output.semantic_index;
            json_output["location"] = output.location;
            json_output["primitive"] = {
                {"name", output.primitive.name}, {"type", static_cast<uint32_t>(output.primitive.type)}};

            json_outputs.push_back(json_output);
        }

        output_json["parameters"] = json_parameters;
        output_json["push_constants"] = json_push_constants;
        output_json["inputs"] = json_inputs;
        output_json["outputs"] = json_outputs;

        const std::string json_dump = output_json.dump(4);
        return std::vector<uint8_t>(json_dump.begin(), json_dump.end());
    }

  private:
    void parse_parameters(const nlohmann::json& json_parameters, ShaderReflection& reflection) const
    {
        for (const nlohmann::json& json_parameter : json_parameters)
        {
            ShaderResource resource{};
            resource.name = json_parameter["name"].get<std::string>();
            resource.binding_info = parse_binding_info(json_parameter["binding_info"]);
            resource.count = json_parameter["count"].get<uint32_t>();

            const std::string_view resource_type = json_parameter["resource_type"].get<std::string_view>();
            if (resource_type == "texture")
            {
                ShaderResourceTexture texture{};
                texture.access = static_cast<ShaderResourceAccessType>(json_parameter["access_type"].get<uint32_t>());

                resource.value = texture;
            }
            else if (resource_type == "texture_cube")
            {
                resource.value = ShaderResourceTextureCube{};
            }
            else if (resource_type == "structured_buffer")
            {
                ShaderResourceStructuredBuffer structured_buffer{};
                structured_buffer.access =
                    static_cast<ShaderResourceAccessType>(json_parameter["access_type"].get<uint32_t>());

                resource.value = structured_buffer;
            }
            else if (resource_type == "byte_address_buffer")
            {
                ShaderResourceByteAddressBuffer byte_address_buffer{};
                byte_address_buffer.access =
                    static_cast<ShaderResourceAccessType>(json_parameter["access_type"].get<uint32_t>());

                resource.value = byte_address_buffer;
            }
            else if (resource_type == "constant_buffer")
            {
                ShaderResourceConstantBuffer constant_buffer{};
                constant_buffer.total_size = json_parameter["total_size"].get<size_t>();

                for (const nlohmann::json& json_member : json_parameter["members"])
                {
                    const ShaderPrimitive member = parse_primitive(json_member);
                    constant_buffer.members.push_back(member);
                }

                resource.value = constant_buffer;
            }
            else if (resource_type == "sampler_state")
            {
                resource.value = ShaderResourceSamplerState{};
            }
            else if (resource_type == "acceleration_structure")
            {
                resource.value = ShaderResourceAccelerationStructure{};
            }
            else
            {
                MIZU_UNREACHABLE("Invalid resource_type or not implemented");
            }

            reflection.add_resource(resource);
        }
    }

    void parse_push_constants(const nlohmann::json& json_push_constants, ShaderReflection& reflection) const
    {
        for (const nlohmann::json& json_push_constant : json_push_constants)
        {
            ShaderPushConstant push_constant{};
            push_constant.name = json_push_constant["name"].get<std::string>();
            push_constant.binding_info = ShaderBindingInfo{
                .set = json_push_constant["binding_info"]["set"].get<uint32_t>(),
                .binding = json_push_constant["binding_info"]["binding"].get<uint32_t>(),
            };
            push_constant.size = json_push_constant["size"].get<uint32_t>();

            reflection.add_push_constant(push_constant);
        }
    }

    void parse_inputs_outputs(const nlohmann::json& json_inputs_outputs, bool is_input, ShaderReflection& reflection)
        const
    {
        for (const nlohmann::json& json_input_output : json_inputs_outputs)
        {
            ShaderInputOutput io{};
            io.location = json_input_output["location"].get<uint32_t>();
            io.semantic_name = json_input_output["semantic_name"].get<std::string>();
            io.semantic_index = json_input_output["semantic_index"].get<uint32_t>();
            io.primitive = parse_primitive(json_input_output["primitive"]);

            if (is_input)
            {
                reflection.add_input(io);
            }
            else
            {
                reflection.add_output(io);
            }
        }
    }

    ShaderPrimitive parse_primitive(const nlohmann::json& json_primitive) const
    {
        ShaderPrimitive primitive{};
        primitive.name = json_primitive["name"].get<std::string>();
        primitive.type = static_cast<ShaderPrimitiveType::Type>(json_primitive["type"].get<uint32_t>());

        return primitive;
    }

    ShaderBindingInfo parse_binding_info(const nlohmann::json& json_binding_info) const
    {
        return ShaderBindingInfo{
            .set = json_binding_info["set"].get<uint32_t>(),
            .binding = json_binding_info["binding"].get<uint32_t>(),
        };
    }
};

IShaderReflectionBackend& get_shader_reflection_backend()
{
    static JsonShaderReflectionBackend backend{};
    return backend;
}

} // namespace

ShaderReflection ShaderReflection::parse(std::span<const uint8_t> data)
{
    IShaderReflectionBackend& backend = get_shader_reflection_backend();
    return backend.parse(data);
}

std::vector<uint8_t> ShaderReflection::dump() const
{
    IShaderReflectionBackend& backend = get_shader_reflection_backend();
    return backend.dump(*this);
}

void ShaderReflection::add_input(ShaderInputOutput input)
{
    m_inputs.push_back(std::move(input));
}

void ShaderReflection::add_output(ShaderInputOutput output)
{
    m_outputs.push_back(std::move(output));
}

void ShaderReflection::add_resource(ShaderResource resource)
{
    m_resources.push_back(std::move(resource));
}

void ShaderReflection::add_push_constant(ShaderPushConstant push_constant)
{
    m_push_constants.push_back(std::move(push_constant));
}

} // namespace Mizu
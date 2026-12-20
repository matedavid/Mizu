#include "core/window.h"

#if MIZU_PLATFORM_WINDOWS && MIZU_RENDER_CORE_DX12_ENABLED
// Need this because glfw3.h defines APIENTRY
#include <Windows.h>
#endif

#if MIZU_RENDER_CORE_VULKAN_ENABLED
#define GLFW_INCLUDE_VULKAN
#endif
#include <GLFW/glfw3.h>

#if MIZU_RENDER_CORE_DX12_ENABLED

#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

#endif

#include "base/debug/assert.h"
#include "render_core/rhi/device.h"

namespace Mizu
{

Window::Window(std::string_view title, uint32_t width, uint32_t height, GraphicsApi graphics_api)
    : m_graphics_api(graphics_api)
{
    const int32_t result = glfwInit();
    MIZU_VERIFY(result, "Failed to initialize GLFW");

    // m_graphics_api == GraphicsApi::Vulkan -> glfwVulkanSupported()
    MIZU_VERIFY(m_graphics_api != GraphicsApi::Vulkan || glfwVulkanSupported(), "GLFW does not support Vulkan");

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

    m_window =
        glfwCreateWindow(static_cast<int32_t>(width), static_cast<int32_t>(height), title.data(), nullptr, nullptr);

    int32_t framebuffer_width, framebuffer_height;
    glfwGetFramebufferSize(m_window, &framebuffer_width, &framebuffer_height);

    int32_t window_width, window_height;
    glfwGetWindowSize(m_window, &window_width, &window_height);

    m_data.framebuffer_width = static_cast<uint32_t>(framebuffer_width);
    m_data.framebuffer_height = static_cast<uint32_t>(framebuffer_height);
    m_data.window_width = static_cast<uint32_t>(window_width);
    m_data.window_height = static_cast<uint32_t>(window_height);
    m_data.mouse_position = glm::vec2(0.0f);
    m_data.mouse_change = glm::vec2(0.0f);
    m_data.scroll_change = glm::vec2(0.0f);
    m_data.event_callback = [&](Event& event) {
        on_event(event);
    };

    glfwSetWindowUserPointer(m_window, &m_data);

    //
    // Window events
    //

    // Framebuffer resize event
    glfwSetFramebufferSizeCallback(m_window, [](GLFWwindow* window, int32_t w, int32_t h) {
        auto* data = static_cast<WindowData*>(glfwGetWindowUserPointer(window));
        data->framebuffer_width = static_cast<uint32_t>(w);
        data->framebuffer_height = static_cast<uint32_t>(h);

        int32_t window_width_local, window_height_local;
        glfwGetWindowSize(window, &window_width_local, &window_height_local);
        data->window_width = static_cast<uint32_t>(window_width_local);
        data->window_height = static_cast<uint32_t>(window_height_local);

        WindowResizedEvent event(data->framebuffer_width, data->framebuffer_height);
        data->event_callback(event);
    });

    // Mouse events
    glfwSetCursorPosCallback(m_window, [](GLFWwindow* window, double xpos, double ypos) {
        auto* data = static_cast<WindowData*>(glfwGetWindowUserPointer(window));

        const glm::vec2 pos = glm::vec2(xpos, ypos);
        data->mouse_change = pos - data->mouse_position;
        data->mouse_position = pos;

        MouseMovedEvent event(xpos, ypos, data->mouse_change);
        data->event_callback(event);
    });

    // Mouse button events
    glfwSetMouseButtonCallback(m_window, [](GLFWwindow* window, int32_t button, int32_t action, int32_t mods) {
        const auto* data = static_cast<WindowData*>(glfwGetWindowUserPointer(window));

        const MouseButton mouse_button = static_cast<MouseButton>(button);
        const ModifierKeyBits mods_bits = static_cast<ModifierKeyBits>(mods);

        if (action == GLFW_PRESS)
        {
            MousePressedEvent event(mouse_button, mods_bits);
            data->event_callback(event);
        }
        else if (action == GLFW_RELEASE)
        {
            MouseReleasedEvent event(mouse_button, mods_bits);
            data->event_callback(event);
        }
    });

    // Scroll event
    glfwSetScrollCallback(m_window, [](GLFWwindow* window, double xoffset, double yoffset) {
        auto* data = static_cast<WindowData*>(glfwGetWindowUserPointer(window));

        data->scroll_change = glm::vec2(xoffset, yoffset);

        MouseScrolledEvent event(xoffset, yoffset);
        data->event_callback(event);
    });

    // Keyboard events
    glfwSetKeyCallback(m_window, [](GLFWwindow* window, int32_t _key, int32_t scancode, int32_t action, int32_t mods) {
        const auto* data = static_cast<WindowData*>(glfwGetWindowUserPointer(window));

        const Key key = static_cast<Key>(_key);
        const ModifierKeyBits mods_bits = static_cast<ModifierKeyBits>(mods);

        if (action == GLFW_PRESS)
        {
            KeyPressedEvent event(key, scancode, mods_bits);
            data->event_callback(event);
        }
        else if (action == GLFW_RELEASE)
        {
            KeyReleasedEvent event(key, scancode, mods_bits);
            data->event_callback(event);
        }
        else if (action == GLFW_REPEAT)
        {
            KeyRepeatEvent event(key, scancode, mods_bits);
            data->event_callback(event);
        }
    });
}

Window::~Window()
{
    glfwDestroyWindow(m_window);
    glfwTerminate();
}

void Window::update()
{
    poll_events();
}

void Window::poll_events()
{
    m_data.mouse_change = glm::vec2(0.0f);
    m_data.scroll_change = glm::vec2(0.0f);
    glfwPollEvents();
}

bool Window::should_close() const
{
    return glfwWindowShouldClose(m_window);
}

double Window::get_current_time() const
{
    return glfwGetTime();
}

void Window::add_event_callback_func(std::function<void(Event&)> func)
{
    m_event_callback_funcs.push_back(std::move(func));
}

#if MIZU_RENDER_CORE_VULKAN_ENABLED

std::vector<const char*> Window::get_vulkan_instance_extensions()
{
    uint32_t number_extensions = 0;
    const auto& glfw_extensions = glfwGetRequiredInstanceExtensions(&number_extensions);

    std::vector<const char*> extensions{};
    for (uint32_t i = 0; i < number_extensions; ++i)
    {
        extensions.push_back(glfw_extensions[i]);
    }

    return extensions;
}

void Window::create_vulkan_surface(VkInstance_T* instance, VkSurfaceKHR_T*& surface) const
{
    [[maybe_unused]] const VkResult result = glfwCreateWindowSurface(instance, m_window, nullptr, &surface);
    MIZU_ASSERT(result == VK_SUCCESS, "Failed to create vulkan window surface");
}

#endif

#if MIZU_RENDER_CORE_DX12_ENABLED

void* Window::create_dx12_window_handle() const
{
    return (void*)glfwGetWin32Window(m_window);
}

#endif

void Window::on_event(Event& event)
{
    for (const auto& func : m_event_callback_funcs)
    {
        func(event);
    }
}

} // namespace Mizu

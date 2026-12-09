project(Test.RenderTests)

add_executable(${PROJECT_NAME})

mizu_configure_module(${PROJECT_NAME})

file(GLOB_RECURSE render_test_sources
    LIST_DIRECTORIES false
    RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    "runner/*.cpp"
    "tests/*.cpp"
)

target_sources(${PROJECT_NAME} PRIVATE ${render_test_sources})

target_sources(${PROJECT_NAME}
    PRIVATE
        FILE_SET private_headers
            TYPE HEADERS
            BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/
            FILES
                runner/render_test.h
                runner/render_tests_registry.h
                runner/render_tests_runner.h
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    Engine.Base
    Engine.RenderCore
    Engine.Asset
    Engine.Shader
    Engine.Render
    Engine.Core
    mizu_stb
    nlohmann_json::nlohmann_json
)

target_compile_definitions(${PROJECT_NAME} PRIVATE MIZU_RENDER_TESTS_REFERENCE_IMAGES_PATH="${CMAKE_CURRENT_SOURCE_DIR}/references")

# Pipeline
mizu_add_asset_pipeline_target(
    TARGET Test.RenderTests
    DISPLAY_NAME "Render Tests"
)

mizu_add_shader_module(Test.RenderTests.ShaderModule)
target_sources(Test.RenderTests.ShaderModule
    PRIVATE
        pipeline/render_tests_shader_provider.cpp

    PUBLIC
        FILE_SET public_headers
            TYPE HEADERS
            BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/pipeline/
            FILES
                pipeline/render_tests.pipeline/hello_triangle_shaders.h
                pipeline/render_tests.pipeline/plasma_shaders.h
                pipeline/render_tests.pipeline/render_test_shaders.h
                pipeline/render_tests.pipeline/simple_rtx_shaders.h
)

set(RENDER_TESTS_SHADERS_SOURCE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
target_compile_definitions(Test.RenderTests.ShaderModule PRIVATE RENDER_TESTS_SHADERS_SOURCE_PATH="${RENDER_TESTS_SHADERS_SOURCE_PATH}")

target_link_libraries(${PROJECT_NAME} PUBLIC Test.RenderTests.ShaderModule)
mizu_attach_shader_module(Test.RenderTests.Pipeline Test.RenderTests.ShaderModule)
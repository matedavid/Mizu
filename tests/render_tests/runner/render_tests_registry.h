#pragma once

#include <span>
#include <vector>

#include "base/utils/static_init.h"

#include "runner/render_test.h"

class RenderTestsRegistry
{
  public:
    ~RenderTestsRegistry();

    static RenderTestsRegistry& get();

    void register_render_test(RenderTest* test);
    std::span<RenderTest*> get_render_tests();

  private:
    std::vector<RenderTest*> m_render_tests;
};

#define REGISTER_RENDER_TEST(_test_class) \
    MIZU_STATIC_INIT(_test_class, []() { RenderTestsRegistry::get().register_render_test(new _test_class{}); })

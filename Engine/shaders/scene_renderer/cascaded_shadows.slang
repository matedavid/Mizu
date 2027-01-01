#ifndef SCENE_RENDERER_CASCADED_SHADOWS
#define SCENE_RENDERER_CASCADED_SHADOWS

struct CascadedShadowInfo
{
    uint32_t num_cascades;
    uint32_t num_lights;
};

uint32_t get_cascade_idx(float position_vs_z, StructuredBuffer<float> cascade_splits, uint32_t num_cascades)
{
    uint32_t cascade_idx = 0;
    for (uint32_t i = 0; i < num_cascades - 1; ++i)
    {
        if (position_vs_z < cascade_splits[i])
        {
            cascade_idx = i + 1;
        }
    }

    return cascade_idx;
}

#endif

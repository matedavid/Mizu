#pragma once

#include "mizu_base_module.h"

namespace Mizu
{

struct LibraryHandle
{
    void* handle = nullptr;

    bool is_valid() const { return handle != nullptr; }
};

MIZU_BASE_API LibraryHandle load_library(const char* path);
MIZU_BASE_API void free_library(LibraryHandle handle);
MIZU_BASE_API void* get_proc_address(LibraryHandle handle, const char* proc_name);

template <typename FuncT>
FuncT get_proc_address(LibraryHandle handle, const char* proc_name)
{
    return reinterpret_cast<FuncT>(get_proc_address(handle, proc_name));
}

} // namespace Mizu
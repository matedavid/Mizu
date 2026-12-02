#include "base/platform/library.h"

#include "base/debug/assert.h"

#if MIZU_PLATFORM_WINDOWS

#include <windows.h>

// Undefine near and far macro definitions from Windows
#undef near
#undef far

#elif MIZU_PLATFORM_UNIX

#include <dlfcn.h>

#else
#error "Unsupported platform"
#endif

namespace Mizu
{

LibraryHandle load_library(const char* path)
{
    void* handle = nullptr;

#if MIZU_PLATFORM_WINDOWS
    HMODULE module = LoadLibraryA(path);
    handle = reinterpret_cast<void*>(module);
#elif MIZU_PLATFORM_UNIX
    handle = dlopen(path, RTLD_NOW);
#endif

    return LibraryHandle{
        .handle = handle,
    };
}

void free_library(LibraryHandle handle)
{
    MIZU_ASSERT(handle.handle != nullptr, "Invalid library handle");

#if MIZU_PLATFORM_WINDOWS
    HMODULE module = reinterpret_cast<HMODULE>(handle.handle);
    FreeLibrary(module);
#elif MIZU_PLATFORM_UNIX
    dlclose(handle.handle);
#endif
}

void* get_proc_address(LibraryHandle handle, const char* proc_name)
{
    MIZU_ASSERT(handle.handle != nullptr, "Invalid library handle");

    void* proc_address = nullptr;
#if MIZU_PLATFORM_WINDOWS
    HMODULE module = reinterpret_cast<HMODULE>(handle.handle);
    proc_address = reinterpret_cast<void*>(GetProcAddress(module, proc_name));
#elif MIZU_PLATFORM_UNIX
    proc_address = dlsym(handle.handle, proc_name);
#endif

    return proc_address;
}

} // namespace Mizu
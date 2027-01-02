#pragma once

// What the devices over a handle of the system share: the type of the handle, the tag that says
// the device takes a handle of the caller, and the access that a device has to it.

namespace jio
{
    /// The handle of the system: a file descriptor, or a HANDLE (void *, so that no header of the
    /// system is needed).
#if defined(_WIN32)
    using native_handle_type = void *;
#else
    using native_handle_type = int;
#endif

    /// Tells that the device takes the handle, and closes it.
    struct adopt_t
    {
        explicit adopt_t() = default;
    };
    inline constexpr adopt_t adopt{};

    namespace detail
    {
        enum class file_access
        {
            read,
            write,
            read_write
        };
    } // namespace detail
} // namespace jio

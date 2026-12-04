#pragma once
#include <cstdint>
#include <expected>

enum class ErrorCode : uint8_t {
    Ok,
    InvalidArgument,
    InvalidAlignment,
    OutOfMemory,
    Overflow,
    SystemError,
    PermissionDenied,
    Empty,
    Full
};

template<typename T>
using Result = std::expected<T, ErrorCode>;
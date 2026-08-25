#pragma once

#include <memory>

namespace wd {

template <typename T>
struct MediaDeleter {
    void operator()(T* object) const
    {
        delete object;
    }
};

template <typename T>
using MediaPtr = std::unique_ptr<T, MediaDeleter<T>>;

}  // namespace wd

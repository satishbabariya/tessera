/*************************************************************************
 *
 * Copyright 2026 The Tessera Authors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 **************************************************************************/

#ifndef TESSERA_TEST_C_HELPERS_HPP
#define TESSERA_TEST_C_HELPERS_HPP

#include <tessera/tessera.h>

#include <catch2/catch_all.hpp>

#include <functional>
#include <string>
#include <vector>

namespace tessera::c_test {

/// A handle that is released at the end of the scope.
template <typename T>
class Owned {
public:
    Owned() = default;
    explicit Owned(T* handle)
        : m_handle(handle)
    {
    }
    Owned(Owned&& other) noexcept
        : m_handle(std::exchange(other.m_handle, nullptr))
    {
    }
    Owned& operator=(Owned&& other) noexcept
    {
        std::swap(m_handle, other.m_handle);
        return *this;
    }
    ~Owned()
    {
        tessera_release(m_handle);
    }
    operator T*() const
    {
        return m_handle;
    }
    /// For an out parameter.
    T** out()
    {
        reset();
        return &m_handle;
    }
    void reset()
    {
        tessera_release(std::exchange(m_handle, nullptr));
    }

private:
    T* m_handle = nullptr;
};

inline std::string str(tessera_string_t string)
{
    return std::string(string.data, string.size);
}

inline std::string str(const tessera_value_t& value)
{
    REQUIRE(value.type == TESSERA_VALUE_STRING);
    return str(value.as.string);
}

inline int64_t integer(const tessera_value_t& value)
{
    REQUIRE(value.type == TESSERA_VALUE_INT);
    return value.as.integer;
}

/// A change callback that calls a function, and counts how often it was freed.
struct Observer {
    std::function<void(const tessera_changes_t*)> function;
    int calls = 0;
    int freed = 0;

    static void call(void* userdata, const tessera_changes_t* changes)
    {
        auto& self = *static_cast<Observer*>(userdata);
        ++self.calls;
        if (self.function)
            self.function(changes);
    }
    static void free(void* userdata)
    {
        ++static_cast<Observer*>(userdata)->freed;
    }
};

} // namespace tessera::c_test

#define REQUIRE_OK(call)                                                                                             \
    do {                                                                                                             \
        auto error_of_call = (call);                                                                                 \
        INFO(#call << ": " << tessera_last_error_message());                                                         \
        REQUIRE(error_of_call == TESSERA_ERR_NONE);                                                                  \
    } while (0)

#define CHECK_ERROR(call, expected)                                                                                  \
    do {                                                                                                             \
        auto error_of_call = (call);                                                                                 \
        INFO(#call << ": " << tessera_error_name(error_of_call) << ": " << tessera_last_error_message());            \
        CHECK(error_of_call == expected);                                                                            \
    } while (0)

#endif // TESSERA_TEST_C_HELPERS_HPP

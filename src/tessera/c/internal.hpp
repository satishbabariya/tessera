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

#ifndef TESSERA_C_INTERNAL_HPP
#define TESSERA_C_INTERNAL_HPP

#include <tessera/tessera.h>

#include <tessera/object-store/database.hpp>
#include <tessera/object-store/dictionary.hpp>
#include <tessera/object-store/list.hpp>
#include <tessera/object-store/object.hpp>
#include <tessera/object-store/results.hpp>
#include <tessera/object-store/set.hpp>
#include <tessera/object-store/thread_safe_reference.hpp>
#include <tessera/object-store/util/scheduler.hpp>

#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace tessera::c {
/// Not named Handle, and TokenUser is not written without its namespace, as macOS and Windows have those names too.
/// Every handle derives from this, and from this first: tessera_release() has only a void*, which must be a
/// HandleBase*.
struct HandleBase {
    HandleBase() = default;
    HandleBase(const HandleBase&) = delete;
    HandleBase& operator=(const HandleBase&) = delete;
    virtual ~HandleBase() = default;
};

/// Remember the exception that is being handled for tessera_last_error_message().
tessera_errno_e set_last_error() noexcept;

/// Run `function`, and turn an exception into an error code. Everything that can throw goes through this.
template <typename Function>
tessera_errno_e guard(Function&& function) noexcept
{
    try {
        function();
        return TESSERA_ERR_NONE;
    }
    catch (...) {
        return set_last_error();
    }
}

[[noreturn]] void throw_null_argument(const char* name);

/// What `pointer` points to, or an error if it is NULL.
template <typename T>
T& deref(T* pointer, const char* name)
{
    if (!pointer)
        throw_null_argument(name);
    return *pointer;
}
#define TESSERA_C_DEREF(pointer) ::tessera::c::deref(pointer, #pointer)

inline const char* check_string(const char* string, const char* name)
{
    return &deref(string, name);
}
#define TESSERA_C_STRING(string) ::tessera::c::check_string(string, #string)

/// The userdata of a callback, which is freed with the last copy of the callback. It must be the first thing that a
/// function makes, so that it is also freed if that function fails.
class Userdata {
public:
    Userdata(void* userdata, tessera_free_userdata_func_t free_userdata)
        : m_userdata(make(userdata, free_userdata))
    {
    }
    void* get() const noexcept
    {
        return m_userdata.get();
    }

private:
    std::shared_ptr<void> m_userdata;

    static std::shared_ptr<void> make(void* userdata, tessera_free_userdata_func_t free_userdata)
    {
        // If this throws, it calls the deleter
        return std::shared_ptr<void>(userdata, [free_userdata](void* userdata) {
            if (free_userdata)
                free_userdata(userdata);
        });
    }
};

class Scheduler : public util::Scheduler {
public:
    /// Belongs to the calling thread, and notifies nobody.
    Scheduler();
    Scheduler(tessera_scheduler_notify_func_t, tessera_scheduler_is_on_thread_func_t, Userdata);

    /// Do the work that is waiting now. If some of it throws, the rest is still done.
    void run();

    void invoke(util::UniqueFunction<void()>&&) override;
    bool is_on_thread() const noexcept override;
    bool is_same_as(const util::Scheduler* other) const noexcept override;
    bool can_invoke() const noexcept override;

private:
    const tessera_scheduler_notify_func_t m_notify = nullptr;
    const tessera_scheduler_is_on_thread_func_t m_is_on_thread = nullptr;
    const Userdata m_userdata{nullptr, nullptr};
    const std::thread::id m_thread = std::this_thread::get_id();

    std::mutex m_mutex;
    std::vector<util::UniqueFunction<void()>> m_work;
};

/// The value, which still points to the memory of the caller.
Mixed from_c(const tessera_value_t&);
StringData from_c(tessera_string_t);

/// `target` is the class that links are to, if the value has only an object key.
tessera_value_t to_c(const Mixed&, TableKey target = {});
tessera_string_t to_c(StringData) noexcept;

/// Memory for tessera_free().
char* copy_string(const std::string&);

/// Check the thread, and that the database is open. With `Write`, also that there is a write transaction.
enum class Access { Read, Write };
void check_database(const Database&, Access = Access::Read);

/// check_database(), and that the class is in the schema.
const ObjectSchema& check_class(Database&, tessera_class_key_t);

/// The column of the backlinks that a linking objects property has. That is the key of the property in this
/// interface, as the schema has none.
ColKey linking_objects_key(const Group&, const Property&);

/// `frozen` must be a frozen database of the same file as `source`.
const std::shared_ptr<Database>& check_frozen(const Database& source, const tessera_database_t* frozen);

/// Core leaves it to its callers to check if a value can be written to a column, or be searched for in it.
void check_assignable(const Table&, ColKey, const Mixed&);
bool is_searchable(const Table&, ColKey, const Mixed&);

/// NULL if there is no such object any more.
tessera_object_t* new_object(const std::shared_ptr<Database>&, const Obj&);
tessera_object_t* new_object(const std::shared_ptr<Database>&, ObjLink);

template <typename Collection>
void check_collection(const Collection& collection, Access access = Access::Read)
{
    check_database(*collection.get_database(), access);
    collection.verify_attached();
}

} // namespace tessera::c

struct tessera_config : tessera::c::HandleBase {
    tessera::DatabaseConfig config;
};

struct tessera_database : tessera::c::HandleBase {
    explicit tessera_database(tessera::SharedDatabase database)
        : database(std::move(database))
    {
    }
    const tessera::SharedDatabase database;
};

struct tessera_schema : tessera::c::HandleBase {
    std::vector<tessera::ObjectSchema> classes;
};

struct tessera_scheduler : tessera::c::HandleBase {
    std::shared_ptr<tessera::c::Scheduler> scheduler;
};

// Destroying one of the accessors below also stops the notifications that were registered on it. A subscription
// shares it with the handle, so that the one can be released before the other.

struct tessera_object : tessera::c::HandleBase {
    explicit tessera_object(tessera::Object object)
        : shared(std::make_shared<tessera::Object>(std::move(object)))
        , object(*shared)
    {
    }
    const std::shared_ptr<tessera::Object> shared;
    tessera::Object& object;
};

struct tessera_list : tessera::c::HandleBase {
    explicit tessera_list(tessera::List list)
        : shared(std::make_shared<tessera::List>(std::move(list)))
        , collection(*shared)
    {
    }
    const std::shared_ptr<tessera::List> shared;
    tessera::List& collection;
};

struct tessera_set : tessera::c::HandleBase {
    explicit tessera_set(tessera::object_store::Set set)
        : shared(std::make_shared<tessera::object_store::Set>(std::move(set)))
        , collection(*shared)
    {
    }
    const std::shared_ptr<tessera::object_store::Set> shared;
    tessera::object_store::Set& collection;
};

struct tessera_dictionary : tessera::c::HandleBase {
    explicit tessera_dictionary(tessera::object_store::Dictionary dictionary)
        : shared(std::make_shared<tessera::object_store::Dictionary>(std::move(dictionary)))
        , collection(*shared)
    {
    }
    const std::shared_ptr<tessera::object_store::Dictionary> shared;
    tessera::object_store::Dictionary& collection;
};

struct tessera_results : tessera::c::HandleBase {
    explicit tessera_results(tessera::Results results)
        : shared(std::make_shared<tessera::Results>(std::move(results)))
        , results(*shared)
    {
    }
    const std::shared_ptr<tessera::Results> shared;
    tessera::Results& results;
};

struct tessera_reference : tessera::c::HandleBase {
    tessera_reference(tessera::ThreadSafeReference reference, std::string path)
        : reference(std::move(reference))
        , path(std::move(path))
    {
    }
    tessera::ThreadSafeReference reference;
    /// Of the file that it is about
    const std::string path;
};

struct tessera_subscription : tessera::c::HandleBase {
    /// `source` is what the token is for. It is kept until after the token has stopped the notifications.
    tessera_subscription(std::shared_ptr<const void> source, tessera::NotificationToken token)
        : m_stop([source = std::move(source), token = std::move(token)]() mutable {
            token.unregister();
            source.reset();
        })
    {
    }
    explicit tessera_subscription(tessera::util::UniqueFunction<void()> stop)
        : m_stop(std::move(stop))
    {
    }
    ~tessera_subscription() override
    {
        m_stop();
    }

private:
    tessera::util::UniqueFunction<void()> m_stop;
};

#endif // TESSERA_C_INTERNAL_HPP

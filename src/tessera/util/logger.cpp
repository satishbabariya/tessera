/*************************************************************************
 *
 * Copyright 2016 Realm Inc.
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

#include <tessera/exceptions.hpp>
#include <tessera/util/logger.hpp>

#include <iostream>
#include <mutex>
#include <map>

namespace tessera::util {

namespace {
auto& s_logger_mutex = *new std::mutex;
auto& s_stderr_logger_mutex = *new std::mutex;
std::shared_ptr<util::Logger> s_default_logger;
} // anonymous namespace

size_t LogCategory::s_next_index = 0;
static std::map<std::string_view, LogCategory*> log_category_map;

// Tessera: the root log category. Every category path is rooted here, so
// users filtering logs write "Tessera.Storage.Transaction" and so on. This
// is user-facing API and the rename is deliberate.
LogCategory LogCategory::database("Tessera", nullptr);
LogCategory LogCategory::storage("Storage", &database);
LogCategory LogCategory::transaction("Transaction", &storage);
LogCategory LogCategory::query("Query", &storage);
LogCategory LogCategory::object("Object", &storage);
LogCategory LogCategory::notification("Notification", &storage);
LogCategory LogCategory::sync("Sync", &database);
LogCategory LogCategory::client("Client", &sync);
LogCategory LogCategory::session("Session", &client);
LogCategory LogCategory::changeset("Changeset", &client);
LogCategory LogCategory::network("Network", &client);
LogCategory LogCategory::reset("Reset", &client);
LogCategory LogCategory::server("Server", &sync);
LogCategory LogCategory::app("App", &database);
LogCategory LogCategory::sdk("SDK", &database);


LogCategory::LogCategory(std::string_view name, LogCategory* parent)
    : m_index(s_next_index++)
    , m_default_level(Logger::Level::info)
{
    if (parent) {
        m_name = parent->get_name() + ".";
        parent->m_children.push_back(this);
    }
    m_name += name;
    log_category_map.emplace(m_name, this);
}

LogCategory& LogCategory::get_category(std::string_view name)
{
    // Tessera: this used map::at, which throws std::out_of_range with the
    // message "map::at: key not found" -- no indication of what was being
    // looked up or what the valid choices are. Category names come from users
    // filtering logs, so a typo aborted the process with an opaque message.
    // During Phase 0b a single stale name crashed two entire test suites before
    // any test ran, twice, and neither failure said which name was at fault.
    auto it = log_category_map.find(name);
    if (it == log_category_map.end()) {
        std::string known;
        for (const auto& [category_name, _] : log_category_map) {
            if (!known.empty())
                known += ", ";
            known += category_name;
        }
        throw InvalidArgument(util::format("Unknown log category '%1'. Known categories are: %2", name, known));
    }
    return *it->second;
}

std::vector<std::string_view> LogCategory::get_category_names()
{
    std::vector<std::string_view> ret;
    ret.reserve(log_category_map.size());
    for (auto& it : log_category_map) {
        ret.push_back(it.second->get_name());
    }
    return ret;
}

void LogCategory::set_default_level_threshold(Level level)
{
    m_default_level.store(level);
    for (auto c : m_children) {
        c->set_default_level_threshold(level);
    }
    std::lock_guard lock(s_logger_mutex);
    if (s_default_logger)
        set_default_level_threshold(s_default_logger.get());
}

LogCategory::Level LogCategory::get_default_level_threshold() const noexcept
{
    return m_default_level.load(std::memory_order_relaxed);
}

void LogCategory::set_level_threshold(Logger* root, Level level) const
{
    root->set_level_threshold(m_index, level);
    for (auto c : m_children) {
        c->set_level_threshold(root, level);
    }
}

void LogCategory::set_default_level_threshold(Logger* root) const
{
    root->set_level_threshold(m_index, m_default_level.load(std::memory_order_relaxed));
    for (auto c : m_children) {
        c->set_default_level_threshold(root);
    }
}

void Logger::set_default_logger(std::shared_ptr<util::Logger> logger) noexcept
{
    std::lock_guard lock(s_logger_mutex);
    s_default_logger = logger;
}

std::shared_ptr<util::Logger>& Logger::get_default_logger() noexcept
{
    std::lock_guard lock(s_logger_mutex);
    if (!s_default_logger) {
        s_default_logger = std::make_shared<StderrLogger>();
    }

    return s_default_logger;
}

const char* Logger::get_level_prefix(Level level) noexcept
{
    switch (level) {
        case Level::off:
            [[fallthrough]];
        case Level::all:
            [[fallthrough]];
        case Level::trace:
            [[fallthrough]];
        case Level::debug:
            [[fallthrough]];
        case Level::detail:
            [[fallthrough]];
        case Level::info:
            break;
        case Level::warn:
            return "WARNING: ";
        case Level::error:
            return "ERROR: ";
        case Level::fatal:
            return "FATAL: ";
    }
    return "";
}

const std::string_view Logger::level_to_string(Level level) noexcept
{
    switch (level) {
        case Logger::Level::all:
            return "all";
        case Logger::Level::trace:
            return "trace";
        case Logger::Level::debug:
            return "debug";
        case Logger::Level::detail:
            return "detail";
        case Logger::Level::info:
            return "info";
        case Logger::Level::warn:
            return "warn";
        case Logger::Level::error:
            return "error";
        case Logger::Level::fatal:
            return "fatal";
        case Logger::Level::off:
            return "off";
    }
    TESSERA_ASSERT(false);
    return "";
}

void StderrLogger::do_log(const LogCategory& cat, Level level, const std::string& message)
{
    std::lock_guard l(s_stderr_logger_mutex);
    // std::cerr is unbuffered, so no need to flush
    std::cerr << cat.get_name() << " - " << get_level_prefix(level) << message << '\n'; // Throws
}

void StreamLogger::do_log(const LogCategory&, Level level, const std::string& message)
{
    m_out << get_level_prefix(level) << message << std::endl; // Throws
}

void ThreadSafeLogger::do_log(const LogCategory& category, Level level, const std::string& message)
{
    LockGuard l(m_mutex);
    Logger::do_log(*m_base_logger_ptr, category, level, message); // Throws
}

void PrefixLogger::do_log(const LogCategory& category, Level level, const std::string& message)
{
    Logger::do_log(m_chained_logger, category, level, m_prefix + message); // Throws
}

void LocalThresholdLogger::do_log(const LogCategory& category, Logger::Level level, std::string const& message)
{
    Logger::do_log(*m_chained_logger, category, level, message); // Throws
}
} // namespace tessera::util

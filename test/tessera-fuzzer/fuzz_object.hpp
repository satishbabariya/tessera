/*************************************************************************
 *
 * Copyright 2022 Realm Inc.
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
#ifndef FUZZ_OBJECT_HPP
#define FUZZ_OBJECT_HPP

#include "util.hpp"
#include <tessera/table_view.hpp>
#include <tessera/object-store/database.hpp>
#include <vector>
#include <fstream>

struct State;
class FuzzLog;
class FuzzObject {
    // list of database operations we support in our fuzzer
public:
    void create_table(tessera::Group& group, FuzzLog& log);
    void remove_table(tessera::Group& group, FuzzLog& lo, State& sg);
    void clear_table(tessera::Group& group, FuzzLog& log, State& s);
    void create_object(tessera::Group& group, FuzzLog& log, State& s);
    void add_column(tessera::Group& group, FuzzLog& log, State& s);
    void remove_column(tessera::Group& group, FuzzLog& log, State& s);
    void rename_column(tessera::Group& group, FuzzLog& log, State& s);
    void add_search_index(tessera::Group& group, FuzzLog& log, State& s);
    void remove_search_index(tessera::Group& group, FuzzLog& log, State& s);
    void add_column_link(tessera::Group& group, FuzzLog& log, State& s);
    void add_column_link_list(tessera::Group& group, FuzzLog& log, State& s);
    void set_obj(tessera::Group& group, FuzzLog& log, State& s);
    void remove_obj(tessera::Group& group, FuzzLog& log, State& s);
    void remove_recursive(tessera::Group& group, FuzzLog& log, State& s);
    void enumerate_column(tessera::Group& group, FuzzLog& log, State& s);
    void get_all_column_names(tessera::Group& group, FuzzLog& log);
    void commit(tessera::SharedDatabase shared_database, FuzzLog& log);
    void rollback(tessera::SharedDatabase shared_database, tessera::Group& group, FuzzLog& log);
    void advance(tessera::SharedDatabase shared_database, FuzzLog& log);
    void close_and_reopen(tessera::SharedDatabase& shared_database, FuzzLog& log,
                          const tessera::Database::Config& config);
    void create_table_view(tessera::Group& group, FuzzLog& log, State& s, std::vector<tessera::TableView>& table_views);
    void check_null(tessera::Group& group, FuzzLog& log, State& s);

    const char* get_encryption_key() const;
    std::string get_current_time_stamp() const;
    unsigned char get_next_token(State&) const;

private:
    tessera::DataType get_type(unsigned char c) const;
    int64_t get_int64(State& s) const;
    int32_t get_int32(State& s) const;
    std::string create_string(size_t length) const;
    std::pair<int64_t, int32_t> get_timestamp_values(State& s) const;
    std::string create_column_name(tessera::DataType t, bool is_list = false);
    std::string create_table_name();

    int m_table_index = 0;
    int m_column_index = 0;
};
#endif

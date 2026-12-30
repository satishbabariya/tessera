////////////////////////////////////////////////////////////////////////////
//
// Copyright 2023 Realm Inc.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
////////////////////////////////////////////////////////////////////////////

#ifndef TESSERA_OS_CLASS_HPP
#define TESSERA_OS_CLASS_HPP

#include <tessera/obj.hpp>
#include "tessera/parser/keypath_mapping.hpp"
#include "tessera/parser/query_parser.hpp"
#include <memory>

namespace tessera {

class ObjectSchema;
class Database;
class Query;

class Class {
public:
    Class(std::shared_ptr<Database> r, const ObjectSchema* object_schema);

    size_t num_objects() const
    {
        return m_table->size();
    }
    bool is_embedded()
    {
        return m_table->is_embedded();
    }
    TableKey get_key() const
    {
        return m_table->get_key();
    }
    ColKey get_column_key(StringData name) const
    {
        return m_table->get_column_key(name);
    }
    std::shared_ptr<Database> get_database() const noexcept
    {
        return m_database;
    }
    TableRef get_table() const noexcept
    {
        return m_table;
    }
    const ObjectSchema& get_schema() const noexcept
    {
        return *m_object_schema;
    }

    Query get_query(const std::string& query_string, query_parser::Arguments& args,
                    const query_parser::KeyPathMapping& mapping) const
    {
        return m_table->query(query_string, args, mapping);
    }


    std::pair<Obj, bool> create_object(Mixed primary_value);
    Obj create_object();
    Obj get_object(Mixed primary_value);

private:
    std::shared_ptr<Database> m_database;
    const ObjectSchema* m_object_schema;
    TableRef m_table;
};

} // namespace tessera

#endif // TESSERA_OS_CLASS_HPP

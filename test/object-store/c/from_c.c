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

/* Compiled as C, so that the header stays usable from it, and called by c_interface.cpp. */

#include <tessera/tessera.h>

#include <string.h>

const char* tessera_test_from_c(const char* path);

#define TRY(call)                                                                                                    \
    do {                                                                                                             \
        if ((call) != TESSERA_ERR_NONE) {                                                                            \
            problem = tessera_last_error_message();                                                                  \
            goto done;                                                                                               \
        }                                                                                                            \
    } while (0)

/* NULL if all went well */
const char* tessera_test_from_c(const char* path)
{
    const char* problem = NULL;
    tessera_schema_t* schema = NULL;
    tessera_config_t* config = NULL;
    tessera_database_t* database = NULL;
    tessera_object_t* object = NULL;
    tessera_results_t* results = NULL;
    tessera_class_key_t person;
    tessera_property_key_t name;
    tessera_value_t value;
    tessera_query_arg_t arg;
    size_t count;

    TRY(tessera_schema_new(&schema));
    TRY(tessera_schema_add_class(schema, "Person", TESSERA_CLASS_TOP_LEVEL));
    TRY(tessera_schema_add_property(schema, "name", TESSERA_PROPERTY_STRING, TESSERA_COLLECTION_NONE,
                                    TESSERA_PROPERTY_DEFAULT, NULL));
    TRY(tessera_config_new(path, &config));
    TRY(tessera_config_set_schema(config, schema, 0));
    TRY(tessera_database_open(config, &database));
    TRY(tessera_database_find_class(database, "Person", &person));
    TRY(tessera_database_find_property(database, person, "name", &name));

    TRY(tessera_database_begin_write(database));
    TRY(tessera_object_create(database, person, &object));
    value = tessera_string_value("Ada");
    TRY(tessera_object_set_value(object, name, &value));
    TRY(tessera_database_commit(database));

    arg.values = &value;
    arg.count = 1;
    arg.is_list = false;
    TRY(tessera_query(database, person, "name == $0", &arg, 1, &results));
    TRY(tessera_results_count(results, &count));
    if (count != 1)
        problem = "The object was not found";
    TRY(tessera_results_get_value(results, 0, &value));
    if (value.type != TESSERA_VALUE_LINK)
        problem = "The value is not a link";
    TRY(tessera_object_get_value(object, name, &value));
    if (value.type != TESSERA_VALUE_STRING || value.as.string.size != 3 ||
        memcmp(value.as.string.data, "Ada", 3) != 0)
        problem = "The name is not the one that was written";

done:
    tessera_release(results);
    tessera_release(object);
    tessera_release(database);
    tessera_release(config);
    tessera_release(schema);
    return problem;
}

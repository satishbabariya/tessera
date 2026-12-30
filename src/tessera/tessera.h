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

#ifndef TESSERA_TESSERA_H
#define TESSERA_TESSERA_H

/**
 * \file tessera.h
 *
 * Tessera for C, and for every language that can call C. The library is
 * tessera-c; docs/c-interface.md is the guide. These rules hold everywhere:
 *
 * Errors. A function that can fail returns a tessera_errno_e, which is
 * TESSERA_ERR_NONE (0) if it worked. tessera_last_error_message() says more. If
 * a function fails, its out parameters are as they were.
 *
 * Handles. A function with an out parameter that is a pointer to a pointer
 * gives you a handle. Free it with tessera_release(). The order does not matter:
 * an object keeps its database alive. A handle that a callback gets as an
 * argument belongs to the library, unless the callback's comment says otherwise.
 *
 * Threads. A database, and everything that came from it, is for the thread
 * that opened it, or for the thread of its scheduler. Other threads get
 * TESSERA_ERR_WRONG_THREAD. Frozen databases, and what comes from them, are for
 * all threads. tessera_release() may be called on any thread, but not while
 * another thread uses the same handle.
 *
 * Strings. Names, paths and queries are zero-terminated UTF-8. Values are a
 * pointer and a size. What you pass in is copied. A string or binary that you
 * get in a tessera_value_t points into the database: copy it before you write
 * to, refresh, close or release that database, or let its scheduler run.
 *
 * Callbacks. Each takes a function, a `userdata` that is passed to it, and a
 * `free_userdata`, which can be NULL. It is called once, on any thread, when the
 * function will not be called again, and also if registering it failed.
 * A callback must not throw, and must not leave with longjmp().
 */

#include <tessera/error_codes.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(TESSERA_C_STATIC)
#define TESSERA_C_EXPORT
#elif defined(_WIN32)
#if defined(TESSERA_C_BUILDING)
#define TESSERA_C_EXPORT __declspec(dllexport)
#else
#define TESSERA_C_EXPORT __declspec(dllimport)
#endif
#else
#define TESSERA_C_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
#define TESSERA_C_API extern "C" TESSERA_C_EXPORT
#else
#define TESSERA_C_API TESSERA_C_EXPORT
#endif

/* ---- Handles ------------------------------------------------------------ */

typedef struct tessera_config tessera_config_t;
typedef struct tessera_database tessera_database_t;
typedef struct tessera_dictionary tessera_dictionary_t;
typedef struct tessera_list tessera_list_t;
typedef struct tessera_object tessera_object_t;
typedef struct tessera_reference tessera_reference_t;
typedef struct tessera_results tessera_results_t;
typedef struct tessera_scheduler tessera_scheduler_t;
typedef struct tessera_schema tessera_schema_t;
typedef struct tessera_set tessera_set_t;
typedef struct tessera_subscription tessera_subscription_t;

/** Free any handle. NULL is allowed. */
TESSERA_C_API void tessera_release(void* handle);

/** Free memory that is not a handle, where a function says so. NULL is allowed. */
TESSERA_C_API void tessera_free(void* memory);

typedef void (*tessera_free_userdata_func_t)(void* userdata);

/* ---- Library ------------------------------------------------------------ */

/** The version of the library, such as "1.0.0". */
TESSERA_C_API const char* tessera_version(void);

/** What went wrong in the last call that failed on this thread. Never NULL. Valid until the next call fails on this
 *  thread. */
TESSERA_C_API const char* tessera_last_error_message(void);

/** The name of an error, such as "WrongThread". Never NULL. */
TESSERA_C_API const char* tessera_error_name(tessera_errno_e error);

/** The kinds of error it is: tessera_error_category_e values, combined with |. */
TESSERA_C_API unsigned tessera_error_categories(tessera_errno_e error);

typedef enum tessera_log_level TESSERA_ENUM_INT {
    TESSERA_LOG_ALL = 0,
    TESSERA_LOG_TRACE = 1,
    TESSERA_LOG_DEBUG = 2,
    TESSERA_LOG_DETAIL = 3,
    TESSERA_LOG_INFO = 4,
    TESSERA_LOG_WARN = 5,
    TESSERA_LOG_ERROR = 6,
    TESSERA_LOG_FATAL = 7,
    TESSERA_LOG_OFF = 8
} tessera_log_level_e;

/** Called on any thread, possibly on several at once. */
typedef void (*tessera_log_func_t)(void* userdata, tessera_log_level_e level, const char* category,
                                   const char* message);

/** Send log messages of `level` and above to `callback`, or to stderr if it is NULL. This affects databases and sync
 *  clients that are created afterwards, so call it first. */
TESSERA_C_API tessera_errno_e tessera_set_logger(tessera_log_level_e level, tessera_log_func_t callback,
                                                 void* userdata, tessera_free_userdata_func_t free_userdata);

/* ---- Values ------------------------------------------------------------- */

/** Identifies a class. It is the same for everyone who has the file open. */
typedef uint32_t tessera_class_key_t;
/** Identifies a property of a class. */
typedef int64_t tessera_property_key_t;
/** Identifies an object of a class, in this file. It can differ in another file that has the same data. */
typedef int64_t tessera_object_key_t;

typedef enum tessera_value_type TESSERA_ENUM_INT {
    TESSERA_VALUE_NULL = 0,
    TESSERA_VALUE_INT = 1,
    TESSERA_VALUE_BOOL = 2,
    TESSERA_VALUE_STRING = 3,
    TESSERA_VALUE_BINARY = 4,
    TESSERA_VALUE_TIMESTAMP = 5,
    TESSERA_VALUE_FLOAT = 6,
    TESSERA_VALUE_DOUBLE = 7,
    TESSERA_VALUE_DECIMAL128 = 8,
    TESSERA_VALUE_OBJECT_ID = 9,
    TESSERA_VALUE_UUID = 10,
    /** An object. tessera_object_get() turns `link` into a handle. */
    TESSERA_VALUE_LINK = 11,
    /** A list inside a mixed property. Functions named *_get_list() give the handle. */
    TESSERA_VALUE_LIST = 12,
    /** A dictionary inside a mixed property. Functions named *_get_dictionary() give the handle. */
    TESSERA_VALUE_DICTIONARY = 13
} tessera_value_type_e;

typedef struct tessera_string {
    const char* data; /**< UTF-8, not zero-terminated. */
    size_t size;      /**< In bytes. */
} tessera_string_t;

typedef struct tessera_binary {
    const uint8_t* data;
    size_t size;
} tessera_binary_t;

/** Time since 1970-01-01 00:00 UTC. For earlier times, both are negative or zero. */
typedef struct tessera_timestamp {
    int64_t seconds;
    int32_t nanoseconds;
} tessera_timestamp_t;

/** An IEEE 754 decimal128 in the BID encoding, low word first. */
typedef struct tessera_decimal128 {
    uint64_t words[2];
} tessera_decimal128_t;

typedef struct tessera_object_id {
    uint8_t bytes[12];
} tessera_object_id_t;

typedef struct tessera_uuid {
    uint8_t bytes[16];
} tessera_uuid_t;

typedef struct tessera_link {
    tessera_object_key_t object_key;
    tessera_class_key_t class_key;
} tessera_link_t;

typedef struct tessera_value {
    tessera_value_type_e type;
    union {
        int64_t integer;
        bool boolean;
        tessera_string_t string;
        tessera_binary_t binary;
        tessera_timestamp_t timestamp;
        float float_number;
        double double_number;
        tessera_decimal128_t decimal128;
        tessera_object_id_t object_id;
        tessera_uuid_t uuid;
        tessera_link_t link;
    } as;
} tessera_value_t;

/** Reads a number such as "12.50". */
TESSERA_C_API tessera_errno_e tessera_decimal128_from_string(const char* string, tessera_decimal128_t* out_decimal);

/** Writes the number and a zero to `buffer`. TESSERA_DECIMAL128_STRING_SIZE bytes are always enough. */
#define TESSERA_DECIMAL128_STRING_SIZE 48
TESSERA_C_API tessera_errno_e tessera_decimal128_to_string(tessera_decimal128_t decimal, char* buffer,
                                                           size_t buffer_size);

/* ---- Schema ------------------------------------------------------------- */

typedef enum tessera_class_type TESSERA_ENUM_INT {
    TESSERA_CLASS_TOP_LEVEL = 0,
    /** Objects that belong to one other object, and are deleted with it. */
    TESSERA_CLASS_EMBEDDED = 1,
    /** Objects that are only uploaded, and cannot be read. For synchronized databases. */
    TESSERA_CLASS_ASYMMETRIC = 2
} tessera_class_type_e;

typedef enum tessera_property_type TESSERA_ENUM_INT {
    TESSERA_PROPERTY_INT = 0,
    TESSERA_PROPERTY_BOOL = 1,
    TESSERA_PROPERTY_STRING = 2,
    TESSERA_PROPERTY_BINARY = 3,
    TESSERA_PROPERTY_TIMESTAMP = 4,
    TESSERA_PROPERTY_FLOAT = 5,
    TESSERA_PROPERTY_DOUBLE = 6,
    /** Another object. Must be nullable, except in a list or a set, where it must not be. */
    TESSERA_PROPERTY_OBJECT = 7,
    /** The objects whose property `link_origin` has this object. Computed, so it cannot be written. */
    TESSERA_PROPERTY_LINKING_OBJECTS = 8,
    /** A value of any type. Always nullable. */
    TESSERA_PROPERTY_MIXED = 9,
    TESSERA_PROPERTY_OBJECT_ID = 10,
    TESSERA_PROPERTY_DECIMAL128 = 11,
    TESSERA_PROPERTY_UUID = 12
} tessera_property_type_e;

typedef enum tessera_collection_type TESSERA_ENUM_INT {
    TESSERA_COLLECTION_NONE = 0,
    TESSERA_COLLECTION_LIST = 1,
    TESSERA_COLLECTION_SET = 2,
    /** The keys are strings. */
    TESSERA_COLLECTION_DICTIONARY = 3
} tessera_collection_type_e;

/** Combine with |. */
typedef enum tessera_property_flags TESSERA_ENUM_INT {
    TESSERA_PROPERTY_DEFAULT = 0,
    TESSERA_PROPERTY_NULLABLE = 1,
    /** At most one property of a class. No two objects of the class have the same value, and it never changes. */
    TESSERA_PROPERTY_PRIMARY_KEY = 2,
    /** Finds equal values faster. */
    TESSERA_PROPERTY_INDEXED = 4,
    /** For the TEXT operator in queries. Strings only. */
    TESSERA_PROPERTY_FULLTEXT_INDEXED = 8
} tessera_property_flags_e;

typedef struct tessera_class_info {
    const char* name;
    tessera_class_type_e type;
    tessera_class_key_t key;
    size_t property_count;
} tessera_class_info_t;

typedef struct tessera_property_info {
    const char* name;
    tessera_property_type_e type;
    tessera_collection_type_e collection;
    unsigned flags;          /**< tessera_property_flags_e values. */
    const char* link_target; /**< The class it links to, or NULL. */
    const char* link_origin; /**< For TESSERA_PROPERTY_LINKING_OBJECTS, the property of that class. Otherwise NULL. */
    tessera_property_key_t key;
} tessera_property_info_t;

/** An empty schema, to add classes to. */
TESSERA_C_API tessera_errno_e tessera_schema_new(tessera_schema_t** out_schema);

TESSERA_C_API tessera_errno_e tessera_schema_add_class(tessera_schema_t* schema, const char* name,
                                                       tessera_class_type_e type);

/** Add a property to the class that was added last. `flags` are tessera_property_flags_e values. `link_target` is for
 *  TESSERA_PROPERTY_OBJECT, and NULL for other types. */
TESSERA_C_API tessera_errno_e tessera_schema_add_property(tessera_schema_t* schema, const char* name,
                                                          tessera_property_type_e type,
                                                          tessera_collection_type_e collection, unsigned flags,
                                                          const char* link_target);

/** Add a TESSERA_PROPERTY_LINKING_OBJECTS property to the class that was added last. */
TESSERA_C_API tessera_errno_e tessera_schema_add_linking_objects(tessera_schema_t* schema, const char* name,
                                                                 const char* origin_class,
                                                                 const char* origin_property);

/** 0 if `schema` is NULL. */
TESSERA_C_API size_t tessera_schema_class_count(const tessera_schema_t* schema);

/** The strings in `out_info` are valid as long as the schema, if it is not changed. The keys are only set in a schema
 *  that came from tessera_database_get_schema(). */
TESSERA_C_API tessera_errno_e tessera_schema_get_class(const tessera_schema_t* schema, size_t class_index,
                                                       tessera_class_info_t* out_info);

/** Properties are in the order in which they were added, with the linking objects last. */
TESSERA_C_API tessera_errno_e tessera_schema_get_property(const tessera_schema_t* schema, size_t class_index,
                                                          size_t property_index, tessera_property_info_t* out_info);

/* ---- Scheduler ---------------------------------------------------------- */

/**
 * A scheduler brings work, such as change notifications, to the thread of a
 * database. The library queues the work and calls `notify`. You then call
 * tessera_scheduler_run() on that thread.
 *
 * Every database has one. If you give it none, it gets one that belongs to the
 * thread that opens it and tells you nothing: call
 * tessera_database_run_pending() from time to time, such as once per frame.
 */

/** There is work: have tessera_scheduler_run() called soon, on the thread of the scheduler. Called on any thread.
 *  Must return quickly, and must not call tessera_scheduler_run() itself. */
typedef void (*tessera_scheduler_notify_func_t)(void* userdata);

/** Whether the calling thread is the one of this scheduler. If your environment moves work between threads, such as
 *  goroutines or a dispatch queue, but never runs two pieces of it at once, return true for all of it. */
typedef bool (*tessera_scheduler_is_on_thread_func_t)(void* userdata);

/** `notify` can be NULL. If `is_on_thread` is NULL, the scheduler belongs to the calling thread. */
TESSERA_C_API tessera_errno_e tessera_scheduler_new(tessera_scheduler_notify_func_t notify,
                                                    tessera_scheduler_is_on_thread_func_t is_on_thread,
                                                    void* userdata, tessera_free_userdata_func_t free_userdata,
                                                    tessera_scheduler_t** out_scheduler);

/** Do the work that is waiting. This is where change callbacks are called. */
TESSERA_C_API tessera_errno_e tessera_scheduler_run(tessera_scheduler_t* scheduler);

/* ---- Configuration ------------------------------------------------------ */

typedef enum tessera_schema_mode TESSERA_ENUM_INT {
    /** Change the file to match the schema. If more than adding classes is needed, the schema version must be higher
     *  than the one in the file, and the migration function is called. */
    TESSERA_SCHEMA_AUTOMATIC = 0,
    /** The file never changes, such as one that comes with an application. */
    TESSERA_SCHEMA_IMMUTABLE = 1,
    /** This database cannot write, but others can. */
    TESSERA_SCHEMA_READ_ONLY = 2,
    /** As TESSERA_SCHEMA_AUTOMATIC, but instead of migrating, delete everything in the file. */
    TESSERA_SCHEMA_RESET_FILE = 3,
    /** Only add classes and properties. Required, and the default, for synchronized databases. */
    TESSERA_SCHEMA_ADDITIVE = 4
} tessera_schema_mode_e;

/** Bring the data from the old schema to the new one. Properties that are in both are copied already. Return false to
 *  stop: opening then fails with TESSERA_ERR_CALLBACK, and the file is as it was. */
typedef bool (*tessera_migration_func_t)(void* userdata, tessera_database_t* old_database,
                                         tessera_database_t* new_database);

/** Write the first data to a file that was just created. A write transaction is active. Return false to stop. */
typedef bool (*tessera_initial_data_func_t)(void* userdata, tessera_database_t* database);

/** A configuration for the database file at `path`. The configuration can be used and changed again after opening. */
TESSERA_C_API tessera_errno_e tessera_config_new(const char* path, tessera_config_t** out_config);

/** Without a schema, the database has the one that is in the file. */
TESSERA_C_API tessera_errno_e tessera_config_set_schema(tessera_config_t* config, const tessera_schema_t* schema,
                                                        uint64_t version);
TESSERA_C_API tessera_errno_e tessera_config_set_schema_mode(tessera_config_t* config, tessera_schema_mode_e mode);
TESSERA_C_API tessera_errno_e tessera_config_set_migration(tessera_config_t* config,
                                                           tessera_migration_func_t callback, void* userdata,
                                                           tessera_free_userdata_func_t free_userdata);
TESSERA_C_API tessera_errno_e tessera_config_set_initial_data(tessera_config_t* config,
                                                              tessera_initial_data_func_t callback, void* userdata,
                                                              tessera_free_userdata_func_t free_userdata);

/** Encrypt the file. The key is 64 bytes. */
TESSERA_C_API tessera_errno_e tessera_config_set_encryption_key(tessera_config_t* config, const uint8_t* key,
                                                                size_t key_size);

/** Delete the data when the last database that uses this path is closed. */
TESSERA_C_API tessera_errno_e tessera_config_set_in_memory(tessera_config_t* config, bool in_memory);

TESSERA_C_API tessera_errno_e tessera_config_set_scheduler(tessera_config_t* config,
                                                           const tessera_scheduler_t* scheduler);

/* ---- Database ----------------------------------------------------------- */

TESSERA_C_API tessera_errno_e tessera_database_open(const tessera_config_t* config,
                                                    tessera_database_t** out_database);

/** Everything that came from this database stops working, but must still be released. Releasing the last handle also
 *  closes a database. */
TESSERA_C_API tessera_errno_e tessera_database_close(tessera_database_t* database);
TESSERA_C_API bool tessera_database_is_closed(const tessera_database_t* database);

/** Delete a database file and the files that belong to it. It must not be open. `out_deleted` can be NULL. */
TESSERA_C_API tessera_errno_e tessera_database_delete_files(const char* path, bool* out_deleted);

/** A copy of the schema, with the keys. */
TESSERA_C_API tessera_errno_e tessera_database_get_schema(const tessera_database_t* database,
                                                          tessera_schema_t** out_schema);
TESSERA_C_API tessera_errno_e tessera_database_get_schema_version(const tessera_database_t* database,
                                                                  uint64_t* out_version);
/** TESSERA_ERR_NO_SUCH_TABLE if there is none. */
TESSERA_C_API tessera_errno_e tessera_database_find_class(const tessera_database_t* database, const char* name,
                                                          tessera_class_key_t* out_key);
/** TESSERA_ERR_INVALID_PROPERTY if there is none. */
TESSERA_C_API tessera_errno_e tessera_database_find_property(const tessera_database_t* database,
                                                             tessera_class_key_t class_key, const char* name,
                                                             tessera_property_key_t* out_key);

/** In a migration function, keep the values of a property that has a new name. */
TESSERA_C_API tessera_errno_e tessera_database_rename_property(tessera_database_t* new_database,
                                                               const char* class_name, const char* old_name,
                                                               const char* new_name);

/** Start a write transaction. There is one at a time for all threads and processes, so this waits for others to
 *  finish. The database then has the newest data. */
TESSERA_C_API tessera_errno_e tessera_database_begin_write(tessera_database_t* database);
TESSERA_C_API tessera_errno_e tessera_database_commit(tessera_database_t* database);
/** Undo everything since tessera_database_begin_write(). */
TESSERA_C_API tessera_errno_e tessera_database_rollback(tessera_database_t* database);
TESSERA_C_API bool tessera_database_is_writing(const tessera_database_t* database);

/** Get the newest data that others have committed, and call the change callbacks. `out_changed`, which can be NULL,
 *  says if there was any. */
TESSERA_C_API tessera_errno_e tessera_database_refresh(tessera_database_t* database, bool* out_changed);

/** tessera_scheduler_run() for the scheduler of this database. */
TESSERA_C_API tessera_errno_e tessera_database_run_pending(tessera_database_t* database);

/** A database that stays as this one is now, for all threads. The space of what it shows is not used again while it
 * is open. Of an unfinished write transaction, it has nothing. */
TESSERA_C_API tessera_errno_e tessera_database_freeze(tessera_database_t* database, tessera_database_t** out_frozen);
TESSERA_C_API bool tessera_database_is_frozen(const tessera_database_t* database);

/** Make the file smaller. `out_compacted`, which can be NULL, is false if that was not possible, because it is also
 *  open elsewhere. */
TESSERA_C_API tessera_errno_e tessera_database_compact(tessera_database_t* database, bool* out_compacted);

/** Write a copy to the path in `config`, with its encryption key. The file must not exist. With a sync configuration,
 *  the copy is one that can be synchronized. */
TESSERA_C_API tessera_errno_e tessera_database_write_copy(tessera_database_t* database,
                                                          const tessera_config_t* config);

/* ---- Objects ------------------------------------------------------------ */

/** For a class without a primary key. */
TESSERA_C_API tessera_errno_e tessera_object_create(tessera_database_t* database, tessera_class_key_t class_key,
                                                    tessera_object_t** out_object);

/** For a class with a primary key. If there is an object with this primary key already, you get that one.
 *  `out_created`, which can be NULL, says which it was. */
TESSERA_C_API tessera_errno_e tessera_object_create_with_primary_key(tessera_database_t* database,
                                                                     tessera_class_key_t class_key,
                                                                     const tessera_value_t* primary_key,
                                                                     tessera_object_t** out_object,
                                                                     bool* out_created);

/** `*out_object` is NULL if there is none. */
TESSERA_C_API tessera_errno_e tessera_object_find(tessera_database_t* database, tessera_class_key_t class_key,
                                                  const tessera_value_t* primary_key, tessera_object_t** out_object);

/** The object of a TESSERA_VALUE_LINK. `*out_object` is NULL if it does not exist any more. */
TESSERA_C_API tessera_errno_e tessera_object_get(tessera_database_t* database, tessera_link_t link,
                                                 tessera_object_t** out_object);

/** For use in a TESSERA_VALUE_LINK. */
TESSERA_C_API tessera_errno_e tessera_object_get_link(const tessera_object_t* object, tessera_link_t* out_link);

/** False if it was deleted, or the database was closed. */
TESSERA_C_API bool tessera_object_is_valid(const tessera_object_t* object);

TESSERA_C_API tessera_errno_e tessera_object_delete(tessera_object_t* object);

/** For properties that are not a collection. */
TESSERA_C_API tessera_errno_e tessera_object_get_value(const tessera_object_t* object,
                                                       tessera_property_key_t property, tessera_value_t* out_value);
TESSERA_C_API tessera_errno_e tessera_object_set_value(tessera_object_t* object, tessera_property_key_t property,
                                                       const tessera_value_t* value);

/** Add to an integer. When several clients do this at the same time, all of them count. */
TESSERA_C_API tessera_errno_e tessera_object_add_int(tessera_object_t* object, tessera_property_key_t property,
                                                     int64_t amount);

/** Create an embedded object and set the property to it. The one that was there is deleted. */
TESSERA_C_API tessera_errno_e tessera_object_set_embedded(tessera_object_t* object, tessera_property_key_t property,
                                                          tessera_object_t** out_embedded);

/** For a list property, or a mixed one that has a list. */
TESSERA_C_API tessera_errno_e tessera_object_get_list(tessera_object_t* object, tessera_property_key_t property,
                                                      tessera_list_t** out_list);
TESSERA_C_API tessera_errno_e tessera_object_get_set(tessera_object_t* object, tessera_property_key_t property,
                                                     tessera_set_t** out_set);
/** For a dictionary property, or a mixed one that has a dictionary. */
TESSERA_C_API tessera_errno_e tessera_object_get_dictionary(tessera_object_t* object, tessera_property_key_t property,
                                                            tessera_dictionary_t** out_dictionary);

/** Set a mixed property to an empty list. If it has a list, that one stays as it is. */
TESSERA_C_API tessera_errno_e tessera_object_set_list(tessera_object_t* object, tessera_property_key_t property,
                                                      tessera_list_t** out_list);
/** Set a mixed property to an empty dictionary. If it has a dictionary, that one stays as it is. */
TESSERA_C_API tessera_errno_e tessera_object_set_dictionary(tessera_object_t* object, tessera_property_key_t property,
                                                            tessera_dictionary_t** out_dictionary);

/** For a TESSERA_PROPERTY_LINKING_OBJECTS property. */
TESSERA_C_API tessera_errno_e tessera_object_get_linking_objects(tessera_object_t* object,
                                                                 tessera_property_key_t property,
                                                                 tessera_results_t** out_results);

/** The object as JSON. Free it with tessera_free(). */
TESSERA_C_API tessera_errno_e tessera_object_to_json(const tessera_object_t* object, char** out_json);

/** The same object in a frozen database. `*out_object` is NULL if it is not there. */
TESSERA_C_API tessera_errno_e tessera_object_freeze(const tessera_object_t* object, const tessera_database_t* frozen,
                                                    tessera_object_t** out_object);

/* ---- Lists -------------------------------------------------------------- */

TESSERA_C_API bool tessera_list_is_valid(const tessera_list_t* list);
TESSERA_C_API tessera_errno_e tessera_list_count(const tessera_list_t* list, size_t* out_count);
TESSERA_C_API tessera_errno_e tessera_list_get_value(const tessera_list_t* list, size_t index,
                                                     tessera_value_t* out_value);
TESSERA_C_API tessera_errno_e tessera_list_set_value(tessera_list_t* list, size_t index,
                                                     const tessera_value_t* value);
/** Insert before `index`, or at the end if it is the count. */
TESSERA_C_API tessera_errno_e tessera_list_insert_value(tessera_list_t* list, size_t index,
                                                        const tessera_value_t* value);
/** `out_index` is SIZE_MAX if it is not there. */
TESSERA_C_API tessera_errno_e tessera_list_find_value(const tessera_list_t* list, const tessera_value_t* value,
                                                      size_t* out_index);
TESSERA_C_API tessera_errno_e tessera_list_erase(tessera_list_t* list, size_t index);
TESSERA_C_API tessera_errno_e tessera_list_move(tessera_list_t* list, size_t from_index, size_t to_index);
/** Objects that were in the list are not deleted, unless they are embedded. */
TESSERA_C_API tessera_errno_e tessera_list_clear(tessera_list_t* list);

TESSERA_C_API tessera_errno_e tessera_list_insert_embedded(tessera_list_t* list, size_t index,
                                                           tessera_object_t** out_embedded);
TESSERA_C_API tessera_errno_e tessera_list_set_embedded(tessera_list_t* list, size_t index,
                                                        tessera_object_t** out_embedded);

/** Collections in a list of mixed values, or in a list in a mixed property. */
TESSERA_C_API tessera_errno_e tessera_list_insert_list(tessera_list_t* list, size_t index, tessera_list_t** out_list);
TESSERA_C_API tessera_errno_e tessera_list_insert_dictionary(tessera_list_t* list, size_t index,
                                                             tessera_dictionary_t** out_dictionary);
TESSERA_C_API tessera_errno_e tessera_list_get_list(const tessera_list_t* list, size_t index,
                                                    tessera_list_t** out_list);
TESSERA_C_API tessera_errno_e tessera_list_get_dictionary(const tessera_list_t* list, size_t index,
                                                          tessera_dictionary_t** out_dictionary);

/** Live results with the values of the list, to filter or sort. */
TESSERA_C_API tessera_errno_e tessera_list_to_results(const tessera_list_t* list, tessera_results_t** out_results);
/** `*out_list` is NULL if it is not there. */
TESSERA_C_API tessera_errno_e tessera_list_freeze(const tessera_list_t* list, const tessera_database_t* frozen,
                                                  tessera_list_t** out_list);

/* ---- Sets --------------------------------------------------------------- */

TESSERA_C_API bool tessera_set_is_valid(const tessera_set_t* set);
TESSERA_C_API tessera_errno_e tessera_set_count(const tessera_set_t* set, size_t* out_count);
/** The order is the library's own, and changes when the set does. */
TESSERA_C_API tessera_errno_e tessera_set_get_value(const tessera_set_t* set, size_t index,
                                                    tessera_value_t* out_value);
/** `out_inserted`, which can be NULL, is false if it was there already. */
TESSERA_C_API tessera_errno_e tessera_set_insert_value(tessera_set_t* set, const tessera_value_t* value,
                                                       bool* out_inserted);
/** `out_erased`, which can be NULL, is false if it was not there. */
TESSERA_C_API tessera_errno_e tessera_set_erase_value(tessera_set_t* set, const tessera_value_t* value,
                                                      bool* out_erased);
/** `out_index` is SIZE_MAX if it is not there. */
TESSERA_C_API tessera_errno_e tessera_set_find_value(const tessera_set_t* set, const tessera_value_t* value,
                                                     size_t* out_index);
TESSERA_C_API tessera_errno_e tessera_set_clear(tessera_set_t* set);
TESSERA_C_API tessera_errno_e tessera_set_to_results(const tessera_set_t* set, tessera_results_t** out_results);
/** `*out_set` is NULL if it is not there. */
TESSERA_C_API tessera_errno_e tessera_set_freeze(const tessera_set_t* set, const tessera_database_t* frozen,
                                                 tessera_set_t** out_set);

/* ---- Dictionaries ------------------------------------------------------- */

TESSERA_C_API bool tessera_dictionary_is_valid(const tessera_dictionary_t* dictionary);
TESSERA_C_API tessera_errno_e tessera_dictionary_count(const tessera_dictionary_t* dictionary, size_t* out_count);
/** The entry at an index, to go through all of them. `out_key` and `out_value` can be NULL. */
TESSERA_C_API tessera_errno_e tessera_dictionary_get_entry(const tessera_dictionary_t* dictionary, size_t index,
                                                           tessera_string_t* out_key, tessera_value_t* out_value);
/** `out_found`, which can be NULL, tells an entry that is null from one that is not there. In both cases `out_value`
 *  is a null. */
TESSERA_C_API tessera_errno_e tessera_dictionary_get_value(const tessera_dictionary_t* dictionary,
                                                           tessera_string_t key, tessera_value_t* out_value,
                                                           bool* out_found);
/** Add an entry, or replace its value. */
TESSERA_C_API tessera_errno_e tessera_dictionary_set_value(tessera_dictionary_t* dictionary, tessera_string_t key,
                                                           const tessera_value_t* value);
/** `out_erased`, which can be NULL, is false if it was not there. */
TESSERA_C_API tessera_errno_e tessera_dictionary_erase(tessera_dictionary_t* dictionary, tessera_string_t key,
                                                       bool* out_erased);
TESSERA_C_API tessera_errno_e tessera_dictionary_clear(tessera_dictionary_t* dictionary);

TESSERA_C_API tessera_errno_e tessera_dictionary_set_embedded(tessera_dictionary_t* dictionary, tessera_string_t key,
                                                              tessera_object_t** out_embedded);

/** Collections in a dictionary of mixed values, or in a dictionary in a mixed property. */
TESSERA_C_API tessera_errno_e tessera_dictionary_set_list(tessera_dictionary_t* dictionary, tessera_string_t key,
                                                          tessera_list_t** out_list);
TESSERA_C_API tessera_errno_e tessera_dictionary_set_dictionary(tessera_dictionary_t* dictionary,
                                                                tessera_string_t key,
                                                                tessera_dictionary_t** out_dictionary);
TESSERA_C_API tessera_errno_e tessera_dictionary_get_list(const tessera_dictionary_t* dictionary,
                                                          tessera_string_t key, tessera_list_t** out_list);
TESSERA_C_API tessera_errno_e tessera_dictionary_get_dictionary(const tessera_dictionary_t* dictionary,
                                                                tessera_string_t key,
                                                                tessera_dictionary_t** out_dictionary);

/** Live results with the values of the dictionary, without the keys. */
TESSERA_C_API tessera_errno_e tessera_dictionary_to_results(const tessera_dictionary_t* dictionary,
                                                            tessera_results_t** out_results);
/** `*out_dictionary` is NULL if it is not there. */
TESSERA_C_API tessera_errno_e tessera_dictionary_freeze(const tessera_dictionary_t* dictionary,
                                                        const tessera_database_t* frozen,
                                                        tessera_dictionary_t** out_dictionary);

/* ---- Queries and results ------------------------------------------------ */

/**
 * What a $0, $1, ... in a query stands for. For a single value, `count` is 1
 * and `is_list` is false. For a list, as in "name IN $0", `is_list` is true.
 */
typedef struct tessera_query_arg {
    const tessera_value_t* values;
    size_t count;
    bool is_list;
} tessera_query_arg_t;

/**
 * Find objects of a class. `query` is in the query language, such as
 * "age > $0 AND city.name BEGINSWITH 'B' SORT(name ASC) LIMIT(10)", or NULL for
 * all objects. Put values that come from users in arguments, never in the query.
 *
 * Results are live: they change when the data does. The query runs when it is
 * needed.
 */
TESSERA_C_API tessera_errno_e tessera_query(tessera_database_t* database, tessera_class_key_t class_key,
                                            const char* query, const tessera_query_arg_t* args, size_t arg_count,
                                            tessera_results_t** out_results);

/** Query in results of objects. */
TESSERA_C_API tessera_errno_e tessera_results_query(const tessera_results_t* results, const char* query,
                                                    const tessera_query_arg_t* args, size_t arg_count,
                                                    tessera_results_t** out_results);

/** Sort by properties, such as "name" or "owner.city", the most important first. For results of values that are not
 *  objects, use "self". `ascending` has as many elements as `key_paths`. */
TESSERA_C_API tessera_errno_e tessera_results_sort(const tessera_results_t* results, const char* const* key_paths,
                                                   const bool* ascending, size_t key_path_count,
                                                   tessera_results_t** out_results);

/** Keep the first of those that have the same values in all these properties. "self" as for tessera_results_sort().
 */
TESSERA_C_API tessera_errno_e tessera_results_distinct(const tessera_results_t* results, const char* const* key_paths,
                                                       size_t key_path_count, tessera_results_t** out_results);

TESSERA_C_API bool tessera_results_is_valid(const tessera_results_t* results);
TESSERA_C_API tessera_errno_e tessera_results_count(tessera_results_t* results, size_t* out_count);
/** An object is a TESSERA_VALUE_LINK. */
TESSERA_C_API tessera_errno_e tessera_results_get_value(tessera_results_t* results, size_t index,
                                                        tessera_value_t* out_value);
/** `*out_object` is NULL if the value there is null, or an object that was deleted after tessera_results_snapshot().
 */
TESSERA_C_API tessera_errno_e tessera_results_get_object(tessera_results_t* results, size_t index,
                                                         tessera_object_t** out_object);
/** For results of mixed values that have collections. */
TESSERA_C_API tessera_errno_e tessera_results_get_list(tessera_results_t* results, size_t index,
                                                       tessera_list_t** out_list);
TESSERA_C_API tessera_errno_e tessera_results_get_dictionary(tessera_results_t* results, size_t index,
                                                             tessera_dictionary_t** out_dictionary);
/** `out_index` is SIZE_MAX if it is not there. */
TESSERA_C_API tessera_errno_e tessera_results_find_value(tessera_results_t* results, const tessera_value_t* value,
                                                         size_t* out_index);

/** Results that keep the same objects, so that you can change or delete them one by one. */
TESSERA_C_API tessera_errno_e tessera_results_snapshot(const tessera_results_t* results,
                                                       tessera_results_t** out_snapshot);

/** Delete all objects in the results. For results of objects. */
TESSERA_C_API tessera_errno_e tessera_results_delete_all(tessera_results_t* results);

typedef enum tessera_aggregate TESSERA_ENUM_INT {
    TESSERA_AGGREGATE_MIN = 0,
    TESSERA_AGGREGATE_MAX = 1,
    TESSERA_AGGREGATE_SUM = 2,
    TESSERA_AGGREGATE_AVERAGE = 3
} tessera_aggregate_e;

/** `property` is ignored for results of values that are not objects. Without values, a sum is 0 and the others are
 *  null. */
TESSERA_C_API tessera_errno_e tessera_results_aggregate(tessera_results_t* results, tessera_aggregate_e aggregate,
                                                        tessera_property_key_t property, tessera_value_t* out_value);

/** `*out_results` is NULL if they come from a collection that is not there. */
TESSERA_C_API tessera_errno_e tessera_results_freeze(tessera_results_t* results, const tessera_database_t* frozen,
                                                     tessera_results_t** out_results);

/* ---- Change callbacks --------------------------------------------------- */

/**
 * Functions named *_on_change() call you when data changes, no matter who
 * changed it: this database, another thread, another process or sync. They are
 * called on the thread of the database: in tessera_scheduler_run(),
 * tessera_database_run_pending(), tessera_database_refresh() or
 * tessera_database_begin_write(), and never before *_on_change() has returned.
 *
 * The first call comes when everything is ready, and has no changes. The
 * library compares versions on a thread of its own, so a callback does not slow
 * down whoever writes.
 *
 * Release the subscription to stop. That can be done in the callback too.
 */

/** Valid during the callback only. */
typedef struct tessera_changes tessera_changes_t;

typedef void (*tessera_on_change_func_t)(void* userdata, const tessera_changes_t* changes);

/** Any change in the database. There are no details, so the callback gets NULL, and there is no first call. */
TESSERA_C_API tessera_errno_e tessera_database_on_change(tessera_database_t* database,
                                                         tessera_on_change_func_t callback, void* userdata,
                                                         tessera_free_userdata_func_t free_userdata,
                                                         tessera_subscription_t** out_subscription);

/**
 * For all functions below, `key_paths` limits what counts as a modification to
 * these properties, such as "name" or "owner.city". With a count of 0,
 * every property counts, including those of linked objects, to a depth of 4.
 */
TESSERA_C_API tessera_errno_e tessera_object_on_change(tessera_object_t* object, const char* const* key_paths,
                                                       size_t key_path_count, tessera_on_change_func_t callback,
                                                       void* userdata, tessera_free_userdata_func_t free_userdata,
                                                       tessera_subscription_t** out_subscription);
TESSERA_C_API tessera_errno_e tessera_list_on_change(tessera_list_t* list, const char* const* key_paths,
                                                     size_t key_path_count, tessera_on_change_func_t callback,
                                                     void* userdata, tessera_free_userdata_func_t free_userdata,
                                                     tessera_subscription_t** out_subscription);
TESSERA_C_API tessera_errno_e tessera_set_on_change(tessera_set_t* set, const char* const* key_paths,
                                                    size_t key_path_count, tessera_on_change_func_t callback,
                                                    void* userdata, tessera_free_userdata_func_t free_userdata,
                                                    tessera_subscription_t** out_subscription);
TESSERA_C_API tessera_errno_e tessera_dictionary_on_change(tessera_dictionary_t* dictionary,
                                                           const char* const* key_paths, size_t key_path_count,
                                                           tessera_on_change_func_t callback, void* userdata,
                                                           tessera_free_userdata_func_t free_userdata,
                                                           tessera_subscription_t** out_subscription);
TESSERA_C_API tessera_errno_e tessera_results_on_change(tessera_results_t* results, const char* const* key_paths,
                                                        size_t key_path_count, tessera_on_change_func_t callback,
                                                        void* userdata, tessera_free_userdata_func_t free_userdata,
                                                        tessera_subscription_t** out_subscription);

typedef enum tessera_change_kind TESSERA_ENUM_INT {
    /** Positions before the change. */
    TESSERA_CHANGE_DELETED = 0,
    /** Positions after the change. */
    TESSERA_CHANGE_INSERTED = 1,
    /** Positions before the change. */
    TESSERA_CHANGE_MODIFIED = 2,
    /** The same entries as TESSERA_CHANGE_MODIFIED, but positions after the change. */
    TESSERA_CHANGE_MODIFIED_AFTER = 3
} tessera_change_kind_e;

typedef struct tessera_move {
    size_t from; /**< Before the change. Also in TESSERA_CHANGE_DELETED. */
    size_t to;   /**< After the change. Also in TESSERA_CHANGE_INSERTED. */
} tessera_move_t;

/** The object was deleted, or the object that the collection belonged to. There will be no more calls. */
TESSERA_C_API bool tessera_changes_is_deleted(const tessera_changes_t* changes);

/**
 * The functions below write up to `max` entries to `out`, which can be NULL if
 * `max` is 0, and return how many there are in all.
 */

/** For lists, sets and results. In ascending order. To update a copy, delete from the last to the first, then insert
 *  from the first to the last, then update what is at TESSERA_CHANGE_MODIFIED_AFTER. */
TESSERA_C_API size_t tessera_changes_get_indexes(const tessera_changes_t* changes, tessera_change_kind_e kind,
                                                 size_t* out, size_t max);
/** For lists and results. Not every move is found: some are only a deletion and an insertion. */
TESSERA_C_API size_t tessera_changes_get_moves(const tessera_changes_t* changes, tessera_move_t* out, size_t max);
/** For objects: the properties that were modified. */
TESSERA_C_API size_t tessera_changes_get_properties(const tessera_changes_t* changes, tessera_property_key_t* out,
                                                    size_t max);
/** For dictionaries. TESSERA_CHANGE_MODIFIED_AFTER is the same as TESSERA_CHANGE_MODIFIED. */
TESSERA_C_API size_t tessera_changes_get_keys(const tessera_changes_t* changes, tessera_change_kind_e kind,
                                              tessera_string_t* out, size_t max);

/* ---- To another thread -------------------------------------------------- */

/**
 * Take an object, list, set, dictionary or results to another thread: make a
 * reference to it, use the reference on the other thread, and release it. A
 * reference works once. It can keep the version that it was made in, so do not
 * keep it for long. For a collection inside another one, take a reference to
 * the outer one.
 */
TESSERA_C_API tessera_errno_e tessera_reference_new(const void* handle, tessera_reference_t** out_reference);

/** `database` is a database for the same file, on this thread. It may be refreshed by this. The handle is NULL if
 *  what the reference is about was deleted. TESSERA_ERR_ILLEGAL_OPERATION if it is something else. */
TESSERA_C_API tessera_errno_e tessera_reference_get_object(tessera_reference_t* reference,
                                                           tessera_database_t* database,
                                                           tessera_object_t** out_object);
TESSERA_C_API tessera_errno_e tessera_reference_get_list(tessera_reference_t* reference, tessera_database_t* database,
                                                         tessera_list_t** out_list);
TESSERA_C_API tessera_errno_e tessera_reference_get_set(tessera_reference_t* reference, tessera_database_t* database,
                                                        tessera_set_t** out_set);
TESSERA_C_API tessera_errno_e tessera_reference_get_dictionary(tessera_reference_t* reference,
                                                               tessera_database_t* database,
                                                               tessera_dictionary_t** out_dictionary);
TESSERA_C_API tessera_errno_e tessera_reference_get_results(tessera_reference_t* reference,
                                                            tessera_database_t* database,
                                                            tessera_results_t** out_results);
/** For a reference from tessera_database_open_synced(). `scheduler` can be NULL, and the database then belongs to the
 *  calling thread. */
TESSERA_C_API tessera_errno_e tessera_reference_get_database(tessera_reference_t* reference,
                                                             const tessera_scheduler_t* scheduler,
                                                             tessera_database_t** out_database);

/* ---- Sync --------------------------------------------------------------- */

/**
 * Not there if the library was built with TESSERA_ENABLE_SYNC=OFF.
 *
 * Callbacks in this part are called on a thread of the sync client. They must
 * return quickly. Handles in this part are for all threads.
 */

typedef struct tessera_sync_client tessera_sync_client_t;
typedef struct tessera_sync_config tessera_sync_config_t;
typedef struct tessera_sync_session tessera_sync_session_t;
typedef struct tessera_token_request tessera_token_request_t;
typedef struct tessera_user tessera_user_t;
typedef struct tessera_open_task tessera_open_task_t;

/** `error` is TESSERA_ERR_NONE, or `message` says more. */
typedef void (*tessera_done_func_t)(void* userdata, tessera_errno_e error, const char* message);

/** A client for the server at a URL such as "wss://sync.example.com/tessera-sync". One is enough for an application.
 *  When it is released, and nothing uses it any more, it waits for its thread to stop, so do not release the last
 *  handle in a sync callback. */
TESSERA_C_API tessera_errno_e tessera_sync_client_new(const char* server_url, tessera_sync_client_t** out_client);

/** Something for the User-Agent header, such as "my-app/1.2". Must be set before the first database is opened. */
TESSERA_C_API tessera_errno_e tessera_sync_client_set_user_agent(tessera_sync_client_t* client,
                                                                 const char* user_agent);

/** Try to connect now, and do not wait for the next attempt. Call this when the network is back. */
TESSERA_C_API tessera_errno_e tessera_sync_client_reconnect(tessera_sync_client_t* client);

/** Wait until the sessions of all closed databases have ended, such as before deleting their files. */
TESSERA_C_API tessera_errno_e tessera_sync_client_wait_for_sessions(tessera_sync_client_t* client);

/** The server did not accept the access token, or it has expired. Get a new one, on any thread, and call
 *  tessera_token_request_complete(). This function gets the handle, so it must be released. If it is released before
 *  it was completed, sync tries again later. */
typedef void (*tessera_token_func_t)(void* userdata, tessera_token_request_t* request);

/**
 * A user with an access token, which your own login service gives out.
 *
 * `token_callback` can be NULL. Then the user is logged out when the token is
 * not accepted. `file_actions_path`, which can be NULL, is a file that
 * remembers over restarts what tessera_user_run_file_actions() has to do. Each
 * user needs its own.
 */
TESSERA_C_API tessera_errno_e tessera_user_new(tessera_sync_client_t* client, const char* user_id,
                                               const char* access_token, tessera_token_func_t token_callback,
                                               void* userdata, tessera_free_userdata_func_t free_userdata,
                                               const char* file_actions_path, tessera_user_t** out_user);

/** Give `access_token`, or give NULL and an error. TESSERA_ERR_AUTH_ERROR logs the user out. After any other error,
 *  sync tries again later. `message` can be NULL. A request can be completed once. */
TESSERA_C_API tessera_errno_e tessera_token_request_complete(tessera_token_request_t* request,
                                                             const char* access_token, tessera_errno_e error,
                                                             const char* message);

TESSERA_C_API tessera_errno_e tessera_user_set_access_token(tessera_user_t* user, const char* access_token);
/** Stop synchronizing the databases of this user. They can still be used. */
TESSERA_C_API tessera_errno_e tessera_user_log_out(tessera_user_t* user);
/** Log in again. Synchronization goes on. */
TESSERA_C_API tessera_errno_e tessera_user_log_in(tessera_user_t* user, const char* access_token);
TESSERA_C_API bool tessera_user_is_logged_in(const tessera_user_t* user);

/** If a client reset could not be done automatically, keep a copy of the file and delete it, so that it can be
 *  downloaded again. Call this when the files are closed, best when the application starts. `out_remaining`, which
 *  can be NULL, is how many are left because they are still open. */
TESSERA_C_API tessera_errno_e tessera_user_run_file_actions(tessera_user_t* user, size_t* out_remaining);

typedef enum tessera_stop_policy TESSERA_ENUM_INT {
    TESSERA_STOP_IMMEDIATELY = 0,
    TESSERA_STOP_NEVER = 1,
    /** The default. */
    TESSERA_STOP_AFTER_UPLOAD = 2
} tessera_stop_policy_e;

/** What to do if this client cannot go on, for instance because the server was restored from a backup. */
typedef enum tessera_client_reset_mode TESSERA_ENUM_INT {
    /** Report an error, and leave the file as it is. */
    TESSERA_CLIENT_RESET_MANUAL = 0,
    /** Download the data again. Changes that were not uploaded are lost. */
    TESSERA_CLIENT_RESET_DISCARD = 1,
    /** Download the data again, and make the changes again that were not uploaded. The default. */
    TESSERA_CLIENT_RESET_RECOVER = 2,
    /** As TESSERA_CLIENT_RESET_RECOVER, but as TESSERA_CLIENT_RESET_DISCARD if that is not possible. */
    TESSERA_CLIENT_RESET_RECOVER_OR_DISCARD = 3
} tessera_client_reset_mode_e;

/** A change that a client reset could not keep. */
typedef struct tessera_lost_change {
    const char* class_name; /**< Empty if the change was unreadable. */
    tessera_value_t primary_key;
    const char* property; /**< Empty if it is about the whole object. */
    const char* reason;
} tessera_lost_change_t;

/** Later versions of the library may add members at the end. */
typedef struct tessera_sync_error {
    tessera_errno_e error;
    const char* message;
    /** Synchronization has stopped. If this is false, it goes on, or tries again. */
    bool is_fatal;
    /** The client cannot go on with this file. See tessera_user_run_file_actions(). */
    bool is_client_reset;
    /** For a client reset, where the copy of the file will be. Otherwise NULL. */
    const char* recovery_path;
    /** For TESSERA_ERR_SYNC_CHANGES_NOT_RECOVERED. */
    const tessera_lost_change_t* lost_changes;
    size_t lost_change_count;
} tessera_sync_error_t;

/** `error`, and all it points to, is valid during the call only. */
typedef void (*tessera_sync_error_func_t)(void* userdata, tessera_sync_session_t* session,
                                          const tessera_sync_error_t* error);

/** A client reset was done. `before`, which is frozen, is the database as it was. Both are valid during the call
 * only, and `after` on this thread only. If `recovered` is false, changes that were not uploaded were discarded. */
typedef void (*tessera_after_client_reset_func_t)(void* userdata, tessera_database_t* before,
                                                  tessera_database_t* after, bool recovered);

/** `server_path`, such as "/teams/42", names the database on the server. All who use the same one have the same data.
 *  See docs/server_path.md for what it can contain. */
TESSERA_C_API tessera_errno_e tessera_sync_config_new(const tessera_user_t* user, const char* server_path,
                                                      tessera_sync_config_t** out_config);
TESSERA_C_API tessera_errno_e tessera_sync_config_set_error_callback(tessera_sync_config_t* config,
                                                                     tessera_sync_error_func_t callback,
                                                                     void* userdata,
                                                                     tessera_free_userdata_func_t free_userdata);
TESSERA_C_API tessera_errno_e tessera_sync_config_set_client_reset(tessera_sync_config_t* config,
                                                                   tessera_client_reset_mode_e mode,
                                                                   tessera_after_client_reset_func_t callback,
                                                                   void* userdata,
                                                                   tessera_free_userdata_func_t free_userdata);
/** When to stop synchronizing after the database was closed. */
TESSERA_C_API tessera_errno_e tessera_sync_config_set_stop_policy(tessera_sync_config_t* config,
                                                                  tessera_stop_policy_e policy);
/** Trust the certificates in this PEM file, instead of those of the system. */
TESSERA_C_API tessera_errno_e tessera_sync_config_set_trusted_certificates(tessera_sync_config_t* config,
                                                                           const char* path);
/** Send this header when connecting. */
TESSERA_C_API tessera_errno_e tessera_sync_config_set_http_header(tessera_sync_config_t* config, const char* name,
                                                                  const char* value);

/** Synchronize the database. Sets the schema mode to TESSERA_SCHEMA_ADDITIVE. NULL turns it off. */
TESSERA_C_API tessera_errno_e tessera_config_set_sync(tessera_config_t* config,
                                                      const tessera_sync_config_t* sync_config);

/** If `error` is TESSERA_ERR_NONE, `reference` is for tessera_reference_get_database(). This function gets the
 * handle, so it must be released. Otherwise it is NULL. */
typedef void (*tessera_opened_func_t)(void* userdata, tessera_reference_t* reference, tessera_errno_e error,
                                      const char* message);

/** Download everything before the database is opened. tessera_database_open() opens it at once and downloads
 *  afterwards. Releasing the task does not cancel it. */
TESSERA_C_API tessera_errno_e tessera_database_open_synced(const tessera_config_t* config,
                                                           tessera_opened_func_t callback, void* userdata,
                                                           tessera_free_userdata_func_t free_userdata,
                                                           tessera_open_task_t** out_task);
/** The callback may be called with TESSERA_ERR_OPERATION_ABORTED, or not at all. */
TESSERA_C_API tessera_errno_e tessera_open_task_cancel(tessera_open_task_t* task);

typedef enum tessera_session_state TESSERA_ENUM_INT {
    TESSERA_SESSION_ACTIVE = 0,
    /** The database is closed, and the last changes are being uploaded. */
    TESSERA_SESSION_DYING = 1,
    TESSERA_SESSION_INACTIVE = 2,
    TESSERA_SESSION_WAITING_FOR_TOKEN = 3,
    TESSERA_SESSION_PAUSED = 4
} tessera_session_state_e;

typedef enum tessera_connection_state TESSERA_ENUM_INT {
    TESSERA_CONNECTION_DISCONNECTED = 0,
    TESSERA_CONNECTION_CONNECTING = 1,
    TESSERA_CONNECTION_CONNECTED = 2
} tessera_connection_state_e;

/** The session of a synchronized database. TESSERA_ERR_ILLEGAL_OPERATION if it is not synchronized. While
 *  there is a handle to the session, the database file counts as open. */
TESSERA_C_API tessera_errno_e tessera_database_get_sync_session(const tessera_database_t* database,
                                                                tessera_sync_session_t** out_session);
TESSERA_C_API tessera_errno_e tessera_sync_session_get_state(const tessera_sync_session_t* session,
                                                             tessera_session_state_e* out_state);
TESSERA_C_API tessera_errno_e tessera_sync_session_get_connection_state(const tessera_sync_session_t* session,
                                                                        tessera_connection_state_e* out_state);
TESSERA_C_API tessera_errno_e tessera_sync_session_pause(tessera_sync_session_t* session);
TESSERA_C_API tessera_errno_e tessera_sync_session_resume(tessera_sync_session_t* session);

/** Call back once, when everything that is committed now is uploaded. */
TESSERA_C_API tessera_errno_e tessera_sync_session_on_uploaded(tessera_sync_session_t* session,
                                                               tessera_done_func_t callback, void* userdata,
                                                               tessera_free_userdata_func_t free_userdata);
/** Call back once, when everything that is on the server now is downloaded. */
TESSERA_C_API tessera_errno_e tessera_sync_session_on_downloaded(tessera_sync_session_t* session,
                                                                 tessera_done_func_t callback, void* userdata,
                                                                 tessera_free_userdata_func_t free_userdata);

typedef enum tessera_sync_direction TESSERA_ENUM_INT {
    TESSERA_SYNC_UPLOAD = 0,
    TESSERA_SYNC_DOWNLOAD = 1
} tessera_sync_direction_e;

/** `estimate` is from 0 to 1. */
typedef void (*tessera_progress_func_t)(void* userdata, uint64_t transferred_bytes, uint64_t transferable_bytes,
                                        double estimate);
/** Call back until the subscription is released, possibly before this returns. A call that has already begun on
 * another thread can go on after tessera_release(), but `free_userdata` waits for it. */
TESSERA_C_API tessera_errno_e tessera_sync_session_on_progress(tessera_sync_session_t* session,
                                                               tessera_sync_direction_e direction,
                                                               tessera_progress_func_t callback, void* userdata,
                                                               tessera_free_userdata_func_t free_userdata,
                                                               tessera_subscription_t** out_subscription);

typedef void (*tessera_connection_func_t)(void* userdata, tessera_connection_state_e old_state,
                                          tessera_connection_state_e new_state);
/** Call back until the subscription is released, as for tessera_sync_session_on_progress(). */
TESSERA_C_API tessera_errno_e tessera_sync_session_on_connection_change(tessera_sync_session_t* session,
                                                                        tessera_connection_func_t callback,
                                                                        void* userdata,
                                                                        tessera_free_userdata_func_t free_userdata,
                                                                        tessera_subscription_t** out_subscription);

/* ---- Shorthands for C --------------------------------------------------- */

static inline tessera_string_t tessera_string(const char* zero_terminated)
{
    tessera_string_t string;
    string.data = zero_terminated;
    string.size = 0;
    while (zero_terminated && zero_terminated[string.size])
        ++string.size;
    return string;
}

static inline tessera_value_t tessera_null_value(void)
{
    tessera_value_t value;
    value.type = TESSERA_VALUE_NULL;
    value.as.integer = 0;
    return value;
}

static inline tessera_value_t tessera_int_value(int64_t integer)
{
    tessera_value_t value;
    value.type = TESSERA_VALUE_INT;
    value.as.integer = integer;
    return value;
}

static inline tessera_value_t tessera_bool_value(bool boolean)
{
    tessera_value_t value;
    value.type = TESSERA_VALUE_BOOL;
    value.as.boolean = boolean;
    return value;
}

static inline tessera_value_t tessera_double_value(double number)
{
    tessera_value_t value;
    value.type = TESSERA_VALUE_DOUBLE;
    value.as.double_number = number;
    return value;
}

static inline tessera_value_t tessera_string_value(const char* zero_terminated)
{
    tessera_value_t value;
    value.type = TESSERA_VALUE_STRING;
    value.as.string = tessera_string(zero_terminated);
    return value;
}

static inline tessera_value_t tessera_link_value(tessera_link_t link)
{
    tessera_value_t value;
    value.type = TESSERA_VALUE_LINK;
    value.as.link = link;
    return value;
}

#endif /* TESSERA_TESSERA_H */

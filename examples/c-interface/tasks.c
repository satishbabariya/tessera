/* A to-do list, in C. See docs/c-interface.md.
 *
 *     cc tasks.c -o tasks $(pkg-config --cflags --libs tessera-c)
 *     ./tasks tasks.tess
 */

#include <tessera/tessera.h>

#include <stdio.h>
#include <stdlib.h>

/* Every call can fail, and says why. */
static void check(tessera_errno_e error)
{
    if (error != TESSERA_ERR_NONE) {
        fprintf(stderr, "%s: %s\n", tessera_error_name(error), tessera_last_error_message());
        exit(1);
    }
}

static void tasks_changed(void* userdata, const tessera_changes_t* changes)
{
    (void)userdata;
    printf("%zu added, %zu modified\n", tessera_changes_get_indexes(changes, TESSERA_CHANGE_INSERTED, NULL, 0),
           tessera_changes_get_indexes(changes, TESSERA_CHANGE_MODIFIED, NULL, 0));
}

int main(int argc, char** argv)
{
    const char* const titles[] = {"Buy milk", "Call Ada", "Write to Bob"};
    const char* const by_title[] = {"title"};
    const bool ascending[] = {true};
    tessera_schema_t* schema;
    tessera_config_t* config;
    tessera_database_t* database;
    tessera_results_t *open_tasks, *sorted;
    tessera_subscription_t* subscription;
    tessera_class_key_t task_class;
    tessera_property_key_t title, done;
    tessera_value_t value;
    tessera_query_arg_t arg;
    size_t i, count;

    if (argc != 2) {
        fprintf(stderr, "usage: %s <file>\n", argv[0]);
        return 2;
    }

    /* What the database has */
    check(tessera_schema_new(&schema));
    check(tessera_schema_add_class(schema, "Task", TESSERA_CLASS_TOP_LEVEL));
    check(tessera_schema_add_property(schema, "_id", TESSERA_PROPERTY_INT, TESSERA_COLLECTION_NONE,
                                      TESSERA_PROPERTY_PRIMARY_KEY, NULL));
    check(tessera_schema_add_property(schema, "title", TESSERA_PROPERTY_STRING, TESSERA_COLLECTION_NONE,
                                      TESSERA_PROPERTY_DEFAULT, NULL));
    check(tessera_schema_add_property(schema, "done", TESSERA_PROPERTY_BOOL, TESSERA_COLLECTION_NONE,
                                      TESSERA_PROPERTY_DEFAULT, NULL));

    check(tessera_config_new(argv[1], &config));
    check(tessera_config_set_schema(config, schema, 0));
    check(tessera_database_open(config, &database));
    tessera_release(config);
    tessera_release(schema);

    check(tessera_database_find_class(database, "Task", &task_class));
    check(tessera_database_find_property(database, task_class, "title", &title));
    check(tessera_database_find_property(database, task_class, "done", &done));

    /* Results are live, and tell you when they change */
    value = tessera_bool_value(false);
    arg.values = &value;
    arg.count = 1;
    arg.is_list = false;
    check(tessera_query(database, task_class, "done = $0", &arg, 1, &open_tasks));
    check(tessera_results_sort(open_tasks, by_title, ascending, 1, &sorted));
    check(tessera_results_on_change(sorted, NULL, 0, tasks_changed, NULL, NULL, &subscription));

    /* All or nothing */
    check(tessera_database_begin_write(database));
    for (i = 0; i < 3; ++i) {
        tessera_object_t* task;
        value = tessera_int_value((int64_t)i);
        check(tessera_object_create_with_primary_key(database, task_class, &value, &task, NULL));
        value = tessera_string_value(titles[i]);
        check(tessera_object_set_value(task, title, &value));
        value = tessera_bool_value(i == 1);
        check(tessera_object_set_value(task, done, &value));
        tessera_release(task);
    }
    check(tessera_database_commit(database));
    check(tessera_database_refresh(database, NULL)); /* Calls tasks_changed() */

    check(tessera_results_count(sorted, &count));
    for (i = 0; i < count; ++i) {
        tessera_object_t* task;
        check(tessera_results_get_object(sorted, i, &task));
        check(tessera_object_get_value(task, title, &value));
        printf("to do: %.*s\n", (int)value.as.string.size, value.as.string.data);
        tessera_release(task);
    }

    tessera_release(subscription);
    tessera_release(sorted);
    tessera_release(open_tasks);
    tessera_release(database);
    return 0;
}

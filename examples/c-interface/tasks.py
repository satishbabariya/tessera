"""The same to-do list as tasks.c, in Python, with nothing but its standard library.

    python3 tasks.py /path/to/libtessera-c.so tasks.tess

It shows what a binding for a language has to do: declare the functions, turn errors
into exceptions, and release what is not used any more. See docs/c-interface.md.
"""

import ctypes
import sys
from ctypes import POINTER, byref, c_bool, c_char_p, c_int, c_int32, c_int64, c_size_t, c_uint, c_uint32, c_uint64
from ctypes import c_void_p


class String(ctypes.Structure):
    _fields_ = [("data", c_void_p), ("size", c_size_t)]


class Timestamp(ctypes.Structure):
    _fields_ = [("seconds", c_int64), ("nanoseconds", c_int32)]


class Link(ctypes.Structure):
    _fields_ = [("object_key", c_int64), ("class_key", c_uint32)]


class As(ctypes.Union):
    _fields_ = [
        ("integer", c_int64),
        ("boolean", c_bool),
        ("string", String),  # Also for binary
        ("timestamp", Timestamp),
        ("float_number", ctypes.c_float),
        ("double_number", ctypes.c_double),
        ("link", Link),
        ("bytes", ctypes.c_uint8 * 16),  # Object IDs, UUIDs and decimals
    ]


class Value(ctypes.Structure):
    _fields_ = [("type", c_int), ("as_", As)]


class QueryArg(ctypes.Structure):
    _fields_ = [("values", POINTER(Value)), ("count", c_size_t), ("is_list", c_bool)]


NULL, INT, BOOL, STRING = 0, 1, 2, 3  # tessera_value_type_e
PROPERTY_INT, PROPERTY_BOOL, PROPERTY_STRING = 0, 1, 2  # tessera_property_type_e
PRIMARY_KEY = 2  # tessera_property_flags_e
INSERTED, MODIFIED = 1, 2  # tessera_change_kind_e

OnChange = ctypes.CFUNCTYPE(None, c_void_p, c_void_p)

FUNCTIONS = {
    "schema_new": [POINTER(c_void_p)],
    "schema_add_class": [c_void_p, c_char_p, c_int],
    "schema_add_property": [c_void_p, c_char_p, c_int, c_int, c_uint, c_char_p],
    "config_new": [c_char_p, POINTER(c_void_p)],
    "config_set_schema": [c_void_p, c_void_p, c_uint64],
    "database_open": [c_void_p, POINTER(c_void_p)],
    "database_find_class": [c_void_p, c_char_p, POINTER(c_uint32)],
    "database_find_property": [c_void_p, c_uint32, c_char_p, POINTER(c_int64)],
    "database_begin_write": [c_void_p],
    "database_commit": [c_void_p],
    "database_rollback": [c_void_p],
    "database_refresh": [c_void_p, POINTER(c_bool)],
    "object_create_with_primary_key": [c_void_p, c_uint32, POINTER(Value), POINTER(c_void_p), POINTER(c_bool)],
    "object_get_value": [c_void_p, c_int64, POINTER(Value)],
    "object_set_value": [c_void_p, c_int64, POINTER(Value)],
    "query": [c_void_p, c_uint32, c_char_p, POINTER(QueryArg), c_size_t, POINTER(c_void_p)],
    "results_count": [c_void_p, POINTER(c_size_t)],
    "results_get_object": [c_void_p, c_size_t, POINTER(c_void_p)],
    "results_on_change": [c_void_p, c_void_p, c_size_t, OnChange, c_void_p, c_void_p, POINTER(c_void_p)],
}


class TesseraError(Exception):
    pass


class Library:
    def __init__(self, path):
        self.library = ctypes.CDLL(path)
        self.library.tessera_release.argtypes = [c_void_p]
        self.library.tessera_release.restype = None
        self.library.tessera_last_error_message.restype = c_char_p
        self.library.tessera_error_name.restype = c_char_p
        self.library.tessera_error_name.argtypes = [c_int]
        self.library.tessera_changes_get_indexes.restype = c_size_t
        self.library.tessera_changes_get_indexes.argtypes = [c_void_p, c_int, c_void_p, c_size_t]
        for name, arguments in FUNCTIONS.items():
            function = getattr(self.library, "tessera_" + name)
            function.argtypes = arguments
            function.restype = c_int

    def call(self, name, *arguments):
        error = getattr(self.library, "tessera_" + name)(*arguments)
        if error:
            kind = self.library.tessera_error_name(error).decode()
            raise TesseraError(f"{kind}: {self.library.tessera_last_error_message().decode()}")

    def make(self, name, *arguments):
        """Call a function whose last parameter is a new handle."""
        out = c_void_p()
        self.call(name, *arguments, byref(out))
        return Handle(self, out.value)


class Handle:
    def __init__(self, library, pointer):
        self.library = library
        self._as_parameter_ = c_void_p(pointer)  # So ctypes can pass it

    def __del__(self):
        self.library.library.tessera_release(self._as_parameter_)


def to_value(python_value):
    """Also returns what has to stay alive while the value is used."""
    value = Value(type=NULL)
    data = None
    if isinstance(python_value, bool):
        value.type, value.as_.boolean = BOOL, python_value
    elif isinstance(python_value, int):
        value.type, value.as_.integer = INT, python_value
    elif isinstance(python_value, str):
        data = python_value.encode()
        value.type = STRING
        value.as_.string = String(ctypes.cast(c_char_p(data), c_void_p), len(data))
    elif python_value is not None:
        raise TypeError(f"no value for {type(python_value)}")
    return value, data


def to_python(value):
    if value.type == INT:
        return value.as_.integer
    if value.type == BOOL:
        return value.as_.boolean
    if value.type == STRING:  # A copy, as the string is in the database
        return ctypes.string_at(value.as_.string.data, value.as_.string.size).decode()
    assert value.type == NULL, "This example knows only the types that it uses"
    return None


class Database:
    def __init__(self, library, path, classes, configure=lambda config: None):
        """`configure` can set more in the configuration, such as sync."""
        self.library = library
        schema = library.make("schema_new")
        for name, properties in classes.items():
            library.call("schema_add_class", schema, name.encode(), 0)
            for property_name, (kind, flags) in properties.items():
                library.call("schema_add_property", schema, property_name.encode(), kind, 0, flags, None)
        config = library.make("config_new", path.encode())
        library.call("config_set_schema", config, schema, 0)
        configure(config)
        self.handle = library.make("database_open", config)

        self.classes = {}
        self.properties = {}
        for name, properties in classes.items():
            class_key = c_uint32()
            library.call("database_find_class", self.handle, name.encode(), byref(class_key))
            self.classes[name] = class_key.value
            for property_name in properties:
                key = c_int64()
                library.call("database_find_property", self.handle, class_key, property_name.encode(), byref(key))
                self.properties[name, property_name] = key.value

    def __enter__(self):
        self.library.call("database_begin_write", self.handle)

    def __exit__(self, error, *_):
        self.library.call("database_rollback" if error else "database_commit", self.handle)

    def put(self, class_name, primary_key, **properties):
        value, _data = to_value(primary_key)
        out = c_void_p()
        self.library.call("object_create_with_primary_key", self.handle, self.classes[class_name], byref(value),
                          byref(out), None)
        item = Handle(self.library, out.value)
        for name, python_value in properties.items():
            value, _data = to_value(python_value)
            self.library.call("object_set_value", item, self.properties[class_name, name], byref(value))

    def query(self, class_name, query, *arguments):
        values = [to_value(argument) for argument in arguments]
        args = (QueryArg * len(values))(*(QueryArg(ctypes.pointer(value), 1, False) for value, _data in values))
        handle = self.library.make("query", self.handle, self.classes[class_name], query.encode(), args, len(args))
        return Results(self, class_name, handle)

    def refresh(self):
        self.library.call("database_refresh", self.handle, None)


class Results:
    def __init__(self, database, class_name, handle):
        self.database, self.class_name, self.handle = database, class_name, handle

    def __len__(self):
        count = c_size_t()
        self.database.library.call("results_count", self.handle, byref(count))
        return count.value

    def get(self, index, name):
        library = self.database.library
        item = library.make("results_get_object", self.handle, index)
        value = Value()
        library.call("object_get_value", item, self.database.properties[self.class_name, name], byref(value))
        return to_python(value)

    def on_change(self, function):
        """Keep what this returns for as long as you want to be called."""
        library = self.database.library
        count = library.library.tessera_changes_get_indexes
        callback = OnChange(lambda _, changes: function(count(changes, INSERTED, None, 0),
                                                        count(changes, MODIFIED, None, 0)))
        return library.make("results_on_change", self.handle, None, 0, callback, None, None), callback


def main():
    if len(sys.argv) != 3:
        sys.exit(f"usage: {sys.argv[0]} <library> <file>")
    database = Database(Library(sys.argv[1]), sys.argv[2], {
        "Task": {"_id": (PROPERTY_INT, PRIMARY_KEY), "title": (PROPERTY_STRING, 0), "done": (PROPERTY_BOOL, 0)},
    })
    open_tasks = database.query("Task", "done = $0 SORT(title ASC)", False)
    subscription = open_tasks.on_change(lambda added, modified: print(f"{added} added, {modified} modified"))

    with database:
        for index, title in enumerate(["Buy milk", "Call Ada", "Write to Bob"]):
            database.put("Task", index, title=title, done=index == 1)
    database.refresh()  # Calls the function above

    for index in range(len(open_tasks)):
        print("to do:", open_tasks.get(index, "title"))
    del subscription


if __name__ == "__main__":
    main()

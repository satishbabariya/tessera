# The array of keys was shorter than the array it was indexed with

Date: 2026-12-25
Task: 0.9.0, limiting how large the server's files grow
Status: done

Found by a random test written for something else: the history compactor, which
applies random changes to two copies of a database and compares them.

`ArrayMixed` holds the values of a `Mixed` property for one cluster, up to 256
objects. An element that is a list, set or dictionary also has a key, kept in a
separate array. `ArrayMixed::set_key()` makes that array only as long as it needs
to be, so with a collection in the second of a hundred objects it has two
elements. `get_key()` knows this and returns zero past the end.

`insert()`, `erase()` and `move()` did not. They used the index of the object as
an index in the array of keys. The bounds are checked by `TESSERA_ASSERT_DEBUG`,
so a debug build stopped at `ndx <= m_size` in `array.cpp`, and a release build
moved memory from beyond the end of the array.

It takes nothing unusual to get there:

```cpp
obj.set_collection(col, CollectionType::List); // on the second object
for (int i = 5; i < 600; ++i)
    table->create_object_with_primary_key(i);
```

Before the fix, a release build of that test ended in a segmentation fault three
times out of three. It needs no sync.

## Why nothing noticed

The tests for collections in `Mixed` use tables with one or a few objects, and
set the collection on the last one, or on every one. In all of those the array of
keys is as long as the array of values.

## The fix

The three functions leave the array of keys alone beyond its end, which is what
`get_key()` already takes the missing elements to mean. The array is not made
longer, so files are as they were.

`ArrayMixed_FewerKeysThanElements` tests the three functions, and
`ArrayMixed_CollectionInOneOfManyObjects` is the case above.

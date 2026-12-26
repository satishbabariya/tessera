# Moving a list inside a list destroyed it

Date: 2026-12-26
Task: 0.10.0, closing what 0.9.0 left open about the size of the server's files
Status: done

Found by the same random test as
[4-a-key-array-shorter-than-its-elements.md](4-a-key-array-shorter-than-its-elements.md),
after it was taught to move elements of lists in `Mixed` properties. It ended with
`Not a list` in one of forty runs, on a machine of the CI.

`Lst<Mixed>::move()` inserts null at the new place, swaps the two elements and
erases the old place. `swap()` is a `get()` of both and a `set()` of both. That is
right for values. For a list or dictionary, the element is only a reference to
where it is stored, and `ArrayMixed::set()` destroys the collection that it
replaces with something else. So the first `set()` freed the collection, and the
second one stored a reference to the space that was now free.

The key by which a collection is found was reset as well, so it could not be
opened after a move, or another element was found in its place.

```cpp
list->insert_collection(0, CollectionType::List);
list->add(1);
list->move(0, 1);
list->get_list(1)->size();  // Throws "This collection is no more"
```

`Group::verify()` stops at once after that. Without it, the next write can put
something else in the freed space. It needs no sync, and all versions since 0.1.0
do it, as does realm-core. With sync, every client and the server did the same on
their own when they got the change.

## The fix

`ArrayMixed::take()` removes an element and leaves alone what it refers to, and
`put()` stores it in another place with its key. `swap()` uses these. An accessor
of a moved collection also stays valid now, because it goes by the key.

`List_NestedCollection_MoveAndSwap` moves and swaps all kinds of elements in a
list that is longer than a leaf of its tree.

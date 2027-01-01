# Getting started

See two clients share a list, build Tessera, and use it from a program of your own. The first
step takes a minute and needs no compiler. The rest takes about fifteen, most of which is the
compiler's work.

## 1. See it work

You need Python 3.8 or later. From
[the release page](https://github.com/satishbabariya/tessera/releases/latest), download the
file for your computer whose name starts with `tessera-c-`: `linux-x64`, `linux-arm64`,
`macos-arm64` for a Mac with Apple silicon, or `windows-x64`. Releases after 1.2.0 have them.
For anything else, do step 2 first.

Then, in the folder that you downloaded it to:

```sh
tar xzf tessera-c-*.tar.gz
cd tessera-c-*/
python3 examples/shopping-list-web/demo.py .
```

On a Mac, run `xattr -dr com.apple.quarantine .` before the last line. It says that you trust
the files, which are not signed by a developer that Apple knows. In PowerShell on Windows:

```powershell
Expand-Archive tessera-c-*-windows-x64.zip .
cd tessera-c-*-windows-x64
Get-ChildItem -Recurse | Unblock-File
python examples/shopping-list-web/demo.py .
```

It opens a page with two phones that have the same shopping list:

![Two phones with the same shopping list, both offline and with different changes](shopping-list.png)

1. Add Milk on one phone. It appears on the other.
2. Take both offline. Press + for Milk on both, and tick it off on one. Each phone goes on
   working, and now they differ.
3. Go online again. Both presses count, and the tick is there too. Nobody had to resolve a
   conflict, and nothing was lost.

Each phone is a database file with a sync client, and they only meet at a sync server, which
runs on your computer too. If you work on a machine without a browser, add `--no-browser`.
Ctrl+C stops everything and removes the files.

This is all you need to use Tessera from a language other than C++: the download has the
library, and its `README` says how to go on.

## 2. Build it

There are no packages for C++ yet, so you need a C++ compiler, CMake 3.25 or later, Git
and Python 3.

**On Ubuntu 24.04** (other distributions have the same under similar names):

```sh
sudo apt-get install build-essential cmake git python3 libssl-dev zlib1g-dev
```

**On a Mac,** with [Homebrew](https://brew.sh):

```sh
xcode-select --install   # if you do not have the command-line tools yet
brew install cmake python
```

Then, on both:

```sh
git clone --depth 1 https://github.com/satishbabariya/tessera
cd tessera
cmake -B build -DCMAKE_BUILD_TYPE=Release -DTESSERA_NO_TESTS=ON
cmake --build build --parallel 4
cmake --install build --prefix build/installed
```

Building took three minutes on a PC with four processor cores. Use a higher number if you
have more. Everything stays in this folder: delete it, and Tessera is gone.
[Windows](#on-windows) needs other commands.

The page of step 1 works with what you built, too:

```sh
python3 examples/shopping-list-web/demo.py build/installed
```

## 3. Use it from a program

[examples/shopping-list-cpp](../examples/shopping-list-cpp/shopping-list.cpp) is the same
list for the command line, in about 200 lines of C++. Build it, and use it without any
server:

```sh
cmake -S examples/shopping-list-cpp -B build/shopping-list \
      -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PWD/build/installed"
cmake --build build/shopping-list

mkdir build/try
cd build/try
../shopping-list/shopping-list home.tess add Milk 2
../shopping-list/shopping-list home.tess add Bread
../shopping-list/shopping-list home.tess bought Bread
../shopping-list/shopping-list home.tess list
```

```
[x] 1 Bread
[ ] 2 Milk
```

Everything is in the file `home.tess`. These are the parts of the program that matter.

**Say what the database has.** A primary key, here the name, identifies an object:

```cpp
tessera::Schema schema = {
    {"Item",
     {
         {"_id", PropertyType::String, tessera::Property::IsPrimary{true}},
         {"quantity", PropertyType::Int},
         {"bought", PropertyType::Bool},
     }},
};

tessera::Database::Config config;
config.path = "home.tess";
config.schema = schema;
config.schema_version = 0;
auto database = tessera::Database::get_shared_database(config);
```

**Change it in a transaction.** All of it happens, or nothing does, even if the power fails:

```cpp
database->begin_transaction();
tessera::Obj item = database->get_class("Item").create_object("Milk").first;
item.add_int("quantity", 2);
item.set("bought", false);
database->commit_transaction();
```

`create_object()` gives you the Milk that is there already, if there is one. `add_int()` is
why both presses of + counted: it says "two more", where `set()` says "it is two now". If two
people `set()` the same property, the last one wins.

**Read it.** Results are live, and always have what is in the database:

```cpp
tessera::Results items = tessera::Results(database->get_class("Item")).sort({{"_id", true}});
for (size_t i = 0; i < items.size(); ++i)
    std::cout << items.get(i).get<tessera::String>("_id") << "\n";
```

**Be told about changes,** no matter who makes them:

```cpp
auto token = items.add_notification_callback([&](const tessera::CollectionChangeSet& changes) {
    // changes.insertions, changes.deletions and changes.modifications say what to redraw
});
```

It is called while your program calls `database->refresh()`, as the example does twenty times
a second. A program with an event loop gives Tessera a
[scheduler](../src/tessera/object-store/util/scheduler.hpp) instead, in `config.scheduler`,
and is then woken up. Apple's run loop, Android's looper and web pages work without that.

To see that, run this in one terminal, and add something from a second one in the same
folder:

```sh
../shopping-list/shopping-list home.tess watch
```

## 4. Share it

Sync needs a server, which you have built already. Everybody who connects needs an access
token. The server checks tokens with a public key, and whoever has the private key can make
them. In `build/try`:

```sh
../installed/bin/tessera-token --generate-keys private.pem public.pem
../installed/bin/tessera-token --key private.pem --identity ada --expires-in 86400 > ada.token
mkdir data
../installed/bin/tessera-sync-server --root data --public-key public.pem
```

It is ready when it says "Listening on localhost:7800". Leave it running, and in a second
terminal, again in `build/try`, give the program the server and the token:

```sh
../shopping-list/shopping-list ada.tess --server ws://localhost:7800/tessera-sync --token ada.token add Milk 2
../shopping-list/shopping-list bob.tess --server ws://localhost:7800/tessera-sync --token ada.token list
```

```
[ ] 2 Milk
```

`bob.tess` is a new file, and got the list from the server. Stop the server with
Ctrl+C, and add something to both lists: that works, and they agree once the server is back
and both have connected again. In a real application, every user has a token of their own.

Use new files for this. One that was made without sync, such as `home.tess`, cannot be
synchronized.

In the program, all that sync adds is this, before the database is opened:

```cpp
auto manager = tessera::SyncManager::create(tessera::SyncClientConfig{});
manager->set_server_url("ws://localhost:7800/tessera-sync");
auto user = tessera::TokenUser::create(manager, "ada", token);

config.sync_config = std::make_shared<tessera::SyncConfig>(user, "/shopping-list");
config.schema_mode = tessera::SchemaMode::AdditiveExplicit;
```

`/shopping-list` names the list on the server, and all who use that name share it. Writing,
reading and being told about changes stay as they were. Writing never waits for the network:
it changes the file, and sync follows.

## Your own program

Copy [examples/shopping-list-cpp](../examples/shopping-list-cpp), with its `CMakeLists.txt`,
to a folder of your own. Tell CMake where Tessera is with `-DCMAKE_PREFIX_PATH`, as above.

Where to go from here:

* [The README](../README.md#self-hosting) says how to run a server for other people, with TLS and your own login
  service, and what an application does when a token expires or a client gets stuck.
* There is a server that you do not have to build, for machines that only need that. The
  table in [the README](../README.md#self-hosting) says for which systems and since which version.
* [The C interface](c-interface.md) is for other languages. The demo above uses it from
  Python, and is a complete example.
* [Stability](stability.md) says what stays compatible, and
  [ARCHITECTURE.md](../ARCHITECTURE.md) how it all works.

If something here did not work, that is a bug in this guide. Please
[report it](https://github.com/satishbabariya/tessera/issues).

## On Windows

You need Visual Studio with "Desktop development with C++", Git, Python 3, and
[vcpkg](https://learn.microsoft.com/vcpkg/get_started/get-started) with `VCPKG_ROOT` set to
its folder. In "Developer PowerShell for VS":

```powershell
git clone --depth 1 https://github.com/satishbabariya/tessera
cd tessera
& "$env:VCPKG_ROOT\vcpkg" install --classic zlib:x64-windows-static openssl:x64-windows-static
$vcpkg = "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake", "-DVCPKG_TARGET_TRIPLET=x64-windows-static"
cmake -B build -A x64 -DTESSERA_NO_TESTS=ON $vcpkg
cmake --build build --config Release --parallel 4
cmake --install build --config Release --prefix build/installed
python examples/shopping-list-web/demo.py build/installed
```

And for the program in step 3:

```powershell
cmake -S examples/shopping-list-cpp -B build/shopping-list -A x64 $vcpkg "-DCMAKE_PREFIX_PATH=$PWD/build/installed"
cmake --build build/shopping-list --config Release
build\shopping-list\Release\shopping-list.exe home.tess add Milk 2
```

From there it is the same, with `\` in paths. In step 4, make the file with the token like
this, because `>` in Windows PowerShell writes a format that the program does not read:

```powershell
build\installed\bin\tessera-token.exe --key private.pem --identity ada --expires-in 86400 | Out-File -Encoding ascii ada.token
```

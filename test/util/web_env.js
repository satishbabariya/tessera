// Linked into the test executables for Emscripten, which has no environment.
//
// The tests are configured with UNITTEST_* variables. They come from the real
// environment in Node, and from the address of the page in a browser:
// tessera-tests.html?UNITTEST_FILTER=Table_*
Module["preRun"] = [].concat(Module["preRun"] || [], () => {
    const settings = typeof process === "object" && process.versions?.node
        ? Object.entries(process.env)
        : [...new URLSearchParams(location.search)];
    for (const [name, value] of settings) {
        if (name.startsWith("UNITTEST_"))
            ENV[name] = value;
    }
});

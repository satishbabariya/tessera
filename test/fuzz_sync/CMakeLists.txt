# Fuzz targets for what the sync server reads from the network.
#
# Each is an ordinary program first, so every build compiles it and ctest runs
# its seeds: a harness nothing builds stops compiling without anyone noticing.
# With TESSERA_LIBFUZZER the same source is also linked against libFuzzer.
function(add_sync_fuzz_target name)
    add_executable(${name} ${name}.cpp standalone_main.cpp fuzz_target.hpp)
    target_link_libraries(${name} SyncServer)
    add_test(NAME ${name} COMMAND ${name})
    if(TESSERA_LIBFUZZER)
        # The option links libFuzzer, and its main(), into everything.
        target_link_options(${name} PRIVATE -fno-sanitize=fuzzer)
        add_executable(${name}-libfuzzer ${name}.cpp fuzz_target.hpp)
        target_link_libraries(${name}-libfuzzer SyncServer)
    endif()
endfunction()

add_sync_fuzz_target(fuzz_server_upload)
add_sync_fuzz_target(fuzz_messages)

# The C interface, <tessera/tessera.h>. It is one shared library with everything
# in it, which exports the functions of the header and nothing else, so that
# languages that load a library at run time can use it, and so that it does not
# matter what C++ code the program has besides.

set(C_SOURCES
    changes.cpp
    database.cpp
    library.cpp
    object.cpp
    results.cpp

    internal.hpp
    ../tessera.h
)
if(TESSERA_ENABLE_SYNC)
    list(APPEND C_SOURCES sync.cpp)
endif()

# The same as a static library, for platforms on which a program is one file,
# and for the test suites.
add_library(CStatic STATIC EXCLUDE_FROM_ALL ${C_SOURCES})
target_compile_definitions(CStatic PUBLIC TESSERA_C_STATIC=1)
target_link_libraries(CStatic PUBLIC ObjectStore)

if(EMSCRIPTEN OR CMAKE_SYSTEM_NAME MATCHES "^(iOS|tvOS|watchOS|visionOS)$")
    set(c_target CStatic)
    set_target_properties(CStatic PROPERTIES EXPORT_NAME C EXCLUDE_FROM_ALL OFF)
else()
    set(c_target C)
    add_library(C SHARED ${C_SOURCES})
    target_compile_definitions(C PRIVATE TESSERA_C_BUILDING=1)
    target_link_libraries(C PRIVATE ObjectStore)
    target_include_directories(C INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../..>
        $<INSTALL_INTERFACE:include>)
    set_target_properties(C PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)

    # Other libraries have another name in a debug build. This one is looked up by
    # name in more ways than CMake's: pkg-config, dlopen(). On Windows, a debug
    # build cannot be mixed with others, so there it does matter.
    if(NOT WIN32)
        set_target_properties(C PROPERTIES DEBUG_POSTFIX "")
    endif()

    # Android looks for a library by its exact name. On other platforms, a
    # program finds the version that it was built with. Versions 0.x
    # could change the interface at any time.
    if(NOT ANDROID)
        if(CONFIG_VERSION_MAJOR EQUAL 0)
            set(so_version 0.${CONFIG_VERSION_MINOR})
        else()
            set(so_version ${CONFIG_VERSION_MAJOR})
        endif()
        set_target_properties(C PROPERTIES
            VERSION ${CONFIG_VERSION_MAJOR}.${CONFIG_VERSION_MINOR}.${CONFIG_VERSION_PATCH}
            SOVERSION ${so_version})
    endif()

    # Hiding is not enough: some code of the C++ standard library is always
    # visible, and must not take the place of that of the program, or the
    # reverse.
    if(APPLE)
        set(exports ${CMAKE_CURRENT_SOURCE_DIR}/exports.apple)
        target_link_options(C PRIVATE "LINKER:-exported_symbols_list,${exports}")
        set_target_properties(C PROPERTIES LINK_DEPENDS ${exports})
    elseif(NOT WIN32)
        set(exports ${CMAKE_CURRENT_SOURCE_DIR}/exports.map)
        target_link_options(C PRIVATE "LINKER:--version-script=${exports}" "LINKER:-Bsymbolic")
        set_target_properties(C PROPERTIES LINK_DEPENDS ${exports})
    endif()
endif()

set_target_properties(${c_target} PROPERTIES OUTPUT_NAME tessera-c)
add_library(Tessera::C ALIAS ${c_target})

install(TARGETS ${c_target} EXPORT tessera
        RUNTIME DESTINATION bin COMPONENT runtime
        LIBRARY DESTINATION lib COMPONENT runtime NAMELINK_COMPONENT devel
        ARCHIVE DESTINATION lib COMPONENT devel)

if(NOT c_target STREQUAL CStatic)
    configure_file(tessera-c.pc.in tessera-c.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/tessera-c.pc
            DESTINATION lib/pkgconfig
            COMPONENT devel)
endif()

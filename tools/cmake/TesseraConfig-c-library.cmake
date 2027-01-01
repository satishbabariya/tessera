# The CMake package of the C library download. That has only the C interface, so this has
# only the target Tessera::C. The package of a Tessera that you built has the same target,
# and those for C++.
get_filename_component(_tessera_root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

if(NOT TARGET Tessera::C)
    add_library(Tessera::C SHARED IMPORTED)
    set_target_properties(Tessera::C PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${_tessera_root}/include")
    if(WIN32)
        set_target_properties(Tessera::C PROPERTIES
            IMPORTED_LOCATION "${_tessera_root}/bin/tessera-c.dll"
            IMPORTED_IMPLIB "${_tessera_root}/lib/tessera-c.lib")
    else()
        set_target_properties(Tessera::C PROPERTIES
            IMPORTED_LOCATION "${_tessera_root}/lib/libtessera-c${CMAKE_SHARED_LIBRARY_SUFFIX}")
    endif()
endif()

unset(_tessera_root)

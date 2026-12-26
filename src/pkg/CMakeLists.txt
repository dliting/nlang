#nlang_pkg — the package-manager library (v0.17.0, design D9): versions
#and ranges, the embedded manifest, the .nproj reader, the lock file,
#the local registry and the resolver. Sits above nlang_core (NcuChecksum,
#the .npkg reader) and beside the compiler/vm pair; they never link it.
add_library(nlang_pkg
    VersionRange.cpp
)
target_include_directories(nlang_pkg
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

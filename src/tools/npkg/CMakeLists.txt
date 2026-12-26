#npkg - the package-manager CLI (v0.16.25, design D8): install/publish/
#list. Links nlang_pkg only (the manager's whole surface); nlang_core
#PUBLIC rides along through nlang_pkg, listed explicitly for the
#container/exit-code headers npkg includes directly.
add_executable(npkg
    main.cpp
    Install.cpp
    Publish.cpp
    List.cpp
)

#UTF-8 active code page (full-Unicode argv and paths; see the manifest).
if(MSVC)
    target_sources(npkg PRIVATE ${PROJECT_SOURCE_DIR}/cmake/nlang-utf8.manifest)
endif()

target_link_libraries(npkg
    PRIVATE
        nlang_pkg
        nlang_core
        tinyxml2
        nlang_version
)

# ASan runtime provisioning (see the root CMakeLists): one sweep covers
# this directory's executable targets.
_nlang_sweep_asan_runtime("${CMAKE_CURRENT_SOURCE_DIR}")

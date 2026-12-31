add_executable(ncc
    main.cpp
    ProjectBuild.cpp
    VerifyCommand.cpp
    VerifyOptions.cpp
    VerifyProperties.cpp
    RunProgram.cpp
)

#UTF-8 active code page (full-Unicode argv and paths; see the manifest).
if(MSVC)
    target_sources(ncc PRIVATE ${PROJECT_SOURCE_DIR}/cmake/nlang-utf8.manifest)
endif()

target_include_directories(ncc
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
)

target_link_libraries(ncc
    PRIVATE
        nlang_compiler
        nlang_runtime
        nlang_vm
        nlang_langservice
        nlang_pkg
        tinyxml2  # VerifyCommand reads verification-plan XML directly
        nlang_version
)

# ASan runtime provisioning (see the root CMakeLists): one sweep covers
# this directory's executable targets.
_nlang_sweep_asan_runtime("${CMAKE_CURRENT_SOURCE_DIR}")

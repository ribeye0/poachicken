# Build the same worker against baseline ggml in a separate CMake cache. The
# source checkouts are shared so building a portable desktop needs no second download.
include(ExternalProject)
FetchContent_GetProperties(kissfft SOURCE_DIR kissfft_source)
set(companion_args
    -DPOACHICKEN_CPU_COMPANION=ON
    -DBUILD_TESTING=OFF
    "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
    "-DQt6_DIR=${Qt6_DIR}"
    "-DFETCHCONTENT_SOURCE_DIR_WHISPER_CPP=${whisper_cpp_SOURCE_DIR}"
    "-DFETCHCONTENT_SOURCE_DIR_POACHICKEN_EIGEN=${poachicken_eigen_SOURCE_DIR}"
    "-DFETCHCONTENT_SOURCE_DIR_POACHICKEN_FBANK=${poachicken_fbank_SOURCE_DIR}"
    "-DFETCHCONTENT_SOURCE_DIR_KISSFFT=${kissfft_source}")
foreach(setting QT_HOST_PATH CMAKE_TOOLCHAIN_FILE CMAKE_SYSROOT CMAKE_C_COMPILER CMAKE_CXX_COMPILER)
    if(${setting})
        list(APPEND companion_args "-D${setting}=${${setting}}")
    endif()
endforeach()
# --config is needed for multi-config generators; single-config builds use their cache.
set(companion_config "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Release>")
ExternalProject_Add(poachicken-portable-worker
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
    BINARY_DIR "${CMAKE_BINARY_DIR}/cpu-worker"
    DOWNLOAD_COMMAND ""
    UPDATE_COMMAND ""
    CMAKE_ARGS ${companion_args}
    BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --config "${companion_config}" --target poachicken-cli --parallel 2
    BUILD_ALWAYS TRUE
    INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR> --config "${companion_config}"
                    --component poachicken-cpu --prefix "$<TARGET_FILE_DIR:poachicken-cli>"
    EXCLUDE_FROM_ALL TRUE)
add_dependencies(poachicken poachicken-portable-worker)

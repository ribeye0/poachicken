# Compile the pinned whisper.cpp with our window scheduler; keep upstream and
# developer-provided FetchContent source directories pristine.
find_package(Git REQUIRED)
set(whisper_overlay "${CMAKE_CURRENT_BINARY_DIR}/poachicken-whisper")
file(MAKE_DIRECTORY "${whisper_overlay}")
configure_file("${whisper_cpp_SOURCE_DIR}/src/whisper.cpp" "${whisper_overlay}/whisper.cpp" COPYONLY)
set(window_patch "${CMAKE_CURRENT_SOURCE_DIR}/cmake/whisper-windows.patch")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${window_patch}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${CMAKE_CURRENT_BINARY_DIR}"
    "${GIT_EXECUTABLE}" apply --no-index --whitespace=nowarn "${window_patch}"
    WORKING_DIRECTORY "${whisper_overlay}" COMMAND_ERROR_IS_FATAL ANY)
get_target_property(whisper_sources whisper SOURCES)
list(REMOVE_ITEM whisper_sources whisper.cpp)
list(APPEND whisper_sources "${whisper_overlay}/whisper.cpp")
set_property(TARGET whisper PROPERTY SOURCES "${whisper_sources}")

# Eigen is header-only. Only kaldi's filterbank and its FFT are linked.
FetchContent_Declare(poachicken_eigen
    URL https://gitlab.com/libeigen/eigen/-/archive/3.4.0/eigen-3.4.0.tar.gz
    URL_HASH SHA256=8586084f71f9bde545ee7fa6d00288b264a2b7ac3607b974e54d13e7162c1c72
    SOURCE_SUBDIR unused)
FetchContent_Declare(kissfft
    URL https://codeload.github.com/mborgerding/kissfft/zip/febd4caeed32e33ad8b2e0bb5ea77542c40f18ec
    URL_HASH SHA256=497103e664168ebe39580b757adbe616f6cf85a16572af581ca7bc42d0ab13fd)
FetchContent_Declare(poachicken_fbank
    URL https://codeload.github.com/csukuangfj/kaldi-native-fbank/tar.gz/refs/tags/v1.22.3
    URL_HASH SHA256=9176cc66fc7ce1edf85cf355b06e320c57db6297df74277f575183468893cf61)
set(KALDI_NATIVE_FBANK_BUILD_PYTHON OFF CACHE BOOL "" FORCE)
set(KALDI_NATIVE_FBANK_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(poachicken_eigen poachicken_fbank)

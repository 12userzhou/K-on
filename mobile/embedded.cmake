enable_language(C)
include(FetchContent)
find_package(Qt6 REQUIRED COMPONENTS Network)
find_package(ZLIB REQUIRED)
find_program(QINGYIN_NODE_EXECUTABLE NAMES node NO_CMAKE_FIND_ROOT_PATH REQUIRED)
# Build only the language runtime. No libc module, file, shell, dynamic imports or CLI.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(qjs
    URL https://codeload.github.com/quickjs-ng/quickjs/tar.gz/refs/tags/v0.19.0
    URL_HASH SHA256=99e20b45dc75293abad3a795957de1a5302e16bdbc707c93550aaf20c9891baf
    SOURCE_SUBDIR qingyin-runtime-only)
FetchContent_MakeAvailable(qjs)
configure_file("${qjs_SOURCE_DIR}/LICENSE" "${CMAKE_CURRENT_BINARY_DIR}/QuickJS-LICENSE.txt" COPYONLY)
add_library(qingyin_js STATIC "${qjs_SOURCE_DIR}/dtoa.c" "${qjs_SOURCE_DIR}/libregexp.c"
    "${qjs_SOURCE_DIR}/libunicode.c" "${qjs_SOURCE_DIR}/quickjs.c")
set_target_properties(qingyin_js PROPERTIES AUTOMOC OFF POSITION_INDEPENDENT_CODE ON C_STANDARD 11)
target_compile_definitions(qingyin_js PRIVATE _GNU_SOURCE)
target_include_directories(qingyin_js SYSTEM PUBLIC "${qjs_SOURCE_DIR}")
target_compile_options(qingyin_js PRIVATE "-ffile-prefix-map=${qjs_SOURCE_DIR}=quickjs" -w)
set(bundle "${CMAKE_CURRENT_BINARY_DIR}/providers.js")
file(GLOB provider_files CONFIGURE_DEPENDS service/*.cjs service/lx-runtime.js mobile/*.cjs)
add_custom_command(OUTPUT "${bundle}" "${bundle}.ca" "${bundle}.inputs"
    COMMAND "${QINGYIN_NODE_EXECUTABLE}" mobile/bundle.cjs "${bundle}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS ${provider_files} service/package-lock.json mobile/package-lock.json VERBATIM)
set_source_files_properties("${bundle}" "${bundle}.ca" PROPERTIES GENERATED TRUE)
qt_add_resources(player_ui embedded_provider PREFIX "/embedded" BASE "${CMAKE_CURRENT_BINARY_DIR}"
    FILES "${bundle}" "${bundle}.ca")
target_compile_definitions(player_ui PUBLIC QINGYIN_EMBEDDED)
target_sources(player_ui PRIVATE src/embedded.cpp)
target_link_libraries(player_ui PUBLIC Qt6::Network PRIVATE qingyin_js ZLIB::ZLIB)
target_sources(player_core PRIVATE src/spotify.cpp src/navigation.cpp src/tvfiles.cpp)
target_compile_definitions(player_ui PUBLIC QINGYIN_PHONE)
target_sources(player_core PRIVATE src/phone.cpp)
if(ANDROID)
    set(QINGYIN_ANDROID_TLS "${CMAKE_CURRENT_SOURCE_DIR}/build-android-tls/${ANDROID_ABI}" CACHE PATH "OpenSSL 3 for Android")
    foreach(lib IN ITEMS crypto ssl)
        set(file "${QINGYIN_ANDROID_TLS}/lib${lib}_3.so")
        if(NOT EXISTS "${file}")
            message(FATAL_ERROR "Build the Android TLS libraries using bash ci/android-tls.sh ${ANDROID_ABI}")
        endif()
        set_property(TARGET qingyin APPEND PROPERTY QT_ANDROID_EXTRA_LIBS "${file}")
    endforeach()
endif()

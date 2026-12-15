cmake_minimum_required(VERSION 3.21)

project(WeirdMVideoEditor LANGUAGES CXX)

include(CTest)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 REQUIRED COMPONENTS Widgets Multimedia)

add_executable(weirdm_editor WIN32
    video_editor.cpp
    video_transform.h
)

target_link_libraries(weirdm_editor PRIVATE
    Qt6::Widgets
    Qt6::Multimedia
)

add_executable(weirdm_40
    weirdm_40.cpp
    video_transform.h
)

if(BUILD_TESTING)
    add_executable(video_transform_tests
        tests/video_transform_tests.cpp
        video_transform.h
    )
    target_include_directories(video_transform_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME video_transform_tests COMMAND video_transform_tests)
endif()

if(WIN32)
    target_link_libraries(weirdm_40 PRIVATE shell32)
endif()

if(WIN32)
    find_program(WINDEPLOYQT_EXECUTABLE
        NAMES windeployqt
        HINTS "${Qt6_DIR}/../../../bin"
        REQUIRED
    )
    add_custom_command(TARGET weirdm_editor POST_BUILD
        COMMAND "${WINDEPLOYQT_EXECUTABLE}"
            --no-translations
            --compiler-runtime
            "$<TARGET_FILE:weirdm_editor>"
        VERBATIM
    )

    get_filename_component(MINGW_RUNTIME_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(TARGET_NAME IN ITEMS weirdm_editor weirdm_40)
        foreach(RUNTIME_DLL IN ITEMS libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll)
            if(EXISTS "${MINGW_RUNTIME_DIR}/${RUNTIME_DLL}")
                add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
                    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                        "${MINGW_RUNTIME_DIR}/${RUNTIME_DLL}"
                        "$<TARGET_FILE_DIR:${TARGET_NAME}>/${RUNTIME_DLL}"
                    VERBATIM
                )
            endif()
        endforeach()
    endforeach()
endif()

add_executable(kujira_tests
    test_main.cpp
    test_index.cpp
    test_media.cpp
    test_views.cpp
    test_fixtures.cpp
)
target_link_libraries(kujira_tests PRIVATE kujira_core)
if(WIN32 AND TARGET SDL2::SDL2main)
    target_link_libraries(kujira_tests PRIVATE SDL2::SDL2main)
endif()
if(MINGW)
    target_link_options(kujira_tests PRIVATE -static-libgcc -static-libstdc++)
    target_link_libraries(kujira_tests PRIVATE -Wl,-Bstatic -lstdc++ -lwinpthread -Wl,-Bdynamic)
endif()

if(WIN32 AND CMAKE_CROSSCOMPILING)
    # Wine maps the Linux filesystem root under Z:
    target_compile_definitions(kujira_tests PRIVATE
        KUJIRA_SOURCE_DIR="Z:${CMAKE_SOURCE_DIR}"
    )
else()
    target_compile_definitions(kujira_tests PRIVATE
        KUJIRA_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
endif()

if(WIN32)
    set(KUJIRA_TEST_DLL_DIR "${CMAKE_SOURCE_DIR}/third_party/win64-deps/prefix/bin")
    if(EXISTS "${KUJIRA_TEST_DLL_DIR}")
        file(GLOB KUJIRA_TEST_DLLS "${KUJIRA_TEST_DLL_DIR}/*.dll")
        foreach(_dll ${KUJIRA_TEST_DLLS})
            add_custom_command(TARGET kujira_tests POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_dll}" "$<TARGET_FILE_DIR:kujira_tests>"
            )
        endforeach()
    endif()
endif()

add_test(NAME kujira_unit_tests COMMAND kujira_tests)
set_tests_properties(kujira_unit_tests PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
)

jetio_require_catch2()
include(Catch)

# Every .cpp here is a unit test source (CONFIGURE_DEPENDS: adding one re-runs CMake). To leave
# a file out, list_filter() the variable.
file(GLOB_RECURSE JETIO_UNIT_TEST_SOURCES LIST_DIRECTORIES false CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
if(WIN32) # file streams are not implemented there yet
    list(FILTER JETIO_UNIT_TEST_SOURCES EXCLUDE REGEX "/file_stream\\.cpp$")
endif()
jetio_add_test_executable(jetio_unit_tests unit ${JETIO_UNIT_TEST_SOURCES})
target_include_directories(jetio_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(jetio_unit_tests PRIVATE Catch2::Catch2WithMain)
target_compile_definitions(jetio_unit_tests PRIVATE
    JETIO_TEST_EXPECTED_VERSION="${PROJECT_VERSION}")

catch_discover_tests(jetio_unit_tests
    DISCOVERY_MODE PRE_TEST
    PROPERTIES LABELS unit)

# Build and run the unit tests, and check that they are fast enough:
#   cmake --build <dir> --target jetio_check
# The limit is for the usual state: a sanitizer makes the tests several times slower (every test
# is a process that starts it), so with one the limit is not checked.
set(JETIO_EFFECTIVE_TIME_LIMIT ${JETIO_UNIT_TEST_TIME_LIMIT})
if(JETIO_SANITIZE)
    set(JETIO_EFFECTIVE_TIME_LIMIT 0)
endif()
add_custom_target(jetio_check
    COMMAND ${CMAKE_COMMAND}
        -DCTEST=${CMAKE_CTEST_COMMAND}
        -DBINARY_DIR=${PROJECT_BINARY_DIR}
        -DCONFIG=$<CONFIG>
        -DLIMIT=${JETIO_EFFECTIVE_TIME_LIMIT}
        -P ${PROJECT_SOURCE_DIR}/cmake/JetioTimedCheck.cmake
    DEPENDS jetio_unit_tests
    USES_TERMINAL)

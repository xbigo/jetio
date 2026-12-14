# Every .cpp here is an example named after the file (CONFIGURE_DEPENDS: adding one re-runs
# CMake). It is built with the tests and run by ctest (label: example), so that it does not rot.
file(GLOB JETIO_EXAMPLE_SOURCES LIST_DIRECTORIES false CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
foreach(source IN LISTS JETIO_EXAMPLE_SOURCES)
    cmake_path(GET source STEM name)
    add_executable(jetio_example_${name} ${source})
    target_link_libraries(jetio_example_${name} PRIVATE jetio_used jetio::dev_options)
    add_test(NAME example.${name} COMMAND jetio_example_${name})
    set_tests_properties(example.${name} PROPERTIES LABELS example)
endforeach()

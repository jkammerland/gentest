file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/moc_late.cpp" "")
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/moc_late.cpp"
    TARGET_DIRECTORY late_tests
    PROPERTIES GENERATED TRUE)
foreach(target IN ITEMS late_tests narrowed_tests)
    target_sources(${target} PRIVATE late.cpp late.hpp notes.txt "${CMAKE_CURRENT_BINARY_DIR}/moc_late.cpp")
endforeach()
target_sources(late_tests PRIVATE FILE_SET late_headers TYPE HEADERS FILES late_set.hpp)

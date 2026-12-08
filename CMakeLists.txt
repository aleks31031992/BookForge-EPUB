cmake_minimum_required(VERSION 3.25)
project(BookForgeEPUB VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

include(CTest)
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
find_package(libzip 1.10 CONFIG REQUIRED)

qt_add_executable(BookForgeEPUB
  src/main.cpp
  src/app/main_window.cpp
  src/app/main_window.h
  src/epub/epub_archive.cpp
  src/epub/epub_archive.h
  src/app/command_line.h
)
target_link_libraries(BookForgeEPUB PRIVATE Qt6::Widgets libzip::zip)
install(TARGETS BookForgeEPUB RUNTIME DESTINATION bin)

if(BUILD_TESTING)
  find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
  qt_add_executable(command_line_test tests/command_line_test.cpp)
  target_sources(command_line_test PRIVATE
    src/epub/epub_archive.cpp
    src/epub/epub_archive.h
  )
  target_link_libraries(command_line_test PRIVATE Qt6::Test libzip::zip)
  add_test(NAME command_line_test COMMAND command_line_test)

  qt_add_executable(reader_ui_test
    tests/reader_ui_test.cpp
    src/app/main_window.cpp
    src/app/main_window.h
    src/epub/epub_archive.cpp
    src/epub/epub_archive.h
  )
  target_link_libraries(reader_ui_test PRIVATE Qt6::Widgets Qt6::Test libzip::zip)
  add_test(NAME reader_ui_test COMMAND reader_ui_test)
  set_tests_properties(reader_ui_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  )
endif()

cmake_minimum_required(VERSION 3.25)
project(BookForgeEPUB VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets WebEngineWidgets)
find_package(libzip 1.10 CONFIG REQUIRED)

qt_add_executable(BookForgeEPUB
  src/main.cpp
  src/app/main_window.cpp
  src/app/main_window.h
  src/editor/book_page.cpp
  src/editor/book_page.h
  src/epub/epub_archive.cpp
  src/epub/epub_archive.h
)
qt_add_resources(BookForgeEPUB "editor" PREFIX "/" BASE "src" FILES src/editor/visual_editor.js)
target_link_libraries(BookForgeEPUB PRIVATE Qt6::Widgets Qt6::WebEngineWidgets libzip::zip)
install(TARGETS BookForgeEPUB RUNTIME DESTINATION bin)



if(MSVC)
  target_compile_options(BookForgeEPUB PRIVATE /utf-8)
endif()

include(CTest)
if(BUILD_TESTING)
  qt_add_executable(BookForgeEditorSmoke
    tests/editor_smoke.cpp
    src/editor/book_page.cpp
    src/editor/book_page.h
    src/epub/epub_archive.cpp
    src/epub/epub_archive.h
  )
  qt_add_resources(BookForgeEditorSmoke "editor_test" PREFIX "/" BASE "src" FILES src/editor/visual_editor.js)
  target_link_libraries(BookForgeEditorSmoke PRIVATE Qt6::Widgets Qt6::WebEngineWidgets libzip::zip)
  if(MSVC)
    target_compile_options(BookForgeEditorSmoke PRIVATE /utf-8)
  endif()
  add_test(NAME visual_editor_roundtrip COMMAND BookForgeEditorSmoke)
  set_tests_properties(visual_editor_roundtrip PROPERTIES TIMEOUT 120)
endif()

cmake_minimum_required(VERSION 3.25)
project(BookForgeEPUB VERSION 0.6.3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets WebEngineWidgets Xml Network)
find_package(libzip 1.10 CONFIG REQUIRED)
find_path(HUNSPELL_INCLUDE_DIR NAMES hunspell/hunspell.h REQUIRED)
find_library(HUNSPELL_LIBRARY NAMES hunspell hunspell-1.7 libhunspell libhunspell-1.7 REQUIRED)

qt_add_executable(BookForgeEPUB WIN32
  src/main.cpp
  src/app/main_window.cpp
  src/app/main_window.h
  src/app/source_highlighter.h
  src/app/toolbar_icons.cpp
  src/app/toolbar_icons.h
  src/editor/book_page.cpp
  src/editor/book_page.h
  src/epub/epub_archive.cpp
  src/epub/epub_archive.h
    src/epub/book_tools.cpp
    src/epub/book_structure.cpp
    src/epub/book_structure.h
    src/app/book_workbench.cpp
    src/epub/book_tools.h
    src/app/workspace_tools.cpp
    src/app/script_tools.cpp
    src/app/integrations.cpp
    src/app/style_panel.cpp
    src/app/style_panel.h
)
qt_add_resources(BookForgeEPUB "editor" PREFIX "/" BASE "src" FILES src/editor/visual_editor.js)
qt_add_resources(BookForgeEPUB "branding" PREFIX "/branding" BASE "assets" FILES assets/bookforge.png.b64)
if(WIN32)
  enable_language(RC)
  # Decode the checked-in multi-size ICO (text-encoded for reproducible Git transport).
  execute_process(COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
    -File "${CMAKE_CURRENT_SOURCE_DIR}/cmake/decode-icon.ps1"
    -InputFile "${CMAKE_CURRENT_SOURCE_DIR}/assets/bookforge.ico.b64"
    -OutputFile "${CMAKE_CURRENT_BINARY_DIR}/bookforge.ico"
    COMMAND_ERROR_IS_FATAL ANY)
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/bookforge.rc" "1 ICON \"${CMAKE_CURRENT_BINARY_DIR}/bookforge.ico\"\n")
  target_sources(BookForgeEPUB PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/bookforge.rc")
endif()
target_link_libraries(BookForgeEPUB PRIVATE Qt6::Widgets Qt6::WebEngineWidgets Qt6::Xml Qt6::Network libzip::zip ${HUNSPELL_LIBRARY})
target_include_directories(BookForgeEPUB PRIVATE ${HUNSPELL_INCLUDE_DIR})
target_compile_definitions(BookForgeEPUB PRIVATE BOOKFORGE_VERSION="${PROJECT_VERSION}")
install(TARGETS BookForgeEPUB RUNTIME DESTINATION bin)



if(MSVC)
  target_compile_options(BookForgeEPUB PRIVATE /utf-8)
endif()

include(CTest)
if(BUILD_TESTING)
  qt_add_executable(BookForgeEditorSmoke
    tests/editor_smoke.cpp
    src/app/main_window.cpp
    src/app/main_window.h
    src/app/source_highlighter.h
    src/app/toolbar_icons.cpp
    src/app/toolbar_icons.h
    src/editor/book_page.cpp
    src/editor/book_page.h
    src/epub/epub_archive.cpp
    src/epub/epub_archive.h
    src/epub/book_tools.cpp
    src/epub/book_structure.cpp
    src/epub/book_structure.h
    src/app/book_workbench.cpp
    src/epub/book_tools.h
    src/app/workspace_tools.cpp
    src/app/script_tools.cpp
    src/app/integrations.cpp
    src/app/style_panel.cpp
    src/app/style_panel.h
  )
  qt_add_resources(BookForgeEditorSmoke "editor_test" PREFIX "/" BASE "src" FILES src/editor/visual_editor.js)
  target_link_libraries(BookForgeEditorSmoke PRIVATE Qt6::Widgets Qt6::WebEngineWidgets Qt6::Xml Qt6::Network libzip::zip ${HUNSPELL_LIBRARY})
  target_include_directories(BookForgeEditorSmoke PRIVATE ${HUNSPELL_INCLUDE_DIR})
  target_compile_definitions(BookForgeEditorSmoke PRIVATE BOOKFORGE_VERSION="${PROJECT_VERSION}" BOOKFORGE_TESTING)
  if(MSVC)
    target_compile_options(BookForgeEditorSmoke PRIVATE /utf-8)
  endif()
  add_test(NAME visual_editor_roundtrip COMMAND BookForgeEditorSmoke)
  set_tests_properties(visual_editor_roundtrip PROPERTIES TIMEOUT 180)
endif()

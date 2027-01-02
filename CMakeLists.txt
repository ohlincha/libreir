cmake_minimum_required(VERSION 3.21)
project(LibreIR VERSION 0.11.11 LANGUAGES CXX)

# LibreIR: one program for the lab's FTIR benches (Harry now; Sally later).
# Layout:  src/core  library: spectrometer files, the FT, the Harry and Sally drivers and simulators, session, local API (Qt Core, Network, SerialPort)
#          src/cli   libreir-cli (LibreIRCLI): JSON command line, also a client of a running program
#          src/gui   Qt Widgets program
#          tests     QtTest unit and end-to-end tests (simulators, synthetic fixtures only)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

option(LIBREIR_GUI "Build the graphical program" ON)
option(LIBREIR_TESTS "Build the tests" ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Core Network SerialPort)

add_compile_definitions(LIBREIR_VERSION="${PROJECT_VERSION}")
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
  add_compile_definitions(_USE_MATH_DEFINES NOMINMAX)
else()
  add_compile_options(-Wall -Wextra)
endif()

# ---- library
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
add_library(libreir_core STATIC ${CORE_SOURCES})
target_include_directories(libreir_core PUBLIC src)
target_link_libraries(libreir_core PUBLIC Qt6::Core Qt6::Network Qt6::SerialPort)

# ---- command line
add_executable(libreir-cli src/cli/main.cpp)
target_link_libraries(libreir-cli PRIVATE libreir_core)
set_target_properties(libreir-cli PROPERTIES OUTPUT_NAME LibreIRCLI)

# ---- GUI
if(LIBREIR_GUI)
  find_package(Qt6 REQUIRED COMPONENTS Gui Widgets)
  file(GLOB GUI_SOURCES CONFIGURE_DEPENDS src/gui/*.cpp src/gui/*.h)
  qt_add_executable(libreir-gui WIN32 MACOSX_BUNDLE ${GUI_SOURCES})
  # the icon, the stylesheet, and the bundled fonts (Inter, JetBrains Mono: SIL Open Font License 1.1)
  qt_add_resources(libreir-gui icon PREFIX "/" BASE resources FILES resources/icon.png resources/icon-small.png resources/theme.qss resources/chevron.png
                   resources/fonts/Inter-Regular.ttf resources/fonts/Inter-Medium.ttf resources/fonts/Inter-SemiBold.ttf
                   resources/fonts/Inter-Bold.ttf resources/fonts/JetBrainsMono-Regular.ttf
                   resources/fonts/JetBrainsMono-SemiBold.ttf resources/fonts/Inter-OFL.txt
                   resources/fonts/JetBrainsMono-OFL.txt resources/help/instructions.html resources/help/methods.html)
  target_link_libraries(libreir-gui PRIVATE libreir_core Qt6::Gui Qt6::Widgets)
  # the microscope's camera (Qt Multimedia); without it the camera tab offers only the simulated camera
  find_package(Qt6 QUIET COMPONENTS Multimedia)
  if(Qt6Multimedia_FOUND)
    target_link_libraries(libreir-gui PRIVATE Qt6::Multimedia)
    target_compile_definitions(libreir-gui PRIVATE LIBREIR_HAVE_MULTIMEDIA)
  else()
    message(STATUS "Qt Multimedia not found: no live camera")
  endif()
  set_target_properties(libreir-gui PROPERTIES OUTPUT_NAME LibreIR)
endif()

include(cmake/Install.cmake)

# ---- tests
if(LIBREIR_TESTS)
  enable_testing()
  find_package(Qt6 REQUIRED COMPONENTS Test)
  file(GLOB TEST_SOURCES CONFIGURE_DEPENDS tests/test_*.cpp)
  foreach(src ${TEST_SOURCES})
    get_filename_component(name ${src} NAME_WE)
    if(name STREQUAL "test_window" AND NOT LIBREIR_GUI)
      continue()
    endif()
    add_executable(${name} ${src})
    target_link_libraries(${name} PRIVATE libreir_core Qt6::Test)
    if(name STREQUAL "test_window")   # the whole window, without a screen
      set(WINDOW_SOURCES ${GUI_SOURCES})
      list(FILTER WINDOW_SOURCES EXCLUDE REGEX "/main\\.cpp$")
      target_sources(${name} PRIVATE ${WINDOW_SOURCES})
      target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
      target_link_libraries(${name} PRIVATE Qt6::Gui Qt6::Widgets)
      if(Qt6Multimedia_FOUND)
        target_link_libraries(${name} PRIVATE Qt6::Multimedia)
        target_compile_definitions(${name} PRIVATE LIBREIR_HAVE_MULTIMEDIA)
      endif()
    endif()
    target_compile_definitions(${name} PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
                               CLI_PATH="$<TARGET_FILE:libreir-cli>")
    add_dependencies(${name} libreir-cli)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endforeach()
endif()

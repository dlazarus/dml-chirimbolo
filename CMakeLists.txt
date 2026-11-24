cmake_minimum_required(VERSION 3.16)
project(plugdoc C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# --- núcleo ---
add_library(plugdoc_core STATIC
  src/host/clap_host.cpp
)
target_include_directories(plugdoc_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap-include
)
target_link_libraries(plugdoc_core PUBLIC dl m pthread)

# --- CLI de verificación (hito m2) ---
add_executable(plugdoc-cli src/cli/main.cpp)
target_link_libraries(plugdoc-cli PRIVATE plugdoc_core)

# --- GUI GTK3 (hito m3 en adelante) ---
find_package(PkgConfig)
if(PkgConfig_FOUND)
  pkg_check_modules(GTK3 gtk+-3.0)
  pkg_check_modules(FFTW3 fftw3f)
  if(GTK3_FOUND AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/main_ui.cpp)
    add_executable(plugdoc
      src/ui/main_ui.cpp
      src/dsp/signals.cpp
      src/dsp/fft.cpp
      src/dsp/measurement.cpp
    )
    target_include_directories(plugdoc PRIVATE ${GTK3_INCLUDE_DIRS} ${FFTW3_INCLUDE_DIRS})
    target_link_libraries(plugdoc PRIVATE plugdoc_core ${GTK3_LIBRARIES} ${FFTW3_LIBRARIES} X11 cairo m pthread)
    target_compile_definitions(plugdoc PRIVATE $ENV{GTK3_CFLAGS_OTHER})
  endif()
endif()

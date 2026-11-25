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
  src/host/vst2_plugin.cpp
  src/host/backend_factory.cpp
)
target_include_directories(plugdoc_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap-include
)
# X11: el backend VST2 usa XQueryTree/XReparentWindow para la GUI
find_package(X11 REQUIRED)
target_link_libraries(plugdoc_core PUBLIC dl m pthread ${X11_LIBRARIES})
target_include_directories(plugdoc_core PUBLIC ${X11_INCLUDE_DIR})

# --- CLI de verificación (hito m2) ---
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFTW3 REQUIRED fftw3f)

add_executable(plugdoc-cli src/cli/main.cpp src/dsp/measurement.cpp)
target_include_directories(plugdoc-cli PRIVATE ${FFTW3_INCLUDE_DIRS})
target_link_libraries(plugdoc-cli PRIVATE plugdoc_core ${FFTW3_LIBRARIES})

# --- GUI GTK3 (hito m3 en adelante) ---
if(PkgConfig_FOUND)
  pkg_check_modules(GTK3 gtk+-3.0)
  if(GTK3_FOUND AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/main_ui.cpp)
    add_executable(plugdoc
      src/ui/main_ui.cpp
      src/dsp/measurement.cpp
    )
    target_include_directories(plugdoc PRIVATE ${GTK3_INCLUDE_DIRS} ${FFTW3_INCLUDE_DIRS})
    target_link_libraries(plugdoc PRIVATE plugdoc_core ${GTK3_LIBRARIES} ${FFTW3_LIBRARIES} X11 cairo m pthread)
    target_compile_definitions(plugdoc PRIVATE $ENV{GTK3_CFLAGS_OTHER})
  endif()
endif()

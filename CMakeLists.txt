cmake_minimum_required(VERSION 3.16)
project(chirimbolo VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# --- núcleo ---
# (los criterios DSP estan en src/dsp/dyncrit.cpp, enlazado donde hace falta)
add_library(chirimbolo_core STATIC
  src/host/clap_host.cpp
  src/host/vst2_plugin.cpp
  src/host/backend_factory.cpp
)
target_include_directories(chirimbolo_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap-include
)
# X11: el backend VST2 usa XQueryTree/XReparentWindow para la GUI
find_package(X11 REQUIRED)
target_link_libraries(chirimbolo_core PUBLIC dl m pthread ${X11_LIBRARIES})
target_include_directories(chirimbolo_core PUBLIC ${X11_INCLUDE_DIR})

# --- CLI de verificación (hito m2) ---
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFTW3 REQUIRED fftw3f)

add_executable(chirimbolo-cli src/cli/main.cpp src/dsp/measurement.cpp src/dsp/dyncrit.cpp)
target_include_directories(chirimbolo-cli PRIVATE ${FFTW3_INCLUDE_DIRS})
target_link_libraries(chirimbolo-cli PRIVATE chirimbolo_core ${FFTW3_LIBRARIES})

# --- GUI GTK3 (hito m3 en adelante) ---
# --- bateria del estimador ataque/release (sin plugin, sin modelo) ---
add_executable(dyncrit-test tests/dyncrit_test.cpp src/dsp/dyncrit.cpp)
target_include_directories(dyncrit-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

if(PkgConfig_FOUND)
  pkg_check_modules(GTK3 gtk+-3.0)
  if(GTK3_FOUND AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/main_ui.cpp)
    add_executable(chirimbolo
      src/ui/main_ui.cpp
      src/dsp/measurement.cpp
      src/dsp/dyncrit.cpp
    )
    target_include_directories(chirimbolo PRIVATE ${GTK3_INCLUDE_DIRS} ${FFTW3_INCLUDE_DIRS})
    target_link_libraries(chirimbolo PRIVATE chirimbolo_core ${GTK3_LIBRARIES} ${FFTW3_LIBRARIES} X11 cairo m pthread)
    target_compile_definitions(chirimbolo PRIVATE $ENV{GTK3_CFLAGS_OTHER})
  endif()
endif()

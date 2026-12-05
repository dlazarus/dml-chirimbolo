cmake_minimum_required(VERSION 3.16)
project(chirimbolo VERSION 0.2.0 LANGUAGES C CXX)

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

# --- backend VST3 (m9/fm1) -------------------------------------------------
# Usa las cabeceras del SDK vendorizadas (third_party/vst3-include, las baja build.sh).
# Se enlazan solo los .cpp minimos del SDK: funknown.cpp (FUID/FUnknownPrivate) y los
# que definen los iids/FID. Nada mas del SDK se compila.
set(VST3INC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3-include)
if(EXISTS ${VST3INC}/pluginterfaces/base/funknown.h)
  target_sources(chirimbolo_core PRIVATE
    src/host/vst3_plugin.cpp
    ${VST3INC}/pluginterfaces/base/funknown.cpp
    ${VST3INC}/pluginterfaces/base/coreiids.cpp
    ${VST3INC}/base/source/baseiids.cpp
    ${VST3INC}/public.sdk/source/common/commoniids.cpp
    ${VST3INC}/public.sdk/source/vst/vstinitiids.cpp
  )
  target_include_directories(chirimbolo_core PUBLIC ${VST3INC})
  target_compile_definitions(chirimbolo_core PUBLIC CHIRIMBOLO_HAVE_VST3=1)
else()
  message(STATUS "Sin third_party/vst3-include: backend VST3 DESACTIVADO (./build.sh lo baja)")
endif()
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

# --- backend LV2 (m9/fm6) -------------------------------------------------
# LV2 no se vendoriza: usa las cabeceras del sistema (paquete `lv2`) y lilv para leer el
# manifest (el discovery de LV2 ES el manifest; no hay factory que enumerar). Si falta
# lilv, el backend se apaga igual que el VST3 sin SDK.
pkg_check_modules(LILV lilv-0)
if(LILV_FOUND)
  target_sources(chirimbolo_core PRIVATE src/host/lv2_plugin.cpp)
  target_include_directories(chirimbolo_core PUBLIC ${LILV_INCLUDE_DIRS})
  target_link_libraries(chirimbolo_core PUBLIC ${LILV_LIBRARIES})
  target_compile_definitions(chirimbolo_core PUBLIC CHIRIMBOLO_HAVE_LV2=1)
else()
  message(STATUS "Sin lilv-0: backend LV2 DESACTIVADO (sudo pacman -S lilv)")
endif()

add_executable(chirimbolo-cli src/cli/main.cpp src/dsp/measurement.cpp src/dsp/dyncrit.cpp)
target_include_directories(chirimbolo-cli PRIVATE ${FFTW3_INCLUDE_DIRS})
target_link_libraries(chirimbolo-cli PRIVATE chirimbolo_core ${FFTW3_LIBRARIES})

# --- GUI GTK3 (hito m3 en adelante) ---
# --- bateria del estimador ataque/release (sin plugin, sin modelo) ---
add_executable(dyncrit-test tests/dyncrit_test.cpp src/dsp/dyncrit.cpp)
target_include_directories(dyncrit-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# --- sonda VST3 (m9/fm0-fm1) ----------------------------------------------
# Usa las CABECERAS del SDK de Steinberg vendorizadas en third_party/vst3-include
# (build.sh las baja). No se compila el SDK: solo los 4 .cpp minimos que definen
# los FUID/iids + funknown.cpp (las definiciones de FUID/FUnknownPrivate).
set(VST3INC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3-include)
if(EXISTS ${VST3INC}/pluginterfaces/base/funknown.h)
  add_executable(vst3-smoke
    tests/vst3_smoke.cpp
    ${VST3INC}/pluginterfaces/base/funknown.cpp
    ${VST3INC}/pluginterfaces/base/coreiids.cpp
    ${VST3INC}/base/source/baseiids.cpp
    ${VST3INC}/public.sdk/source/common/commoniids.cpp
    ${VST3INC}/public.sdk/source/vst/vstinitiids.cpp
  )
  target_include_directories(vst3-smoke PRIVATE ${VST3INC})
  target_link_libraries(vst3-smoke PRIVATE dl)
else()
  message(STATUS "Sin third_party/vst3-include: se omite el target vst3-smoke (./build.sh lo descarga)")
endif()

# --- sonda GUI VST2 (m9/fm5) ----------------------------------------------
# Editor X11 del sujeto: reparenteo sobre un XID propio (sin mapear: nada en pantalla),
# audioMasterSizeWindow y automate por `opt`. Sin DISPLAY sale con rc=0 y aviso.
add_executable(vst2-gui-probe tests/vst2_gui_probe.cpp)
target_link_libraries(vst2-gui-probe PRIVATE chirimbolo_core)

# --- sonda UI LV2 (m9/fm7) --------------------------------------------------
# UI X11 de un bundle .lv2: ui:parent con el XID, resize, write_function (float desnudo),
# port_event y la propiedad DML_PORT_VALUE. Solo con lilv (igual que el backend).
if(LILV_FOUND)
  add_executable(lv2-gui-probe tests/lv2_gui_probe.cpp)
  target_include_directories(lv2-gui-probe PRIVATE ${LILV_INCLUDE_DIRS})
  target_link_libraries(lv2-gui-probe PRIVATE chirimbolo_core)
endif()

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

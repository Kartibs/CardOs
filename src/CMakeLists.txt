cmake_minimum_required(VERSION 3.18)
project(cardos VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# device : framebuffer + evdev (CardputerZero)   sim : fenetre SDL2 sur PC
set(CARDOS_TARGET "sim" CACHE STRING "device ou sim")
option(CARDOS_WITH_UI "Compiler LVGL, le lanceur et les applis" ON)
option(CARDOS_BUILD_TESTS "Compiler les tests unitaires" ON)
set(LVGL_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lvgl" CACHE PATH "Sources LVGL 9")

if(CARDOS_TARGET STREQUAL "sim")
    set(CARDOS_SIM 1)
else()
    set(CARDOS_SIM 0)
endif()

add_compile_options(-Wall -Wextra -Wno-unused-parameter)

# --- Partie sans LVGL (testable partout) -----------------------------------
add_library(cardos_core STATIC
    lib/cardos_app.c
    lib/cardos_sys.c
    lib/cardos_keymap.c)
target_include_directories(cardos_core PUBLIC lib)
set_target_properties(cardos_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(CARDOS_BUILD_TESTS)
    enable_testing()
    add_executable(test_cardos tests/test_cardos.c tests/test_apps.c
        apps/wifi/wifi_core.c apps/files/files_core.c apps/terminal/term_core.c
        apps/remote/remote_core.c)
    target_include_directories(test_cardos PRIVATE apps/wifi apps/files apps/terminal apps/remote)

    # Serveur de la telecommande compile pour le PC : teste par tests/test_remote.py
    add_executable(cardos-remoted-host apps/remote/remoted.c apps/remote/remote_core.c)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME remote COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_remote.py
                 $<TARGET_FILE:cardos-remoted-host> ${CMAKE_CURRENT_SOURCE_DIR}/apps/remote/www)
    endif()
    target_link_libraries(test_cardos cardos_core)
    add_test(NAME cardos COMMAND test_cardos ${CMAKE_CURRENT_SOURCE_DIR}/tests)
endif()

if(NOT CARDOS_WITH_UI)
    return()
endif()

# --- LVGL ------------------------------------------------------------------
if(NOT EXISTS "${LVGL_SOURCE_DIR}/lvgl.h")
    message(STATUS "LVGL absent de ${LVGL_SOURCE_DIR} : telechargement (v9.2.2)")
    include(FetchContent)
    # SOURCE_SUBDIR inexistant : on telecharge sans add_subdirectory(),
    # LVGL est compile plus bas avec notre lv_conf.h.
    FetchContent_Declare(lvgl_src
        URL https://github.com/lvgl/lvgl/archive/refs/tags/v9.2.2.tar.gz
        SOURCE_SUBDIR cardos_no_cmake)
    FetchContent_MakeAvailable(lvgl_src)
    set(LVGL_SOURCE_DIR "${lvgl_src_SOURCE_DIR}")
endif()

file(GLOB_RECURSE LVGL_SOURCES "${LVGL_SOURCE_DIR}/src/*.c")
add_library(lvgl ${LVGL_SOURCES})
target_include_directories(lvgl SYSTEM PUBLIC "${LVGL_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/config")
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE CARDOS_SIM=${CARDOS_SIM})
target_compile_options(lvgl PRIVATE -w)
target_link_libraries(lvgl PUBLIC m)

if(CARDOS_SIM)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
    target_link_libraries(lvgl PUBLIC PkgConfig::SDL2)
endif()

# --- libcardos (core + plateforme + UI) ------------------------------------
add_library(cardos
    lib/cardos_app.c
    lib/cardos_sys.c
    lib/cardos_keymap.c
    lib/cardos_platform.c
    lib/cardos_ui.c)
target_include_directories(cardos PUBLIC lib)
target_link_libraries(cardos PUBLIC lvgl)

# --- Lanceur ---------------------------------------------------------------
add_executable(cardos-launcher launcher/main.c)
target_link_libraries(cardos-launcher cardos)
install(TARGETS cardos-launcher RUNTIME DESTINATION bin)
install(TARGETS cardos lvgl
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib)

# --- Applis ----------------------------------------------------------------
# Chaque appli est un dossier apps/<id>/ avec app.json. On reproduit le
# meme agencement dans le dossier de build pour le simulateur :
#   build/apps/<id>/{app.json, executable}
set(CARDOS_APPS_BUILD_DIR "${CMAKE_BINARY_DIR}/apps")
set(CARDOS_APPS_INSTALL_DIR "share/cardos/apps")

# Appli en C : cardos_add_app(<id> sources...)
function(cardos_add_app id)
    add_executable(${id} ${ARGN})
    target_link_libraries(${id} cardos)
    set_target_properties(${id} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CARDOS_APPS_BUILD_DIR}/${id}")
    configure_file(apps/${id}/app.json "${CARDOS_APPS_BUILD_DIR}/${id}/app.json" COPYONLY)
    install(TARGETS ${id} RUNTIME DESTINATION ${CARDOS_APPS_INSTALL_DIR}/${id})
    install(FILES apps/${id}/app.json DESTINATION ${CARDOS_APPS_INSTALL_DIR}/${id})
endfunction()

# Appli en script : cardos_add_script_app(<id> script)
function(cardos_add_script_app id script)
    file(COPY apps/${id}/${script} apps/${id}/app.json DESTINATION "${CARDOS_APPS_BUILD_DIR}/${id}")
    install(PROGRAMS apps/${id}/${script} DESTINATION ${CARDOS_APPS_INSTALL_DIR}/${id})
    install(FILES apps/${id}/app.json DESTINATION ${CARDOS_APPS_INSTALL_DIR}/${id})
endfunction()

cardos_add_app(sysinfo apps/sysinfo/main.c)
cardos_add_app(keytest apps/keytest/main.c)
cardos_add_app(wifi apps/wifi/main.c apps/wifi/wifi_core.c)
cardos_add_app(files apps/files/main.c apps/files/files_core.c)
cardos_add_app(terminal apps/terminal/main.c apps/terminal/term_core.c)
target_link_libraries(terminal util)
cardos_add_script_app(power poweroff.sh)

# Telecommande : appli (QR code) + serveur cardos-remoted + page web
cardos_add_app(remote apps/remote/main.c)
add_executable(cardos-remoted apps/remote/remoted.c apps/remote/remote_core.c)
set_target_properties(cardos-remoted PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CARDOS_APPS_BUILD_DIR}/remote")
install(TARGETS cardos-remoted RUNTIME DESTINATION ${CARDOS_APPS_INSTALL_DIR}/remote)
file(COPY apps/remote/www DESTINATION "${CARDOS_APPS_BUILD_DIR}/remote")
install(DIRECTORY apps/remote/www DESTINATION ${CARDOS_APPS_INSTALL_DIR}/remote)

# --- En-tetes pour compiler des applis hors de ce depot --------------------
install(FILES lib/cardos.h lib/cardos_ui.h config/lv_conf.h DESTINATION include/cardos)
install(FILES "${LVGL_SOURCE_DIR}/lvgl.h" DESTINATION include/cardos)
install(DIRECTORY "${LVGL_SOURCE_DIR}/src" DESTINATION include/cardos
    FILES_MATCHING PATTERN "*.h")

# Lancer le simulateur : make run
add_custom_target(run
    COMMAND ${CMAKE_COMMAND} -E env CARDOS_APP_PATH=${CARDOS_APPS_BUILD_DIR} CARDOS_WIFI_FAKE=1
            CARDOS_DATA_ROOT=${CMAKE_BINARY_DIR}/appdata $<TARGET_FILE:cardos-launcher>
    DEPENDS cardos-launcher sysinfo keytest wifi files terminal remote
    USES_TERMINAL)

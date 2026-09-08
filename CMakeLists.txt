cmake_minimum_required(VERSION 3.12)
project(zbar C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -Wextra -D_POSIX_C_SOURCE=200809L")

# Dependencies
find_package(PkgConfig REQUIRED)

pkg_check_modules(WAYLAND REQUIRED wayland-client)
pkg_check_modules(PIXMAN REQUIRED pixman-1)
pkg_check_modules(FREETYPE REQUIRED freetype2)
pkg_check_modules(FONTCONFIG REQUIRED fontconfig)
pkg_check_modules(PULSE REQUIRED libpulse)

# Wayland Protocols
find_program(WAYLAND_SCANNER wayland-scanner)

# Helper to generate protocol code
function(generate_protocol_code xml_path client_header_path private_code_path)
    add_custom_command(
        OUTPUT ${client_header_path}
        COMMAND ${WAYLAND_SCANNER} client-header ${xml_path} ${client_header_path}
        DEPENDS ${xml_path}
    )
    add_custom_command(
        OUTPUT ${private_code_path}
        COMMAND ${WAYLAND_SCANNER} private-code ${xml_path} ${private_code_path}
        DEPENDS ${xml_path}
    )
endfunction()

# Protocols logic
set(PROTOCOLS_DIR "${CMAKE_SOURCE_DIR}/protocols")

pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)

# Layer Shell
set(WLR_LAYER_SHELL_XML "${PROTOCOLS_DIR}/wlr-layer-shell-unstable-v1.xml")
set(WLR_LAYER_SHELL_H "${PROTOCOLS_DIR}/wlr-layer-shell-unstable-v1-client-protocol.h")
set(WLR_LAYER_SHELL_C "${PROTOCOLS_DIR}/wlr-layer-shell-unstable-v1-protocol.c")
generate_protocol_code(${WLR_LAYER_SHELL_XML} ${WLR_LAYER_SHELL_H} ${WLR_LAYER_SHELL_C})

# XDG Shell (Required by Layer Shell for popup references)
set(XDG_SHELL_XML "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml")
set(XDG_SHELL_H "${PROTOCOLS_DIR}/xdg-shell-client-protocol.h")
set(XDG_SHELL_C "${PROTOCOLS_DIR}/xdg-shell-protocol.c")
generate_protocol_code(${XDG_SHELL_XML} ${XDG_SHELL_H} ${XDG_SHELL_C})

# Math library
find_library(M_LIB m)

# Include directories
include_directories(
    include
    include/toml
    src
    protocols
    ${WAYLAND_INCLUDE_DIRS}
    ${PIXMAN_INCLUDE_DIRS}
    ${FREETYPE_INCLUDE_DIRS}
    ${FONTCONFIG_INCLUDE_DIRS}
    ${PULSE_INCLUDE_DIRS}
)

# Source files
set(SOURCES
    src/main.c
    src/config.c
    src/bar.c
    src/ipc.c
    src/events.c
    src/render.c
    src/tooltip.c
    src/widget.c
    src/toml/toml.c
    src/widgets/workspaces.c
    src/widgets/window_title.c
    src/widgets/integrations.c
    src/widgets/volume.c
    src/widgets/network.c
    src/widgets/battery.c
    src/widgets/clock.c
    ${WLR_LAYER_SHELL_C}
    ${WLR_LAYER_SHELL_H}
    ${XDG_SHELL_C}
    ${XDG_SHELL_H}
)

# Executable
add_executable(zbar ${SOURCES})

target_link_libraries(zbar
    ${WAYLAND_LIBRARIES}
    ${PIXMAN_LIBRARIES}
    ${FREETYPE_LIBRARIES}
    ${FONTCONFIG_LIBRARIES}
    ${PULSE_LIBRARIES}
    ${M_LIB}
)

# Install
install(TARGETS zbar DESTINATION bin)

# Install the config file (the share/zbar directory is created
# automatically if it does not exist). config.toml is user-specific and
# gitignored, so a fresh checkout may not have it - only install it when
# present so `make install` never fails.
if(EXISTS "${CMAKE_SOURCE_DIR}/config.toml")
  install(FILES "${CMAKE_SOURCE_DIR}/config.toml" DESTINATION share/zbar)
endif()

# Install the plugin scripts
install(PROGRAMS
    scripts/music.py
    scripts/weather.py
    DESTINATION share/zbar/scripts
)

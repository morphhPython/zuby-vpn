cmake_minimum_required(VERSION 3.21)
project(zuby-vpn VERSION 1.1.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui Quick QuickControls2 Network WebSockets Svg ShaderTools)

qt_standard_project_setup(REQUIRES 6.7)

qt_add_executable(zuby-vpn
    src/main.cpp
    src/appcontroller.cpp
    src/configparser.cpp
    src/engine.cpp
    src/servermodel.cpp
    src/singbox.cpp
)

# sing-box core next to the binary
if(WIN32)
    set(ZUBY_SINGBOX bin/sing-box.exe)
else()
    set(ZUBY_SINGBOX bin/sing-box)
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${ZUBY_SINGBOX}")
    file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/${ZUBY_SINGBOX}" DESTINATION "${CMAKE_BINARY_DIR}/bin")
    if(UNIX)
        file(CHMOD "${CMAKE_BINARY_DIR}/bin/sing-box" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    endif()
endif()

target_link_libraries(zuby-vpn PRIVATE
    Qt6::Core Qt6::Gui Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::WebSockets Qt6::Svg Qt6::ShaderTools
)
if(WIN32)
    target_link_libraries(zuby-vpn PRIVATE iphlpapi shell32)
    set_target_properties(zuby-vpn PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

target_compile_options(zuby-vpn PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8>
)

# Headless feed harvester: probes public subscriptions and publishes the live
# server list that the client subscribes to by default.
qt_add_executable(zuby-feed
    tools/feed/main.cpp
    src/configparser.cpp
    src/configparser.h
    src/singbox.cpp
    src/singbox.h
    src/servermodel.cpp
    src/servermodel.h
)
target_include_directories(zuby-feed PRIVATE src)
target_link_libraries(zuby-feed PRIVATE Qt6::Core Qt6::Network)
target_compile_options(zuby-feed PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8>
)
if(WIN32)
    # No console window when launched by Task Scheduler; logs go to --log file.
    set_target_properties(zuby-feed PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# --- resources (QML + shaders + mascot) ---
set(ZUBY_QML
    qml/Main.qml
    qml/LiquidGlass.qml
    qml/GlassPanel.qml
    qml/ZBtn.qml
    qml/ZField.qml
    qml/ZSwitch.qml
)
set(ZUBY_SHADERS
    shaders/glass.vert
    shaders/glass.frag
    shaders/bg.vert
    shaders/bg.frag
)
set(ZUBY_ASSETS
    assets/tooth.svg
    assets/tooth_happy.svg
    assets/tooth.png
    assets/tooth_happy.png
    assets/seed_servers.txt
)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/qml/Main.qml")
    qt_add_resources(zuby-vpn "zuby_resources"
        PREFIX "/"
        BASE "."
        FILES ${ZUBY_QML} ${ZUBY_ASSETS}
    )
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/glass.frag")
        qt_add_shaders(zuby-vpn "zuby_shaders"
            PREFIX "/"
            BASE "shaders"
            FILES ${ZUBY_SHADERS}
        )
    endif()
endif()

# --- tests -------------------------------------------------------------
include(CTest)
if(BUILD_TESTING)
    qt_add_executable(zuby-test-parse
        tests/test_parse.cpp
        src/configparser.h
        src/configparser.cpp
        src/servermodel.h
        src/servermodel.cpp
        src/singbox.h
        src/singbox.cpp
    )
    target_include_directories(zuby-test-parse PRIVATE src)
    target_link_libraries(zuby-test-parse PRIVATE Qt6::Core)
    target_compile_options(zuby-test-parse PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>
        $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8>
    )
    add_test(NAME parse COMMAND zuby-test-parse)
endif()

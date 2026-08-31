cmake_minimum_required(VERSION 3.16)

project(purge_bot VERSION 1.0.0 LANGUAGES C)

option(PURGE_BOT_BUILD_EXAMPLE "Build the minimal host-game example" ON)
option(PURGE_BOT_BUILD_TESTS "Build the standalone tests" ON)

add_library(purge_bot STATIC src/purge_bot.c)
add_library(PurgeBot::purge_bot ALIAS purge_bot)

target_include_directories(purge_bot
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)
target_compile_features(purge_bot PUBLIC c_std_11)
set_target_properties(purge_bot PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO)

if(MSVC)
    target_compile_options(purge_bot PRIVATE /W4)
else()
    target_compile_options(purge_bot PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(purge_bot PUBLIC m)
endif()

if(PURGE_BOT_BUILD_EXAMPLE)
    add_executable(purge_bot_example examples/minimal_game.c)
    target_link_libraries(purge_bot_example PRIVATE PurgeBot::purge_bot)
endif()

if(PURGE_BOT_BUILD_TESTS)
    enable_testing()
    add_executable(purge_bot_tests tests/test_purge_bot.c)
    target_link_libraries(purge_bot_tests PRIVATE PurgeBot::purge_bot)
    add_test(NAME purge_bot_tests COMMAND purge_bot_tests)
endif()

include(GNUInstallDirs)
install(TARGETS purge_bot EXPORT PurgeBotTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES include/purge_bot.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT PurgeBotTargets
    FILE PurgeBotTargets.cmake
    NAMESPACE PurgeBot::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/PurgeBot)

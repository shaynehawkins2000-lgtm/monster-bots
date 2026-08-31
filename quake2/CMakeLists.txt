cmake_minimum_required(VERSION 3.16)
project(purge_bot_q2 LANGUAGES C)

set(PURGE_Q2_SOURCES
    purge_game.c purge_q2.c purge_monster.c
    g_ai.c g_chase.c g_cmds.c g_combat.c g_ctf.c g_func.c g_items.c
    g_main.c g_misc.c g_monster.c g_phys.c g_save.c g_spawn.c g_turret.c
    g_svcmds.c g_target.c g_trigger.c g_utils.c g_weapon.c
    m_actor.c m_berserk.c m_boss2.c m_boss3.c m_boss31.c m_boss32.c
    m_brain.c m_chick.c m_flash.c m_flipper.c m_float.c m_flyer.c
    m_gladiator.c m_gunner.c m_hover.c m_infantry.c m_insane.c m_medic.c
    m_move.c m_mutant.c m_parasite.c m_soldier.c m_supertank.c m_tank.c
    p_client.c p_hud.c p_menu.c p_trail.c p_view.c p_weapon.c
    q_shared.c ../src/purge_bot.c)

if(WIN32)
    list(APPEND PURGE_Q2_SOURCES game.def)
endif()

add_library(purge_bot_q2 SHARED ${PURGE_Q2_SOURCES})
target_include_directories(purge_bot_q2 PRIVATE . ../include)
target_compile_features(purge_bot_q2 PRIVATE c_std_11)
target_compile_definitions(purge_bot_q2 PRIVATE C_ONLY)
set_target_properties(purge_bot_q2 PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS YES
    PREFIX "")

if(WIN32)
    set(PURGE_Q2_DEFAULT_NAME gamex86)
    target_link_libraries(purge_bot_q2 PRIVATE ws2_32)
else()
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(PURGE_Q2_DEFAULT_NAME gamei386)
    else()
        set(PURGE_Q2_DEFAULT_NAME gamex86_64)
    endif()
    target_compile_definitions(purge_bot_q2 PRIVATE stricmp=strcasecmp)
    target_link_libraries(purge_bot_q2 PRIVATE m)
endif()

set(PURGE_Q2_OUTPUT_NAME "${PURGE_Q2_DEFAULT_NAME}" CACHE STRING
    "Filename expected by the target Quake II engine")
set_target_properties(purge_bot_q2 PROPERTIES OUTPUT_NAME "${PURGE_Q2_OUTPUT_NAME}")

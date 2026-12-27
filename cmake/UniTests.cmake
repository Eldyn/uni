# Explicit test sources that need only the core libraries.
set(UNI_TEST_CORE_SOURCES
    tests/unit/asset_index_test.cpp
    tests/unit/audio_probe_test.cpp
    tests/unit/base64_test.cpp
    tests/unit/bomb_acceptance_test.cpp
    tests/unit/cardschema_catalog_test.cpp
    tests/unit/cardschema_identifier_test.cpp
    tests/unit/cardschema_loader_test.cpp
    tests/unit/cardschema_model_test.cpp
    tests/unit/cardschema_resolve_test.cpp
    tests/unit/cardschema_validate_test.cpp
    tests/unit/cardschema_verify_mods_test.cpp
    tests/unit/color_options_test.cpp
    tests/unit/database_test.cpp
    tests/unit/db_worker_identity_test.cpp
    tests/unit/db_worker_test.cpp
    tests/unit/env_test.cpp
    tests/unit/event_catalogue_test.cpp
    tests/unit/event_definitions_test.cpp
    tests/unit/expr_assignment_test.cpp
    tests/unit/expr_checker_test.cpp
    tests/unit/expr_condition_test.cpp
    tests/unit/expr_conformance_test.cpp
    tests/unit/expr_diagnostic_test.cpp
    tests/unit/expr_evaluator_test.cpp
    tests/unit/expr_lexer_test.cpp
    tests/unit/expr_parser_test.cpp
    tests/unit/expr_schema_test.cpp
    tests/unit/expr_verify_command_test.cpp
    tests/unit/expr_widen_test.cpp
    tests/unit/fuzz_loader_test.cpp
    tests/unit/manifest_order_test.cpp
    tests/unit/mod_loader_cardschema_test.cpp
    tests/unit/mod_loader_deck_expand_test.cpp
    tests/unit/mod_loader_test.cpp
    tests/unit/mod_source_test.cpp
    tests/unit/model_probe_test.cpp
    tests/unit/old_event_names_guard_test.cpp
    tests/unit/play_conditions_test.cpp
    tests/unit/rule_verify_test.cpp
    tests/unit/semantic_validator_test.cpp
    tests/unit/setting_range_test.cpp
    tests/unit/shader_probe_test.cpp
    tests/unit/sql_json_test.cpp
    tests/unit/step_catalogue_test.cpp
    tests/unit/step_compiler_test.cpp
    tests/unit/stmt_cache_test.cpp
    tests/unit/tick_metrics_test.cpp
    tests/unit/uni_card_catalog_test.cpp
    tests/unit/uni_content_test.cpp
    tests/unit/uni_mods_explain_test.cpp
    tests/unit/uni_mods_pack_test.cpp
    tests/unit/uni_mods_schema_test.cpp
    tests/unit/workshop_bundle_test.cpp
    tests/unit/workshop_object_store_test.cpp
    tests/unit/workshop_store_test.cpp
)

# Explicit test sources that need the app library.
set(UNI_TEST_APP_SOURCES
    tests/unit/account_reaper_test.cpp
    tests/unit/action_router_test.cpp
    tests/unit/auth_cache_test.cpp
    tests/unit/auth_controller_test.cpp
    tests/unit/auth_service_test.cpp
    tests/unit/avatar_catalogue_test.cpp
    tests/unit/avatar_controller_test.cpp
    tests/unit/avatar_loadout_test.cpp
    tests/unit/blanks_registry_test.cpp
    tests/unit/chat_controller_test.cpp
    tests/unit/chat_service_test.cpp
    tests/unit/content_boot_test.cpp
    tests/unit/content_controller_test.cpp
    tests/unit/content_fixtures_test.cpp
    tests/unit/content_store_test.cpp
    tests/unit/content_validate_test.cpp
    tests/unit/crypto_pool_test.cpp
    tests/unit/deck_controller_test.cpp
    tests/unit/deck_service_test.cpp
    tests/unit/deck_store_test.cpp
    tests/unit/economy_controller_test.cpp
    tests/unit/economy_payout_test.cpp
    tests/unit/economy_service_test.cpp
    tests/unit/email_queue_test.cpp
    tests/unit/email_sender_test.cpp
    tests/unit/email_templates_test.cpp
    tests/unit/engine_race_test.cpp
    tests/unit/friend_controller_test.cpp
    tests/unit/friend_service_test.cpp
    tests/unit/http_test.cpp
    tests/unit/lobby_controller_test.cpp
    tests/unit/lobby_test.cpp
    tests/unit/login_throttle_test.cpp
    tests/unit/match_controller_test.cpp
    tests/unit/mod_access_test.cpp
    tests/unit/password_reset_controller_test.cpp
    tests/unit/password_reset_service_test.cpp
    tests/unit/presence_registry_test.cpp
    tests/unit/rate_limiter_test.cpp
    tests/unit/rules_catalogue_test.cpp
    tests/unit/stats_service_test.cpp
    tests/unit/user_controller_test.cpp
    tests/unit/user_service_test.cpp
    tests/unit/verification_service_test.cpp
    tests/unit/webserver_test.cpp
    tests/unit/workshop_controller_test.cpp
    tests/unit/workshop_identity_test.cpp
    tests/unit/workshop_moderation_test.cpp
    tests/unit/ws_parse_test.cpp
)

set(UNI_TEST_MAIN_SOURCE tests/unit/test_main.cpp)

set(UNI_TEST_OPT_LEVEL "O1" CACHE STRING
    "Optimization level for test object libraries (empty keeps the build type flag)")

file(GLOB_RECURSE UNI_TEST_MATCH_SOURCES RELATIVE "${CMAKE_SOURCE_DIR}"
    CONFIGURE_DEPENDS "tests/unit/*.cpp")
list(REMOVE_ITEM UNI_TEST_MATCH_SOURCES
    ${UNI_TEST_CORE_SOURCES}
    ${UNI_TEST_APP_SOURCES}
    ${UNI_TEST_MAIN_SOURCE}
)

add_library(uni_test_main_obj OBJECT ${UNI_TEST_MAIN_SOURCE})
add_library(uni_test_core_obj OBJECT ${UNI_TEST_CORE_SOURCES})
add_library(uni_test_match_obj OBJECT ${UNI_TEST_MATCH_SOURCES})
add_library(uni_test_app_obj OBJECT
    ${UNI_TEST_APP_SOURCES}
    src/common/email_sender.cpp
)

set(UNI_TEST_INCLUDE_DIRS
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_SOURCE_DIR}/tools"
)
foreach(test_obj
    uni_test_main_obj
    uni_test_core_obj
    uni_test_match_obj
    uni_test_app_obj
)
    target_include_directories(${test_obj} PRIVATE ${UNI_TEST_INCLUDE_DIRS})
    target_link_libraries(${test_obj} PRIVATE uni_generated doctest::doctest)
    if(UNI_TEST_OPT_LEVEL)
        if(UNI_TEST_OPT_LEVEL MATCHES "^-")
            target_compile_options(${test_obj} PRIVATE "${UNI_TEST_OPT_LEVEL}")
        else()
            target_compile_options(${test_obj} PRIVATE "-${UNI_TEST_OPT_LEVEL}")
        endif()
    endif()
endforeach()

target_link_libraries(uni_test_core_obj PRIVATE uni_modload uni_mods_core)
target_link_libraries(uni_test_match_obj PRIVATE uni_match)
target_link_libraries(uni_test_app_obj PRIVATE uni_app uni_mods_core)

add_executable(uni_tests
    $<TARGET_OBJECTS:uni_test_main_obj>
    $<TARGET_OBJECTS:uni_test_core_obj>
    $<TARGET_OBJECTS:uni_test_match_obj>
    $<TARGET_OBJECTS:uni_test_app_obj>
)
target_link_libraries(uni_tests PRIVATE
    doctest::doctest
    uni_app
    uni_mods_core
)

add_executable(uni_tests_core EXCLUDE_FROM_ALL
    $<TARGET_OBJECTS:uni_test_main_obj>
    $<TARGET_OBJECTS:uni_test_core_obj>
)
target_link_libraries(uni_tests_core PRIVATE
    doctest::doctest
    uni_modload
    uni_mods_core
)

add_executable(uni_tests_match EXCLUDE_FROM_ALL
    $<TARGET_OBJECTS:uni_test_main_obj>
    $<TARGET_OBJECTS:uni_test_match_obj>
)
target_link_libraries(uni_tests_match PRIVATE
    doctest::doctest
    uni_match
)

add_executable(uni_tests_app EXCLUDE_FROM_ALL
    $<TARGET_OBJECTS:uni_test_main_obj>
    $<TARGET_OBJECTS:uni_test_app_obj>
)
target_link_libraries(uni_tests_app PRIVATE
    doctest::doctest
    uni_app
    uni_mods_core
)

add_test(NAME unit COMMAND uni_tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

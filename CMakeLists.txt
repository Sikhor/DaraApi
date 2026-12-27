cmake_minimum_required(VERSION 3.16)
project(DaraApi LANGUAGES CXX)

find_package(Boost 1.70 REQUIRED)
find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
find_path(MYSQL_CONNECTOR_INCLUDE_DIR mysql_driver.h REQUIRED)
find_library(MYSQL_CONNECTOR_LIBRARY mysqlcppconn REQUIRED)

find_path(JSON_C_INCLUDE_DIR json-c/json.h REQUIRED)
find_library(JSON_C_LIBRARY json-c REQUIRED)

add_executable(DaraApi src/main.cpp src/dara_admin.cpp src/quest.cpp src/auth.cpp src/mob_catalog.cpp)
target_compile_features(DaraApi PRIVATE cxx_std_17)
target_include_directories(DaraApi SYSTEM PRIVATE third_party/jwt-cpp/include)
target_link_libraries(DaraApi PRIVATE OpenSSL::Crypto)
target_compile_definitions(DaraApi PRIVATE BOOST_ERROR_CODE_HEADER_ONLY)
target_include_directories(DaraApi PRIVATE "${MYSQL_CONNECTOR_INCLUDE_DIR}" "${JSON_C_INCLUDE_DIR}")
target_link_libraries(DaraApi PRIVATE Boost::boost Threads::Threads "${MYSQL_CONNECTOR_LIBRARY}" "${JSON_C_LIBRARY}")

add_library(QuestXAdmin STATIC
    src/quest_x_json.cpp
    src/quest_x_admin_controller.cpp
    src/quest_x_admin_service.cpp
    src/quest_x_admin_repository.cpp)
target_compile_features(QuestXAdmin PUBLIC cxx_std_17)
target_include_directories(QuestXAdmin PUBLIC src PRIVATE "${MYSQL_CONNECTOR_INCLUDE_DIR}" "${JSON_C_INCLUDE_DIR}")
target_link_libraries(QuestXAdmin PRIVATE Boost::boost "${MYSQL_CONNECTOR_LIBRARY}" "${JSON_C_LIBRARY}")
target_link_libraries(DaraApi PRIVATE QuestXAdmin)

add_library(QuestXPlayer STATIC
    src/quest_x_player_controller.cpp
    src/quest_x_player_repository.cpp
    src/quest_x_player_json.cpp)
target_compile_features(QuestXPlayer PUBLIC cxx_std_17)
target_include_directories(QuestXPlayer PUBLIC src "${MYSQL_CONNECTOR_INCLUDE_DIR}" "${JSON_C_INCLUDE_DIR}")
target_link_libraries(QuestXPlayer PRIVATE QuestXAdmin OpenSSL::Crypto "${MYSQL_CONNECTOR_LIBRARY}" "${JSON_C_LIBRARY}")
target_link_libraries(DaraApi PRIVATE QuestXPlayer)

include(CTest)
if(BUILD_TESTING)
    add_executable(QuestXAdminTests tests/quest_x_admin_tests.cpp)
    target_link_libraries(QuestXAdminTests PRIVATE QuestXAdmin)
    add_test(NAME QuestXAdminUnit COMMAND QuestXAdminTests)

    add_executable(QuestXPlayerTests tests/quest_x_player_tests.cpp)
    target_link_libraries(QuestXPlayerTests PRIVATE QuestXPlayer)
    add_test(NAME QuestXPlayerUnit COMMAND QuestXPlayerTests)

    option(QUEST_X_PLAYER_INTEGRATION "Run player HTTP tests with a private local MySQL instance" OFF)
    if(QUEST_X_PLAYER_INTEGRATION)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        add_test(NAME QuestXPlayerHttp COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_quest_x_player.py" $<TARGET_FILE:DaraApi>)
    endif()

    option(MOB_CATALOG_INTEGRATION "Run mob HTTP tests with a private local MySQL instance" OFF)
    if(MOB_CATALOG_INTEGRATION)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        add_test(NAME MobCatalogHttp COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mob_catalog.py" $<TARGET_FILE:DaraApi>)
    endif()

    option(QUEST_X_RESET_REAL "Run real QuestX reset procedures in a disposable MySQL 8.4 instance" OFF)
    if(QUEST_X_RESET_REAL)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        find_program(QUEST_X_MYSQL84D mysqld REQUIRED)
        add_test(NAME QuestXResetReal COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_quest_x_reset_real.py" $<TARGET_FILE:DaraApi>
                 --mysqld "${QUEST_X_MYSQL84D}")
    endif()

    option(QUEST_X_ADMIN_INTEGRATION "Run HTTP tests with a private local MySQL instance" OFF)
    if(QUEST_X_ADMIN_INTEGRATION)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        add_test(NAME DaraAcquisitionHttp COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_dara_acquisition.py" $<TARGET_FILE:DaraApi>)
        add_test(NAME DaraAdminHttp COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_dara_admin.py" $<TARGET_FILE:DaraApi>)
        add_test(NAME LootSystemHttp COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_loot_system.py" $<TARGET_FILE:DaraApi>)
        add_test(NAME QuestXResetHttp COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_quest_x_reset.py" $<TARGET_FILE:DaraApi>)
        add_test(NAME QuestXAdminHttp COMMAND "${Python3_EXECUTABLE}"
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_quest_x_admin.py" $<TARGET_FILE:DaraApi>)
    endif()
endif()

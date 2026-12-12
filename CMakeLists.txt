cmake_minimum_required(VERSION 3.16)
project(DaraApi LANGUAGES CXX)

find_package(Boost 1.70 REQUIRED)
find_package(Threads REQUIRED)
find_path(MYSQL_CONNECTOR_INCLUDE_DIR mysql_driver.h REQUIRED)
find_library(MYSQL_CONNECTOR_LIBRARY mysqlcppconn REQUIRED)

find_path(JSON_C_INCLUDE_DIR json-c/json.h REQUIRED)
find_library(JSON_C_LIBRARY json-c REQUIRED)

add_executable(DaraApi src/main.cpp src/quest.cpp)
target_compile_features(DaraApi PRIVATE cxx_std_17)
target_compile_definitions(DaraApi PRIVATE BOOST_ERROR_CODE_HEADER_ONLY)
target_include_directories(DaraApi PRIVATE "${MYSQL_CONNECTOR_INCLUDE_DIR}" "${JSON_C_INCLUDE_DIR}")
target_link_libraries(DaraApi PRIVATE Boost::boost Threads::Threads "${MYSQL_CONNECTOR_LIBRARY}" "${JSON_C_LIBRARY}")

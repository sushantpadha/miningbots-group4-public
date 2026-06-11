cmake_minimum_required(VERSION 3.28)
project(
  miningbots-console-client
  VERSION 0.0.1
  LANGUAGES C CXX)

if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.0 AND NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM)
  set(CMAKE_POLICY_VERSION_MINIMUM
      3.5
      CACHE STRING
            "Allow older CMake policies in vendored FetchContent dependencies")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "AppleClang|Clang")
  add_compile_definitions(FMT_CONSTEVAL=)
endif()

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra")
set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS} -ggdb -g3")
set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS} -O3")

set(BASE_SOURCES)
#set(SERVER_SOURCES
#    src/server/game_manager.cc src/server/game.cc src/server/player.cc
#    src/server/bot.cc src/server/observer.cc)
set(CLIENT_SOURCES src/client/connection.cc src/client/sudo.cc src/base_client/server_http_library.cc src/base_client/bot.cc src/base_client/player.cc src/base_client/observer.cc src/base_client/game.cc)
#set(TEST_SOURCES test/test_1.cc)

#add_executable(mb-server src/server_main.cc ${BASE_SOURCES} ${SERVER_SOURCES})
add_executable(mb-client src/client_main.cc ${BASE_SOURCES} ${CLIENT_SOURCES})

#add_executable(server-tests test/run_tests.cc ${BASE_SOURCES} ${SERVER_SOURCES}
#                            ${TEST_SOURCES})

include(FetchContent)

set(WITH_OPENSSL TRUE)
FetchContent_Declare(
  uSockets_content
  GIT_REPOSITORY https://github.com/uNetworking/uSockets
  GIT_TAG v0.8.5
  GIT_SHALLOW ON
  GIT_SUBMODULES "")
FetchContent_MakeAvailable(uSockets_content)
file(GLOB_RECURSE SOURCES ${usockets_content_SOURCE_DIR}/src/*.c)
add_library(uSockets ${SOURCES})
find_package(nlohmann_json 3.2.0 REQUIRED)
# Find Readline
set (CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Modules/")
find_package(Readline REQUIRED)
include_directories(${READLINE_INCLUDE_DIR})
target_include_directories(uSockets PUBLIC ${usockets_content_SOURCE_DIR}/src)
target_compile_definitions(uSockets PRIVATE LIBUS_NO_SSL)

FIND_PACKAGE( Boost 1.40 REQUIRED )
INCLUDE_DIRECTORIES( ${Boost_INCLUDE_DIR} )

TARGET_LINK_LIBRARIES( mb-client LINK_PUBLIC ${Boost_LIBRARIES} ${READLINE_LIBRARY} nlohmann_json::nlohmann_json )

FetchContent_Declare(
  uWebSockets_content
  GIT_REPOSITORY https://github.com/uNetworking/uWebSockets
  GIT_TAG v20.37.0
  GIT_SHALLOW ON
  GIT_SUBMODULES "")
FetchContent_MakeAvailable(uWebSockets_content)
find_package(ZLIB REQUIRED)
add_library(uWebSockets INTERFACE)
target_include_directories(uWebSockets
                           INTERFACE ${uwebsockets_content_SOURCE_DIR}/src/)
target_link_libraries(uWebSockets INTERFACE uSockets ${ZLIB_LIBRARIES})
target_compile_options(uWebSockets INTERFACE -Wno-deprecated-declarations)

FetchContent_Declare(
  spdlog
  GIT_REPOSITORY https://github.com/gabime/spdlog.git
  GIT_TAG tags/v1.14.1
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(spdlog)

# FetchContent_Declare( ryml GIT_REPOSITORY
# https://github.com/biojppm/rapidyaml.git GIT_TAG tags/v0.6.0 GIT_SHALLOW
# FALSE) FetchContent_MakeAvailable(ryml)

FetchContent_Declare(
  glaze
  GIT_REPOSITORY https://github.com/stephenberry/glaze.git
  GIT_TAG v2.6.8
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(glaze)

FetchContent_Declare(
  cpr
  GIT_REPOSITORY https://github.com/libcpr/cpr.git
  GIT_TAG 1.10.5
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(cpr)

set(USE_TLS TRUE)
FetchContent_Declare(
  ixwebsocket
  GIT_REPOSITORY https://github.com/machinezone/IXWebSocket
  GIT_TAG v11.4.5
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(ixwebsocket)

set(CPPTRACE_UNWIND_WITH_NOTHING TRUE)
FetchContent_Declare(
  cpptrace
  GIT_REPOSITORY https://github.com/jeremy-rifkin/cpptrace.git
  GIT_TAG v0.6.1)
FetchContent_MakeAvailable(cpptrace)

find_package(OpenSSL REQUIRED)

include(CTest)
include(GoogleTest)
enable_testing()

set(BASE_LIBRARIES spdlog glaze::glaze cpptrace::cpptrace)

# ryml
set(SERVER_LIBRARIES uWebSockets)

set(CLIENT_LIBRARIES ixwebsocket cpr OpenSSL::SSL OpenSSL::Crypto)

#target_include_directories(mb-server PRIVATE external)
#target_include_directories(mb-server PRIVATE include)
#target_link_libraries(mb-server ${BASE_LIBRARIES} ${SERVER_LIBRARIES})

target_include_directories(mb-client PRIVATE external)
target_include_directories(mb-client PRIVATE include)
target_link_libraries(mb-client PRIVATE ${BASE_LIBRARIES} ${CLIENT_LIBRARIES})

#target_include_directories(server-tests PRIVATE external)
#target_include_directories(server-tests PRIVATE include)
#target_link_libraries(server-tests PRIVATE ${BASE_LIBRARIES}
#                                           ${SERVER_LIBRARIES})

set(CPACK_PROJECT_NAME ${PROJECT_NAME})
set(CPACK_PROJECT_VERSION ${PROJECT_VERSION})
include(CPack)

cmake_minimum_required(VERSION 3.25)   # CMakePresets.json version 6 (workflow 프리셋)
project(rpg2d VERSION 0.1 LANGUAGES C CXX)

# ===================================================
# 지원플랫폼: Linux (GCC/Clang), MacOSX (Apple Clang)
# ===================================================

if(NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" OR APPLE))
  message(WARNING "${CMAKE_SYSTEM_NAME}: 아직 지원하지 않는 플랫폼입니다 (Linux, macOS만 지원)")
endif()

# ===================================================
# 옵션
# ===================================================

option(HOT_RELOAD "모듈을 DLL로 빌드" ON)
option(IMGUI_DEMO "imgui_demo.cpp 포함" ON)
option(FETCH_SDL2 "시스템 SDL2 대신 고정 버전을 소스로 받아 빌드" OFF)
option(LINK_COMPILE_COMMANDS "compile_commands.json 링크를 소스 루트에 생성 (clangd용)" OFF)

# 고정 버전. 캐시 변수가 아니므로 여기서 바꾸면 기존 빌드 디렉터리에도 그대로 반영된다.
set(IMGUI_VERSION  "v1.92.9b")          # third_party/imgui 가 없을 때 받을 ImGui 태그
set(SDL2_FETCH_TAG "release-2.32.10")   # SDL2를 소스로 받을 때의 태그

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)

include (FetchContent)

# ===================================================
# 빌드 도구: 설치된 경우 사용 
# ===================================================

find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
  # PCH를 쓰는 컴파일도 캐시되게 한다 (ccache 문서 "Precompiled headers").
  # Clang은 추가로 -fno-pch-timestamp 가 필요하다 (game 타깃 참고).
  set(CCACHE_LAUNCHER ${CMAKE_COMMAND} -E env
    CCACHE_SLOPPINESS=pch_defines,time_macros,include_file_mtime,include_file_ctime
    ${CCACHE_PROGRAM})
  set(CMAKE_C_COMPILER_LAUNCHER   ${CCACHE_LAUNCHER})
  set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_LAUNCHER})
endif()

# mold - Linux 전용, macOS는 기본링커 사용
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_program(MOLD_PROGRAM mold)
  if(MOLD_PROGRAM)
    add_link_options(-fuse-ld=mold)
  endif()
endif()

if(LINK_COMPILE_COMMANDS)
  file(CREATE_LINK
    ${CMAKE_BINARY_DIR}/compile_commands.json
    ${CMAKE_SOURCE_DIR}/compile_commands.json
    SYMBOLIC)
endif()


# ===================================================
# SDL2
#   Linux: apt install libsdl2-dev
#   macOS: brew install sdl2
#   FETCH_SDL2=ON 이거나 시스템에 없으면 스스로 받아 정적 빌드함 
# ===================================================

if(NOT FETCH_SDL2)
  find_package(SDL2 CONFIG QUIET)
endif()

if(TARGET SDL2::SDL2)
  set(SDL2_TARGET SDL2::SDL2)
  message(STATUS "SDL2: 시스템 라이브러리 ${SDL2_VERSION}")
  # sdl2-compat(SDL3 위에서 SDL2 API를 제공)은 2.32.50 이상 버전 번호를 쓴다.
  # 진짜 SDL2와 동작이 다를 수 있으므로 OS 간 동작을 맞추려면 dev-fetch 프리셋을 쓴다.
  if(SDL2_VERSION VERSION_GREATER_EQUAL 2.32.50)
    message(STATUS "SDL2: ${SDL2_VERSION}은 sdl2-compat(SDL3 기반)입니다. "
                   "다른 OS와 같은 SDL2(${SDL2_FETCH_TAG})로 맞추려면 dev-fetch 프리셋을 쓰세요.")
  endif()
else()
  message(STATUS "SDL2: ${SDL2_FETCH_TAG} 소스를 받아 정적 빌드")
  set(SDL_SHARED       OFF  CACHE BOOL "" FORCE)
  set(SDL_STATIC       ON   CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF  CACHE BOOL "" FORCE)
  set(SDL_TESTS        OFF  CACHE BOOL "" FORCE)
  FetchContent_Declare(SDL2
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        ${SDL2_FETCH_TAG}
    GIT_SHALLOW    TRUE)
  FetchContent_MakeAvailable(SDL2)
  set(SDL2_TARGET SDL2::SDL2-static)
endif()

# ===================================================
# Dear ImGui : third_party/imgui 가 있으면 사용, 없으면 고정 버전을 사용
# ===================================================

set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/third_party/imgui)
if(NOT EXISTS ${IMGUI_DIR}/imgui.h)
  FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        ${IMGUI_VERSION}
    GIT_SHALLOW    TRUE)
  FetchContent_MakeAvailable(imgui)
  set(IMGUI_DIR ${imgui_SOURCE_DIR})
endif()

# ImGui 코어: 호스트와 게임 모듈 링크 (SDL 의존 없음)
add_library(imgui STATIC
  ${IMGUI_DIR}/imgui.cpp
  ${IMGUI_DIR}/imgui_draw.cpp
  ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp
  $<$<BOOL:${IMGUI_DEMO}>:${IMGUI_DIR}/imgui_demo.cpp>)
target_include_directories(imgui SYSTEM PUBLIC ${IMGUI_DIR})
target_compile_definitions(imgui PUBLIC
  IMGUI_DISABLE_OBSOLETE_FUNCTIONS
  $<$<NOT:$<BOOL:${IMGUI_DEMO}>>:IMGUI_DISABLE_DEMO_WINDOWS>)
set_target_properties(imgui PROPERTIES
  POSITION_INDEPENDENT_CODE ON   # 동적 모듈에도 링크됨
  UNITY_BUILD OFF)

# ImGui 백엔드 : SDL2 플랫폼 + SDL2_Renderer
add_library(imgui_sdl2 STATIC
  ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
  ${IMGUI_DIR}/backends/imgui_impl_sdlrenderer2.cpp)
target_include_directories(imgui_sdl2 SYSTEM PUBLIC ${IMGUI_DIR}/backends)
target_link_libraries(imgui_sdl2 PUBLIC imgui ${SDL2_TARGET})
set_target_properties(imgui_sdl2 PROPERTIES UNITY_BUILD OFF)

# ===================================================
# 프로젝트 공통
# ===================================================

add_library(project_options INTERFACE)
target_compile_options(project_options INTERFACE
  -Wall -Wextra
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>)
target_include_directories(project_options INTERFACE ${CMAKE_SOURCE_DIR}/src/common)

# ===================================================
# 게임 로직 모듈 
# ===================================================

if(HOT_RELOAD)
  # MODULE: dlopen 전용 라이브러리 (Linux .so, macOS 번들 .so)
  add_library(game MODULE src/game/game.cpp)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # GCC 전용: 인라인 함수의 static 변수 때문에 dlclose가 무시되는 것을 막음
    target_compile_options(game PRIVATE -fno-gnu-unique)
  endif()
else()
  add_library(game STATIC src/game/game.cpp)
endif()

target_link_libraries(game PRIVATE project_options imgui)
target_precompile_headers(game PRIVATE src/pch.h)
if(CCACHE_PROGRAM AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")   # Clang, AppleClang
  target_compile_options(game PRIVATE "SHELL:-Xclang -fno-pch-timestamp")
endif()

# ===================================================
# 호스트 실행 파일
# ===================================================

add_executable(host src/host/main.cpp)
target_link_libraries(host PRIVATE project_options imgui_sdl2)

if(HOT_RELOAD)
  target_compile_definitions(host PRIVATE
    HOT_RELOAD
    GAME_MODULE_PATH="$<TARGET_FILE:game>")
  target_link_libraries(host PRIVATE ${CMAKE_DL_LIBS})   # Linux: -ldl, macOS 없음
  add_dependencies(host game)
else()
  target_link_libraries(host PRIVATE game)
endif()


# ===================================================
# 테스트
# ===================================================

enable_testing()
add_test(NAME smoke COMMAND host --frames 120)
set_tests_properties(smoke PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy")

# rpg2d

2000~2010년대 저사양 PC를 겨냥한 C++17 2D 게임 뼈대입니다. SDL2와 Dear ImGui를 쓰며, Linux와 macOS에서 개발합니다(Windows는 나중에 포팅할 예정입니다). 프로젝트 안에서 쓰는 이름은 `retro`입니다.

지금은 320×240 소프트웨어 프레임버퍼에 흐르는 그라데이션 배경을 그리고, 방향키로 16×16 흰 사각형을 움직이는 정도만 구현되어 있습니다. 이 저장소의 중심은 게임 내용보다 **개발 환경**입니다. 게임 로직을 동적 모듈로 빌드해서 **실행 중에 교체(핫리로드)** 할 수 있습니다.

## 구조

```
src/
├── common/module_api.h   호스트와 게임 모듈 사이의 유일한 C ABI 경계
├── host/main.cpp         SDL2 창·입력·렌더러, ImGui, 메모리 할당, 모듈 리로드
├── game/game.cpp         게임 상태, update/render, ImGui 디버그 창
└── pch.h                 미리 컴파일된 헤더 (<cmath>, <cstdint>, <cstring>)
CMakeLists.txt
CMakePresets.json
```

```mermaid
flowchart LR
  subgraph Host[host 실행 파일]
    SDL[SDL2 창·입력] --> Loop[프레임 루프]
    Mem[GameMemory<br/>permanent 1MB, ImGui 컨텍스트]
    Reload[0.25초마다 mtime 확인]
  end
  subgraph Game[libgame.so]
    U[update] --> R[render]
  end
  Loop -->|GameInput, dt| U
  Loop -->|Framebuffer ARGB| R
  Mem <--> U
  Reload -->|복사 후 dlopen| Game
```

## 동작 방식

### 호스트와 모듈의 경계 (`src/common/module_api.h`)

- 경계는 `GameAPI { version, update, render }` 구조체와 `extern "C"` 함수 `game_get_api()` 하나로 이루어집니다.
- 새로 로드한 모듈의 `GAME_API_VERSION`이 호스트와 다르면 호스트는 그 모듈을 거부하고 기존 모듈을 계속 씁니다. 같은 파일로는 다시 시도하지 않고 다음 빌드를 기다립니다.
- 구조체나 함수 목록을 바꾸면 반드시 `GAME_API_VERSION`을 올려야 합니다.

### 메모리

- `GameMemory.permanent`(1MB)는 호스트가 `calloc`으로 할당하고 직접 소유합니다. 그래서 모듈을 교체해도 게임 상태가 유지됩니다.
- 게임은 이 영역을 `State*`로 캐스팅해서 씁니다. 이 영역에는 **순수 데이터만** 넣어야 합니다. 함수 포인터, vtable, 문자열 리터럴, 모듈 안의 static 변수를 가리키는 포인터는 리로드한 뒤에 무효가 됩니다.

### 핫리로드

- 호스트는 빌드된 `.so`를 `$TMPDIR/retro_game_<pid>_<n>.so`로 복사한 뒤 `dlopen`하고, 복사본은 바로 `unlink`합니다. 복사본을 쓰는 이유는 두 가지입니다.
  - 같은 경로를 다시 `dlopen`하면 이전 매핑이 재사용될 수 있습니다.
  - macOS(Apple Silicon)에서는 로드된 파일을 덮어쓰면 코드 서명 검사에 걸려 프로세스가 죽을 수 있습니다.
- 빌드 중인 파일을 읽는 등의 이유로 로드에 실패하면 기존 모듈을 그대로 씁니다.
- GCC로 빌드할 때는 `-fno-gnu-unique`를 줍니다. 이 옵션이 없으면 인라인 함수의 static 변수 때문에 `dlclose`가 무시될 수 있습니다.
- `CMakeLists.txt`에서 CMake의 `MODULE` 라이브러리로 빌드하므로, macOS에서도 확장자가 `.so`입니다.

### ImGui 공유

- ImGui는 정적 라이브러리라서 호스트와 모듈 안에 사본이 하나씩 들어갑니다.
- 모듈은 `update` 맨 앞에서 `ImGui::SetAllocatorFunctions`와 `ImGui::SetCurrentContext`를 호출해 호스트의 컨텍스트와 할당자를 씁니다. **이 두 호출은 지우거나 옮기면 안 됩니다.**
- 모듈 쪽의 "Game" 디버그 창(frame 표시, x/y 드래그)도 핫리로드로 곧바로 바뀝니다.

### 프레임 루프

1. 이벤트 처리
2. 모듈 변경 확인 (0.25초 간격)
3. 입력 수집
4. `update`
5. 텍스처를 잠그고 `render`
6. 게임 화면 위에 ImGui를 그려서 출력

- `dt`는 0.1초를 넘지 않게 자릅니다. 디버거로 멈췄다가 재개할 때 값이 튀지 않게 하려는 것입니다.
- vsync를 사용합니다. vsync를 쓸 수 없거나 창이 최소화되면 60fps로 제한합니다.

### 화면 배율

- 창 크기를 자유롭게 조절할 수 있고, 전체 화면은 데스크톱 해상도 그대로 씁니다(디스플레이 모드를 바꾸지 않음).
- 게임 화면(320×240)은 출력 영역에 들어가는 **가장 큰 정수 배율**로 확대하고(nearest 필터), 가운데에 놓습니다. 남는 부분은 검은 레터박스입니다. 그래서 어떤 창 크기에서도 픽셀 크기가 균일합니다.
- 배율은 실제 픽셀 기준으로 계산합니다. 예를 들어 Retina 화면에서 640×480 포인트 창은 1280×960 픽셀이므로 4배가 됩니다.
- 창은 320×240보다 작게 줄일 수 없습니다.
- ImGui 디버그 UI는 레터박스와 관계없이 창 전체 좌표계에서 그려집니다.

### 조작

| 키 | 동작 |
|---|---|
| 방향키 | 이동 (120 px/s) |
| F1 | ImGui 데모 창 |
| F11, Alt+Enter, Ctrl+Cmd+F | 전체 화면 전환 (macOS는 F11을 시스템이 가로채므로 Ctrl+Cmd+F 또는 Alt+Enter 사용) |
| R | 상태 초기화 (`State` 구조체를 바꾼 뒤에 사용) |
| ESC | 종료 |

## 빌드

### 필요한 것

- CMake 3.25 이상, Ninja
- C++17 컴파일러: Linux는 GCC 또는 Clang, macOS는 Apple Clang
- SDL2
  - Linux: `apt install libsdl2-dev`
  - macOS: `brew install sdl2`
  - 시스템에 SDL2가 없으면 `release-2.32.10`을 소스로 받아 정적으로 빌드합니다.
- Dear ImGui
  - `third_party/imgui`가 있으면 그 소스를 씁니다.
  - 없으면 `v1.92.9b`를 받아서 씁니다.
- 있으면 자동으로 쓰는 도구: ccache(PCH 포함 캐시), mold(Linux 전용)

### 명령

```sh
cmake --workflow --preset dev        # 구성 + 빌드 + 테스트
cmake --build --preset dev           # 일상 빌드
ctest --preset dev                   # 테스트
cmake --workflow --preset release    # 배포 빌드
```

빌드 결과는 `build/<OS 이름>/<프리셋>/`에 생깁니다(예: `build/Darwin/dev`). 개발 빌드를 실행한 상태에서 `cmake --build --preset dev`를 다시 하면 게임 모듈이 실행 중에 교체됩니다.

### 프리셋

| 프리셋 | 빌드 타입 | 핫리로드 | 기타 |
|---|---|---|---|
| `dev` | Debug | ON | ASan+UBSan, ImGui 데모, `compile_commands.json` 링크 |
| `dev-fetch` | Debug | ON | SDL2를 소스로 받아 정적 빌드 (두 OS의 SDL 버전을 똑같이 맞출 때) |
| `profile` | RelWithDebInfo | ON | 성능 측정용 |
| `release` | Release | OFF | 게임을 정적 링크한 단일 실행 파일, Unity 빌드 |

테스트는 smoke 테스트 하나입니다. `SDL_VIDEODRIVER=dummy`로 창 없이 `host --frames 120`을 실행합니다.

> macOS Homebrew의 `sdl2`는 sdl2-compat(SDL3 위에서 SDL2 API를 제공하는 호환 계층)이라서 진짜 SDL2와 동작이 다를 수 있습니다. 이 경우 구성 단계에서 안내 메시지가 나옵니다. Linux와 같은 SDL2로 맞추려면 `dev-fetch` 프리셋을 쓰세요.

## 개발 규칙

- C++17. 예외와 RTTI는 쓰지 않습니다(`-fno-exceptions -fno-rtti`).
- `<iostream>`, `<regex>`, `<filesystem>`, `<thread>` 같은 무거운 표준 헤더는 쓰지 않습니다. 출력은 `<cstdio>`로 합니다.
- `module_api.h`에는 C ABI만 둡니다: `extern "C"` 함수, 단순 구조체, 고정 크기 정수.
- 저사양 타깃이므로 SSE2, AVX 같은 명령어를 직접 쓰지 않고, 메모리는 수백 MB 기준으로 설계합니다.
- Linux와 macOS 양쪽에서 경고 없이 빌드되어야 합니다. OS별 코드는 되도록 SDL API로 처리해 분기를 피합니다.

자세한 규칙은 [`AGENTS.md`](AGENTS.md)에 있습니다.

## 문서

- [`MEMORY.md`](MEMORY.md): 메모리 영역 배치와 에셋(폰트, 스프라이트, 음향) 관리 설계. 리로드 때 유지되는 것과 무효가 되는 것, 권장 구조, 구현 전에 정할 항목을 정리했습니다.

## 라이선스

[MIT](LICENSE)

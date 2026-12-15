# 기술 스택과 구조

이 문서는 프로젝트의 기술적인 내용을 모았습니다.

- **다루는 것:** 사용하는 기술, 프로그램 구조, 빌드 방법, 렌더링, 플랫폼 관련 사항.
- **다른 문서:**
  - 프로젝트 소개와 조작법: [`README.md`](../README.md)
  - 메모리 배치와 데이터 구조: [`MEMORY.md`](MEMORY.md)
  - 코드 작성 규칙: [`AGENTS.md`](../AGENTS.md)

## 1. 한눈에 보기

| 분류 | 사용 기술 | 비고 |
|---|---|---|
| 언어 | C++17 (게임, 호스트), C99 | 예외와 RTTI를 쓰지 않음 (`-fno-exceptions -fno-rtti`) |
| 창, 입력, 렌더러 | SDL2 | 시스템 라이브러리 또는 `release-2.32.10` 소스 빌드 |
| 디버그 UI | Dear ImGui `v1.92.9b` | SDL2 플랫폼 백엔드와 SDL_Renderer 백엔드 사용 |
| 빌드 | CMake 3.25 이상, Ninja, CMake 프리셋 | 구성, 빌드, 테스트를 workflow 프리셋 하나로 실행 |
| 컴파일러 | Linux: GCC 또는 Clang / macOS: Apple Clang | 양쪽 모두 경고 없이 빌드되어야 함 |
| 빌드 가속 (있으면 사용) | ccache (PCH 포함), mold (Linux 전용) | |
| 검사 도구 | AddressSanitizer, UndefinedBehaviorSanitizer | `dev` 프리셋 |
| 지원 플랫폼 | Linux, macOS | Windows는 나중에 포팅 |

## 2. 디렉터리 구조

```
src/
├── common/module_api.h   호스트와 게임 모듈 사이의 유일한 C ABI 경계
├── host/main.cpp         SDL2 창·입력·렌더러, ImGui, 메모리 할당, 모듈 리로드
├── game/game.cpp         게임 상태, update/render, ImGui 디버그 창
└── pch.h                 미리 컴파일된 헤더 (<cmath>, <cstdint>, <cstring>)
docs/                     기술 문서 (이 문서, MEMORY.md)
CMakeLists.txt
CMakePresets.json
```

- `src/host/`는 거의 바꾸지 않습니다.
- 게임 로직은 `src/game/`에 둡니다. 개발 빌드에서는 동적 모듈로 빌드되어 실행 중에 교체됩니다.

## 3. 호스트와 게임 모듈

```mermaid
flowchart LR
  subgraph Host[host 실행 파일]
    SDL[SDL2 창·입력] --> Loop[프레임 루프]
    Mem[GameMemory<br/>permanent, ImGui 컨텍스트]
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

### 3.1 경계 (`src/common/module_api.h`)

- 경계는 `GameAPI { version, update, render }` 구조체와 `extern "C"` 함수 `game_get_api()` 하나로 이루어집니다.
- 이 헤더에는 C ABI만 둡니다: `extern "C"` 함수, 단순 구조체, 고정 크기 정수.
- 구조체나 함수 목록을 바꾸면 반드시 `GAME_API_VERSION`을 올려야 합니다.
- 새로 로드한 모듈의 버전이 호스트와 다르면 호스트는 그 모듈을 거부하고 기존 모듈을 계속 씁니다. 같은 파일로는 다시 시도하지 않고 다음 빌드를 기다립니다.
- 게임 상태를 담는 메모리(`GameMemory`)는 호스트가 할당하고 소유합니다. 무엇을 어디에 두는지는 [`MEMORY.md`](MEMORY.md)에 있습니다.

### 3.2 핫리로드

- 호스트는 빌드된 `.so`를 `$TMPDIR/retro_game_<pid>_<n>.so`로 복사한 뒤 `dlopen`하고, 복사본은 바로 `unlink`합니다. 복사본을 쓰는 이유는 두 가지입니다.
  - 같은 경로를 다시 `dlopen`하면 이전 매핑이 재사용될 수 있습니다.
  - macOS(Apple Silicon)에서는 로드된 파일을 덮어쓰면 코드 서명 검사에 걸려 프로세스가 죽을 수 있습니다.
- 빌드 중인 파일을 읽는 등의 이유로 로드에 실패하면 기존 모듈을 그대로 씁니다.
- GCC로 빌드할 때는 `-fno-gnu-unique`를 줍니다. 이 옵션이 없으면 인라인 함수의 static 변수 때문에 `dlclose`가 무시될 수 있습니다.
- CMake의 `MODULE` 라이브러리로 빌드하므로, macOS에서도 확장자가 `.so`입니다.
- `release` 프리셋은 핫리로드를 끄고 게임을 정적으로 링크합니다.

### 3.3 ImGui 공유

- ImGui는 정적 라이브러리라서 호스트와 모듈 안에 사본이 하나씩 들어갑니다.
- 모듈은 `update` 맨 앞에서 `ImGui::SetAllocatorFunctions`와 `ImGui::SetCurrentContext`를 호출해 호스트의 컨텍스트와 할당자를 씁니다. **이 두 호출은 지우거나 옮기면 안 됩니다.**
- 그래서 모듈 쪽의 "Game" 디버그 창도 핫리로드로 곧바로 바뀝니다.

### 3.4 프레임 루프

1. 이벤트 처리
2. 모듈 변경 확인 (0.25초 간격)
3. 입력 수집
4. `update`
5. 텍스처를 잠그고 `render`
6. 게임 화면 위에 ImGui를 그려서 출력

- `dt`는 0.1초를 넘지 않게 자릅니다. 디버거로 멈췄다가 재개할 때 값이 튀지 않게 하려는 것입니다.
- vsync는 `SDL_HINT_RENDER_VSYNC` 힌트로 요청합니다. 힌트라서 지원하지 않는 드라이버에서도 렌더러 생성이 실패하지 않습니다.
- vsync가 실제로 켜지지 않았거나 창이 최소화·숨김 상태이면 60fps로 제한합니다.
- `--frames N`(0 이상의 정수)을 주면 N프레임 뒤 종료합니다. 이 모드에서는 vsync와 속도 제한을 쓰지 않습니다. 값이 잘못되면 종료 코드 2로 끝납니다.

## 4. 렌더링

### 4.1 소프트웨어 프레임버퍼

- 게임은 CPU로 320×240 ARGB8888 픽셀 배열(`Framebuffer`)만 채웁니다.
- 호스트가 그 배열을 스트리밍 텍스처로 올리고(`SDL_LockTexture`), GPU로 확대해서 출력합니다.
- ImGui는 그 위에 GPU로 따로 그립니다. 그래서 게임은 저해상도로, 디버그 UI는 창의 실제 해상도(Retina 포함)로 선명하게 그려집니다.

| 장점 | 단점 |
|---|---|
| 모듈 경계가 `Framebuffer` 구조체 하나로 끝나고, 모듈 안에 GPU 자원이 없어 리로드에 안전함 | 그리는 비용이 해상도와 겹쳐 그리는 양에 비례함. 저사양 CPU에서는 640×480이 사실상 상한 |
| 이식성: GPU에 하는 일이 텍스처 하나 올리고 확대하기뿐이라 OS·드라이버 차이가 작음. GPU가 없으면 SDL 소프트웨어 렌더러로 동작 | 블릿, 클리핑, 블렌딩, 폰트를 직접 구현해야 함. 클리핑 실수는 곧 메모리 오염 |
| 결정적인 출력: 창 없는 테스트, 프레임버퍼 해시 비교, 입력 녹화·재생이 쉬움 | 회전, 확대, 셰이더 효과는 소프트웨어로 하면 비싸고 복잡함 |
| 픽셀 단위 제어: 팔레트 교체, 래스터 효과, 디더링 | SIMD를 직접 쓰지 않는 규칙 때문에 블렌딩 루프는 컴파일러 자동 벡터화에 의존 |
| 프레임버퍼 하나가 300KB로 메모리 부담이 작음 | 화면이 바뀌지 않아도 매 프레임 텍스처 전체를 다시 올림 |

| 내부 해상도 | 한 레이어당 픽셀 처리량 (60fps) |
|---|---|
| 320×240 | 4.6 M픽셀/s |
| 640×480 | 18.4 M픽셀/s |
| 1280×720 | 55.3 M픽셀/s |

**확장할 때:** 프레임버퍼는 이미 텍스처이므로 다음과 같이 넓힐 수 있습니다.
- CRT 같은 후처리는 호스트 쪽에서 GPU로 추가할 수 있습니다. 모듈 경계는 그대로입니다.
- 스프라이트는 모듈이 그리기 명령 목록(순수 데이터)을 채우고 호스트가 GPU로 그리는 방식으로 넓힐 수 있습니다.

### 4.2 화면 배율

- 창 크기를 자유롭게 조절할 수 있습니다. 전체 화면은 `SDL_WINDOW_FULLSCREEN_DESKTOP`이라 데스크톱 해상도를 그대로 쓰고 디스플레이 모드를 바꾸지 않습니다.
- 게임 화면은 출력 영역에 들어가는 **가장 큰 정수 배율**로 확대하고(nearest 필터), 가운데에 놓습니다. 남는 부분은 검은 레터박스입니다.
- 배율은 실제 출력 픽셀(`SDL_GetRendererOutputSize`) 기준으로 계산합니다. 예를 들어 Retina 화면에서 640×480 포인트 창은 1280×960 픽셀이므로 4배가 됩니다.
- 창은 320×240보다 작게 줄일 수 없습니다.
- 렌더러 스케일은 1로 둡니다. 렌더러 스케일이 1이면 ImGui 백엔드가 `DisplayFramebufferScale`을 스스로 적용합니다.
- 나중에 마우스 입력을 쓰면, 창 좌표를 게임 좌표로 바꿀 때 레터박스 오프셋을 빼고 배율로 나눠야 합니다.

## 5. 빌드

### 5.1 준비

- CMake 3.25 이상, Ninja, C++17 컴파일러
- SDL2
  - Linux: `apt install libsdl2-dev`
  - macOS: `brew install sdl2`
  - 시스템에 SDL2가 없거나 `FETCH_SDL2=ON`이면 `release-2.32.10`을 소스로 받아 정적으로 빌드합니다.
- Dear ImGui
  - `third_party/imgui`가 있으면 그 소스를 씁니다.
  - 없으면 `v1.92.9b`를 받아서 씁니다.
- 고정 버전(`IMGUI_VERSION`, `SDL2_FETCH_TAG`)은 `CMakeLists.txt`의 일반 변수입니다. 캐시 변수가 아니므로 값을 바꾸면 기존 빌드 디렉터리에도 그대로 반영됩니다.

### 5.2 명령

```sh
cmake --workflow --preset dev        # 구성 + 빌드 + 테스트
cmake --build --preset dev           # 일상 빌드
ctest --preset dev                   # 테스트
cmake --workflow --preset release    # 배포 빌드
```

- 빌드 결과는 `build/<OS 이름>/<프리셋>/`에 생깁니다(예: `build/Darwin/dev`).
- 개발 빌드를 실행한 상태에서 `cmake --build --preset dev`를 다시 하면 게임 모듈이 실행 중에 교체됩니다.

### 5.3 프리셋

| 프리셋 | 빌드 타입 | 핫리로드 | 기타 |
|---|---|---|---|
| `dev` | Debug | ON | ASan+UBSan, ImGui 데모, `compile_commands.json` 링크 |
| `dev-fetch` | Debug | ON | SDL2를 소스로 받아 정적 빌드 (두 OS의 SDL 버전을 똑같이 맞출 때) |
| `profile` | RelWithDebInfo | ON | 성능 측정용, 새니타이저 없음 |
| `release` | Release | OFF | 게임을 정적 링크한 단일 실행 파일, Unity 빌드 |

- **테스트:** smoke 테스트 하나입니다. `SDL_VIDEODRIVER=dummy`로 창 없이 `host --frames 120`을 실행합니다. 리로드는 시험하지 않습니다.
- **sdl2-compat:** macOS Homebrew의 `sdl2`는 sdl2-compat(SDL3 위에서 SDL2 API를 제공하는 호환 계층)이라서 진짜 SDL2와 동작이 다를 수 있습니다.
  - 버전 번호가 2.32.50 이상이면 sdl2-compat으로 보고, 구성 단계에서 안내 메시지를 출력합니다.
  - Linux와 같은 SDL2로 맞추려면 `dev-fetch` 프리셋을 쓰세요.
- **ccache:** `CCACHE_SLOPPINESS=pch_defines,time_macros,include_file_mtime,include_file_ctime`로 실행합니다. Clang이면 `game` 타깃에 `-Xclang -fno-pch-timestamp`도 줍니다. 그래서 PCH를 쓰는 컴파일도 캐시됩니다.

## 6. 계획: 플랫폼 서비스와 오디오 (아직 구현하지 않음)

### 6.1 파일 입출력

- 게임 모듈은 SDL을 링크하지 않습니다. 플랫폼 의존 코드는 호스트에 둡니다.
- 호스트가 파일 기능을 함수 포인터로 넘깁니다. 지금의 `imgui_alloc`처럼 호스트 함수를 가리키므로 리로드 후에도 유효합니다.
- 리소스 경로는 `SDL_GetBasePath()`를 기준으로 호스트 안에서 정합니다.

```c
typedef struct PlatformAPI {
    /* 파일 전체를 dst에 읽는다. 크기를 반환하고, 실패하면 -1 */
    int64_t (*read_file)(const char *path, void *dst, size_t capacity);
    int64_t (*file_size)(const char *path);
    int64_t (*file_mtime)(const char *path);     /* 에셋 핫리로드용 */
} PlatformAPI;
```

`GameMemory`에 메모리 영역([`MEMORY.md`](MEMORY.md) §3)과 `PlatformAPI`를 추가하면 `module_api.h`의 구조체가 바뀌므로 **`GAME_API_VERSION`을 올려야 합니다.**

### 6.2 오디오 출력 (반드시 지킬 것)

- SDL 오디오 콜백은 **별도 스레드**에서 실행됩니다. 콜백 함수가 모듈 안에 있으면, 리로드 때 `dlclose`된 코드를 오디오 스레드가 실행하다가 프로세스가 죽습니다.
- 그래서 **오디오 출력은 호스트가 맡고, 게임 모듈은 메인 스레드에서만 실행되게** 합니다.
- 권장 방식:
  1. `GameAPI`에 "이번 프레임 분량의 샘플을 이 버퍼에 채워라"라는 함수를 추가합니다.
  2. 호스트가 매 프레임 그 함수를 호출하고, 결과를 `SDL_QueueAudio`로 넘깁니다.
- 이렇게 하면 모듈 안에 스레드가 생기지 않고, 믹싱 코드도 핫리로드 대상이 됩니다.
- 음향 데이터의 크기와 적재 방식은 [`MEMORY.md`](MEMORY.md) §6에 있습니다.

### 6.3 에셋 파일 형식

| 방식 | 장점 | 단점 |
|---|---|---|
| PNG/OGG를 실행 중에 디코딩 | 원본 파일을 그대로 씀 | stb_image, stb_vorbis 같은 새 외부 라이브러리가 필요함. 저사양 PC에서 로딩이 느림 |
| **빌드 때 변환** (PNG → 팔레트 색인 원시 데이터, WAV → 원시 PCM, 하나의 `.pak`으로 묶기) | 실행 중 디코딩 비용 0, 게임에 외부 라이브러리가 필요 없음, 로딩은 파일 읽기 한 번 | 변환 도구를 따로 만들어야 함 |

- 저사양 타깃과 "무거운 의존성 금지"라는 방향에는 빌드 때 변환하는 쪽이 맞습니다.
- 변환 도구는 개발 PC에서만 돌기 때문에, 그 안에서 stb 같은 라이브러리를 써도 게임 바이너리에는 영향이 없습니다.
- 변환 도구는 에셋 ID 상수 헤더(예: `assets_generated.h`)도 함께 생성합니다([`MEMORY.md`](MEMORY.md) §5.6).

## 7. 개발 규칙 요약

- C++17. 예외와 RTTI는 쓰지 않습니다.
- `<iostream>`, `<regex>`, `<filesystem>`, `<thread>` 같은 무거운 표준 헤더는 쓰지 않습니다. 출력은 `<cstdio>`로 합니다.
- 저사양 타깃이므로 SSE2, AVX 같은 명령어를 직접 쓰지 않고, 메모리는 수백 MB 기준으로 설계합니다.
- Linux와 macOS 양쪽에서 경고 없이 빌드되어야 합니다. 컴파일러 전용 플래그는 `CMAKE_CXX_COMPILER_ID`로 감쌉니다. OS별 코드는 되도록 SDL API로 처리해 분기를 피합니다.
- 파일 경로는 하드코딩하지 않습니다(`/tmp` 대신 `TMPDIR`, 리소스는 `SDL_GetBasePath()` 기준).
- 새 외부 라이브러리는 추가하기 전에 먼저 확인합니다.

전체 규칙은 [`AGENTS.md`](../AGENTS.md)에 있습니다.

## 8. 알려진 문제

### dev 빌드에서 반복 리로드 시 ASan 크래시 (macOS)

- **증상:** `dev` 프리셋으로 실행한 상태에서 게임 모듈을 2~3번 다시 빌드하면 `AddressSanitizer: odr-violation ('GImGui')` 또는 `nested bug`가 나며 프로세스가 중단됩니다.
- **재현:** 소스를 바꾸지 않고 다시 빌드해도 일어납니다. 레이아웃 헤더를 넣기 전 코드에서도 일어났습니다.
- **원인 [추정]:** ASan이 계측한 모듈을 `dlclose`할 때 그 모듈의 전역 변수 등록이 해제되지 않는 것으로 보입니다. 다음 모듈이 같은 주소에 올라오면 ASan은 같은 전역 변수가 두 번 등록됐다고 판단합니다.
- **영향 범위:** 새니타이저가 없는 `profile` 프리셋에서는 5번 리로드해도 일어나지 않았습니다. smoke 테스트는 리로드를 하지 않아서 이 문제를 잡지 못합니다.
- **지금 할 수 있는 우회:** 핫리로드를 많이 쓰는 작업은 `profile` 프리셋으로 합니다.
- **해결 후보:**
  1. 게임 모듈에만 ASan을 빼기
  2. 핫리로드용으로 새니타이저 없는 개발 프리셋을 따로 두기
  3. 원인을 더 확인한 뒤 ASan 옵션으로 해결하기

## 9. 결정이 필요한 기술 항목

1. 이미지와 소리를 실행 중에 디코딩할지, 빌드 때 변환할지 (§6.3).
2. 외부 라이브러리(stb 등)를 쓸지. 쓴다면 변환 도구에만 쓸지, 게임에도 넣을지.
3. dev 빌드의 ASan 리로드 크래시를 어떻게 해결할지 (§8).

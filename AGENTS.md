# retro

2000~2010년대 저사양 PC용 C++ 게임/GUI 프로젝트. SDL2 + Dear ImGui.
개발은 Linux와 macOS를 오가며 한다. Windows는 나중에 포팅한다.

## 빌드와 확인

- 한 번에: `cmake --workflow --preset dev` (구성 + 빌드 + 테스트)
- 일상 빌드: `cmake --build --preset dev`
- 테스트: `ctest --preset dev` (창 없이 120프레임 실행하는 스모크 테스트)
- 배포 빌드: `cmake --workflow --preset release`
- 빌드 결과는 `build/<OS 이름>/<프리셋>/` 에 생긴다 (예: `build/Linux/dev`, `build/Darwin/dev`).

코드를 바꾸면 반드시 빌드와 테스트를 통과시킨 뒤 끝낼 것.

## 구조

- `src/host/`: 창, 입력, 메모리, ImGui 초기화, 화면 출력, 모듈 리로드. 거의 바꾸지 않는다.
- `src/game/`: 게임 로직. 개발 빌드에서는 동적 모듈로 빌드되어 실행 중에 교체된다.
- `src/common/module_api.h`: 호스트와 모듈 사이의 유일한 경계.

## 규칙

- C++17. 예외와 RTTI는 쓰지 않는다 (`-fno-exceptions -fno-rtti`).
- 무거운 표준 헤더 금지: `<iostream>`, `<regex>`, `<filesystem>`, `<thread>` 등. 출력은 `<cstdio>`.
- `module_api.h`는 C ABI만: `extern "C"` 함수, 단순 구조체, 고정 크기 정수.
- `GameMemory.permanent`에는 순수 데이터만 둔다. 함수 포인터, 가상 함수를 가진 객체, 문자열 리터럴 주소, 모듈 안의 static 변수를 가리키는 포인터는 리로드 후 무효가 된다.
- `module_api.h`의 구조체나 함수 목록을 바꾸면 `GAME_API_VERSION`을 올린다.
- 게임 모듈에서 ImGui를 쓰기 전에는 `update` 맨 앞의 `SetAllocatorFunctions` + `SetCurrentContext` 호출을 지운다거나 옮기지 않는다.
- 저사양 타깃: SSE2, AVX 같은 명령어를 직접 쓰지 않는다. 메모리는 수백 MB 기준으로 설계한다.
- 새 외부 라이브러리를 추가하기 전에 먼저 물어볼 것.

## 플랫폼 이식성 (Linux + macOS)

- 컴파일러는 Linux에서 GCC 또는 Clang, macOS에서 Apple Clang. 양쪽에서 경고 없이 빌드되어야 한다.
- 컴파일러 전용 플래그(`-fno-gnu-unique` 등)는 `CMAKE_CXX_COMPILER_ID`로 감싼다.
- OS별 코드는 `#if defined(__APPLE__)` / `#else`로 나누고, 가능한 한 SDL API를 써서 분기를 피한다.
- 파일 경로는 하드코딩하지 않는다 (`/tmp` 대신 `TMPDIR`, 리소스는 `SDL_GetBasePath()` 기준).
- `/proc`, `epoll`, `inotify` 같은 Linux 전용 API와 `kqueue` 같은 macOS 전용 API는 쓰지 않는다.

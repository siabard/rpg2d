/* 호스트와 게임 모듈 사이의 유일한 경계. C ABI만 사용한다. */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* 구조체 레이아웃이나 함수 목록을 바꾸면 올린다. 다르면 호스트가 로드를 거부. */
#define GAME_API_VERSION 2

typedef struct GameInput {
    float move_x, move_y;   /* -1 ~ 1 */
} GameInput;

/* 호스트가 할당하고 소유한다. 리로드해도 내용이 유지된다.
   여기에는 순수 데이터만 둘 것: 모듈 안을 가리키는 포인터(함수, 문자열 리터럴, vtable) 금지. */
typedef struct GameMemory {
    void  *permanent;
    size_t permanent_size;
    int    initialized;

    /* ImGui 컨텍스트 공유. 모듈은 update 시작 시 SetAllocatorFunctions +
       SetCurrentContext 로 이 값을 적용한다. 호스트 쪽 함수를 가리키므로 리로드 후에도 유효. */
    void  *imgui_ctx;
    void *(*imgui_alloc)(size_t size, void *user);
    void  (*imgui_free)(void *ptr, void *user);
    void  *imgui_alloc_user;
} GameMemory;

/* 소프트웨어 렌더링 대상. 0xAARRGGBB 픽셀. */
typedef struct Framebuffer {
    uint32_t *pixels;
    int width, height;
    int pitch;              /* 한 줄의 픽셀 수 */
} Framebuffer;

typedef struct GameAPI {
    int  version;
    void (*update)(GameMemory *mem, const GameInput *input, float dt);
    void (*render)(GameMemory *mem, Framebuffer *fb);
} GameAPI;

#ifdef __cplusplus
extern "C"
#endif
const GameAPI *game_get_api(void);

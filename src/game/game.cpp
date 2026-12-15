// 게임 로직 모듈. 개발 중에는 .so로 빌드되어 실행 중에 교체된다.
#include <cmath>
#include <cstdint>

#include "module_api.h"
#include "imgui.h"

namespace {

struct State {
    float x, y;
    uint32_t frame;
};

void update(GameMemory *mem, const GameInput *in, float dt)
{
    // 이 .so 안의 ImGui 사본이 호스트의 컨텍스트와 할당자를 쓰도록 연결
    ImGui::SetAllocatorFunctions(mem->imgui_alloc, mem->imgui_free, mem->imgui_alloc_user);
    ImGui::SetCurrentContext(static_cast<ImGuiContext *>(mem->imgui_ctx));

    State *s = static_cast<State *>(mem->permanent);
    if (!mem->initialized) {
        s->x = 160.0f;
        s->y = 120.0f;
        s->frame = 0;
        mem->initialized = 1;
    }

    const float speed = 120.0f;                 // 픽셀/초
    s->x = std::fmin(std::fmax(s->x + in->move_x * speed * dt, 0.0f), 304.0f);
    s->y = std::fmin(std::fmax(s->y + in->move_y * speed * dt, 0.0f), 224.0f);
    s->frame++;

    // 게임 모듈의 디버그 창: 이 코드도 핫리로드로 바로 바뀐다
    ImGui::Begin("Game");
    ImGui::Text("frame %u", s->frame);
    // AlwaysClamp: Ctrl+클릭 직접 입력도 범위 안으로 제한 (기본값은 제한하지 않음)
    ImGui::DragFloat("x", &s->x, 1.0f, 0.0f, 304.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat("y", &s->y, 1.0f, 0.0f, 224.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::End();
}

void render(GameMemory *mem, Framebuffer *fb)
{
    const State *s = static_cast<const State *>(mem->permanent);

    // 배경: 시간에 따라 흐르는 그라데이션
    for (int y = 0; y < fb->height; ++y) {
        uint32_t *row = fb->pixels + y * fb->pitch;
        for (int x = 0; x < fb->width; ++x) {
            uint32_t r = (x + s->frame) & 0xFF;
            uint32_t g = (y * 2) & 0xFF;
            row[x] = 0xFF000000u | (r << 16) | (g << 8) | 0x40u;
        }
    }

    // 플레이어: 16x16 사각형. 프레임버퍼 밖으로 나간 부분은 잘라낸다.
    const int px = static_cast<int>(s->x);
    const int py = static_cast<int>(s->y);
    const int x0 = px > 0 ? px : 0;
    const int y0 = py > 0 ? py : 0;
    const int x1 = px + 16 < fb->width ? px + 16 : fb->width;
    const int y1 = py + 16 < fb->height ? py + 16 : fb->height;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            fb->pixels[y * fb->pitch + x] = 0xFFFFFFFFu;
}

const GameAPI api = { GAME_API_VERSION, update, render };

} // namespace

extern "C" __attribute__((visibility("default")))
const GameAPI *game_get_api(void)
{
    return &api;
}

// 호스트: 창, 입력, 메모리, 화면 출력, 모듈 리로드만 담당한다.
#include <SDL.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "module_api.h"
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

#ifdef HOT_RELOAD
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

struct Module {
    void *handle = nullptr;
    const GameAPI *api = nullptr;
    long long mtime = 0;        // 마지막으로 로드를 시도한 파일의 mtime (성공 여부와 무관)
    int generation = 0;
};

long long file_mtime(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return 0;
#if defined(__APPLE__)
    const struct timespec &t = st.st_mtimespec;     // macOS/BSD 필드 이름
#else
    const struct timespec &t = st.st_mtim;          // Linux(POSIX 2008) 필드 이름
#endif
    return static_cast<long long>(t.tv_sec) * 1000000000LL + t.tv_nsec;
}

bool copy_file(const char *src, const char *dst)
{
    FILE *in = std::fopen(src, "rb");
    if (!in) return false;
    FILE *out = std::fopen(dst, "wb");
    if (!out) { std::fclose(in); return false; }
    char buf[64 * 1024];
    size_t n;
    bool ok = true;
    while ((n = std::fread(buf, 1, sizeof buf, in)) > 0)
        if (std::fwrite(buf, 1, n, out) != n) { ok = false; break; }
    std::fclose(in);
    std::fclose(out);
    return ok;
}

// 빌드 산출물을 매번 새 이름으로 복사해 로드한다.
//  - 같은 경로를 다시 dlopen하면 이전 매핑이 재사용될 수 있다.
//  - macOS(Apple Silicon)는 로드된 파일을 덮어쓰면 서명 검사로 프로세스가 죽을 수 있다.
// 실패하면 기존 모듈을 그대로 유지한다 (빌드 중인 파일을 읽은 경우 등).
bool load_module(Module &m)
{
    const long long mtime = file_mtime(GAME_MODULE_PATH);
    if (mtime == 0) return false;
    // 실패해도 기록한다: 같은 파일로 매 주기 재시도하며 로그를 반복하지 않고, 다음 빌드를 기다린다.
    m.mtime = mtime;

    const char *tmpdir = std::getenv("TMPDIR");     // macOS는 사용자별 임시 폴더
    if (!tmpdir || !*tmpdir) tmpdir = "/tmp";
    char tmp[1024];
    std::snprintf(tmp, sizeof tmp, "%s/retro_game_%d_%d.so", tmpdir,
                  static_cast<int>(getpid()), m.generation + 1);
    if (!copy_file(GAME_MODULE_PATH, tmp)) return false;

    void *h = dlopen(tmp, RTLD_NOW | RTLD_LOCAL);
    unlink(tmp);                        // 매핑된 뒤에는 지워도 됨
    if (!h) {
        std::fprintf(stderr, "[reload] dlopen 실패: %s\n", dlerror());
        return false;
    }

    using GetApi = const GameAPI *(*)();
    auto get_api = reinterpret_cast<GetApi>(dlsym(h, "game_get_api"));
    const GameAPI *api = get_api ? get_api() : nullptr;
    if (!api || api->version != GAME_API_VERSION) {
        std::fprintf(stderr, "[reload] API 버전 불일치: 호스트를 다시 빌드하고 재시작하세요\n");
        dlclose(h);
        return false;
    }

    if (m.handle) dlclose(m.handle);
    m.handle = h;
    m.api = api;
    m.generation++;
    std::fprintf(stderr, "[reload] 게임 모듈 로드 #%d\n", m.generation);
    return true;
}

} // namespace
#endif // HOT_RELOAD

int main(int argc, char **argv)
{
    // --frames N : N프레임 후 종료 (창 없는 스모크 테스트용). N은 0 이상의 정수.
    // 지정하지 않으면 -1 = 제한 없음.
    long long max_frames = -1;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") != 0) continue;
        const char *arg = i + 1 < argc ? argv[++i] : nullptr;
        char *end = nullptr;
        errno = 0;
        const long long n = arg ? std::strtoll(arg, &end, 10) : -1;
        if (!arg || end == arg || *end != '\0' || errno == ERANGE || n < 0) {
            std::fprintf(stderr, "--frames: 0 이상의 정수가 필요합니다 (받은 값: %s)\n",
                         arg ? arg : "없음");
            return 2;
        }
        max_frames = n;
    }

    const int FB_W = 320, FB_H = 240, SCALE = 2;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("retro", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       FB_W * SCALE, FB_H * SCALE,
                                       SDL_WINDOW_ALLOW_HIGHDPI |   // macOS Retina에서 UI가 선명하게
                                       SDL_WINDOW_RESIZABLE);
    if (win) SDL_SetWindowMinimumSize(win, FB_W, FB_H);   // 1배율 아래로 줄지 않게
    // vsync는 힌트로 요청한다: 지원하지 않는 드라이버에서도 렌더러 생성이 실패하지 않는다.
    // 스모크 테스트(--frames)는 속도 제한 없이 돌린다 (dummy 드라이버도 vsync를 흉내 내 느려짐).
    if (max_frames < 0) SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, 0) : nullptr;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");  // 확대 시 픽셀이 번지지 않게
    SDL_Texture *tex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                               SDL_TEXTUREACCESS_STREAMING, FB_W, FB_H)
                           : nullptr;
    if (!tex) {
        std::fprintf(stderr, "SDL 초기화 실패: %s\n", SDL_GetError());
        return 1;
    }
    SDL_RendererInfo ren_info;
    const bool vsync = SDL_GetRendererInfo(ren, &ren_info) == 0 &&
                       (ren_info.flags & SDL_RENDERER_PRESENTVSYNC) != 0;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;           // imgui.ini 파일 생성 안 함
    ImGui_ImplSDL2_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer2_Init(ren);
    bool show_demo = false;

    GameMemory mem{};
    mem.permanent_size = 1024 * 1024;
    mem.permanent = std::calloc(1, mem.permanent_size);
    mem.imgui_ctx = ImGui::GetCurrentContext();
    {
        ImGuiMemAllocFunc alloc_fn;
        ImGuiMemFreeFunc free_fn;
        ImGui::GetAllocatorFunctions(&alloc_fn, &free_fn, &mem.imgui_alloc_user);
        mem.imgui_alloc = alloc_fn;
        mem.imgui_free = free_fn;
    }

#ifdef HOT_RELOAD
    Module mod;
    if (!load_module(mod)) return 1;
    Uint32 last_check = SDL_GetTicks();
#else
    const GameAPI *api = game_get_api();
#endif

    Uint64 prev = SDL_GetPerformanceCounter();
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    bool running = true;

    // 카운터는 모든 플랫폼에서 64비트(long long)라 오버플로우에 닿지 않는다.
    // (Windows와 32비트 Linux는 long이 32비트)
    for (long long frame = 0; running && (max_frames < 0 || frame < max_frames); ++frame) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL2_ProcessEvent(&e);
            if (e.type == SDL_QUIT) running = false;
            if (ImGui::GetIO().WantCaptureKeyboard) continue;   // UI 입력 중이면 게임에 넘기지 않음
            if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_F1) show_demo = !show_demo;
            // 전체 화면 전환 (데스크톱 해상도 그대로, 모드 변경 없음):
            // F11, Alt+Enter, Ctrl+Cmd+F (macOS 표준. macOS는 F11을 "데스크탑 보기"로 가로챈다)
            if (e.type == SDL_KEYDOWN && !e.key.repeat &&
                (e.key.keysym.sym == SDLK_F11 ||
                 (e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT)) ||
                 (e.key.keysym.sym == SDLK_f && (e.key.keysym.mod & KMOD_CTRL) &&
                  (e.key.keysym.mod & KMOD_GUI)))) {
                const bool fullscreen = SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP;
                SDL_SetWindowFullscreen(win, fullscreen ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            }
            // R: 상태 초기화 (State 레이아웃 변경은 게임 모듈이 자동 감지한다. docs/MEMORY.md §5.4)
            if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_r) mem.initialized = 0;
            if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) running = false;
        }

#ifdef HOT_RELOAD
        if (SDL_GetTicks() - last_check > 250) {     // 0.25초마다 변경 확인
            last_check = SDL_GetTicks();
            if (file_mtime(GAME_MODULE_PATH) != mod.mtime) load_module(mod);
        }
        const GameAPI *api = mod.api;
#endif

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        const Uint8 *keys = SDL_GetKeyboardState(nullptr);
        GameInput in{};
        if (!ImGui::GetIO().WantCaptureKeyboard) {
            in.move_x = static_cast<float>(keys[SDL_SCANCODE_RIGHT] - keys[SDL_SCANCODE_LEFT]);
            in.move_y = static_cast<float>(keys[SDL_SCANCODE_DOWN] - keys[SDL_SCANCODE_UP]);
        }

        const Uint64 now = SDL_GetPerformanceCounter();
        float dt = static_cast<float>((now - prev) / freq);
        prev = now;
        if (dt > 0.1f) dt = 0.1f;                   // 디버거로 멈췄다 재개할 때 튀지 않게

        api->update(&mem, &in, dt);

        void *pixels;
        int pitch_bytes;
        if (SDL_LockTexture(tex, nullptr, &pixels, &pitch_bytes) == 0) {
            Framebuffer fb{ static_cast<uint32_t *>(pixels), FB_W, FB_H, pitch_bytes / 4 };
            api->render(&mem, &fb);
            SDL_UnlockTexture(tex);
        }
#ifndef IMGUI_DISABLE_DEMO_WINDOWS
        if (show_demo) ImGui::ShowDemoWindow(&show_demo);   // F1
#endif
        ImGui::Render();

        // 게임 화면: 출력(실제 픽셀, Retina 포함)에 들어가는 최대 정수 배율로 가운데에 놓고
        // 남는 부분은 검은 레터박스로 둔다. 렌더러 스케일은 1로 두고 픽셀 좌표로 계산한다.
        // ImGui 백엔드는 렌더러 스케일이 1이면 DisplayFramebufferScale을 스스로 적용한다.
        int out_w = FB_W, out_h = FB_H;
        SDL_GetRendererOutputSize(ren, &out_w, &out_h);
        int scale = out_w / FB_W < out_h / FB_H ? out_w / FB_W : out_h / FB_H;
        if (scale < 1) scale = 1;
        const SDL_Rect dst = { (out_w - FB_W * scale) / 2, (out_h - FB_H * scale) / 2,
                               FB_W * scale, FB_H * scale };
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, nullptr, &dst);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), ren);  // 그 위에 UI
        SDL_RenderPresent(ren);
        // vsync가 없거나 창이 숨겨져 present가 기다리지 않으면 60fps로 제한한다.
        // 스모크 테스트(--frames)는 제한하지 않는다.
        if (max_frames < 0 &&
            (!vsync || (SDL_GetWindowFlags(win) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)))) {
            const double elapsed = static_cast<double>(SDL_GetPerformanceCounter() - now) / freq;
            const double wait_ms = (1.0 / 60.0 - elapsed) * 1000.0;
            if (wait_ms >= 1.0) SDL_Delay(static_cast<Uint32>(wait_ms));
        }
    }

    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();

    std::free(mem.permanent);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

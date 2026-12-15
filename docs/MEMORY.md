# 메모리와 에셋 관리

메모리 배치, 데이터 구조, 에셋 데이터(폰트, 스프라이트, 음향) 관리 방침을 적은 설계 문서입니다.

- **다른 문서:**
  - 파일 입출력, 오디오 출력, 에셋 파일 형식 같은 기술 사항: [`TECH_STACK.md`](TECH_STACK.md)
  - 프로젝트 소개: [`README.md`](../README.md)
- **현재 구현:** §1에 적었습니다.
- **§2 이후:** 앞으로 구현할 권장 구조입니다. **§5.4의 레이아웃 헤더만 구현했고, 나머지는 아직 구현하지 않았습니다.**
- **결정이 필요한 항목:** §7에 모았습니다.

## 1. 현재 상태

- 호스트가 `GameMemory.permanent`를 1MB 할당합니다(`src/host/main.cpp`, `std::calloc`).
- 게임 모듈은 이 영역을 `State*`로 캐스팅해서 씁니다. 지금 `State`는 24바이트(레이아웃 헤더 12바이트 포함)뿐이라, 1MB는 예제에 맞춰 잡은 값일 뿐 제한 값이 아닙니다.
- `State` 맨 앞에는 레이아웃 헤더(magic/version/size)가 있습니다. 리로드한 모듈의 레이아웃이 다르면 상태를 자동으로 초기화합니다(§5.4, `src/game/game.cpp`).
- 에셋을 불러오는 기능, 파일 입출력 API, 오디오 출력은 아직 없습니다.

## 2. 리로드 규칙의 정확한 의미

`permanent`는 프로그램이 쓸 수 있는 메모리 전체가 아니라, **코드를 리로드해도 살아남아야 하는 게임 상태**를 두는 곳입니다. 리로드로 무효가 되는 것은 **모듈(.so) 이미지 안을 가리키는 것**뿐입니다.

| 대상 | 리로드 후 |
|---|---|
| 모듈의 코드, 함수 포인터, vtable, 문자열 리터럴 | ✗ 무효 (`dlclose`로 매핑이 사라짐) |
| 모듈의 static/전역 변수 | ✗ 새 모듈에서 초기값으로 다시 시작 |
| 호스트가 할당한 메모리 (`permanent` 등) | ✓ 유지 |
| 그 메모리 **안을 가리키는** 포인터 | ✓ 유지 (호스트 메모리는 움직이지 않음) |
| 호스트 함수를 가리키는 포인터 (`imgui_alloc` 등) | ✓ 유지 |
| 모듈이 `malloc`으로 받은 힙 메모리 | 메모리 자체는 남지만, 그 포인터를 static 변수에 두었다면 잃어버림 (누수) |

**규칙: 리로드 뒤에도 필요한 것은 모두 `GameMemory`에서 출발해 찾아갈 수 있어야 한다.**

- permanent 안에서 permanent를 가리키는 포인터는 써도 됩니다.
- 다만 세이브를 메모리 통째 복사로 구현할 생각이면 포인터 대신 오프셋이나 ID를 쓰세요.

## 3. 권장 메모리 구조

```mermaid
flowchart TB
  subgraph Host[호스트가 시작할 때 한 번 할당, 리로드 후에도 유지]
    P[permanent<br/>게임 상태: 월드, 엔티티, 진행도]
    A[asset arena<br/>디코딩된 스프라이트·폰트·효과음]
    T[transient<br/>프레임 스크래치, 매 프레임 비움]
  end
  Game[게임 모듈] -->|ID로 참조| A
  Game --> P
  Game -->|임시 계산| T
  Host2[호스트 플랫폼 서비스<br/>파일 읽기, 오디오 출력] -->|함수 포인터| Game
```

- **영역 분리:** 호스트가 시작할 때 큰 블록 하나를 잡고 용도별로 나눕니다.
- **아레나 할당자:** 각 영역 안에서는 포인터를 앞으로 밀기만 하는 단순한 할당자를 씁니다. 개별 `free`가 없어 단편화와 누수가 없고, 저사양 PC에서도 할당 비용이 거의 없습니다.
- **시작 크기 예시** (수백 MB 기준, 실측 후 조정):

| 영역 | 크기 | 내용 | 비우는 시점 |
|---|---|---|---|
| permanent | 16–64MB | 게임 상태 | R키 초기화, 새 게임 |
| asset | 64–128MB | 디코딩된 에셋 | 에셋 다시 불러오기 |
| transient | 16–32MB | 정렬, 경로 탐색 같은 임시 계산 | 매 프레임 |

- **R키 초기화:** 지금은 `initialized = 0`만 합니다. 아레나를 쓰게 되면 permanent 아레나도 되감아야 하고, asset 아레나는 그대로 둡니다.

## 4. 에셋은 ID로 참조

- 게임 상태에는 에셋 포인터가 아니라 정수(`uint16_t`, `uint32_t`) **ID(핸들)** 를 둡니다. 예: `SpriteId player = SPR_PLAYER;`.
- ID는 코드를 리로드해도, 에셋만 다시 불러와도 유효하고, 세이브 파일에 그대로 쓸 수 있습니다.
- 에셋 테이블은 ID로 asset 아레나 안의 위치를 찾아 주는 배열이고, 이 테이블도 호스트 메모리에 둡니다.
- **에셋 핫리로드:** 코드 리로드와 같은 방식입니다. 파일의 mtime이 바뀌면 같은 ID 자리에 다시 불러옵니다.

## 5. 데이터 구조

### 5.1 어디에 둘 것인가

영역은 리로드 안전성이 아니라 **수명**으로 나눕니다. 호스트가 할당한 영역은 모두 리로드에 안전합니다.

| 데이터 | 영역 | 이유 |
|---|---|---|
| `GameState` (진행도, 시간, 카메라 등) | permanent | 게임 한 판의 상태 |
| `Entity` 배열 | permanent | 게임 상태의 일부 |
| 맵의 **변경분** (부서진 벽, 열린 상자) | permanent | 플레이에 따라 바뀜 |
| 에셋 아틀라스 (스프라이트 위치 표, 픽셀 데이터) | asset | 새 게임을 시작해도 다시 불러올 필요 없음. 에셋을 다시 불러와도 게임 상태는 유지돼야 함 |
| 맵의 **원본** 타일 데이터 | asset | 바뀌지 않는 데이터 |

두 영역을 섞으면 R키로 초기화할 때 에셋까지 날아가거나, 에셋을 다시 불러올 때 게임 상태가 깨집니다.

### 5.2 포인터 대신 ID를 쓰는 이유

호스트 메모리를 가리키는 포인터는 코드 리로드 후에도 유효합니다(§2). 그래도 **ID를 기본으로** 쓰는 이유는 다음과 같습니다.

| 문제 | 포인터 | index/ID |
|---|---|---|
| 코드 리로드 | ✓ 호스트 메모리를 가리키면 유효 | ✓ |
| 세이브/로드, 리플레이 스냅샷 | ✗ 다시 불러온 메모리의 시작 주소가 다르면 무효 | ✓ 값 그대로 저장 가능 |
| 삭제된 엔티티를 계속 참조 | ✗ 그 자리에 다른 엔티티가 들어오면 엉뚱한 대상을 가리킴 | ✓ 세대 번호(generation)로 감지 |
| 크기 | 8바이트 | 2~4바이트 (캐시에 유리) |
| 디버거에서 읽기 | 주소값 | "엔티티 37번" |

- **포인터는 한 프레임 안의 지역 변수로만** 씁니다. 구조체 필드에는 ID를 둡니다.
- **시작 주소 고정 방식은 쓰지 않습니다.** 메모리를 고정 주소에 할당해 포인터가 들어간 세이브를 가능하게 하는 기법(Handmade Hero)은 ASLR이나 OS에 따라 실패할 수 있고, Linux/macOS 이식성 규칙과 맞지 않습니다.
- **vtable 대신** 타입 태그(`enum`)와 `switch`를 씁니다. 타입별 함수 표를 둬도 되지만, **그 표는 모듈 코드 안의 상수 배열이어야** 합니다. 리로드할 때마다 새 모듈의 표로 바뀌므로 안전합니다. 하지 말아야 할 것은 함수 포인터를 permanent에 **저장**하는 것뿐입니다.

### 5.3 기본 원칙

- 모든 상태 구조체는 **trivially copyable**이어야 합니다. 즉 가상 함수, 포인터를 품은 `std::vector`/`std::string`, 생성자나 소멸자가 필요한 멤버가 없어야 합니다. `static_assert(std::is_trivially_copyable<T>::value)`로 컴파일 시점에 강제합니다.
- 컨테이너는 **고정 용량 배열과 개수**로 만듭니다. 용량이 정해지지 않은 데이터는 permanent 아레나 안의 `offset + count`로 표현합니다.
- 문자열은 `char name[32]` 같은 고정 배열이나, 에셋의 문자열 표를 가리키는 ID로 둡니다. 대사 같은 긴 텍스트는 에셋입니다.
- ID 값 0은 "없음"으로 예약합니다. 0으로 초기화된 메모리(`calloc`, `State{}`)에서 모든 참조가 자동으로 무효가 됩니다.

### 5.4 GameState: 레이아웃 헤더 (구현됨)

핫리로드에서 가장 쉽게 빠지는 함정이 있습니다. `GameState`에 필드를 추가하거나 순서를 바꾼 뒤 리로드하면, 새 코드가 **이전 레이아웃으로 저장된 메모리를 새 레이아웃으로 해석**합니다. 그래서 구조체 맨 앞에 레이아웃 헤더를 둡니다(`src/game/game.cpp`).

```cpp
constexpr uint32_t STATE_MAGIC   = 0x52504732u;   // 'RPG2'
constexpr uint32_t STATE_VERSION = 1;             // 크기가 같은 레이아웃 변경 때 올린다

struct State {
    uint32_t magic, version, size;   // 반드시 맨 앞에 둔다
    // ... 게임 상태 ...
};
static_assert(std::is_trivially_copyable<State>::value, "...");
```

`update`는 맨 앞에서(ImGui 컨텍스트를 설정한 직후) 헤더를 확인합니다. 다르면 `[game] State 레이아웃이 바뀌어 상태를 초기화합니다`를 출력하고 자동으로 초기화합니다.

| 변경 | 감지 방법 |
|---|---|
| 필드 추가, 삭제, 타입 변경으로 크기가 바뀜 | `size != sizeof(State)` → 자동 |
| 같은 크기의 필드끼리 순서 바꾸기, 의미 바꾸기 | `STATE_VERSION`을 **직접 올려야** 함 |
| 처음 실행, R키 | `initialized == 0` → 초기화 (메시지 없음) |

- 헤더는 반드시 구조체 맨 앞에 둡니다. 헤더 앞에 필드를 넣으면 헤더 위치가 바뀌어 검사 자체가 틀어집니다.
- 나중에 세이브 파일을 만들 때도 이 헤더를 그대로 버전 확인에 씁니다.

### 5.5 엔티티: 고정 배열, 타입 태그, 세대 핸들

2D RPG에서 엔티티는 많아야 수천 개라서 ECS까지는 필요 없습니다. 공통 필드를 모은 큰 구조체(fat struct) 배열이 가장 단순하고 빠릅니다.

```cpp
struct EntityId { uint16_t index; uint16_t generation; };   // index 0 = 없음
using SpriteId = uint16_t;

enum class EntityType : uint8_t { None, Player, Npc, Enemy, Item };

struct NpcData   { uint16_t dialogue_id; uint8_t mood; };
struct EnemyData { uint16_t ai_state; float aggro_range; EntityId target; };
struct ItemData  { uint16_t item_id; uint16_t count; };

struct Entity {
    EntityType type;            // None이면 빈 슬롯
    uint8_t    flags;
    uint16_t   generation;      // 슬롯을 다시 쓸 때마다 증가
    float      x, y, vx, vy;
    SpriteId   sprite;
    uint16_t   anim_frame;
    int16_t    hp, hp_max;
    uint16_t   next_free;       // 빈 슬롯 목록용
    union { NpcData npc; EnemyData enemy; ItemData item; };   // 타입별 데이터
};

constexpr uint16_t MAX_ENTITIES = 4096;   // 4096 × 약 48B ≈ 192KB

struct World {
    uint16_t free_head;                   // 빈 슬롯 목록의 시작 (0이면 가득 참)
    uint16_t count;
    Entity   entities[MAX_ENTITIES];      // entities[0]은 쓰지 않음
};
```

핸들을 실제 엔티티로 바꿀 때는 **매번 세대 번호를 확인**합니다. 삭제된 대상을 참조하면 `nullptr`이 돌아오므로, 사라진 대상을 계속 쫓는 버그가 크래시 대신 "대상 없음"으로 처리됩니다.

```cpp
Entity *get(World &w, EntityId id)
{
    if (id.index == 0 || id.index >= MAX_ENTITIES) return nullptr;
    Entity &e = w.entities[id.index];
    return (e.type != EntityType::None && e.generation == id.generation) ? &e : nullptr;
}
```

타입별 동작은 `switch`로 나눕니다. 이 코드는 모듈 안에 있으므로 리로드하면 바로 바뀝니다.

```cpp
for (Entity &e : w.entities) {
    switch (e.type) {
    case EntityType::Enemy: update_enemy(s, e, dt); break;
    case EntityType::Npc:   update_npc(s, e, dt);   break;
    default: break;
    }
}
```

### 5.6 에셋 아틀라스: asset 영역의 표

```cpp
struct SpriteInfo {
    uint16_t atlas;              // 몇 번째 아틀라스 이미지인지
    uint16_t x, y, w, h;         // 아틀라스 안의 위치
    int16_t  pivot_x, pivot_y;   // 그리는 기준점 (발밑 등)
};

struct AtlasInfo {
    uint32_t pixels_offset;      // asset 아레나 안의 위치 (포인터 아님)
    uint16_t w, h;
};

struct AssetTable {
    uint32_t   magic, version;   // GameState와 같은 레이아웃 헤더
    uint16_t   sprite_count, atlas_count;
    SpriteInfo sprites[MAX_SPRITES];
    AtlasInfo  atlases[MAX_ATLASES];
};
```

- 코드에서는 `SPR_PLAYER_IDLE` 같은 **상수 ID**로 참조합니다.
- 이 상수는 에셋 변환 도구가 `.pak`과 함께 생성하는 헤더(예: `assets_generated.h`)에서 옵니다. 에셋 순서가 바뀌어도 다시 빌드하면 맞춰집니다. 변환 도구는 [`TECH_STACK.md`](TECH_STACK.md) §6.3에 있습니다.
- 이름 문자열로 찾는 방식은 로딩할 때 한 번만 쓰고, 게임 루프 안에서는 ID만 씁니다.

## 6. 종류별 관리 방법

### 스프라이트

| 형식 | 256×256 시트 하나의 크기 |
|---|---|
| ARGB8888 | 256KB |
| 8비트 팔레트 색인 | 64KB |

- 320×240 화면에서는 모든 스프라이트를 메모리에 올려 두어도 대개 수 MB 안에 들어갑니다. 처음에는 **전부 상주**시킵니다.
- 팔레트 색인 형식은 메모리가 4분의 1이고, 팔레트 교체 효과(색만 다른 적, 피격 깜빡임)를 공짜로 얻을 수 있어 소프트웨어 프레임버퍼와 잘 맞습니다.

### 폰트

- 비트맵 폰트를 씁니다. ASCII 8×8 96글자는 1KB도 되지 않습니다.
- 한글은 방식에 따라 크기가 크게 다릅니다.

| 방식 | 크기 (16×16, 1비트) | 특징 |
|---|---|---|
| 완성형 11,172자 전부 | 11,172 × 32B ≈ 349KB | 구현이 단순함 (글자마다 비트맵 하나) |
| 조합형 벌식 (초성·중성·종성 조각을 겹쳐 그림, 예: 8×4×4벌) | 약 360조각 × 32B ≈ 11KB | DOS 시절 방식, 조합 규칙을 구현해야 함 |

- 두 방식 모두 수백 MB 기준에서는 부담이 없습니다. 구현의 단순함과 레트로 느낌 중 무엇을 우선할지로 고르면 됩니다.

### 음향

**크기와 적재 방식**

| 종류 | 형식 예시 | 크기 | 적재 방식 |
|---|---|---|---|
| 효과음 | 22,050Hz 16비트 모노 | 1초에 약 43KB | 전부 메모리에 상주 |
| 배경음악 (PCM) | 44,100Hz 16비트 스테레오 | 3분에 약 30MB | 조금씩 읽어 재생 (스트리밍) |
| 배경음악 (트래커 MOD/XM) | 패턴과 샘플 | 곡당 수십 KB | 전부 상주 |

오디오 출력은 호스트가 맡고 게임 모듈은 메인 스레드에서만 실행되어야 합니다. 오디오 콜백이 모듈 안에 있으면 리로드할 때 프로세스가 죽습니다. 자세한 방식은 [`TECH_STACK.md`](TECH_STACK.md) §6.2에 있습니다.

## 7. 정리와 결정이 필요한 항목

| 데이터 | 둘 곳 | 참조 방식 | 수명 |
|---|---|---|---|
| 게임 상태 (위치, HP, 진행도) | permanent | 직접 | 게임 전체 |
| 스프라이트, 폰트, 효과음 | asset 아레나 | ID | 로드 후 계속 상주 |
| 배경음악 | 호스트의 스트리밍 버퍼 | 곡 ID | 재생하는 동안 |
| 임시 계산 | transient | 직접 | 한 프레임 |
| 파일 입출력, 오디오 장치 | 호스트 | 함수 포인터 | 프로세스 전체 |

**구현하기 전에 정할 것**

1. 한글 폰트를 완성형으로 할지, 조합형 벌식으로 할지.
2. 배경음악을 PCM 스트리밍으로 할지, 트래커 형식으로 할지.

에셋 파일 형식(실행 중 디코딩 또는 빌드 때 변환)과 외부 라이브러리 사용 여부는 기술 항목이라 [`TECH_STACK.md`](TECH_STACK.md) §9에 있습니다.

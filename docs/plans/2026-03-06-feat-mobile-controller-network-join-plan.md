---
title: "feat: Mobile Controller Network Join"
type: feat
status: completed
date: 2026-03-06
origin: docs/brainstorms/2026-03-06-mobile-controller-brainstorm.md
---

# Mobile Controller Network Join

## Overview

Add a "network jump-in" co-op mode where a second player joins NEON VOID from their mobile phone's browser. The game hosts an embedded HTTP/WebSocket server on the local network. The phone player opens the displayed URL, gets a dual virtual joystick controller page, and immediately joins as Player 2 — reusing all existing co-op infrastructure via a new `INPUT_NETWORK` device type and a single shared camera.

## Problem Statement

NEON VOID's co-op mode currently requires two input devices on the same machine (keyboard split or two gamepads). This limits accessibility — most players don't have a second gamepad, and split-keyboard is cramped. A phone-as-controller approach removes the hardware barrier entirely: everyone has a phone, and LAN WebSocket latency (1-5ms) is comparable to Bluetooth controllers (see brainstorm: docs/brainstorms/2026-03-06-mobile-controller-brainstorm.md).

## Proposed Solution

Embed a Mongoose HTTP/WebSocket server in the game process. Serve a self-contained HTML controller page with nippleJS dual joysticks. The phone sends binary input at 60Hz; the game reads it via `mg_mgr_poll(&mgr, 0)` each frame (non-blocking). The network player maps to `CoopPlayer players[1]` with `INPUT_NETWORK`, reusing all existing co-op logic. A single shared camera replaces split-screen for network mode.

## Technical Approach

### Architecture

```
Phone Browser                          C Game (raylib)
+------------------+                   +---------------------------+
| nippleJS sticks  |                   | main loop:                |
| weapon/dash btns |   WebSocket       |   mg_mgr_poll(&mgr, 0)   |
| Binary 20 bytes  | ----WiFi----->    |   parse NetworkInput      |
| (rAF @ 60Hz)    |                   |   CoopUpdate() as usual   |
|                  | <---WiFi-----     |   send state JSON @ 10Hz  |
| health/weapon/   |   JSON (~100B)    |   GameDraw() shared cam   |
| game state HUD   |                   |                           |
+------------------+                   +---------------------------+
```

### New Files

| File | Purpose |
|------|---------|
| `src/network.c` | Mongoose integration, WebSocket handler, remote input state, server lifecycle |
| `src/network.h` | NetworkInput struct, NetworkState, public API |
| `src/controller.h` | Embedded HTML/JS/CSS controller page as C string constant |
| `lib/mongoose.c` / `lib/mongoose.h` | Dropped into `lib/` directory (2-file library, GPLv2) — kept out of `src/` to avoid wildcard compilation conflicts |
| `tests/test_network.c` | Unit tests for input parsing, validation, camera zoom math |

### Binary Input Protocol (Client → Server)

Extend the brainstorm's 16-byte format to 20 bytes to include button state:

```c
// network.h
typedef struct NetworkInput {
    float moveX;      // [-1.0, 1.0] left joystick X
    float moveY;      // [-1.0, 1.0] left joystick Y
    float aimX;       // [-1.0, 1.0] right joystick X
    float aimY;       // [-1.0, 1.0] right joystick Y
    uint32_t buttons;  // bit 0: dash, bit 1: weapon_prev, bit 2: weapon_next
} NetworkInput; // 20 bytes
```

**Struct packing:** Add `static_assert(sizeof(NetworkInput) == 20, "NetworkInput must be 20 bytes")` to catch unexpected compiler padding.

**Byte order:** Both JS `Float32Array` and C on x86/ARM/Apple Silicon use little-endian. No byte-swapping needed. If targeting big-endian platforms in the future, add endianness conversion.

**Validation on receive:** Clamp all floats to `[-1.0, 1.0]`. Reject `NaN`/`Inf` (replace with 0). Ignore unknown button bits. Drop messages that aren't exactly 20 bytes.

**Aim at rest:** When aim joystick is zero vector (both aimX and aimY are 0), retain last non-zero aim direction and continue auto-fire in that direction.

### State Update Protocol (Server → Client)

JSON at 10Hz (low frequency, human-readable for debugging):

```json
{
  "t": "state",
  "weapon": "Pulse Cannon",
  "hp": 85,
  "maxHp": 100,
  "gameState": "playing",
  "revive": false
}
```

`gameState` values: `"playing"`, `"paused"`, `"levelup"`, `"gameover"`, `"waiting"`.

### State Machine Changes

New state: `STATE_NETWORK_LOBBY` — inserted between `STATE_MODE_SELECT` and `STATE_CHARACTER_SELECT`.

```
STATE_MODE_SELECT
  └─ "Network Co-op" ──► STATE_NETWORK_LOBBY
                            ├─ ESC ──► STATE_MODE_SELECT (server stops)
                            ├─ ENTER (P2 connected) ──► STATE_CHARACTER_SELECT (P1 only)
                            └─ ENTER (P2 not connected) ──► STATE_CHARACTER_SELECT (solo-network, P2 can join mid-game)

STATE_CHARACTER_SELECT
  └─ P1 picks ──► STATE_STARTING ──► STATE_PLAYING
                                        ├─ P2 connects mid-game ──► spawn P2 at P1's position
                                        ├─ P2 disconnects ──► 15s grace, then clear slot
                                        ├─ P2 reconnects in grace ──► restore slot
                                        ├─ ESC (pause) ──► STATE_PAUSED (server keeps running, poll continues)
                                        └─ game over ──► STATE_GAMEOVER (server keeps running for potential rematch)

STATE_GAMEOVER / STATE_MENU
  └─ server stops when returning to STATE_MODE_SELECT or STATE_MENU
```

**Key decisions (resolving brainstorm gaps):**

1. **P2 character selection:** P2 is auto-assigned VANGUARD. No phone-side character picker in MVP — simplifies the flow and avoids building a second UI. Can be added later.
2. **P1 can start without P2:** The lobby is optional waiting — P1 can press ENTER to proceed. P2 can join mid-game at any time.
3. **Upgrade selection in network co-op:** P1 always picks upgrades. The phone shows `"gameState": "levelup"` so P2 knows what's happening. The existing `upgradeSelector` alternation bug in `game.c:1695-1736` should be noted but is out of scope for this feature.
4. **Server lifecycle:** Server starts on entering `STATE_NETWORK_LOBBY`, stops on returning to `STATE_MENU` or `STATE_MODE_SELECT`.
5. **P2 during pause:** Server keeps polling (connection stays alive). Phone shows `"gameState": "paused"`. P2 input is ignored until unpaused.

### Shared Camera System

Replace split-screen viewports with a single shared camera for network co-op mode:

```c
// In coop.c (alongside existing CoopUpdateCameras)
void UpdateSharedCamera(Camera2D *camera, Vector2 p1Pos, Vector2 p2Pos, float dt) {
    // Target = midpoint between players
    Vector2 midpoint = { (p1Pos.x + p2Pos.x) / 2, (p1Pos.y + p2Pos.y) / 2 };

    // Smooth follow
    camera->target = Vector2Lerp(camera->target, midpoint, CAMERA_LERP_SPEED * dt);

    // Distance-based zoom: 1.0x when close, 0.5x when far
    float dist = Vector2Distance(p1Pos, p2Pos);
    float targetZoom = Clamp(1.0f - (dist / MAX_PLAYER_SEPARATION), 0.5f, 1.0f);
    camera->zoom = Lerp(camera->zoom, targetZoom, 3.0f * dt);
}
```

- `MAX_PLAYER_SEPARATION`: ~800 units (tunable). At this distance, zoom reaches minimum 0.5x.
- If players exceed visible area at 0.5x, show an arrow indicator toward the off-screen partner.
- No per-player render textures needed — single full-screen render through the existing post-processing chain.
- P1 mouse aiming must use `GetScreenToWorld2D()` with the shared camera (already the pattern in `player.c:237-260`).

### Connection Lifecycle

(see brainstorm: docs/brainstorms/2026-03-06-mobile-controller-brainstorm.md — Connection Lifecycle section)

Additional details resolved:

| Scenario | Behavior |
|----------|----------|
| P2 disconnects mid-game | Entity stands still, remains vulnerable. If killed → normal revive state |
| Grace period expires (15s) | P2 slot cleared. Game continues as effective solo. Server stays up for rejoin |
| P2 reconnects after grace | Treated as new join — spawns at P1 position with full HP as VANGUARD |
| Second phone connects while P2 active | Reject with WebSocket close code 4001 + "slot full" message |
| Port 8080 occupied | Try ports 8080-8089 sequentially. Display whichever succeeds. If all fail, show error |
| Multiple network interfaces | Show first non-loopback IPv4 address. If ambiguous, show all |

### Session Token for Reconnection

- Server generates a random 16-byte hex token on P2 join, sends it in the join confirmation message
- Phone stores token in `localStorage`
- On reconnect, phone sends token as first WebSocket message (text frame: `{"t":"rejoin","token":"..."}`)
- Server validates token + checks grace period. If valid, restores P2 slot. If invalid, treats as new join

### Mobile Controller Page (`src/controller.h`)

Self-contained HTML/JS/CSS embedded as a C string constant. Key features:

- **Layout:** Landscape-only. Portrait shows centered "Rotate your device" with icon
- **Controls:** nippleJS dual static joysticks (left = move, right = aim), dash button (center-top), weapon prev/next buttons (center between joysticks)
- **HUD:** Weapon name, health bar, connection status dot (green/yellow/red)
- **Browser hardening:**
  - `<meta name="viewport" content="width=device-width, initial-scale=1, user-scalable=no">`
  - CSS `touch-action: none` on body
  - `document.documentElement.requestFullscreen()` on first touch (graceful fail on iOS Safari)
  - Wake Lock API request to prevent screen auto-lock (graceful fallback — show "keep screen on" hint if unsupported)
- **Reconnection:** Exponential backoff (1s, 2s, 4s, 8s cap). Visual "Reconnecting..." overlay with spinner
- **Input send:** `requestAnimationFrame` loop packs input into a 20-byte `ArrayBuffer` using `DataView`: 4 floats via `setFloat32()` + 1 uint32 via `setUint32()` (little-endian). Sent as binary WebSocket message at display refresh rate. Do NOT use `Float32Array(5)` — the button bitfield is `uint32`, not float

**Known iOS Safari limitation:** Fullscreen API is not supported. The page will work but with the browser chrome visible. Mitigated by viewport meta tag and minimal page padding.

### Integration Points

| Location | Change |
|----------|--------|
| `src/coop.h:27-31` | Add `INPUT_NETWORK` to `InputDevice` enum |
| `src/coop.c:290-308` | Add `INPUT_NETWORK` case to `CoopUpdatePlayerInput()` switch — read from `NetworkInput` buffer |
| `src/coop.c:38-44` | Modify `CoopStateInit()` to accept `INPUT_NETWORK` for P2 when in network mode |
| `src/game.h:18-31` | Add `STATE_NETWORK_LOBBY` to game state enum |
| `src/game.c:849` | Add `STATE_NETWORK_LOBBY` case to `GameUpdate()` switch |
| `src/game.c:1181-1200` | Modify `STATE_STARTING` init to use shared camera when in network mode |
| `src/game.c:1293-1308` | Route to shared camera update instead of split-screen in network co-op |
| `src/game.c` (draw) | Skip split-screen compositing in network mode — draw single full-screen view |
| `src/game.h` (GameData) | Add `NetworkState` field, `bool isNetworkCoop` flag |
| `Makefile` | Add `lib/mongoose.c` as explicit object target (not via wildcard), add `-Ilib` to include path |
| `Makefile` (test target) | Add `tests/test_network.c` to `TEST_SRCS` |

### Implementation Phases

#### Phase 1: Foundation — Mongoose + Server Skeleton

**Tasks:**
- [x] Create `lib/` directory, drop `mongoose.c` + `mongoose.h` into it
- [x] Create `src/network.h` with `NetworkInput`, `NetworkState` structs and public API
- [x] Create `src/network.c` with server init/shutdown, HTTP handler (serves static string), WebSocket handler (echo)
- [x] Update `Makefile` to compile mongoose.c and link it
- [x] Verify game builds and runs with mongoose compiled in but inactive
- [x] Add `STATE_NETWORK_LOBBY` to game state enum
- [x] Implement lobby screen: display local IP, "Waiting for P2", ESC to cancel
- [x] Test: game builds, lobby state transitions work, server starts/stops

**Success criteria:** Game compiles with Mongoose. Entering "Network Co-op" shows IP on screen. Visiting the IP in a browser returns a placeholder page. ESC returns to mode select and stops the server.

#### Phase 2: WebSocket Communication + Input Pipeline

**Tasks:**
- [x] Implement WebSocket upgrade handler in `src/network.c`
- [x] Parse 20-byte binary messages into `NetworkInput` struct with validation (clamp, NaN check)
- [x] Add `INPUT_NETWORK` to `InputDevice` enum in `coop.h`
- [x] Add `INPUT_NETWORK` case in `CoopUpdatePlayerInput()` — read movement/aim from network buffer, handle dash/weapon buttons
- [x] Implement "aim at rest" behavior: retain last non-zero aim direction
- [x] Auto-assign P2 as VANGUARD, skip `STATE_CHARACTER_SELECT_P2` in network mode
- [x] Handle P2 mid-game join: spawn at P1 position with full HP
- [x] Implement 10Hz state update sends (weapon, health, gameState)
- [x] Implement heartbeat: client ping every 2s, server timeout after 5s
- [x] Implement disconnect handling: mark P2 inactive, start 15s grace timer
- [x] Implement session token generation, storage, and reconnection validation
- [x] Reject additional connections when P2 slot is full (WebSocket close 4001)
- [x] Port fallback: try 8080-8089
- [x] Write `tests/test_network.c`: input validation, clamp logic, token matching, grace period logic
- [x] Run `make test` to verify

**Success criteria:** A WebSocket client (e.g., `websocat`) can connect, send binary input, and control P2 in the game. Disconnect/reconnect works within the grace period. Tests pass.

#### Phase 3: Mobile Controller Page

**Tasks:**
- [x] Create `src/controller.h` with the full HTML/JS/CSS as a C string
- [x] Integrate nippleJS (inline the minified source — it's ~8KB)
- [x] Implement dual static joysticks: left = move, right = aim
- [x] Implement dash button and weapon prev/next buttons
- [x] Implement binary message packing: `Float32Array` + button bitfield → 20 bytes
- [x] Implement `requestAnimationFrame` send loop
- [x] Implement landscape detection with portrait "rotate device" prompt
- [x] Implement fullscreen request on first touch (graceful fail)
- [x] Implement Wake Lock API request (graceful fallback with hint)
- [x] Implement minimal HUD: weapon name, health bar, connection status indicator
- [x] Implement reconnection with exponential backoff + visual overlay
- [x] Implement session token storage/retrieval in `localStorage`
- [x] Apply browser hardening: viewport meta, touch-action:none, prevent zoom
- [ ] Test on Chrome Android and Safari iOS

**Success criteria:** Opening the URL on a phone shows the controller. Touching joysticks sends input that moves P2 in the game. Dash and weapon switch work. Reconnection works after brief WiFi drop.

#### Phase 4: Shared Camera + QR Code + Polish

**Tasks:**
- [x] Implement `UpdateSharedCamera()` with midpoint tracking and distance-based zoom (1.0x-0.5x)
- [x] Add zoom smoothing with lerp
- [x] Add off-screen partner arrow indicator when players exceed visible area at min zoom
- [x] Wire shared camera into game loop for network co-op mode (bypass split-screen rendering)
- [x] Verify post-processing shaders (bloom, CRT, chromatic aberration) work with shared camera
- [x] Verify enemy spawn logic works at reduced zoom (enemies should spawn outside visible area)
- [x] Add QR code generation using qrcodegen library (public domain, ~500 lines C)
- [x] Render QR code as a texture on the lobby screen alongside the IP text
- [x] Add haptic feedback on phone: vibrate on dash (50ms) and damage taken (100ms) via Vibration API
- [x] Send `"revive": true` in state updates so phone can show "You died! P1 must revive you"
- [ ] End-to-end playtest: full co-op session from lobby → gameplay → death → revive → game over
- [ ] Performance test: verify frame rate holds at 0.5x zoom (4x visible area)

**Success criteria:** Full network co-op game session works end-to-end. Camera smoothly tracks both players. QR code scan connects the phone. Post-processing effects render correctly.

## Alternative Approaches Considered

(see brainstorm: docs/brainstorms/2026-03-06-mobile-controller-brainstorm.md)

| Alternative | Why Rejected |
|-------------|-------------|
| HTTP polling | 50-200ms+ latency, unsuitable for real-time input |
| WebRTC data channels | Massive C implementation complexity for negligible LAN benefit |
| CivetWeb instead of Mongoose | Mongoose is better maintained; CivetWeb is MIT if license matters later |
| Split-screen for network co-op | Wastes half the screen — phone player watches the main screen anyway |
| Phone-side character selection | Adds UI complexity for MVP. P2 gets VANGUARD; can add later |

## System-Wide Impact

### Interaction Graph

1. `mg_mgr_poll()` fires in game loop → triggers `ev_handler()` → writes to `NetworkInput` buffer
2. `CoopUpdatePlayerInput()` reads `NetworkInput` → updates `Player` movement/aim/dash/weapon exactly like local input
3. All downstream systems (projectile spawn, collision, XP, particle) are unaffected — they operate on `Player` state, not input source
4. `UpdateSharedCamera()` reads both player positions → updates single `Camera2D` → all draw calls use this camera

### Error Propagation

- Malformed WebSocket messages → silently dropped (logged in debug builds)
- Connection timeout → `MG_EV_CLOSE` → P2 marked inactive → grace timer starts
- Mongoose internal errors → logged via `MG_ERROR()` → game continues without network
- Port bind failure → try next port → if all fail, show error and return to mode select

### State Lifecycle Risks

- **Partial failure:** If server starts but WebSocket handler crashes, P2 slot could be in a half-assigned state. Mitigate: only assign P2 slot on successful WebSocket handshake completion.
- **Grace period race:** If P2 reconnects at exactly 15s, the token check and grace timer check must be atomic (single-threaded game loop makes this trivial — no actual race).
- **Server leak:** If game crashes during network mode, the port remains bound until OS reclaims it (typically seconds). No persistent state to corrupt.

### API Surface Parity

- `CoopUpdatePlayerInput()` is the only function that needs a new `INPUT_NETWORK` path
- `CoopInitPlayers()` needs to accept network mode flag for auto-assigning P2 character
- No other co-op functions need changes — they operate on `CoopPlayer` state, not input device

## Acceptance Criteria

### Functional Requirements

- [ ] "Network Co-op" option appears in mode select
- [ ] Lobby screen shows local IP address and QR code
- [ ] Phone browser loads controller page from the displayed URL
- [ ] Dual virtual joysticks control P2 movement and aim
- [ ] Dash button and weapon switch buttons work
- [ ] P2 joins the game as VANGUARD when connecting
- [ ] P2 can join mid-game (spawns at P1's position)
- [ ] Single shared camera follows both players with auto-zoom
- [ ] Camera zoom range is 1.0x (close) to 0.5x (far apart)
- [ ] Phone shows current weapon name, health bar, and connection status
- [ ] P2 disconnect triggers 15s grace period, then clears slot
- [ ] P2 reconnection within grace period restores their slot
- [ ] P2 reconnection after grace period starts fresh
- [ ] Second phone connection rejected with "slot full" message
- [ ] ESC from lobby returns to mode select and stops server
- [ ] Game over / return to menu stops the server
- [ ] P1 can start without P2 connected

### Non-Functional Requirements

- [ ] Input latency < 25ms total pipeline (touch → game action) on LAN
- [ ] Binary message size: exactly 20 bytes per input frame
- [ ] State update frequency: 10Hz server → client
- [ ] Frame rate: no regression at 0.5x zoom (4x visible area)
- [ ] Controller page loads in < 1 second (single self-contained HTML)
- [ ] No dynamic memory allocation at runtime for network operations

### Quality Gates

- [ ] `make test` passes with new `test_network.c` tests
- [ ] `make` builds cleanly with `-Wall -Wextra`
- [ ] Tested on Chrome Android and Safari iOS
- [ ] Full co-op session playtest: lobby → join → gameplay → death/revive → game over
- [ ] Reconnection playtest: disconnect WiFi, reconnect within 15s, verify state preserved

## Dependencies & Prerequisites

- **Mongoose library** (GPLv2): 2-file drop-in, no build system changes beyond adding mongoose.c
- **qrcodegen library** (public domain): ~500 lines C, single header
- **nippleJS**: Inlined into controller page as minified JS (~8KB)
- **No new system dependencies:** Mongoose uses BSD sockets (POSIX), already available on macOS/Linux

## Risk Analysis & Mitigation

| Risk | Likelihood | Impact | Mitigation |
|------|-----------|--------|------------|
| iOS Safari fullscreen not supported | Certain | Low | Page works without fullscreen; viewport meta minimizes chrome |
| Phone screen auto-lock drops connection | High | Medium | Wake Lock API + user hint if unsupported |
| Port 8080 occupied | Medium | Low | Fallback to 8081-8089 |
| Virtual joysticks feel imprecise | Medium | Medium | Static positioning, tunable deadzone, haptic feedback |
| 0.5x zoom performance regression | Low | Medium | Profile during Phase 4; reduce particle count if needed |
| Mongoose GPLv2 license concern | Low | Low | CivetWeb (MIT) is drop-in alternative |
| Multiple network interfaces confuse IP display | Medium | Low | Show all non-loopback IPs; user picks correct one |

## Future Considerations

- **Phone-side character selection:** Add a character picker UI to the controller page
- **Phone-side upgrade selection:** Show upgrade choices on phone when it's P2's turn
- **Spectator mode:** Additional phone connections view the game without controlling
- **Internet play:** Replace Mongoose with a relay server for non-LAN play (significant scope increase)
- **Controller customization:** Left-handed layout toggle, sensitivity sliders
- **Multi-platform controller page:** PWA with app-like install prompt

## Sources & References

### Origin

- **Brainstorm document:** [docs/brainstorms/2026-03-06-mobile-controller-brainstorm.md](docs/brainstorms/2026-03-06-mobile-controller-brainstorm.md) — Key decisions carried forward: WebSocket + Mongoose for networking, nippleJS for touch controls, `INPUT_NETWORK` device type reusing co-op infrastructure, single shared camera

### Internal References

- Input device enum: `src/coop.h:27-31`
- Input dispatch switch: `src/coop.c:290-308`
- Co-op player init: `src/coop.c:38-44`
- Game state enum: `src/game.h:18-31`
- Game state machine: `src/game.c:849`
- Co-op camera system: `src/coop.c:340-421`
- Solo camera: `src/game.c:633-658`
- Mouse-to-world conversion: `src/player.c:237-260`
- GameData struct: `src/game.h:42-115`
- Makefile test target: `Makefile:68-70`
- Architecture docs: `agent_docs/architecture.md`, `agent_docs/systems.md`

### External References

- Mongoose library: https://mongoose.ws/
- nippleJS: https://yoannmoi.net/nipplejs/
- qrcodegen: https://www.nayuki.io/page/qr-code-generator-library
- Wake Lock API: https://developer.mozilla.org/en-US/docs/Web/API/Screen_Wake_Lock_API
- Vibration API: https://developer.mozilla.org/en-US/docs/Web/API/Vibration_API

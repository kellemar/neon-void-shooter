#ifndef NETWORK_H
#define NETWORK_H

#include <stdbool.h>
#include <stdint.h>
#include "raylib.h"

// Network configuration
#define NETWORK_PORT_START 8080
#define NETWORK_PORT_END 8089
#define NETWORK_STATE_SEND_INTERVAL 0.1f   // 10Hz state updates
#define NETWORK_HEARTBEAT_TIMEOUT 5.0f     // Seconds before disconnect
#define NETWORK_GRACE_PERIOD 15.0f         // Seconds before clearing P2 slot
#define NETWORK_SESSION_TOKEN_LEN 16       // Bytes (32 hex chars)
#define MAX_PLAYER_SEPARATION 800.0f       // Distance for min zoom

// Button bitfield flags
#define BTN_DASH        (1u << 0)
#define BTN_WEAPON_PREV (1u << 1)
#define BTN_WEAPON_NEXT (1u << 2)

// Binary input from phone controller (20 bytes)
typedef struct NetworkInput {
    float moveX;       // [-1.0, 1.0] left joystick X
    float moveY;       // [-1.0, 1.0] left joystick Y
    float aimX;        // [-1.0, 1.0] right joystick X
    float aimY;        // [-1.0, 1.0] right joystick Y
    uint32_t buttons;  // Bitfield: dash, weapon_prev, weapon_next
} NetworkInput;

_Static_assert(sizeof(NetworkInput) == 20, "NetworkInput must be 20 bytes");

// Connection state for P2
typedef enum P2ConnectionState {
    P2_DISCONNECTED,    // No player connected
    P2_CONNECTED,       // Active connection
    P2_GRACE_PERIOD     // Disconnected, waiting for reconnect
} P2ConnectionState;

// Full network state
typedef struct NetworkState {
    bool serverRunning;
    int port;                       // Actual port bound
    char ipAddress[64];             // Display IP for lobby
    char allIPs[4][64];             // All non-loopback IPs
    int ipCount;

    // P2 connection
    P2ConnectionState p2State;
    NetworkInput currentInput;      // Latest validated input from P2
    Vector2 lastAimDir;             // Last non-zero aim direction
    uint32_t prevButtons;           // Previous frame buttons (for edge detection)

    // Session token (hex string, null-terminated)
    char sessionToken[NETWORK_SESSION_TOKEN_LEN * 2 + 1];
    bool hasSessionToken;

    // Timers
    float heartbeatTimer;           // Time since last message from P2
    float graceTimer;               // Countdown when in grace period
    float stateSendTimer;           // Timer for 10Hz state updates

    // Internal mongoose state (opaque to rest of game)
    void *mgr;                      // struct mg_mgr*
    void *p2Conn;                   // struct mg_connection* for P2 WebSocket

    // QR code texture
    Texture2D qrTexture;
    bool qrGenerated;
} NetworkState;

// Server lifecycle
bool NetworkInit(NetworkState *net);
void NetworkShutdown(NetworkState *net);
void NetworkPoll(NetworkState *net);

// State updates to send to phone
void NetworkSendState(NetworkState *net, const char *weaponName, int hp, int maxHp,
                      const char *gameState, bool revive);

// Input access
NetworkInput NetworkGetInput(NetworkState *net);
bool NetworkIsP2Connected(NetworkState *net);
bool NetworkIsP2Active(NetworkState *net);  // Connected or in grace period

// Grace period management
void NetworkUpdateGrace(NetworkState *net, float dt);
void NetworkOnP2Disconnect(NetworkState *net);
void NetworkOnP2Reconnect(NetworkState *net);

// Utility (pure, testable)
float NetworkClampAxis(float val);
bool NetworkValidateInput(NetworkInput *input);
void NetworkGenerateToken(char *out, int len);
bool NetworkTokenMatches(const char *a, const char *b);

// QR code
void NetworkGenerateQR(NetworkState *net);
void NetworkCleanupQR(NetworkState *net);

// Get local IP addresses
void NetworkGetLocalIPs(NetworkState *net);

#endif

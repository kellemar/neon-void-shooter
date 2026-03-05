#include "network.h"
#include "mongoose.h"
#include "types.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// Controller page HTML (embedded as C string constant)
#include "controller.h"

// ---- Pure utility functions (testable) ----

float NetworkClampAxis(float val)
{
    if (val != val) return 0.0f;  // NaN check
    // Infinity check (must be before clamp, since inf > 1.0f is true)
    if (val > 0.0f && val == val + 1.0f) return 0.0f;
    if (val < 0.0f && val == val - 1.0f) return 0.0f;
    if (val > 1.0f) return 1.0f;
    if (val < -1.0f) return -1.0f;
    return val;
}

bool NetworkValidateInput(NetworkInput *input)
{
    if (!input) return false;
    input->moveX = NetworkClampAxis(input->moveX);
    input->moveY = NetworkClampAxis(input->moveY);
    input->aimX = NetworkClampAxis(input->aimX);
    input->aimY = NetworkClampAxis(input->aimY);
    // Mask unknown button bits
    input->buttons &= (BTN_DASH | BTN_WEAPON_PREV | BTN_WEAPON_NEXT);
    return true;
}

void NetworkGenerateToken(char *out, int len)
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < len; i++)
    {
        unsigned char b = (unsigned char)(rand() & 0xFF);
        out[i * 2] = hex[b >> 4];
        out[i * 2 + 1] = hex[b & 0x0F];
    }
    out[len * 2] = '\0';
}

bool NetworkTokenMatches(const char *a, const char *b)
{
    if (!a || !b) return false;
    return strcmp(a, b) == 0;
}

// ---- WebSocket event handler ----

static void ev_handler(struct mg_connection *c, int ev, void *ev_data)
{
    NetworkState *net = (NetworkState *)c->fn_data;

    if (ev == MG_EV_HTTP_MSG)
    {
        struct mg_http_message *hm = (struct mg_http_message *)ev_data;

        // Check if this is a WebSocket upgrade request
        if (mg_match(hm->uri, mg_str("/ws"), NULL))
        {
            // Check if P2 slot is available
            if (net->p2State == P2_CONNECTED && net->p2Conn != NULL && net->p2Conn != c)
            {
                // Slot full - reject
                mg_http_reply(c, 409, "", "slot full\n");
                return;
            }
            mg_ws_upgrade(c, hm, NULL);
            return;
        }

        // Serve controller page for root
        if (mg_match(hm->uri, mg_str("/"), NULL) ||
            mg_match(hm->uri, mg_str("/controller"), NULL))
        {
            mg_http_reply(c, 200, "Content-Type: text/html\r\n",
                          "%s", CONTROLLER_HTML ? CONTROLLER_HTML : "<h1>NEON VOID Controller</h1>");
            return;
        }

        // 404 for everything else
        mg_http_reply(c, 404, "", "Not found\n");
    }
    else if (ev == MG_EV_WS_OPEN)
    {
        // WebSocket connection opened
        if (net->p2State == P2_CONNECTED && net->p2Conn != NULL && net->p2Conn != c)
        {
            // Slot already taken - close with 4001
            mg_ws_send(c, "slot full", 9, WEBSOCKET_OP_TEXT);
            c->is_closing = 1;
            return;
        }

        // Accept this connection as P2
        net->p2Conn = c;
        net->p2State = P2_CONNECTED;
        net->heartbeatTimer = 0.0f;
        memset(&net->currentInput, 0, sizeof(NetworkInput));
        net->prevButtons = 0;

        // Generate session token
        NetworkGenerateToken(net->sessionToken, NETWORK_SESSION_TOKEN_LEN);
        net->hasSessionToken = true;

        // Send welcome with token
        char welcome[128];
        snprintf(welcome, sizeof(welcome),
                 "{\"t\":\"welcome\",\"token\":\"%s\"}", net->sessionToken);
        mg_ws_send(c, welcome, strlen(welcome), WEBSOCKET_OP_TEXT);
    }
    else if (ev == MG_EV_WS_MSG)
    {
        struct mg_ws_message *wm = (struct mg_ws_message *)ev_data;
        net->heartbeatTimer = 0.0f;  // Any message resets heartbeat

        // Check for binary input (exactly 20 bytes)
        if ((wm->flags & 0x0F) == WEBSOCKET_OP_BINARY && wm->data.len == sizeof(NetworkInput))
        {
            NetworkInput input;
            memcpy(&input, wm->data.buf, sizeof(NetworkInput));
            if (NetworkValidateInput(&input))
            {
                net->currentInput = input;
            }
        }
        else if ((wm->flags & 0x0F) == WEBSOCKET_OP_TEXT)
        {
            // Check for rejoin message: {"t":"rejoin","token":"..."}
            if (wm->data.len > 10 && wm->data.buf[0] == '{')
            {
                // Simple token extraction - find "token":" and read the hex string
                const char *tokenKey = "\"token\":\"";
                char *found = strstr(wm->data.buf, tokenKey);
                if (found)
                {
                    found += strlen(tokenKey);
                    char token[NETWORK_SESSION_TOKEN_LEN * 2 + 1];
                    int tokenLen = NETWORK_SESSION_TOKEN_LEN * 2;
                    if (wm->data.buf + wm->data.len - found >= tokenLen)
                    {
                        memcpy(token, found, tokenLen);
                        token[tokenLen] = '\0';

                        if (net->p2State == P2_GRACE_PERIOD &&
                            NetworkTokenMatches(token, net->sessionToken))
                        {
                            // Valid reconnection
                            net->p2Conn = c;
                            net->p2State = P2_CONNECTED;
                            net->graceTimer = 0.0f;
                            net->heartbeatTimer = 0.0f;

                            // Send reconnect confirmation
                            const char *msg = "{\"t\":\"reconnected\"}";
                            mg_ws_send(c, msg, strlen(msg), WEBSOCKET_OP_TEXT);
                            return;
                        }
                    }
                }

                // If we get here and P2 is in grace but token didn't match,
                // treat as new connection (handled by WS_OPEN above)
            }
        }
    }
    else if (ev == MG_EV_CLOSE)
    {
        if (c == net->p2Conn)
        {
            NetworkOnP2Disconnect(net);
        }
    }
}

// ---- Server lifecycle ----

// Get local IP addresses (non-loopback)
void NetworkGetLocalIPs(NetworkState *net)
{
    net->ipCount = 0;
    memset(net->ipAddress, 0, sizeof(net->ipAddress));

#ifdef __APPLE__
    // Use ifconfig on macOS
    FILE *fp = popen("ifconfig | grep 'inet ' | grep -v '127.0.0.1' | awk '{print $2}'", "r");
#else
    // Use hostname -I on Linux
    FILE *fp = popen("hostname -I 2>/dev/null || ip addr show | grep 'inet ' | grep -v '127.0.0.1' | awk '{print $2}' | cut -d/ -f1", "r");
#endif

    if (fp)
    {
        char line[64];
        while (fgets(line, sizeof(line), fp) && net->ipCount < 4)
        {
            // Strip newline
            size_t len = strlen(line);
            if (len > 0 && line[len - 1] == '\n') line[len - 1] = '\0';
            if (strlen(line) > 0)
            {
                strncpy(net->allIPs[net->ipCount], line, 63);
                net->allIPs[net->ipCount][63] = '\0';
                net->ipCount++;
            }
        }
        pclose(fp);
    }

    // Set primary IP
    if (net->ipCount > 0)
    {
        strncpy(net->ipAddress, net->allIPs[0], 63);
        net->ipAddress[63] = '\0';
    }
    else
    {
        strncpy(net->ipAddress, "?.?.?.?", 63);
    }
}

bool NetworkInit(NetworkState *net)
{
    memset(net, 0, sizeof(NetworkState));
    srand((unsigned int)time(NULL));

    // Get local IPs for display
    NetworkGetLocalIPs(net);

    // Allocate mongoose manager
    struct mg_mgr *mgr = (struct mg_mgr *)calloc(1, sizeof(struct mg_mgr));
    if (!mgr) return false;

    mg_mgr_init(mgr);
    net->mgr = mgr;

    // Try ports 8080-8089
    struct mg_connection *conn = NULL;
    for (int port = NETWORK_PORT_START; port <= NETWORK_PORT_END; port++)
    {
        char url[64];
        snprintf(url, sizeof(url), "http://0.0.0.0:%d", port);
        conn = mg_http_listen(mgr, url, ev_handler, net);
        if (conn)
        {
            net->port = port;
            break;
        }
    }

    if (!conn)
    {
        mg_mgr_free(mgr);
        free(mgr);
        net->mgr = NULL;
        return false;
    }

    net->serverRunning = true;
    net->p2State = P2_DISCONNECTED;
    net->lastAimDir = (Vector2){ 1.0f, 0.0f };  // Default aim right
    return true;
}

void NetworkShutdown(NetworkState *net)
{
    if (!net->serverRunning) return;

    NetworkCleanupQR(net);

    if (net->mgr)
    {
        struct mg_mgr *mgr = (struct mg_mgr *)net->mgr;
        mg_mgr_free(mgr);
        free(mgr);
        net->mgr = NULL;
    }

    net->serverRunning = false;
    net->p2State = P2_DISCONNECTED;
    net->p2Conn = NULL;
}

void NetworkPoll(NetworkState *net)
{
    if (!net->serverRunning || !net->mgr) return;
    struct mg_mgr *mgr = (struct mg_mgr *)net->mgr;
    mg_mgr_poll(mgr, 0);  // Non-blocking
}

// ---- State updates ----

void NetworkSendState(NetworkState *net, const char *weaponName, int hp, int maxHp,
                      const char *gameState, bool revive)
{
    if (!net->serverRunning || net->p2State != P2_CONNECTED || !net->p2Conn) return;

    char buf[256];
    snprintf(buf, sizeof(buf),
             "{\"t\":\"state\",\"weapon\":\"%s\",\"hp\":%d,\"maxHp\":%d,"
             "\"gameState\":\"%s\",\"revive\":%s}",
             weaponName, hp, maxHp, gameState, revive ? "true" : "false");

    struct mg_connection *c = (struct mg_connection *)net->p2Conn;
    mg_ws_send(c, buf, strlen(buf), WEBSOCKET_OP_TEXT);
}

NetworkInput NetworkGetInput(NetworkState *net)
{
    return net->currentInput;
}

bool NetworkIsP2Connected(NetworkState *net)
{
    return net->p2State == P2_CONNECTED;
}

bool NetworkIsP2Active(NetworkState *net)
{
    return net->p2State == P2_CONNECTED || net->p2State == P2_GRACE_PERIOD;
}

// ---- Grace period ----

void NetworkUpdateGrace(NetworkState *net, float dt)
{
    if (!net->serverRunning) return;

    // Heartbeat timeout check
    if (net->p2State == P2_CONNECTED)
    {
        net->heartbeatTimer += dt;
        if (net->heartbeatTimer >= NETWORK_HEARTBEAT_TIMEOUT)
        {
            NetworkOnP2Disconnect(net);
        }
    }

    // Grace period countdown
    if (net->p2State == P2_GRACE_PERIOD)
    {
        net->graceTimer -= dt;
        if (net->graceTimer <= 0.0f)
        {
            // Grace period expired - clear P2 slot
            net->p2State = P2_DISCONNECTED;
            net->p2Conn = NULL;
            net->hasSessionToken = false;
            memset(&net->currentInput, 0, sizeof(NetworkInput));
        }
    }

    // State send timer
    if (net->p2State == P2_CONNECTED)
    {
        net->stateSendTimer += dt;
    }
}

void NetworkOnP2Disconnect(NetworkState *net)
{
    if (net->p2State == P2_CONNECTED)
    {
        net->p2State = P2_GRACE_PERIOD;
        net->graceTimer = NETWORK_GRACE_PERIOD;
        net->p2Conn = NULL;
        // Keep session token for reconnection
        // Zero out input so P2 stands still
        memset(&net->currentInput, 0, sizeof(NetworkInput));
    }
}

void NetworkOnP2Reconnect(NetworkState *net)
{
    // Called when a valid rejoin happens (handled in ev_handler)
    net->p2State = P2_CONNECTED;
    net->graceTimer = 0.0f;
    net->heartbeatTimer = 0.0f;
}

// ---- QR Code ----

void NetworkGenerateQR(NetworkState *net)
{
    if (net->qrGenerated) return;
    if (!net->serverRunning) return;

    // Build URL
    char url[128];
    snprintf(url, sizeof(url), "http://%s:%d", net->ipAddress, net->port);

    // Generate QR code using qrcodegen
    #include "qrcodegen.h"

    uint8_t qrcode[qrcodegen_BUFFER_LEN_MAX];
    uint8_t tempBuffer[qrcodegen_BUFFER_LEN_MAX];

    bool ok = qrcodegen_encodeText(url, tempBuffer, qrcode,
                                    qrcodegen_Ecc_LOW, qrcodegen_VERSION_MIN,
                                    qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true);
    if (!ok) return;

    int size = qrcodegen_getSize(qrcode);
    int scale = 4;  // Each QR module = 4x4 pixels
    int border = 2; // 2-module quiet zone
    int imgSize = (size + border * 2) * scale;

    // Create image
    Image img = GenImageColor(imgSize, imgSize, WHITE);

    for (int y = 0; y < size; y++)
    {
        for (int x = 0; x < size; x++)
        {
            if (qrcodegen_getModule(qrcode, x, y))
            {
                // Draw a scaled black module
                for (int dy = 0; dy < scale; dy++)
                {
                    for (int dx = 0; dx < scale; dx++)
                    {
                        ImageDrawPixel(&img,
                                       (x + border) * scale + dx,
                                       (y + border) * scale + dy,
                                       BLACK);
                    }
                }
            }
        }
    }

    net->qrTexture = LoadTextureFromImage(img);
    UnloadImage(img);
    net->qrGenerated = true;
}

void NetworkCleanupQR(NetworkState *net)
{
    if (net->qrGenerated)
    {
        UnloadTexture(net->qrTexture);
        net->qrGenerated = false;
    }
}

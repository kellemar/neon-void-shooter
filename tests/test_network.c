#include "minunit.h"
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <stdlib.h>

// Pull in the pure utility functions we want to test.
// We redefine them here to avoid dragging in raylib/mongoose dependencies.

// From network.h
#define BTN_DASH        (1u << 0)
#define BTN_WEAPON_PREV (1u << 1)
#define BTN_WEAPON_NEXT (1u << 2)
#define NETWORK_SESSION_TOKEN_LEN 16

typedef struct NetworkInput {
    float moveX;
    float moveY;
    float aimX;
    float aimY;
    uint32_t buttons;
} NetworkInput;

// Implementations copied from network.c (pure logic, no deps)

static float NetworkClampAxis(float val)
{
    if (val != val) return 0.0f;
    if (val > 0.0f && val == val + 1.0f) return 0.0f;
    if (val < 0.0f && val == val - 1.0f) return 0.0f;
    if (val > 1.0f) return 1.0f;
    if (val < -1.0f) return -1.0f;
    return val;
}

static bool NetworkValidateInput(NetworkInput *input)
{
    if (!input) return false;
    input->moveX = NetworkClampAxis(input->moveX);
    input->moveY = NetworkClampAxis(input->moveY);
    input->aimX = NetworkClampAxis(input->aimX);
    input->aimY = NetworkClampAxis(input->aimY);
    input->buttons &= (BTN_DASH | BTN_WEAPON_PREV | BTN_WEAPON_NEXT);
    return true;
}

static void NetworkGenerateToken(char *out, int len)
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

static bool NetworkTokenMatches(const char *a, const char *b)
{
    if (!a || !b) return false;
    return strcmp(a, b) == 0;
}

// ---- Tests ----

static const char* test_clamp_normal_values(void)
{
    mu_assert_float_eq(0.5f, NetworkClampAxis(0.5f));
    mu_assert_float_eq(-0.5f, NetworkClampAxis(-0.5f));
    mu_assert_float_eq(0.0f, NetworkClampAxis(0.0f));
    return 0;
}

static const char* test_clamp_boundary_values(void)
{
    mu_assert_float_eq(1.0f, NetworkClampAxis(1.0f));
    mu_assert_float_eq(-1.0f, NetworkClampAxis(-1.0f));
    return 0;
}

static const char* test_clamp_overflow_values(void)
{
    mu_assert_float_eq(1.0f, NetworkClampAxis(1.5f));
    mu_assert_float_eq(-1.0f, NetworkClampAxis(-2.0f));
    mu_assert_float_eq(1.0f, NetworkClampAxis(100.0f));
    return 0;
}

static const char* test_clamp_nan(void)
{
    float nan_val = 0.0f / 0.0f;
    mu_assert_float_eq(0.0f, NetworkClampAxis(nan_val));
    return 0;
}

static const char* test_clamp_infinity(void)
{
    float inf = 1.0f / 0.0f;
    float neg_inf = -1.0f / 0.0f;
    mu_assert_float_eq(0.0f, NetworkClampAxis(inf));
    mu_assert_float_eq(0.0f, NetworkClampAxis(neg_inf));
    return 0;
}

static const char* test_validate_input_normal(void)
{
    NetworkInput input = { 0.5f, -0.3f, 0.8f, -0.1f, BTN_DASH };
    mu_assert_true(NetworkValidateInput(&input));
    mu_assert_float_eq(0.5f, input.moveX);
    mu_assert_float_eq(-0.3f, input.moveY);
    mu_assert_float_eq(0.8f, input.aimX);
    mu_assert_float_eq(-0.1f, input.aimY);
    mu_assert_int_eq(BTN_DASH, (int)input.buttons);
    return 0;
}

static const char* test_validate_input_clamps(void)
{
    NetworkInput input = { 2.0f, -3.0f, 1.5f, -1.5f, 0 };
    NetworkValidateInput(&input);
    mu_assert_float_eq(1.0f, input.moveX);
    mu_assert_float_eq(-1.0f, input.moveY);
    mu_assert_float_eq(1.0f, input.aimX);
    mu_assert_float_eq(-1.0f, input.aimY);
    return 0;
}

static const char* test_validate_input_masks_buttons(void)
{
    NetworkInput input = { 0, 0, 0, 0, 0xFFFFFFFF };
    NetworkValidateInput(&input);
    mu_assert_int_eq(BTN_DASH | BTN_WEAPON_PREV | BTN_WEAPON_NEXT, (int)input.buttons);
    return 0;
}

static const char* test_validate_input_null(void)
{
    mu_assert_false(NetworkValidateInput(NULL));
    return 0;
}

static const char* test_token_generation(void)
{
    char token[NETWORK_SESSION_TOKEN_LEN * 2 + 1];
    NetworkGenerateToken(token, NETWORK_SESSION_TOKEN_LEN);

    // Should be 32 hex chars
    mu_assert_int_eq(NETWORK_SESSION_TOKEN_LEN * 2, (int)strlen(token));

    // All chars should be hex
    for (int i = 0; i < NETWORK_SESSION_TOKEN_LEN * 2; i++)
    {
        char c = token[i];
        bool isHex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        mu_assert(isHex, "token contains non-hex character");
    }
    return 0;
}

static const char* test_token_matching(void)
{
    mu_assert_true(NetworkTokenMatches("abc123", "abc123"));
    mu_assert_false(NetworkTokenMatches("abc123", "abc124"));
    mu_assert_false(NetworkTokenMatches(NULL, "abc123"));
    mu_assert_false(NetworkTokenMatches("abc123", NULL));
    mu_assert_false(NetworkTokenMatches(NULL, NULL));
    return 0;
}

static const char* test_input_struct_size(void)
{
    mu_assert_int_eq(20, (int)sizeof(NetworkInput));
    return 0;
}

const char* run_network_tests(void)
{
    mu_run_test(test_clamp_normal_values);
    mu_run_test(test_clamp_boundary_values);
    mu_run_test(test_clamp_overflow_values);
    mu_run_test(test_clamp_nan);
    mu_run_test(test_clamp_infinity);
    mu_run_test(test_validate_input_normal);
    mu_run_test(test_validate_input_clamps);
    mu_run_test(test_validate_input_masks_buttons);
    mu_run_test(test_validate_input_null);
    mu_run_test(test_token_generation);
    mu_run_test(test_token_matching);
    mu_run_test(test_input_struct_size);
    return 0;
}

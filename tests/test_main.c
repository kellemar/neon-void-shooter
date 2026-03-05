#include <stdio.h>
#define MINUNIT_MAIN
#include "minunit.h"

extern const char* run_utils_tests(void);
extern const char* run_enemy_tests(void);
extern const char* run_projectile_tests(void);
extern const char* run_xp_tests(void);
extern const char* run_weapon_tests(void);
extern const char* run_upgrade_tests(void);
extern const char* run_unlocks_tests(void);
extern const char* run_leaderboard_tests(void);
extern const char* run_character_tests(void);
extern const char* run_achievement_tests(void);
extern const char* run_coop_tests(void);
extern const char* run_network_tests(void);

int main(void)
{
    printf("NEON VOID - Unit Tests\n");
    printf("========================================\n");

    mu_run_suite("Utils", run_utils_tests);
    mu_run_suite("Enemy", run_enemy_tests);
    mu_run_suite("Projectile", run_projectile_tests);
    mu_run_suite("XP", run_xp_tests);
    mu_run_suite("Weapon", run_weapon_tests);
    mu_run_suite("Upgrade", run_upgrade_tests);
    mu_run_suite("Unlocks", run_unlocks_tests);
    mu_run_suite("Leaderboard", run_leaderboard_tests);
    mu_run_suite("Character", run_character_tests);
    mu_run_suite("Achievement", run_achievement_tests);
    mu_run_suite("Coop", run_coop_tests);
    mu_run_suite("Network", run_network_tests);

    mu_print_summary();

    return mu_success() ? 0 : 1;
}

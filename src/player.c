#include "player.h"
#include "types.h"
#include "upgrade.h"
#include "raymath.h"
#include <math.h>

void PlayerInit(Player *player)
{
    // Default to Vanguard character
    PlayerInitWithCharacter(player, CHARACTER_VANGUARD);
}

void PlayerInitWithCharacter(Player *player, CharacterType type)
{
    CharacterDef def = GetCharacterDef(type);

    player->pos = (Vector2){ SCREEN_WIDTH / 2.0f, SCREEN_HEIGHT / 2.0f };
    player->vel = (Vector2){ 0.0f, 0.0f };
    player->aimDir = (Vector2){ 1.0f, 0.0f };

    // Apply character stats
    player->radius = def.radius;
    player->speed = def.speed;
    player->health = def.maxHealth;
    player->maxHealth = def.maxHealth;
    player->magnetRadius = def.magnetRadius;
    player->armor = def.armor;

    player->invincibilityTimer = 0.0f;
    player->level = 1;
    player->xp = 0;
    player->xpToNextLevel = 10;
    player->alive = true;
    WeaponInit(&player->weapon, def.startingWeapon);

    // Apply character damage and XP multipliers
    player->weapon.damage *= def.damageMultiplier;
    player->xpMultiplier = def.xpMultiplier;

    // Initialize trail
    player->trailUpdateTimer = 0.0f;
    for (int i = 0; i < PLAYER_TRAIL_LENGTH; i++)
    {
        player->trailPositions[i] = player->pos;
    }

    // Initialize dash with character modifier
    player->dashCooldown = 0.0f;
    player->dashTimer = 0.0f;
    player->isDashing = false;
    player->dashDir = (Vector2){ 0.0f, 0.0f };

    // Initialize upgrade stats
    player->regen = 0.0f;
    player->regenTimer = 0.0f;
    player->knockbackMultiplier = 1.0f;
    player->dashDamage = 0.0f;
    player->vampirism = 0.0f;
    player->slowAuraRadius = 0.0f;
    player->slowAuraAmount = 0.0f;

    // Evolution tracking
    player->acquiredUpgrades = 0;

    // Character visuals
    player->characterType = type;
    player->primaryColor = def.primaryColor;
    player->secondaryColor = def.secondaryColor;

    // Squash/stretch effect
    player->squashScale = 1.0f;
    player->stretchScale = 1.0f;
    player->prevVel = (Vector2){ 0.0f, 0.0f };
}

void PlayerUpdate(Player *player, float dt, ProjectilePool *projectiles, Camera2D camera)
{
    if (!player->alive) return;

    // Handle health regeneration
    if (player->regen > 0.0f && player->health < player->maxHealth)
    {
        player->regenTimer += dt;
        if (player->regenTimer >= 1.0f)
        {
            player->regenTimer -= 1.0f;
            player->health += player->regen;
            if (player->health > player->maxHealth)
            {
                player->health = player->maxHealth;
            }
        }
    }

    if (player->invincibilityTimer > 0.0f)
    {
        player->invincibilityTimer -= dt;
    }

    // Update dash cooldown
    if (player->dashCooldown > 0.0f)
    {
        player->dashCooldown -= dt;
    }

    // Handle active dash
    if (player->isDashing)
    {
        player->dashTimer -= dt;
        if (player->dashTimer <= 0.0f)
        {
            player->isDashing = false;
            player->dashTimer = 0.0f;
        }
        else
        {
            // Dash movement: fast in dash direction
            float dashSpeed = 800.0f;
            player->pos = Vector2Add(player->pos, Vector2Scale(player->dashDir, dashSpeed * dt));
            // Keep invincible during dash
            if (player->invincibilityTimer < 0.1f)
            {
                player->invincibilityTimer = 0.1f;
            }
            // Skip normal movement during dash
            WeaponUpdate(&player->weapon, dt);
            return;
        }
    }

    // Trigger dash on SPACE or gamepad button
    bool dashPressed = IsKeyPressed(KEY_SPACE);
    if (IsGamepadAvailable(0) && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_RIGHT_FACE_DOWN))
    {
        dashPressed = true;
    }

    WeaponUpdate(&player->weapon, dt);

    Vector2 input = { 0.0f, 0.0f };

    if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) input.y -= 1.0f;
    if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN)) input.y += 1.0f;
    if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) input.x -= 1.0f;
    if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) input.x += 1.0f;

    if (IsGamepadAvailable(0))
    {
        float axisX = GetGamepadAxisMovement(0, GAMEPAD_AXIS_LEFT_X);
        float axisY = GetGamepadAxisMovement(0, GAMEPAD_AXIS_LEFT_Y);
        if (fabsf(axisX) > 0.2f) input.x = axisX;
        if (fabsf(axisY) > 0.2f) input.y = axisY;
    }

    float inputLength = Vector2Length(input);
    if (inputLength > 0.0f)
    {
        input = Vector2Scale(input, 1.0f / inputLength);
    }

    // Trigger dash if available
    if (dashPressed && player->dashCooldown <= 0.0f)
    {
        player->isDashing = true;
        player->dashTimer = 0.15f;       // Dash duration: 150ms
        player->dashCooldown = 1.5f;     // Cooldown: 1.5 seconds
        // Dash in movement direction, or aim direction if not moving
        if (inputLength > 0.0f)
        {
            player->dashDir = input;
        }
        else
        {
            player->dashDir = player->aimDir;
        }
        player->invincibilityTimer = 0.2f;  // Brief invincibility
    }

    player->vel = Vector2Scale(input, player->speed);
    player->pos = Vector2Add(player->pos, Vector2Scale(player->vel, dt));

    // Squash/stretch effect: calculate based on velocity magnitude and direction change
    float velMag = Vector2Length(player->vel);
    float prevVelMag = Vector2Length(player->prevVel);

    // Direction change detection (dot product of normalized velocities)
    float dirChange = 0.0f;
    if (velMag > 10.0f && prevVelMag > 10.0f)
    {
        Vector2 velNorm = Vector2Scale(player->vel, 1.0f / velMag);
        Vector2 prevNorm = Vector2Scale(player->prevVel, 1.0f / prevVelMag);
        dirChange = 1.0f - Vector2DotProduct(velNorm, prevNorm);  // 0 = same dir, 2 = opposite
    }

    // Target squash: more squash when moving fast or changing direction
    float targetSquash = 1.0f;
    float targetStretch = 1.0f;

    if (velMag > 50.0f)
    {
        // Squash based on speed (up to 15% squash at max speed)
        float speedFactor = fminf(velMag / player->speed, 1.0f);
        targetSquash = 1.0f + speedFactor * 0.15f;   // Wider when moving
        targetStretch = 1.0f - speedFactor * 0.10f;  // Shorter when moving
    }

    // Additional squash on direction change
    if (dirChange > 0.3f)
    {
        float changeFactor = fminf(dirChange, 1.0f);
        targetSquash += changeFactor * 0.2f;   // Extra squash on turn
        targetStretch -= changeFactor * 0.15f;
    }

    // Smoothly interpolate toward target (spring-like behavior)
    float lerpSpeed = 12.0f * dt;
    player->squashScale += (targetSquash - player->squashScale) * lerpSpeed;
    player->stretchScale += (targetStretch - player->stretchScale) * lerpSpeed;

    // Store velocity for next frame
    player->prevVel = player->vel;

    // Update trail positions (subtle effect)
    player->trailUpdateTimer += dt;
    float trailInterval = 0.04f;
    if (player->trailUpdateTimer >= trailInterval)
    {
        player->trailUpdateTimer = 0.0f;
        // Shift positions back
        for (int i = PLAYER_TRAIL_LENGTH - 1; i > 0; i--)
        {
            player->trailPositions[i] = player->trailPositions[i - 1];
        }
        player->trailPositions[0] = player->pos;
    }

    Vector2 mouseScreenPos = GetMousePosition();
    Vector2 mouseWorldPos = GetScreenToWorld2D(mouseScreenPos, camera);
    Vector2 toMouse = Vector2Subtract(mouseWorldPos, player->pos);
    float toMouseLength = Vector2Length(toMouse);

    if (IsGamepadAvailable(0))
    {
        float rightX = GetGamepadAxisMovement(0, GAMEPAD_AXIS_RIGHT_X);
        float rightY = GetGamepadAxisMovement(0, GAMEPAD_AXIS_RIGHT_Y);
        float rightLen = sqrtf(rightX * rightX + rightY * rightY);
        if (rightLen > 0.3f)
        {
            player->aimDir = (Vector2){ rightX / rightLen, rightY / rightLen };
        }
        else if (toMouseLength > 1.0f)
        {
            player->aimDir = Vector2Scale(toMouse, 1.0f / toMouseLength);
        }
    }
    else if (toMouseLength > 1.0f)
    {
        player->aimDir = Vector2Scale(toMouse, 1.0f / toMouseLength);
    }

    WeaponFire(&player->weapon, projectiles, player->pos, player->aimDir, &player->pos);
}

void PlayerDraw(Player *player, Texture2D shipTexture)
{
    if (!player->alive) return;

    // Draw dash trail (more prominent when dashing)
    if (player->isDashing)
    {
        for (int i = 0; i < 5; i++)
        {
            float t = (float)i * 0.2f;
            Vector2 trailPos = Vector2Subtract(player->pos, Vector2Scale(player->dashDir, t * 60.0f));
            float alpha = (1.0f - t) * 200.0f;
            float size = player->radius * (1.0f - t * 0.5f);
            DrawCircleV(trailPos, size, (Color){ 255, 100, 255, (unsigned char)alpha });
        }
    }

    // Draw trail (behind player) - subtle effect
    float velMagnitude = Vector2Length(player->vel);
    if (velMagnitude > 50.0f)  // Only show trail when moving faster
    {
        for (int i = PLAYER_TRAIL_LENGTH - 1; i >= 0; i--)
        {
            float t = (float)i / (float)PLAYER_TRAIL_LENGTH;
            float alpha = (1.0f - t) * 60.0f;  // Lower max alpha (was 150)
            float radius = player->radius * (0.6f - t * 0.4f);  // Smaller circles
            Color trailColor = (Color){ 50, 255, 255, (unsigned char)alpha };
            DrawCircleV(player->trailPositions[i], radius, trailColor);
        }
    }

    bool visible = true;
    if (player->invincibilityTimer > 0.0f)
    {
        visible = ((int)(player->invincibilityTimer * 10.0f) % 2) == 0;
    }

    if (visible)
    {
        if (shipTexture.id != 0 && player->characterType == CHARACTER_VANGUARD)
        {
            // Draw ship texture rotated to face aim direction
            float size = player->radius * 3.5f;
            float rotation = atan2f(player->aimDir.y, player->aimDir.x) * RAD2DEG + 90.0f;

            // Draw engine thruster flames when moving
            float velMag = Vector2Length(player->vel);
            if (velMag > 20.0f)
            {
                // Thruster position: opposite of aim direction (behind the ship)
                float thrustAngleRad = atan2f(player->aimDir.y, player->aimDir.x) + PI;
                float halfSize = size / 2.0f;

                // Flickering flame length based on speed
                float speedFactor = fminf(velMag / player->speed, 1.0f);
                float flicker = 0.8f + 0.4f * sinf((float)GetTime() * 30.0f);
                float flameLength = halfSize * (0.5f + speedFactor * 0.8f) * flicker;
                float flameWidth = size * 0.18f;

                // Base position at the rear of the ship
                Vector2 thrustBase = {
                    player->pos.x + cosf(thrustAngleRad) * (halfSize * 0.4f),
                    player->pos.y + sinf(thrustAngleRad) * (halfSize * 0.4f)
                };

                // Flame tip
                Vector2 flameTip = {
                    thrustBase.x + cosf(thrustAngleRad) * flameLength,
                    thrustBase.y + sinf(thrustAngleRad) * flameLength
                };

                // Perpendicular direction for flame width
                float perpX = -sinf(thrustAngleRad) * flameWidth;
                float perpY = cosf(thrustAngleRad) * flameWidth;

                // Outer flame (cyan/blue)
                Vector2 outerLeft = { thrustBase.x + perpX, thrustBase.y + perpY };
                Vector2 outerRight = { thrustBase.x - perpX, thrustBase.y - perpY };
                unsigned char outerAlpha = (unsigned char)(180.0f * speedFactor);
                DrawTriangle(flameTip, outerRight, outerLeft, (Color){ 0, 200, 255, outerAlpha });

                // Inner flame (white-hot core, shorter)
                float innerLength = flameLength * 0.5f;
                float innerWidth = flameWidth * 0.5f;
                Vector2 innerTip = {
                    thrustBase.x + cosf(thrustAngleRad) * innerLength,
                    thrustBase.y + sinf(thrustAngleRad) * innerLength
                };
                float iPerpX = -sinf(thrustAngleRad) * innerWidth;
                float iPerpY = cosf(thrustAngleRad) * innerWidth;
                Vector2 innerLeft = { thrustBase.x + iPerpX, thrustBase.y + iPerpY };
                Vector2 innerRight = { thrustBase.x - iPerpX, thrustBase.y - iPerpY };
                DrawTriangle(innerTip, innerRight, innerLeft, (Color){ 255, 255, 255, outerAlpha });
            }

            Rectangle src = { 0, 0, (float)shipTexture.width, (float)shipTexture.height };
            Rectangle dst = { player->pos.x, player->pos.y, size, size };
            Vector2 origin = { size / 2.0f, size / 2.0f };
            DrawTexturePro(shipTexture, src, dst, origin, rotation, WHITE);
        }
        else
        {
            // Calculate ellipse radii based on squash/stretch
            float baseRadius = player->radius;
            float radiusX = baseRadius;
            float radiusY = baseRadius;

            float velLen = Vector2Length(player->vel);
            if (velLen > 50.0f)
            {
                float absVelX = fabsf(player->vel.x);
                float absVelY = fabsf(player->vel.y);

                if (absVelX > absVelY)
                {
                    radiusX = baseRadius * player->squashScale;
                    radiusY = baseRadius * player->stretchScale;
                }
                else
                {
                    radiusX = baseRadius * player->stretchScale;
                    radiusY = baseRadius * player->squashScale;
                }
            }

            // Draw with character colors using ellipses
            DrawEllipse((int)player->pos.x, (int)player->pos.y, radiusX, radiusY, player->primaryColor);
            Color innerColor = (Color){
                (unsigned char)(player->primaryColor.r * 0.6f + 100),
                (unsigned char)(player->primaryColor.g * 0.6f + 100),
                (unsigned char)(player->primaryColor.b * 0.6f + 100),
                200
            };
            DrawEllipse((int)player->pos.x, (int)player->pos.y, radiusX * 0.6f, radiusY * 0.6f, innerColor);
            DrawEllipse((int)player->pos.x, (int)player->pos.y, radiusX * 0.3f, radiusY * 0.3f, NEON_WHITE);

            Vector2 aimEnd = Vector2Add(player->pos, Vector2Scale(player->aimDir, player->radius + 12.0f));
            DrawLineEx(player->pos, aimEnd, 3.0f, player->secondaryColor);
        }
    }

    float healthBarWidth = 50.0f;
    float healthBarHeight = 6.0f;
    float healthBarX = player->pos.x - healthBarWidth / 2.0f;
    float healthBarY = player->pos.y + player->radius + 10.0f;
    float healthRatio = player->health / player->maxHealth;

    DrawRectangle((int)healthBarX, (int)healthBarY, (int)healthBarWidth, (int)healthBarHeight, (Color){ 80, 20, 20, 255 });
    DrawRectangle((int)healthBarX, (int)healthBarY, (int)(healthBarWidth * healthRatio), (int)healthBarHeight, NEON_GREEN);
    DrawRectangleLinesEx((Rectangle){ healthBarX, healthBarY, healthBarWidth, healthBarHeight }, 1.0f, NEON_WHITE);
}

void PlayerTakeDamage(Player *player, float damage)
{
    if (!player->alive) return;
    if (player->invincibilityTimer > 0.0f) return;

    // Apply armor damage reduction
    float actualDamage = damage - player->armor;
    if (actualDamage < 1.0f) actualDamage = 1.0f;  // Minimum 1 damage

    player->health -= actualDamage;
    player->invincibilityTimer = 0.5f;

    if (player->health <= 0.0f)
    {
        player->health = 0.0f;
        player->alive = false;
    }
}

void PlayerSwitchWeapon(Player *player, WeaponType type)
{
    if (type >= 0 && type < WEAPON_COUNT)
    {
        WeaponInit(&player->weapon, type);
    }
}

void PlayerCycleWeapon(Player *player, int direction)
{
    // Only cycle through base weapons, not evolved ones
    int newType = (int)player->weapon.type + direction;

    // Wrap around within base weapons only
    if (newType < 0) newType = WEAPON_BASE_COUNT - 1;
    if (newType >= WEAPON_BASE_COUNT) newType = 0;

    PlayerSwitchWeapon(player, (WeaponType)newType);
}

void PlayerMarkUpgradeAcquired(Player *player, int upgradeType)
{
    if (upgradeType >= 0 && upgradeType < 32)
    {
        player->acquiredUpgrades |= (1u << upgradeType);
    }
}

bool PlayerHasUpgrade(Player *player, int upgradeType)
{
    if (upgradeType < 0 || upgradeType >= 32) return false;
    return (player->acquiredUpgrades & (1u << upgradeType)) != 0;
}

bool PlayerCanEvolveWeapon(Player *player)
{
    // Check if weapon is at max level and is a base weapon
    if (player->weapon.level < WEAPON_MAX_LEVEL) return false;
    if (player->weapon.type >= WEAPON_BASE_COUNT) return false;  // Already evolved

    // Check if player has the catalyst upgrade for this weapon
    UpgradeType catalyst = GetEvolutionCatalyst(player->weapon.type);
    return PlayerHasUpgrade(player, (int)catalyst);
}

void PlayerEvolveWeapon(Player *player)
{
    if (!PlayerCanEvolveWeapon(player)) return;

    WeaponType evolvedType = WeaponGetEvolvedType(player->weapon.type);
    if (evolvedType != player->weapon.type)
    {
        WeaponEvolve(&player->weapon);
    }
}

#include <windows.h>
#include <cstdint>
#include <algorithm>
#include "MinHook.h"

// Game RVAs (Elden Ring v2.7.2.0 / App 1.16)
constexpr uintptr_t RVA_WORLD_CHR_MAN       = 0x3d6d018; // WorldChrMan singleton
constexpr uintptr_t OFF_MAIN_PLAYER         = 0x1e508;   // Local Player ChrIns*
constexpr uintptr_t RVA_PROCESS_DAMAGE      = 0x445650;  // CSChrDamageModule Slot 7 (All combat hits)
constexpr uintptr_t RVA_PROCESS_SPECIAL_DMG = 0x444e30;  // CSChrDamageModule Slot 9 (Ripostes/Grab hits)

// Multipliers:
// Set g_DamageMultiplier = 3.0f for 3x damage; 3000.0f for instant one-shots
static float g_DamageMultiplier = 3000.0f;    // Set to 3000.0f for godmode one-shots
static float g_PoiseMultiplier  = 2000.0f;    // Set to 2000.0f for instant 1-hit stance breaks

using DamageFn = void(__fastcall*)(void* defenderDmgModule, void* attackerChrIns, void* attackData);
static DamageFn oProcessDamage     = nullptr;
static DamageFn oProcessSpecialDmg = nullptr;
static uintptr_t g_ModuleBase      = 0;

// Resolves whether an attacker pointer belongs to the local player
static bool IsPlayerOrPlayerOwned(void* attackerChrIns, void* attackData) {
    if (!g_ModuleBase) return false;

    uintptr_t worldChrMan = *reinterpret_cast<uintptr_t*>(g_ModuleBase + RVA_WORLD_CHR_MAN);
    if (!worldChrMan) return false;

    void* mainPlayer = *reinterpret_cast<void**>(worldChrMan + OFF_MAIN_PLAYER);
    if (!mainPlayer) return false;

    // 1. Direct melee attacker
    if (attackerChrIns == mainPlayer) return true;

    // 2. Attacker stored in AttackData + 0x1D8 (secondary hitboxes & weapons)
    if (attackData) {
        auto* raw = reinterpret_cast<uint8_t*>(attackData);
        void* dataAttacker = *reinterpret_cast<void**>(raw + 0x1D8);
        if (dataAttacker == mainPlayer) return true;
    }

    // 3. Projectiles / Spells / Arrows (Bullet owner pointer at BulletIns + 0x1D8)
    if (attackerChrIns) {
        __try {
            void* bulletOwner = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(attackerChrIns) + 0x1D8);
            if (bulletOwner == mainPlayer) return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    return false;
}

static void ApplyMultipliers(void* defenderDmgModule, void* attackerChrIns, void* attackData) {
    if (!defenderDmgModule || !attackData) return;

    // Verify attacker is the local player (prevents enemies from one-shotting you)
    if (!IsPlayerOrPlayerOwned(attackerChrIns, attackData)) return;

    auto* raw = reinterpret_cast<uint8_t*>(attackData);

    // Safety cap: keep any single float under 50,000,000.0f so (int) conversion never overflows INT_MAX
    constexpr float MAX_SAFE_FLOAT = 50000000.0f;

    // 1. Scale primary raw incoming attack powers (+0x00 .. +0x10)
    // 0x00: Physical, 0x04: Magic, 0x08: Fire, 0x0C: Lightning, 0x10: Holy
    bool hasRawAtk = false;
    for (size_t offset = 0x00; offset <= 0x10; offset += 4) {
        float& atk = *reinterpret_cast<float*>(raw + offset);
        if (atk > 0.0f) {
            atk = (std::min)(atk * g_DamageMultiplier, MAX_SAFE_FLOAT);
            hasRawAtk = true;
        }
    }

    // 2. If raw attack power was 0 (special flat-rate attacks), scale scaling channels (+0xB4 .. +0xC4)
    if (!hasRawAtk) {
        for (size_t offset = 0xB4; offset <= 0xC4; offset += 4) {
            float& buffAtk = *reinterpret_cast<float*>(raw + offset);
            if (buffAtk > 0.0f) {
                buffAtk = (std::min)(buffAtk * g_DamageMultiplier, MAX_SAFE_FLOAT);
            }
        }
    }

    // 3. Scale pure stance-break / poise rate (+0x100) and stamina damage (+0x1FC)
    // Offset +0x100 is used by FUN_140487230 for stance breaks and does not contaminate damage
    float& poiseRate = *reinterpret_cast<float*>(raw + 0x100);
    if (poiseRate > 0.0f) {
        poiseRate = (std::min)(poiseRate * g_PoiseMultiplier, MAX_SAFE_FLOAT);
    }

    float& stamRate = *reinterpret_cast<float*>(raw + 0x1FC);
    if (stamRate > 0.0f) {
        stamRate = (std::min)(stamRate * g_PoiseMultiplier, MAX_SAFE_FLOAT);
    }

    // 4. Fallback flat damage if present (+0xFC)
    float& flatDmg = *reinterpret_cast<float*>(raw + 0xFC);
    if (flatDmg > 0.0f) {
        flatDmg = (std::min)(flatDmg * g_DamageMultiplier, MAX_SAFE_FLOAT);
    }
}

static void __fastcall hkProcessDamage(void* defenderDmgModule, void* attackerChrIns, void* attackData) {
    ApplyMultipliers(defenderDmgModule, attackerChrIns, attackData);
    oProcessDamage(defenderDmgModule, attackerChrIns, attackData);
}

static void __fastcall hkProcessSpecialDmg(void* defenderDmgModule, void* attackerChrIns, void* attackData) {
    ApplyMultipliers(defenderDmgModule, attackerChrIns, attackData);
    oProcessSpecialDmg(defenderDmgModule, attackerChrIns, attackData);
}

static DWORD WINAPI InitThread(LPVOID) {
    g_ModuleBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));

    void* targetNormal  = reinterpret_cast<void*>(g_ModuleBase + RVA_PROCESS_DAMAGE);
    void* targetSpecial = reinterpret_cast<void*>(g_ModuleBase + RVA_PROCESS_SPECIAL_DMG);

    if (MH_Initialize() == MH_OK) {
        MH_CreateHook(targetNormal,  &hkProcessDamage,     reinterpret_cast<void**>(&oProcessDamage));
        MH_CreateHook(targetSpecial, &hkProcessSpecialDmg, reinterpret_cast<void**>(&oProcessSpecialDmg));
        MH_EnableHook(MH_ALL_HOOKS);
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
    }
    return TRUE;
}
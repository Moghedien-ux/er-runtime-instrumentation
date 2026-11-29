#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include "MinHook.h"

// ============================================================================
// Configuration
// ============================================================================
static float g_DamageMultiplier       = 3000.0f;  // 3x damage (or set to 3000.0f for one-shots)
static float g_PoiseMultiplier        = 2000.0f;  // 2x stance break / stagger
static float g_AttackSpeedMultiplier  = 10.0f;    // 10x attack speed
static bool  g_FastAttacksOnly        = true;     // Hotkey F3: true = attacks only, false = all animations
static bool  g_SpeedModEnabled        = true;     // Hotkey F2: toggles fast attack speed on/off
static bool  g_AlwaysLightLoad        = true;     // Hotkey F4: toggles Always Light Load on/off
static bool  g_Immortal               = true;     // Hotkey F5: toggles Full Immortality on/off
static bool  g_FreeSpellCast          = true;     // Hotkey F6: toggles Staffless/Sealless Sorcery & Incantation casting
static float g_MassAttackRadius       = 65.0f;    // Hotkey F7: cycles proximity radius (65m -> 120m -> 25m)
static bool  g_FlyNoclip              = false;    // Hotkey F8: toggles Fly / Noclip + Walk-Up Camera-Pitch Flight
static float g_FlySpeedMultiplier     = 1.0f;     // Hotkey F9: cycles Fly speed (1.0x -> 2.5x -> 6.0x)

// Cast Spell hotkeys when holding weapons in both hands (V or Mouse 5 / Forward thumb button).
// Unarmed (empty Left or Right hand) also casts spells natively with normal L1/R1 (or LB/RB on controller)!
static constexpr int CAST_KEY_PRIMARY   = 'V';
static constexpr int CAST_KEY_SECONDARY = VK_XBUTTON2;

// Proximity Mass-Attack hotkey (Z): attacks all hostile mobs in range via Elden Ring's native ChrHit_ApplyAttack pipeline
// (zero direct HP writes, zero spawned hitboxes — runs through hkProcessDamage so damage/poise multipliers & runes apply!)
static constexpr int MASS_ATTACK_KEY         = 'Z';
static constexpr ULONGLONG MASS_ATTACK_CD_MS = 250;
static constexpr int32_t MASS_ATTACK_PARAM_ID = 200000; // AtkParam_Pc 200000: standard 1H R1-1 (inherits real weapon AR/type/buffs)

// Safe cap to prevent int32 overflow in FromSoft's damage pipeline
static constexpr float MAX_SAFE_FLOAT = 50000000.0f;

// Verified Offsets (Elden Ring App 1.16 / FileVersion 2.7.2.0)
static constexpr uintptr_t RVA_WORLD_CHR_MAN          = 0x3d6d018;
static constexpr uintptr_t RVA_CHR_DBG_PLAYER_NODEAD  = 0x3d6d230; // ChrDbgFlags::PlayerNoDead (1 byte)
static constexpr uintptr_t RVA_SOLO_PARAM_REPO        = 0x3d88f98;
static constexpr uintptr_t RVA_REGULATION_MGR         = 0x3d8dd08;

// Damage & Weight Hooks
static constexpr uintptr_t RVA_PROCESS_DAMAGE         = 0x445650;  // Slot 7: universal hits
static constexpr uintptr_t RVA_PROCESS_SPECIAL_DMG    = 0x444e30;  // Slot 9: criticals / grabs
static constexpr uintptr_t RVA_GET_WEIGHT_TYPE        = 0x3003B0;  // HKS GetWeightType (0=Light..3=Overloaded)

// Immortality, Fall-Death, Killbox, DeathCam & DeathBlight Hooks
static constexpr uintptr_t RVA_SET_HP_INTERNAL        = 0x4374e0;  // CSChrDataModule::SetHpInternal
static constexpr uintptr_t RVA_IS_DEAD                = 0x437b10;  // CSChrDataModule::IsDead
static constexpr uintptr_t RVA_FORCE_KILL             = 0x3ee730;  // ChrIns::ForceKill (scripted/killbox death)
static constexpr uintptr_t RVA_TRIGGER_FALL_DEATH     = 0x44e170;  // CSChrFallModule::TriggerFallDeath (killboxes / void planes)
static constexpr uintptr_t RVA_APPLY_FALL_DAMAGE      = 0x44e7e0;  // CSChrFallModule::ApplyFallDamage (landing fall dmg/death)
static constexpr uintptr_t RVA_GET_FALL_HEIGHT        = 0x44e320;  // CSChrFallModule::GetFallHeight (controls splat anim & dmg)
static constexpr uintptr_t RVA_IS_FALL_TIME_EXCEEDED  = 0x44e480;  // CSChrFallModule::IsFallTimeExceeded (12s mid-air fall death)
static constexpr uintptr_t RVA_SET_DEATH_CAM          = 0x3f74a0;  // ChrIns::SetDeathCamTriggered (chr+0x1c8 bit 2)
static constexpr uintptr_t RVA_APPLY_RESIST_BUILDUP   = 0x43de90;  // CSChrResistModule::ApplyBuildup (returns 1=resisted, 0=procced!)
static constexpr uintptr_t RVA_PROCESS_SPEFF_BUILDUP  = 0x43e0e0;  // CSChrResistModule::ProcessSpEffectBuildup (returns 1=block/delete SpEffect)
static constexpr uintptr_t RVA_RIDE_GET_MOUNT_CHR     = 0x474b90;  // CSChrRideModule::GetMountChr (Torrent ChrIns*)
static constexpr uintptr_t RVA_RIDE_GET_FALL_HEIGHT   = 0x474c20;  // CSChrRideModule::GetFallHeight (mounted fall height)

// Free Spell / Incantation Casting Hooks & Helpers (Staffless / Sealless)
static constexpr uintptr_t RVA_IS_VALID_CATALYST      = 0x68efa0;  // IsWeaponValidCatalystForMagic(magicParam*, wepParam*)
static constexpr uintptr_t RVA_CALC_SPELL_SCALING     = 0x653800;  // PlayerIns::CalcSpellScaling(player*, float out[4], wepId)
static constexpr uintptr_t RVA_GET_EQUIP_WEP_CAT      = 0x657bb0;  // PlayerIns::GetEquipWeaponCategory(player*, hand)
static constexpr uintptr_t RVA_GET_EQUIP_WEP_ID       = 0x657c60;  // PlayerIns::GetEquipWepId(player*, slot: -2=Left, -1=Right)
static constexpr uintptr_t RVA_PROCESS_MAGIC_INPUTS   = 0x3db9e0;  // PadManipulator::ProcessMagicActionInputs(padManip*)
static constexpr uintptr_t RVA_GET_ACTION_DURATION    = 0x407840;  // CSChrActionRequestModule::GetActionDuration(mod*, actionId)
static constexpr uintptr_t RVA_LOOKUP_MAGIC_PARAM     = 0xd413a0;  // LookupMagicParam(MagicParamWrapper*, magicId)
static constexpr uintptr_t RVA_CHR_IS_RIDING          = 0x3f4890;  // ChrIns::IsRiding(chrIns*)

// Deep-Rooted Native Combat / Proximity Mass-Attack Engine Functions (App 1.16 / 2.7.2.0)
static constexpr uintptr_t RVA_ATK_INPUT_CTOR         = 0x38cd70;  // AttackCalcInput::ctor(atkInput*)
static constexpr uintptr_t RVA_FILL_PLAYER_ATK_INPUT  = 0x6912a0;  // FillPlayerWeaponAtkInput(atkInput*, player*, atkId, bhvId, p5, slot, p7, flags)
static constexpr uintptr_t RVA_ATTACK_DATA_CTOR       = 0x5294b0;  // AttackData::ctor(atkData*)
static constexpr uintptr_t RVA_BUILD_ATK_DATA         = 0xd272b0;  // BuildAttackDataFromParam(atkData*, atkInput*, isBullet, hitFlag, pByte*, pErr*, p7)
static constexpr uintptr_t RVA_CHRHIT_APPLY_ATTACK    = 0x44af50;  // ChrHit_ApplyAttack(atkData*, defenderChrIns*, attackerChrIns*) -> ProcessDamage!
static constexpr uintptr_t RVA_CAN_HIT_TEAM           = 0x51bcb0;  // TeamRelation::CanHitTeam(attacker*, defender*, oppose, friendly, self)
static constexpr uintptr_t RVA_CHR_GET_POS            = 0x3f0e20;  // ChrIns::GetPos(chrIns*, float outPos[4])

// Fly / Noclip & Position Calculation Engine Functions (App 1.16 / 2.7.2.0)
static constexpr uintptr_t RVA_CHR_CTRL_UPDATE        = 0x3c8620;  // ChrCtrl::Update(chrCtrl*) — collision flags + PrePhysicsStep + StepProxy
static constexpr uintptr_t RVA_PHYSICS_COMPUTE_VEL    = 0x467360;  // CSChrPhysicsModule::ComputeLinearVelocity(physMod*, outVel4*, rootMotion*, stepInfo*)
static constexpr uintptr_t RVA_SET_PROXY_LINEAR_VEL   = 0xc5dff0;  // hkpCharacterProxy::SetLinearVelocity(proxy*, const float vel4_aligned16*)

namespace FlyConstants {
    // ChrCtrl + 0xF0 flags that put Havok character proxy + hit capsule into Layer 1 (full ghost / zero map/object/chr collision):
    //   0x00000004 = disable_map_collision
    //   0x00000008 = disable_map_collision_2
    //   0x00000010 = disable_all_collision (forces Havok layer 1 in 0x1403CAEB0 & 0x1403CB210)
    //   0x00080000 = disable_object_collision (bypasses props/doors/fences/fog walls)
    constexpr uint32_t NOCLIP_CTRL_FLAGS = 0x00000004u | 0x00000008u | 0x00000010u | 0x00080000u;
    constexpr float    MAX_FLY_VEL       = 120.0f; // m/s Havok stability safety clamp
    constexpr float    ELEVATOR_SPEED    = 10.0f;  // m/s pure vertical hover speed (Page Up / Page Down)
}

namespace MagicConstants {
    constexpr int32_t HAND_LEFT              = 0;
    constexpr int32_t HAND_RIGHT             = 1;
    constexpr int32_t ARM_STYLE_1H           = 1;
    constexpr int32_t ARM_STYLE_2H_LEFT      = 2;
    constexpr int32_t ARM_STYLE_2H_RIGHT     = 3;
    constexpr int32_t WEAPON_CATEGORY_STAFF  = 41;     // WEPMOTION_CATEGORY: Catalyst (Staves & Seals)
    constexpr int32_t UNARMED_WEAPON_ID      = 110000; // EquipParamWeapon: Bare Fist
    constexpr int32_t ACTION_ARM_R1          = 0;
    constexpr int32_t ACTION_ARM_L1          = 2;
    constexpr int32_t ACTION_ARM_MAGIC_R     = 19;     // 1ULL << 19 (0x80000)
    constexpr int32_t ACTION_ARM_MAGIC_L     = 20;     // 1ULL << 20 (0x100000)
}

namespace ChrOffsets {
    constexpr uintptr_t MainPlayer          = 0x1E508; // WorldChrMan -> Player ChrIns*
    constexpr uintptr_t ChrCam              = 0x1ECF0; // WorldChrMan -> ChrCam* (+0x30 = look axis row2, +0x40 = camPos)
    constexpr uintptr_t ChrDistVecBegin     = 0x1F1E8; // WorldChrMan -> ChrInsDistanceEntry* begin (stride 0x10, sorted by distance)
    constexpr uintptr_t ChrDistVecEnd       = 0x1F1F0; // WorldChrMan -> ChrInsDistanceEntry* end
    constexpr uintptr_t ChrCtrl             = 0x58;    // ChrIns -> ChrCtrl*
    constexpr uintptr_t TeamType            = 0x6C;    // ChrIns -> uint8_t team_type
    constexpr uintptr_t ChrModules          = 0x190;   // ChrIns -> ChrModules*
    constexpr uintptr_t ChrFlags1C4         = 0x1C4;   // ChrIns -> bit 5 (0x20) = no_gravity
    constexpr uintptr_t ChrFlags1C8         = 0x1C8;   // ChrIns -> bit 2 (0x04) = DeathCamTriggered
    constexpr uintptr_t PlayerGameData      = 0x580;   // PlayerIns -> PlayerGameData*
    constexpr uintptr_t EquipData           = 0x638;   // PlayerIns -> EquipData* (+0x08 = ArmStyle)

    // Inside ChrCtrl:
    constexpr uintptr_t CtrlOwnerChr        = 0x10;    // ChrCtrl -> ChrIns* owner
    constexpr uintptr_t CtrlFlags           = 0xF0;    // ChrCtrl -> uint32_t ChrCtrlFlags
    constexpr uintptr_t CtrlFlagsCopy       = 0xF4;    // ChrCtrl -> uint32_t cached flags (diff triggers Havok filter rebuild)

    // Inside ChrCam:
    constexpr uintptr_t CamForwardRow       = 0x30;    // float[4] camera Z look basis vector
    constexpr uintptr_t CamPosition         = 0x40;    // float[4] camera eye world position

    // Inside PlayerGameData:
    constexpr uintptr_t StatInt             = 0x2A0;   // int32 Intelligence
    constexpr uintptr_t StatFai             = 0x2A4;   // int32 Faith
    constexpr uintptr_t StatArc             = 0x2A8;   // int32 Arcane

    // Inside ChrModules:
    constexpr uintptr_t DataMod             = 0x00;    // ChrModules -> CSChrDataModule*
    constexpr uintptr_t ResistMod           = 0x20;    // ChrModules -> CSChrResistModule*
    constexpr uintptr_t BehaviorMod         = 0x28;    // ChrModules -> CSChrBehaviorModule*
    constexpr uintptr_t MagicMod            = 0x60;    // ChrModules -> CSPlayerMagicModule* (+0x18 = currentMagicId)
    constexpr uintptr_t PhysicsMod          = 0x68;    // ChrModules -> CSChrPhysicsModule*
    constexpr uintptr_t FallMod             = 0x70;    // ChrModules -> CSChrFallModule*
    constexpr uintptr_t ActionReqMod        = 0x80;    // ChrModules -> CSChrActionRequestModule*
    constexpr uintptr_t DamageMod           = 0x98;    // ChrModules -> CSChrDamageModule*
    constexpr uintptr_t RideMod             = 0xE8;    // ChrModules -> CSChrRideModule*

    // Inside CSChrPhysicsModule:
    constexpr uintptr_t PhysPosition        = 0x70;    // float[4] Havok world position {x, y, z, 1}
    constexpr uintptr_t PhysOnGround        = 0x92;    // uint8_t standing_on_solid_ground (1 -> IsFalling == FALSE)
    constexpr uintptr_t PhysIsLanding       = 0x93;    // uint8_t env(IsLanding)
    constexpr uintptr_t PhysChrProxy        = 0x98;    // hkpCharacterProxy* primary
    constexpr uintptr_t PhysChrProxy2       = 0xA0;    // hkpCharacterProxy* secondary
    constexpr uintptr_t PhysLinearVel       = 0x120;   // float[4] world-space linear velocity
    constexpr uintptr_t PhysLinearVelFinal  = 0x130;   // float[4] final world-space linear velocity
    constexpr uintptr_t PhysIsFalling       = 0x1D0;   // uint8_t is_falling
    constexpr uintptr_t PhysTouchGround     = 0x1D1;   // uint8_t is_touching_ground
    constexpr uintptr_t PhysEffectiveNoGrav = 0x1D2;   // uint8_t effective_no_gravity (zeroes Havok gravity vector)
    constexpr uintptr_t PhysGravityDisabled = 0x1D5;   // uint8_t per-frame gravity disable request
    constexpr uintptr_t PhysFlyingFallReq   = 0x1D9;   // uint8_t flying_character_fall_requested

    // Inside CSChrDataModule:
    constexpr uintptr_t Hp                  = 0x138;   // int32 current HP
    constexpr uintptr_t MaxHp               = 0x13C;   // int32 max HP
    constexpr uintptr_t ChrDebugFlags       = 0x19B;   // bit 0 (0x01) = NoDead, bit 1 (0x02) = NoDamage

    // Inside CSChrResistModule:
    constexpr uintptr_t CurseResist         = 0x1C;    // int32 Death Blight gauge (counts down to 0)
    constexpr uintptr_t MaxCurseResist      = 0x38;    // int32 max Death Blight resistance
    constexpr uintptr_t ResistProcFlags     = 0xB8;    // uint32 bitfield of procced statuses (bit 3 = Curse/DeathBlight)

    // Inside CSChrBehaviorModule:
    constexpr uintptr_t AnimSpeed           = 0x17C8;  // float anim_speed

    // Inside CSChrFallModule:
    constexpr uintptr_t FallTimer           = 0x18;    // float continuous fall duration (seconds)
    constexpr uintptr_t ForceLethalHeight   = 0x1D;    // uint8_t forced 10000m fall flag (case 0x0e)

    // Inside CSChrActionRequestModule:
    constexpr uintptr_t ActionRequests      = 0x10;    // uint64_t raw action request bitmask

    // Inside PadManipulator:
    constexpr uintptr_t PadOwnerChr         = 0xA8;    // PlayerIns*
    constexpr uintptr_t PadInputDisabled    = 0x1E4;   // uint8_t non-zero when menu/dialogue blocks combat inputs
}

namespace AttackOffsets {
    constexpr uintptr_t PhysAtk      = 0x00;
    constexpr uintptr_t MagAtk       = 0x04;
    constexpr uintptr_t FireAtk      = 0x08;
    constexpr uintptr_t ThunAtk      = 0x0C;
    constexpr uintptr_t HolyAtk      = 0x10;
    constexpr uintptr_t BaseBuffPhys = 0xB4;
    constexpr uintptr_t BaseBuffMag  = 0xB8;
    constexpr uintptr_t BaseBuffFire = 0xBC;
    constexpr uintptr_t BaseBuffThun = 0xC0;
    constexpr uintptr_t BaseBuffHoly = 0xC4;
    constexpr uintptr_t FinalDmg     = 0xFC;
    constexpr uintptr_t PoiseRate    = 0x100;
    constexpr uintptr_t AttackerPtr  = 0x1D8;
    constexpr uintptr_t StaminaRate  = 0x1FC;
}

// ============================================================================
// Globals & Typedefs
// ============================================================================
static uintptr_t g_ModuleBase = 0;

typedef void(__fastcall* tProcessDamage)(void* defenderDmgModule, void* attackerChrIns, void* attackData);
static tProcessDamage oProcessDamage     = nullptr;
static tProcessDamage oProcessSpecialDmg = nullptr;

typedef int64_t(__fastcall* tGetWeightType)(void* rcx);
static tGetWeightType oGetWeightType = nullptr;

typedef void(__fastcall* tSetHpInternal)(void* dataMod, int32_t newHp, uint8_t p3, float p4, float p5, uint8_t p6);
static tSetHpInternal oSetHpInternal = nullptr;

typedef uint8_t(__fastcall* tIsDead)(void* dataMod);
static tIsDead oIsDead = nullptr;

typedef void(__fastcall* tForceKill)(void* chrIns, uint8_t param2);
static tForceKill oForceKill = nullptr;

typedef void(__fastcall* tTriggerFallDeath)(void* fallMod);
static tTriggerFallDeath oTriggerFallDeath = nullptr;

typedef void(__fastcall* tApplyFallDamage)(void* fallMod, float dmgRatio, float fallHeight, uint8_t isFatal, uint8_t isRiding, void* p6);
static tApplyFallDamage oApplyFallDamage = nullptr;

typedef float(__fastcall* tGetFallHeight)(void* fallMod);
static tGetFallHeight oGetFallHeight = nullptr;

typedef uint8_t(__fastcall* tIsFallTimeExceeded)(void* fallMod, float maxFallTime);
static tIsFallTimeExceeded oIsFallTimeExceeded = nullptr;

typedef void(__fastcall* tSetDeathCam)(void* chrIns, uint8_t enable);
static tSetDeathCam oSetDeathCam = nullptr;

typedef uint8_t(__fastcall* tApplyResistBuildup)(void* resistMod, int32_t resistIndex, int32_t amount);
static tApplyResistBuildup oApplyResistBuildup = nullptr;

typedef uint8_t(__fastcall* tProcessSpEffectBuildup)(void* resistMod, void* spEffectParam, void* resistMults);
static tProcessSpEffectBuildup oProcessSpEffectBuildup = nullptr;

typedef void*(__fastcall* tGetMountChr)(void* rideMod);
static tGetMountChr pGetMountChr = nullptr;

typedef float(__fastcall* tRideGetFallHeight)(void* rideMod);
static tRideGetFallHeight oRideGetFallHeight = nullptr;

// Free Spell / Incantation Casting typedefs & state
struct MagicParamWrapper {
    int32_t  id  = -1;
    uint32_t pad = 0;
    uint8_t* row = nullptr;
};

typedef uint8_t(__fastcall* tIsValidCatalyst)(void* magicParamWrapper, void* wepParamWrapper);
static tIsValidCatalyst oIsValidCatalyst = nullptr;

typedef float*(__fastcall* tCalcSpellScaling)(void* playerIns, float* outScaling4, int32_t catalystWepId);
static tCalcSpellScaling oCalcSpellScaling = nullptr;

typedef int32_t(__fastcall* tGetEquipWeaponCategory)(void* playerIns, int32_t hand);
static tGetEquipWeaponCategory oGetEquipWeaponCategory = nullptr;

typedef int32_t(__fastcall* tGetEquipWepId)(void* playerIns, int32_t slot);
static tGetEquipWepId pGetEquipWepId = nullptr;

typedef void(__fastcall* tProcessMagicInputs)(void* padManip);
static tProcessMagicInputs oProcessMagicInputs = nullptr;

typedef float(__fastcall* tGetActionDuration)(void* actionReqMod, int32_t actionId);
static tGetActionDuration oGetActionDuration = nullptr;

typedef void(__fastcall* tLookupMagicParam)(MagicParamWrapper* outParam, int32_t magicId);
static tLookupMagicParam pLookupMagicParam = nullptr;

typedef uint8_t(__fastcall* tChrIsRiding)(void* chrIns);
static tChrIsRiding pChrIsRiding = nullptr;

static volatile ULONGLONG g_CastKeyActiveUntilMs = 0;
static volatile int32_t   g_CastKeyActiveHand    = MagicConstants::HAND_RIGHT;
static volatile float     g_CastKeyHoldDuration  = 0.0f;
static LARGE_INTEGER      g_QpcFreq              = {};
static LARGE_INTEGER      g_LastCastInputQpc     = {};

// Deep-Rooted Proximity Mass-Attack Engine Typedefs & State
struct ChrInsDistanceEntry {
    void*    chrIns;   // +0x00: ChrIns*
    float    distance; // +0x08: distance to MainPlayer
    uint32_t pad;      // +0x0C
};

typedef void*(__fastcall* tAtkCalcInputCtor)(void* atkInput);
static tAtkCalcInputCtor pAtkCalcInputCtor = nullptr;

typedef void(__fastcall* tFillPlayerWeaponAtkInput)(
    void* atkInput, void* playerIns, int32_t atkParamId, int32_t behaviorId,
    uint8_t p5, int32_t weaponSlot, uint8_t p7, uint32_t flags);
static tFillPlayerWeaponAtkInput pFillPlayerWeaponAtkInput = nullptr;

typedef void*(__fastcall* tAttackDataCtor)(void* atkData);
static tAttackDataCtor pAttackDataCtor = nullptr;

typedef uint8_t(__fastcall* tBuildAttackDataFromParam)(
    void* outAtkData, void* atkInput, uint8_t isBullet, uint32_t atkTypeFlag,
    uint8_t* pFlagByte, uint32_t* pErrOut, uint32_t p7);
static tBuildAttackDataFromParam pBuildAttackDataFromParam = nullptr;

typedef void(__fastcall* tChrHitApplyAttack)(void* atkData, void* defenderChrIns, void* attackerChrIns);
static tChrHitApplyAttack pChrHitApplyAttack = nullptr;

typedef uint8_t(__fastcall* tCanHitTeam)(
    void* attackerChrIns, void* defenderChrIns, int32_t opposeTarget, int32_t friendlyTarget, int32_t selfTarget);
static tCanHitTeam pCanHitTeam = nullptr;

typedef float*(__fastcall* tChrGetPos)(void* chrIns, float* outPos4);
static tChrGetPos pChrGetPos = nullptr;

static volatile LONG      g_PendingMassAttack = 0;
static volatile ULONGLONG g_LastMassAttackMs  = 0;

// Fly / Noclip Typedefs & State
typedef void(__fastcall* tChrCtrlUpdate)(void* chrCtrl);
static tChrCtrlUpdate oChrCtrlUpdate = nullptr;

typedef void(__fastcall* tComputeLinearVelocity)(void* physicsMod, float* outVel4, float* rootMotionPtr, void* stepInfo);
static tComputeLinearVelocity oComputeLinearVelocity = nullptr;

typedef void(__fastcall* tSetProxyLinearVel)(void* chrProxy, const float* vel4Aligned16);
static tSetProxyLinearVel pSetProxyLinearVel = nullptr;

static volatile bool      g_MenusOpen          = false;
static volatile ULONGLONG g_FlyLandSnapUntilMs = 0;
static volatile bool      g_FlyDirtyPlayer     = false;
static volatile bool      g_FlyDirtyMount      = false;

// ============================================================================
// Helper Functions
// ============================================================================
static void* GetMainPlayer() {
    if (!g_ModuleBase) return nullptr;
    __try {
        uintptr_t wcmPtr = *reinterpret_cast<uintptr_t*>(g_ModuleBase + RVA_WORLD_CHR_MAN);
        if (!wcmPtr) return nullptr;
        return *reinterpret_cast<void**>(wcmPtr + ChrOffsets::MainPlayer);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void* GetModuleOwner(void* chrModule) {
    if (!chrModule) return nullptr;
    __try {
        return *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(chrModule) + 0x08);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void* GetPlayerRideModule(void* player) {
    if (!player) return nullptr;
    __try {
        uintptr_t chrModules = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(player) + ChrOffsets::ChrModules);
        if (!chrModules) return nullptr;
        return *reinterpret_cast<void**>(chrModules + ChrOffsets::RideMod);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void* GetPlayerMount(void* player) {
    if (!player || !pGetMountChr) return nullptr;
    __try {
        void* rideMod = GetPlayerRideModule(player);
        if (!rideMod) return nullptr;
        uintptr_t rideData = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(rideMod) + 0x10);
        if (!rideData) return nullptr;
        return pGetMountChr(rideMod);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static bool IsPlayerOrMount(void* chrIns) {
    if (!chrIns) return false;
    void* player = GetMainPlayer();
    if (!player) return false;
    if (chrIns == player) return true;
    void* mount = GetPlayerMount(player);
    return (mount != nullptr && chrIns == mount);
}

static bool IsPlayerOrPlayerOwned(void* attackerChrIns, void* attackData) {
    void* mainPlayer = GetMainPlayer();
    if (!mainPlayer) return false;

    if (attackerChrIns == mainPlayer) return true;

    if (attackData) {
        uint8_t* raw = reinterpret_cast<uint8_t*>(attackData);
        void* attackOwner = *reinterpret_cast<void**>(raw + AttackOffsets::AttackerPtr);
        if (attackOwner == mainPlayer) return true;

        if (attackOwner) {
            void* bulletOwner = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(attackOwner) + AttackOffsets::AttackerPtr);
            if (bulletOwner == mainPlayer) return true;
        }
    }
    return false;
}

static void SafeMultiplyFloat(float* ptr, float multiplier) {
    if (!ptr || *ptr == 0.0f) return;
    float res = *ptr * multiplier;
    *ptr = std::clamp(res, -MAX_SAFE_FLOAT, MAX_SAFE_FLOAT);
}

static void ApplyDamageMultipliers(void* defenderDmgModule, void* attackerChrIns, void* attackData) {
    if (!defenderDmgModule || !attackData) return;

    void* defenderChrIns = GetModuleOwner(defenderDmgModule);
    if (IsPlayerOrMount(defenderChrIns)) {
        return; // Never amplify incoming damage to the player or Torrent
    }

    if (!IsPlayerOrPlayerOwned(attackerChrIns, attackData)) {
        return;
    }

    uint8_t* raw = reinterpret_cast<uint8_t*>(attackData);

    // Scale primary attack powers
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::PhysAtk), g_DamageMultiplier);
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::MagAtk),  g_DamageMultiplier);
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::FireAtk), g_DamageMultiplier);
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::ThunAtk), g_DamageMultiplier);
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::HolyAtk), g_DamageMultiplier);

    // Fallback buff channels
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::BaseBuffPhys), g_DamageMultiplier);
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::BaseBuffMag),  g_DamageMultiplier);
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::BaseBuffFire), g_DamageMultiplier);
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::BaseBuffThun), g_DamageMultiplier);
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::BaseBuffHoly), g_DamageMultiplier);

    // Stance / Poise & Stamina damage
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::PoiseRate),   g_PoiseMultiplier);
    SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::StaminaRate), g_DamageMultiplier);

    // Pre-computed fallback
    float finalDmg = *reinterpret_cast<float*>(raw + AttackOffsets::FinalDmg);
    if (finalDmg > 0.0f) {
        SafeMultiplyFloat(reinterpret_cast<float*>(raw + AttackOffsets::FinalDmg), g_DamageMultiplier);
    }
}

// ============================================================================
// Damage Hooks
// ============================================================================
static void __fastcall hkProcessDamage(void* defenderDmgModule, void* attackerChrIns, void* attackData) {
    ApplyDamageMultipliers(defenderDmgModule, attackerChrIns, attackData);
    oProcessDamage(defenderDmgModule, attackerChrIns, attackData);
}

static void __fastcall hkProcessSpecialDmg(void* defenderDmgModule, void* attackerChrIns, void* attackData) {
    ApplyDamageMultipliers(defenderDmgModule, attackerChrIns, attackData);
    oProcessSpecialDmg(defenderDmgModule, attackerChrIns, attackData);
}

// ============================================================================
// Full Immortality Hooks (HP Floor, Anti-Death, Anti-Fall, Anti-Killbox,
// Anti-DeathCam, Anti-DeathBlight — protects both MainPlayer and Torrent)
// ============================================================================
static void __fastcall hkSetHpInternal(void* dataMod, int32_t newHp, uint8_t p3, float p4, float p5, uint8_t p6) {
    if (g_Immortal && newHp < 1 && IsPlayerOrMount(GetModuleOwner(dataMod))) {
        newHp = 1; // Never let HP drop below 1 (prevents HKS W_DeathStart / menu lock / regen stop)
    }
    oSetHpInternal(dataMod, newHp, p3, p4, p5, p6);
}

static uint8_t __fastcall hkIsDead(void* dataMod) {
    if (g_Immortal && IsPlayerOrMount(GetModuleOwner(dataMod))) {
        return 0; // Never considered dead even if anything forces HP to 0 in memory
    }
    return oIsDead(dataMod);
}

static void __fastcall hkForceKill(void* chrIns, uint8_t param2) {
    if (g_Immortal && IsPlayerOrMount(chrIns)) {
        return; // Block scripted / killbox / out-of-bounds forced kills
    }
    oForceKill(chrIns, param2);
}

static void __fastcall hkTriggerFallDeath(void* fallMod) {
    if ((g_Immortal || g_FlyNoclip) && IsPlayerOrMount(GetModuleOwner(fallMod))) {
        return; // Block void killboxes & instant fall-death planes (case 0x0f)
    }
    oTriggerFallDeath(fallMod);
}

static void __fastcall hkApplyFallDamage(void* fallMod, float dmgRatio, float fallHeight, uint8_t isFatal, uint8_t isRiding, void* p6) {
    if ((g_Immortal || g_FlyNoclip) && IsPlayerOrMount(GetModuleOwner(fallMod))) {
        return; // Zero fall damage and zero lethal landing deaths from any height
    }
    oApplyFallDamage(fallMod, dmgRatio, fallHeight, isFatal, isRiding, p6);
}

static float __fastcall hkGetFallHeight(void* fallMod) {
    if ((g_Immortal || g_FlyNoclip) && IsPlayerOrMount(GetModuleOwner(fallMod))) {
        return 0.0f; // Ensures clean landing animation instead of lethal splat/heavy stagger
    }
    return oGetFallHeight(fallMod);
}

static float __fastcall hkRideGetFallHeight(void* rideMod) {
    if (g_Immortal || g_FlyNoclip) {
        void* player = GetMainPlayer();
        if (player && rideMod && rideMod == GetPlayerRideModule(player)) {
            return 0.0f; // Smooth landing when jumping off cliffs / flying on Torrent
        }
    }
    return oRideGetFallHeight(rideMod);
}

static uint8_t __fastcall hkIsFallTimeExceeded(void* fallMod, float maxFallTime) {
    if ((g_Immortal || g_FlyNoclip) && IsPlayerOrMount(GetModuleOwner(fallMod))) {
        return 0; // Block the 12-second continuous mid-air fall death timer
    }
    return oIsFallTimeExceeded(fallMod, maxFallTime);
}

static void __fastcall hkSetDeathCam(void* chrIns, uint8_t enable) {
    if ((g_Immortal || g_FlyNoclip) && enable != 0 && IsPlayerOrMount(chrIns)) {
        oSetDeathCam(chrIns, 0); // Block Death Cam plane (case 0x0d) so camera stays normal
        return;
    }
    oSetDeathCam(chrIns, enable);
}

static uint8_t __fastcall hkApplyResistBuildup(void* resistMod, int32_t resistIndex, int32_t amount) {
    // resistIndex 3 = Curse / Death Blight (instant death status).
    // IMPORTANT: CSChrResistModule::ApplyBuildup returns 1 when NOT procced (still alive/resisted)
    // and returns 0 when the status PROCS (triggers Death Blight animation!).
    if (g_Immortal && resistIndex == 3 && IsPlayerOrMount(GetModuleOwner(resistMod))) {
        __try {
            uint8_t* raw = reinterpret_cast<uint8_t*>(resistMod);
            int32_t maxCurse = *reinterpret_cast<int32_t*>(raw + ChrOffsets::MaxCurseResist);
            if (maxCurse > 0) {
                *reinterpret_cast<int32_t*>(raw + ChrOffsets::CurseResist) = maxCurse;
            }
            *reinterpret_cast<uint32_t*>(raw + ChrOffsets::ResistProcFlags) &= ~(1u << 3);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        return 1; // 1 = resisted / do NOT proc Death Blight!
    }
    return oApplyResistBuildup(resistMod, resistIndex, amount);
}

static uint8_t __fastcall hkProcessSpEffectBuildup(void* resistMod, void* spEffectParam, void* resistMults) {
    // Returning 1 causes ChrIns::ApplySpEffect (0x1403FB174) to IMMEDIATELY delete the SpEffect
    // before it can tick or trigger HKS W_DeathStart / W_RideDeath.
    if (g_Immortal && resistMod && spEffectParam && IsPlayerOrMount(GetModuleOwner(resistMod))) {
        __try {
            uint8_t* spRow = *reinterpret_cast<uint8_t**>(spEffectParam);
            int32_t spEffectId = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(spEffectParam) + 0x08);

            // Block scripted / boss / PvP instant-death SpEffects directly checked by c0000.hks
            if (spEffectId == 19700  || // DEATH_TYPE_CRY
                spEffectId == 102351 || // DEATH_TYPE_SLEEP
                spEffectId == 19680  || // DEATH_TYPE_CHARM (Heart Stolen)
                spEffectId == 9913) {   // DEATH_TYPE_TRINA_EVENT
                return 1;
            }

            if (spRow) {
                uint16_t stateInfo = *reinterpret_cast<uint16_t*>(spRow + 0x156);
                switch (stateInfo) {
                    case 116: // 0x74: Death Blight Build-Up
                    case 117: // 0x75: Death Blight Death (CONDITION_TYPE_STONE)
                    case 118: // 0x76: Direct Curse Drain / Cure Death Blight
                    case 136: // 0x88: HKS Flag Crystal (CONDITION_TYPE_CRYSTAL)
                    case 199: // 0xC7: Kill Trigger
                    case 431: // 0x1AF: Kill Trigger (Enemy)
                    case 475: // 0x1DB: Spirit Death Trigger
                        return 1; // Immediately reject & delete lethal SpEffect
                    default:
                        break;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    return oProcessSpEffectBuildup(resistMod, spEffectParam, resistMults);
}

// ============================================================================
// Free Spell & Incantation Casting (Staffless / Sealless)
// ============================================================================
static int32_t GetCurrentMagicId(void* player) {
    if (!player) return -1;
    __try {
        uintptr_t chrModules = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(player) + ChrOffsets::ChrModules);
        if (!chrModules) return -1;
        uintptr_t magicMod = *reinterpret_cast<uintptr_t*>(chrModules + ChrOffsets::MagicMod);
        if (!magicMod) return -1;
        return *reinterpret_cast<int32_t*>(magicMod + 0x18);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

static bool HasEquippedMagic(void* player) {
    return GetCurrentMagicId(player) > 0;
}

static int32_t GetPlayerArmStyle(void* player) {
    if (!player) return MagicConstants::ARM_STYLE_1H;
    __try {
        uintptr_t equipData = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(player) + ChrOffsets::EquipData);
        if (!equipData) return MagicConstants::ARM_STYLE_1H;
        return *reinterpret_cast<int32_t*>(equipData + 0x08);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return MagicConstants::ARM_STYLE_1H;
    }
}

static int32_t GetPlayerHandWeaponId(void* player, int32_t hand) {
    if (!player || !pGetEquipWepId) return -1;
    __try {
        uintptr_t equipData = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(player) + ChrOffsets::EquipData);
        if (!equipData) return -1;
        int32_t slot = (hand == MagicConstants::HAND_LEFT) ? -2 : -1;
        return pGetEquipWepId(player, slot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

static bool IsPlayerRiding(void* player) {
    if (!player || !pChrIsRiding) return false;
    __try {
        uintptr_t chrModules = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(player) + ChrOffsets::ChrModules);
        if (!chrModules) return false;
        uintptr_t rideMod = *reinterpret_cast<uintptr_t*>(chrModules + ChrOffsets::RideMod);
        if (!rideMod) return false;
        uintptr_t rideData = *reinterpret_cast<uintptr_t*>(rideMod + 0x10);
        if (!rideData) return false;
        return pChrIsRiding(player) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool IsSelectedMagicWeaponEnchant(void* player) {
    if (!player || !pLookupMagicParam) return false;
    int32_t magicId = GetCurrentMagicId(player);
    if (magicId <= 0) return false;
    __try {
        MagicParamWrapper wrapper{};
        pLookupMagicParam(&wrapper, magicId);
        if (!wrapper.row) return false;
        // MagicParam + 0x31 bit 2 (0x04) = Right-Hand Weapon Enchant (Bloodflame Blade, Scholar's Armament, etc.)
        return (wrapper.row[0x31] & 0x04) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void* GetPlayerActionReqModule(void* player) {
    if (!player) return nullptr;
    __try {
        uintptr_t chrModules = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(player) + ChrOffsets::ChrModules);
        if (!chrModules) return nullptr;
        return *reinterpret_cast<void**>(chrModules + ChrOffsets::ActionReqMod);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static bool IsCastKeyPressed() {
    // Ignore Alt+V so window shortcuts never trigger a spell
    if (GetAsyncKeyState(VK_MENU) & 0x8000) return false;
    if (GetAsyncKeyState(CAST_KEY_PRIMARY)   & 0x8000) return true;
    if (GetAsyncKeyState(CAST_KEY_SECONDARY) & 0x8000) return true;
    return false;
}

static uint8_t __fastcall hkIsValidCatalyst(void* magicParamWrapper, void* wepParamWrapper) {
    if (g_FreeSpellCast && magicParamWrapper && wepParamWrapper) {
        __try {
            void* magicRow = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(magicParamWrapper) + 0x08);
            void* wepRow   = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(wepParamWrapper)   + 0x08);
            if (magicRow != nullptr && wepRow != nullptr) {
                return 1; // Every weapon & bare hand is a valid catalyst for Sorceries, Incantations, Pyromancies, Vow Magics
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    return oIsValidCatalyst(magicParamWrapper, wepParamWrapper);
}

static float* __fastcall hkCalcSpellScaling(void* playerIns, float* outScaling4, int32_t catalystWepId) {
    float* res = oCalcSpellScaling(playerIns, outScaling4, catalystWepId);
    if (g_FreeSpellCast && res && playerIns && playerIns == GetMainPlayer()) {
        __try {
            uint8_t* gameData = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(playerIns) + ChrOffsets::PlayerGameData);
            if (gameData) {
                int32_t statInt = *reinterpret_cast<int32_t*>(gameData + ChrOffsets::StatInt);
                int32_t statFai = *reinterpret_cast<int32_t*>(gameData + ChrOffsets::StatFai);
                int32_t statArc = *reinterpret_cast<int32_t*>(gameData + ChrOffsets::StatArc);

                // Natural upgraded catalyst floor (1.0f = 100 scaling; 80 INT/FAI -> 3.80f = 380 scaling)
                // Keeps any higher scaling if a real upgraded staff/seal is actually equipped.
                float sorcFloor   = 1.0f + static_cast<float>(std::max({statInt, statArc, 10})) * 0.035f;
                float incantFloor = 1.0f + static_cast<float>(std::max({statFai, statArc, 10})) * 0.035f;
                if (res[0] < sorcFloor)   res[0] = sorcFloor;
                if (res[1] < incantFloor) res[1] = incantFloor;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    return res;
}

static int32_t __fastcall hkGetEquipWeaponCategory(void* playerIns, int32_t hand) {
    if (g_FreeSpellCast && playerIns && playerIns == GetMainPlayer()) {
        // 1. Dedicated Cast Key (V / Mouse 5) active or within 180ms input-buffer grace window
        if (GetTickCount64() <= g_CastKeyActiveUntilMs && hand == g_CastKeyActiveHand) {
            return MagicConstants::WEAPON_CATEGORY_STAFF;
        }
        // 2. Bare Hand (Unarmed 110000) acts as a native omni-catalyst when any spell is attuned
        if ((hand == MagicConstants::HAND_LEFT || hand == MagicConstants::HAND_RIGHT) && HasEquippedMagic(playerIns)) {
            if (GetPlayerHandWeaponId(playerIns, hand) == MagicConstants::UNARMED_WEAPON_ID) {
                return MagicConstants::WEAPON_CATEGORY_STAFF;
            }
        }
    }
    return oGetEquipWeaponCategory(playerIns, hand);
}

// ============================================================================
// Deep-Rooted Proximity Mass-Attack (Rune Farming / AoE Native Hit Dispatch)
// Uses Elden Ring's own AttackCalcInput + BuildAttackDataFromParam + ChrHit_ApplyAttack
// pipeline on the main simulation thread:
//   - Zero direct HP writes, zero spawned hitboxes/bullets
//   - Routes directly through hkProcessDamage so Damage & Poise Multipliers apply
//   - Awards full native Runes, item drops, overkill bonuses, on-hit effects & animations
//   - Double-filtered against TeamRelation + TEAM_TYPE so friendly NPCs / summons are never hit
// ============================================================================
static bool IsHostileEnemyTeam(uint8_t teamType) {
    switch (teamType) {
        case 6:  // Enemy (standard mobs, Albinaurics, soldiers, knights, beasts)
        case 7:  // Boss
        case 9:  // Hostile Ally
        case 13: // Invader
        case 16: // Invader
        case 17: // Invader
        case 18: // Invader
        case 21: // Hostile
        case 23: // Enemy 1
        case 24: // Enemy 2
        case 25: // Strong Enemy
        case 27: // Hostile NPC (already hostile/aggroed NPCs)
        case 29: // Indiscriminate (giant crows, monsters hostile to all)
        case 32: // Invader Mad Phantom
        case 33: // Arch Enemy Team
            return true;
        default:
            // Strictly excludes Friendly NPC (26), Neutral (14), Ally (8), Co-op (20/28),
            // Spirit Summon (47), Live/Player (1), White Ghost (2), Host (19), None (0), etc.
            return false;
    }
}

static bool IsAliveTarget(void* chrIns) {
    if (!chrIns) return false;
    __try {
        uint8_t* raw = reinterpret_cast<uint8_t*>(chrIns);
        if (!*reinterpret_cast<void**>(raw + ChrOffsets::ChrCtrl)) return false;

        uintptr_t chrModules = *reinterpret_cast<uintptr_t*>(raw + ChrOffsets::ChrModules);
        if (!chrModules) return false;

        void* dataMod   = *reinterpret_cast<void**>(chrModules + ChrOffsets::DataMod);
        void* damageMod = *reinterpret_cast<void**>(chrModules + ChrOffsets::DamageMod);
        if (!dataMod || !damageMod) return false;

        int32_t hp = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(dataMod) + ChrOffsets::Hp);
        if (hp <= 0) return false;
        if (oIsDead && oIsDead(dataMod) != 0) return false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void ExecuteProximityMassAttack(void* player) {
    if (!player || !g_ModuleBase) return;
    if (!pAtkCalcInputCtor || !pFillPlayerWeaponAtkInput || !pAttackDataCtor ||
        !pBuildAttackDataFromParam || !pChrHitApplyAttack || !pCanHitTeam || !pChrGetPos) {
        return;
    }

    __try {
        uintptr_t wcmPtr = *reinterpret_cast<uintptr_t*>(g_ModuleBase + RVA_WORLD_CHR_MAN);
        if (!wcmPtr) return;

        auto* vecBegin = *reinterpret_cast<ChrInsDistanceEntry**>(wcmPtr + ChrOffsets::ChrDistVecBegin);
        auto* vecEnd   = *reinterpret_cast<ChrInsDistanceEntry**>(wcmPtr + ChrOffsets::ChrDistVecEnd);
        if (!vecBegin || !vecEnd || vecEnd <= vecBegin) return;

        size_t entryCount = static_cast<size_t>(vecEnd - vecBegin);
        if (entryCount == 0 || entryCount > 4096) return;

        // Read player position
        if (!*reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(player) + ChrOffsets::ChrCtrl)) return;
        alignas(16) float playerPos[4] = {};
        pChrGetPos(player, playerPos);

        // Snapshot all valid, alive, hostile targets within g_MassAttackRadius BEFORE dispatching hits
        // (avoids iterator invalidation if killing an enemy updates WorldChrMan lists)
        void* targets[256] = {};
        size_t targetCount = 0;
        const float maxDistSq = g_MassAttackRadius * g_MassAttackRadius;

        for (size_t i = 0; i < entryCount && targetCount < 256; ++i) {
            void* target = vecBegin[i].chrIns;
            if (!target || target == player || IsPlayerOrMount(target)) continue;
            if (!IsAliveTarget(target)) continue;

            // Double-layer hostility verification: explicit enemy team whitelist + FromSoft's 79x79 TeamRelation matrix
            uint8_t teamType = *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(target) + ChrOffsets::TeamType);
            if (!IsHostileEnemyTeam(teamType)) continue;
            if (pCanHitTeam(player, target, 1, 0, 0) == 0) continue;

            alignas(16) float targetPos[4] = {};
            pChrGetPos(target, targetPos);

            float dx = targetPos[0] - playerPos[0];
            float dy = targetPos[1] - playerPos[1];
            float dz = targetPos[2] - playerPos[2];
            if ((dx * dx + dy * dy + dz * dz) > maxDistSq) continue;

            targets[targetCount++] = target;
        }

        if (targetCount == 0) return;

        // Build ONE genuine AttackData from MainPlayer's actual equipped weapon, upgrades, stats, talismans & buffs!
        alignas(16) uint8_t atkInput[0x140] = {};
        pAtkCalcInputCtor(atkInput);

        int32_t armStyle   = GetPlayerArmStyle(player);
        int32_t weaponSlot = (armStyle == MagicConstants::ARM_STYLE_2H_LEFT) ? -2 : -1;
        pFillPlayerWeaponAtkInput(atkInput, player, MASS_ATTACK_PARAM_ID, -1, 0, weaponSlot, 0, 1);

        alignas(16) uint8_t baseAtkData[0x2A0] = {};
        pAttackDataCtor(baseAtkData);

        uint8_t  hitTypeFlag = 0;
        uint32_t buildErr    = 6;
        uint8_t  built       = pBuildAttackDataFromParam(baseAtkData, atkInput, 0, 0, &hitTypeFlag, &buildErr, 0);
        if (!built || buildErr == 1) {
            buildErr = 6;
            built = pBuildAttackDataFromParam(baseAtkData, atkInput, 1, 0, &hitTypeFlag, &buildErr, 0);
        }
        if (!built || buildErr == 1) return;

        // Ensure at least a base physical AR if player holds an unusual 0-AR utility tool
        float totalAr =
            *reinterpret_cast<float*>(baseAtkData + AttackOffsets::PhysAtk) +
            *reinterpret_cast<float*>(baseAtkData + AttackOffsets::MagAtk)  +
            *reinterpret_cast<float*>(baseAtkData + AttackOffsets::FireAtk) +
            *reinterpret_cast<float*>(baseAtkData + AttackOffsets::ThunAtk) +
            *reinterpret_cast<float*>(baseAtkData + AttackOffsets::HolyAtk);
        if (totalAr <= 0.0f) {
            *reinterpret_cast<float*>(baseAtkData + AttackOffsets::PhysAtk) = 50.0f;
        }

        // Clear wall-raycast block bit (bit 2 at +0x115) so mobs behind hills/slopes/rocks in range are cleanly hit
        baseAtkData[0x115] &= ~0x04;

        static const float kUpNormal[4] = { 0.0f, 1.0f, 0.0f, 0.0f };

        // Dispatch a fresh copy of AttackData to every hostile target through ChrHit_ApplyAttack -> hkProcessDamage!
        for (size_t i = 0; i < targetCount; ++i) {
            void* target = targets[i];
            if (!IsAliveTarget(target)) continue;

            alignas(16) float targetPos[4] = {};
            pChrGetPos(target, targetPos);

            alignas(16) uint8_t atkData[0x2A0];
            std::memcpy(atkData, baseAtkData, sizeof(atkData));

            *reinterpret_cast<void**>(atkData + 0x1D8) = player; // Attacker (MainPlayer)
            *reinterpret_cast<void**>(atkData + 0x1E0) = target; // Defender (Enemy ChrIns)
            std::memcpy(atkData + 0x190, playerPos, sizeof(playerPos)); // Attack origin
            std::memcpy(atkData + 0x1A0, targetPos, sizeof(targetPos)); // Impact point on enemy (sparks/blood VFX)
            std::memcpy(atkData + 0x1B0, kUpNormal, sizeof(kUpNormal)); // Impact normal

            // Native engine combat resolution:
            // ChrHit_ApplyAttack -> defenderDmgMod->vtable[+0x38] (hkProcessDamage -> Damage/Poise Multipliers -> oProcessDamage)
            pChrHitApplyAttack(atkData, target, player);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Safe catch during load screens / area transitions
    }
}

static void __fastcall hkProcessMagicInputs(void* padManip) {
    oProcessMagicInputs(padManip);
    if (!padManip) {
        g_CastKeyHoldDuration = 0.0f;
        return;
    }

    __try {
        uint8_t* rawPad = reinterpret_cast<uint8_t*>(padManip);
        g_MenusOpen = (rawPad[ChrOffsets::PadInputDisabled] != 0);
        if (g_MenusOpen) {
            g_CastKeyHoldDuration = 0.0f;
            InterlockedExchange(&g_PendingMassAttack, 0);
            return; // Menus / dialogues open — do not inject combat actions
        }

        void* player = *reinterpret_cast<void**>(rawPad + ChrOffsets::PadOwnerChr);
        if (!player || player != GetMainPlayer()) return;

        // Execute queued Proximity Mass-Attack safely on Elden Ring's main simulation thread
        if (InterlockedExchange(&g_PendingMassAttack, 0) != 0) {
            ExecuteProximityMassAttack(player);
        }

        if (!g_FreeSpellCast) {
            g_CastKeyHoldDuration = 0.0f;
            return;
        }

        void* actionReqMod = GetPlayerActionReqModule(player);
        if (!actionReqMod) return;

        uint64_t* pRawActions = reinterpret_cast<uint64_t*>(reinterpret_cast<uint8_t*>(actionReqMod) + ChrOffsets::ActionRequests);
        uint64_t rawActions = *pRawActions;

        if (!HasEquippedMagic(player)) {
            g_CastKeyHoldDuration = 0.0f;
            return;
        }

        int32_t armStyle   = GetPlayerArmStyle(player);
        int32_t rightWepId = GetPlayerHandWeaponId(player, MagicConstants::HAND_RIGHT);
        int32_t leftWepId  = GetPlayerHandWeaponId(player, MagicConstants::HAND_LEFT);
        bool    isRiding   = IsPlayerRiding(player);

        // Mode 1: Bare Hand (Unarmed 110000) native casting on R1 / L1 (KB+M and Controller RB/LB!)
        int32_t activeRightWepId = (armStyle == MagicConstants::ARM_STYLE_2H_LEFT) ? leftWepId : rightWepId;
        if (activeRightWepId == MagicConstants::UNARMED_WEAPON_ID &&
            (rawActions & (1ULL << MagicConstants::ACTION_ARM_R1)) != 0) {
            *pRawActions |= (1ULL << MagicConstants::ACTION_ARM_MAGIC_R);
        }
        if (armStyle == MagicConstants::ARM_STYLE_1H && !isRiding &&
            leftWepId == MagicConstants::UNARMED_WEAPON_ID &&
            (rawActions & (1ULL << MagicConstants::ACTION_ARM_L1)) != 0) {
            *pRawActions |= (1ULL << MagicConstants::ACTION_ARM_MAGIC_L);
        }

        // Mode 2: Dedicated Cast Key (V or Mouse 5) — cast even when holding weapons in BOTH hands!
        if (IsCastKeyPressed()) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            float dt = 0.016f;
            if (g_QpcFreq.QuadPart > 0 && g_LastCastInputQpc.QuadPart > 0) {
                dt = static_cast<float>(now.QuadPart - g_LastCastInputQpc.QuadPart) / static_cast<float>(g_QpcFreq.QuadPart);
                dt = std::clamp(dt, 0.001f, 0.1f);
            }
            g_LastCastInputQpc = now;

            if (g_CastKeyHoldDuration <= 0.0f) {
                g_CastKeyHoldDuration = 0.05f;
            } else {
                g_CastKeyHoldDuration = g_CastKeyHoldDuration + dt;
            }

            // Route Right-Hand Weapon Enchants (Bloodflame Blade, Scholar's Armament, etc.) to Left Hand
            // when one-handing on foot so they properly buff the Right-Hand weapon!
            bool useLeftHand = (armStyle == MagicConstants::ARM_STYLE_1H) && !isRiding && IsSelectedMagicWeaponEnchant(player);
            if (useLeftHand) {
                g_CastKeyActiveHand = MagicConstants::HAND_LEFT;
                *pRawActions |= (1ULL << MagicConstants::ACTION_ARM_MAGIC_L);
            } else {
                g_CastKeyActiveHand = (armStyle == MagicConstants::ARM_STYLE_2H_LEFT)
                    ? MagicConstants::HAND_LEFT
                    : MagicConstants::HAND_RIGHT;
                *pRawActions |= (1ULL << MagicConstants::ACTION_ARM_MAGIC_R);
            }

            // Keep Catalyst category reported for 180ms so buffered casts execute cleanly after rolls/attacks
            g_CastKeyActiveUntilMs = GetTickCount64() + 180;
        } else {
            g_CastKeyHoldDuration = 0.0f;
            g_LastCastInputQpc.QuadPart = 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static float __fastcall hkGetActionDuration(void* actionReqMod, int32_t actionId) {
    float orig = oGetActionDuration(actionReqMod, actionId);
    // Feed Cast Key hold duration to ACTION_ARM_R1 (0) so charged & channeled spells
    // (Comet Azur, Dragon Breath, Charged Comet, Lightning Spear, Flame of Frenzy) charge smoothly while holding V/Mouse 5!
    if (g_FreeSpellCast && orig <= 0.0f && g_CastKeyHoldDuration > 0.0f &&
        actionId == MagicConstants::ACTION_ARM_R1 && actionReqMod) {
        void* player = GetMainPlayer();
        if (player && actionReqMod == GetPlayerActionReqModule(player)) {
            return g_CastKeyHoldDuration;
        }
    }
    return orig;
}

// ============================================================================
// Fly / Noclip & Walk-Up Camera-Pitch Flight
// Hooks Elden Ring's native ChrCtrl::Update (0x1403C8620) & CSChrPhysicsModule::
// ComputeLinearVelocity (0x140467360) so movement flows cleanly through Havok's
// own character proxy (Mode 3: zero gravity, zero ground snap, zero jitter):
//   - Noclip: sets ChrCtrlFlags (0x04|0x08|0x10|0x80000) -> Havok Layer 1 ghost
//   - Walk-Up Flight: projects horizontal walk/sprint/Torrent velocity onto the
//     camera's 3D look pitch (WorldChrMan+0x1ECF0), so looking up and walking
//     walks smoothly up into the sky, looking down walks down through floors!
//   - Optional Page Up / Page Down pure vertical hover + F9 speed multiplier
// ============================================================================
static void RestoreFlyStateOnChr(void* chrIns, void* chrCtrl) {
    if (!chrIns) return;
    __try {
        uint8_t* chrBytes = reinterpret_cast<uint8_t*>(chrIns);
        chrBytes[ChrOffsets::ChrFlags1C4] &= ~0x20; // Restore vanilla gravity

        if (!chrCtrl) {
            chrCtrl = *reinterpret_cast<void**>(chrBytes + ChrOffsets::ChrCtrl);
        }
        if (chrCtrl) {
            uint8_t* ctrlBytes = reinterpret_cast<uint8_t*>(chrCtrl);
            *reinterpret_cast<uint32_t*>(ctrlBytes + ChrOffsets::CtrlFlags) &= ~FlyConstants::NOCLIP_CTRL_FLAGS;
            // Force ChrCtrl::Update to rebuild vanilla Havok map/object/capsule collision filters immediately
            *reinterpret_cast<uint32_t*>(ctrlBytes + ChrOffsets::CtrlFlagsCopy) = 0xFFFFFFFFu;
        }

        uintptr_t chrModules = *reinterpret_cast<uintptr_t*>(chrBytes + ChrOffsets::ChrModules);
        if (chrModules) {
            uint8_t* physMod = *reinterpret_cast<uint8_t**>(chrModules + ChrOffsets::PhysicsMod);
            if (physMod) {
                physMod[ChrOffsets::PhysGravityDisabled] = 0;
                physMod[ChrOffsets::PhysEffectiveNoGrav] = 0;
            }
            uint8_t* fallMod = *reinterpret_cast<uint8_t**>(chrModules + ChrOffsets::FallMod);
            if (fallMod) {
                *reinterpret_cast<float*>(fallMod + ChrOffsets::FallTimer) = 0.0f;
                fallMod[ChrOffsets::ForceLethalHeight] = 0;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void __fastcall hkChrCtrlUpdate(void* chrCtrl) {
    if (chrCtrl) {
        __try {
            void* owner  = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(chrCtrl) + ChrOffsets::CtrlOwnerChr);
            void* player = GetMainPlayer();
            if (owner && player) {
                void* mount        = GetPlayerMount(player);
                bool  isMainPlayer = (owner == player);
                bool  isMount      = (mount != nullptr && owner == mount);

                if (isMainPlayer || isMount) {
                    if (g_FlyNoclip) {
                        uint8_t* chrBytes  = reinterpret_cast<uint8_t*>(owner);
                        uint8_t* ctrlBytes = reinterpret_cast<uint8_t*>(chrCtrl);

                        // 1. Native No-Gravity bit (automatically selects CSChrPhysicsModule Mode 3: zero gravity & zero ground-snap)
                        chrBytes[ChrOffsets::ChrFlags1C4] |= 0x20;

                        // 2. Native Havok Noclip bits (ChrCtrl::Update detects diff -> calls 0x1403CAEB0 & 0x1403CB210 -> Layer 1 ghost)
                        *reinterpret_cast<uint32_t*>(ctrlBytes + ChrOffsets::CtrlFlags) |= FlyConstants::NOCLIP_CTRL_FLAGS;

                        uintptr_t chrModules = *reinterpret_cast<uintptr_t*>(chrBytes + ChrOffsets::ChrModules);
                        if (chrModules) {
                            uint8_t* physMod = *reinterpret_cast<uint8_t**>(chrModules + ChrOffsets::PhysicsMod);
                            if (physMod) {
                                physMod[ChrOffsets::PhysGravityDisabled] = 1;
                                physMod[ChrOffsets::PhysEffectiveNoGrav] = 1;
                                physMod[ChrOffsets::PhysFlyingFallReq]   = 0;
                                physMod[ChrOffsets::PhysOnGround]        = 1; // env(IsFalling) == FALSE (walk/sprint normally in air)
                                physMod[ChrOffsets::PhysTouchGround]     = 1;
                                physMod[ChrOffsets::PhysIsFalling]       = 0;
                                // On Fly activation while already falling, pulse IsLanding = TRUE so HKS snaps cleanly to Idle/Walk
                                if (GetTickCount64() <= g_FlyLandSnapUntilMs) {
                                    physMod[ChrOffsets::PhysIsLanding] = 1;
                                }
                            }
                            uint8_t* fallMod = *reinterpret_cast<uint8_t**>(chrModules + ChrOffsets::FallMod);
                            if (fallMod) {
                                *reinterpret_cast<float*>(fallMod + ChrOffsets::FallTimer) = 0.0f;
                                fallMod[ChrOffsets::ForceLethalHeight] = 0;
                            }
                        }

                        if (isMainPlayer) g_FlyDirtyPlayer = true;
                        if (isMount)      g_FlyDirtyMount  = true;
                    } else {
                        if (isMainPlayer && g_FlyDirtyPlayer) {
                            RestoreFlyStateOnChr(owner, chrCtrl);
                            g_FlyDirtyPlayer = false;
                        }
                        if (isMount && g_FlyDirtyMount) {
                            RestoreFlyStateOnChr(owner, chrCtrl);
                            g_FlyDirtyMount = false;
                        }
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    oChrCtrlUpdate(chrCtrl);
}

static void __fastcall hkComputeLinearVelocity(void* physicsMod, float* outVel4, float* rootMotionPtr, void* stepInfo) {
    oComputeLinearVelocity(physicsMod, outVel4, rootMotionPtr, stepInfo);

    if (!g_FlyNoclip || !physicsMod || !outVel4 || !pSetProxyLinearVel) return;

    __try {
        void* owner  = GetModuleOwner(physicsMod);
        void* player = GetMainPlayer();
        if (!owner || !player) return;

        // Drive 3D flight on whichever body owns locomotion (Torrent while riding, MainPlayer on foot)
        void* mount        = GetPlayerMount(player);
        bool  riding       = IsPlayerRiding(player) && (mount != nullptr);
        void* activeFlyChr = riding ? mount : player;
        if (owner != activeFlyChr) return;

        float vx = outVel4[0];
        float vy = outVel4[1];
        float vz = outVel4[2];

        // 1. Walk-Up / Walk-Down Camera-Pitch Flight:
        //    Read ChrCam (WorldChrMan + 0x1ECF0): row2 (+0x30) = camera look axis, pos (+0x40) = camera eye.
        //    Verify look direction sign via dot(row2, chrHeadPos - camPos) so forward always points into screen.
        float pitchVy = 0.0f;
        uintptr_t wcmPtr = *reinterpret_cast<uintptr_t*>(g_ModuleBase + RVA_WORLD_CHR_MAN);
        if (wcmPtr) {
            uint8_t* chrCam = *reinterpret_cast<uint8_t**>(wcmPtr + ChrOffsets::ChrCam);
            if (chrCam) {
                const float* row2   = reinterpret_cast<const float*>(chrCam + ChrOffsets::CamForwardRow);
                const float* camPos = reinterpret_cast<const float*>(chrCam + ChrOffsets::CamPosition);
                const float* chrPos = reinterpret_cast<const float*>(reinterpret_cast<uint8_t*>(physicsMod) + ChrOffsets::PhysPosition);

                float lenSq = row2[0] * row2[0] + row2[1] * row2[1] + row2[2] * row2[2];
                if (lenSq > 0.25f && std::isfinite(lenSq)) {
                    float invLen = 1.0f / std::sqrt(lenSq);
                    float fx = row2[0] * invLen;
                    float fy = row2[1] * invLen;
                    float fz = row2[2] * invLen;

                    // Ensure (fx, fy, fz) points from camera toward character (immune to view-matrix Z sign convention)
                    float toChrX = chrPos[0] - camPos[0];
                    float toChrY = (chrPos[1] + 1.5f) - camPos[1];
                    float toChrZ = chrPos[2] - camPos[2];
                    if ((fx * toChrX + fy * toChrY + fz * toChrZ) < 0.0f) {
                        fx = -fx;
                        fy = -fy;
                        fz = -fz;
                    }

                    // Project character's native horizontal walk/run/sprint velocity onto camera's horizontal forward axis
                    float horizLen = std::sqrt(fx * fx + fz * fz);
                    if (horizLen > 0.001f) {
                        float forwardSpeed = (vx * fx + vz * fz) / horizLen;

                        // Smooth C0-continuous pitch deadzone tuned for Elden Ring's slightly elevated 3rd-person camera:
                        //   fy > +0.06 (~+3.5 deg up):   smoothly walk/run UP into the sky
                        //   fy < -0.22 (~-12.7 deg down): smoothly walk/run DOWN through floors/terrain
                        //   between -0.22 and +0.06:      stay dead-level horizontally in mid-air
                        float effPitchY = 0.0f;
                        if (fy > 0.06f) {
                            effPitchY = (fy - 0.06f) / (1.0f - 0.06f);
                        } else if (fy < -0.22f) {
                            effPitchY = (fy + 0.22f) / (1.0f - 0.22f);
                        }

                        if (effPitchY != 0.0f) {
                            float climbSlope = std::clamp(effPitchY / std::max(horizLen, 0.32f), -2.8f, 2.8f);
                            pitchVy = forwardSpeed * climbSlope;
                        }
                    }
                }
            }
        }

        // 2. Optional pure-vertical hover keys (Page Up = straight up, Page Down = straight down)
        float elevVy = 0.0f;
        if (!g_MenusOpen) {
            if (GetAsyncKeyState(VK_PRIOR) & 0x8000) elevVy += FlyConstants::ELEVATOR_SPEED;
            if (GetAsyncKeyState(VK_NEXT)  & 0x8000) elevVy -= FlyConstants::ELEVATOR_SPEED;
        }

        // 3. Apply Fly speed multiplier (F9: 1.0x / 2.5x / 6.0x) and Havok stability clamp
        float mult = g_FlySpeedMultiplier;
        alignas(16) float finalVel[4] = {
            std::clamp(vx * mult,                      -FlyConstants::MAX_FLY_VEL, FlyConstants::MAX_FLY_VEL),
            std::clamp((vy + pitchVy + elevVy) * mult, -FlyConstants::MAX_FLY_VEL, FlyConstants::MAX_FLY_VEL),
            std::clamp(vz * mult,                      -FlyConstants::MAX_FLY_VEL, FlyConstants::MAX_FLY_VEL),
            0.0f
        };

        if (!std::isfinite(finalVel[0]) || !std::isfinite(finalVel[1]) || !std::isfinite(finalVel[2])) {
            return;
        }

        // 4. Commit 3D velocity to outVel4 (checked by 0x140466900), CSChrPhysicsModule (+0x120/+0x130), and Havok proxies
        std::memcpy(outVel4, finalVel, sizeof(finalVel));
        uint8_t* physBytes = reinterpret_cast<uint8_t*>(physicsMod);
        std::memcpy(physBytes + ChrOffsets::PhysLinearVel,      finalVel, sizeof(finalVel));
        std::memcpy(physBytes + ChrOffsets::PhysLinearVelFinal, finalVel, sizeof(finalVel));

        void* chrProxy  = *reinterpret_cast<void**>(physBytes + ChrOffsets::PhysChrProxy);
        void* chrProxy2 = *reinterpret_cast<void**>(physBytes + ChrOffsets::PhysChrProxy2);
        if (chrProxy)  pSetProxyLinearVel(chrProxy,  finalVel);
        if (chrProxy2) pSetProxyLinearVel(chrProxy2, finalVel);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// ============================================================================
// Weight & Equip Load Hook (HKS GetWeightType)
// 0 = Light Load (Light Roll: maximum distance, maximum i-frames, light backstep)
// 1 = Mid Load
// 2 = Heavy Load (Fat roll)
// 3 = Overloaded (Cannot roll)
// ============================================================================
static int64_t __fastcall hkGetWeightType(void* rcx) {
    if (g_AlwaysLightLoad) {
        return 0; // 0 = Always Light Roll (triggers animation ID 7000 in c0000.hks)
    }
    return oGetWeightType(rcx);
}

// ============================================================================
// Synchronize PlayerCommonParam Weight Thresholds
// Sets npcPlayerAnalogWeightRate thresholds to 255 so the game engine natively
// classifies all equipment loads as "Light Load" in UI and stamina calculations.
// ============================================================================
static uint8_t s_OrigLight      = 0;
static uint8_t s_OrigNormal     = 0;
static uint8_t s_OrigHeavy      = 0;
static uint8_t s_OrigWeightOver = 0;
static bool    s_ParamsBackedUp = false;

static void SyncPlayerCommonParam() {
    if (!g_ModuleBase) return;
    __try {
        uintptr_t pRepo = *reinterpret_cast<uintptr_t*>(g_ModuleBase + RVA_SOLO_PARAM_REPO);
        if (!pRepo) return;

        uintptr_t p1 = *reinterpret_cast<uintptr_t*>(pRepo + 0x2908);
        if (!p1) return;
        uintptr_t p2 = *reinterpret_cast<uintptr_t*>(p1 + 0x80);
        if (!p2) return;
        uintptr_t p3 = *reinterpret_cast<uintptr_t*>(p2 + 0x80);
        if (!p3) return;

        // In ParamTable, rows[0].param_offset is at offset 0x48
        uint32_t rowOffset = *reinterpret_cast<uint32_t*>(p3 + 0x48);
        if (rowOffset == 0 || rowOffset > 0x1000) rowOffset = 0x58; // fallback to 0x58
        uint8_t* row0 = reinterpret_cast<uint8_t*>(p3 + rowOffset);

        uint8_t* pWeights = row0 + 0x5B;

        if (!s_ParamsBackedUp && pWeights[0] != 255) {
            s_OrigLight      = pWeights[0]; // Default: 30
            s_OrigNormal     = pWeights[1]; // Default: 70
            s_OrigHeavy      = pWeights[2]; // Default: 100
            s_OrigWeightOver = pWeights[3]; // Default: 100
            s_ParamsBackedUp = true;
        }

        DWORD oldProt;
        if (g_AlwaysLightLoad) {
            if (pWeights[0] != 255) {
                if (VirtualProtect(pWeights, 4, PAGE_EXECUTE_READWRITE, &oldProt)) {
                    pWeights[0] = 255;
                    pWeights[1] = 255;
                    pWeights[2] = 255;
                    pWeights[3] = 255;
                    VirtualProtect(pWeights, 4, oldProt, &oldProt);
                }
            }
        } else if (s_ParamsBackedUp && pWeights[0] == 255) {
            if (VirtualProtect(pWeights, 4, PAGE_EXECUTE_READWRITE, &oldProt)) {
                pWeights[0] = s_OrigLight;
                pWeights[1] = s_OrigNormal;
                pWeights[2] = s_OrigHeavy;
                pWeights[3] = s_OrigWeightOver;
                VirtualProtect(pWeights, 4, oldProt, &oldProt);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Safe catch for load screens or uninitialized params
    }
}

// ============================================================================
// Synchronize Immortality Engine Flags (NoDead, DeathCam, FallTimer, DeathBlight)
// ============================================================================
static void ApplyChrImmortalFlags(void* chrIns, bool enable) {
    if (!chrIns) return;
    __try {
        uint8_t* chrBytes = reinterpret_cast<uint8_t*>(chrIns);
        uintptr_t chrModules = *reinterpret_cast<uintptr_t*>(chrBytes + ChrOffsets::ChrModules);
        if (!chrModules) return;

        // 1. CSChrDataModule: NoDead bit (bit 0 at +0x19B) + HP floor safety
        uintptr_t dataMod = *reinterpret_cast<uintptr_t*>(chrModules + ChrOffsets::DataMod);
        if (dataMod) {
            uint8_t* pFlags = reinterpret_cast<uint8_t*>(dataMod + ChrOffsets::ChrDebugFlags);
            if (enable) {
                *pFlags |= 0x01; // NoDead ON
                int32_t* pHp = reinterpret_cast<int32_t*>(dataMod + ChrOffsets::Hp);
                if (*pHp < 1) {
                    *pHp = 1; // Safety net if HP was ever externally forced to 0
                }
            } else {
                *pFlags &= ~0x01; // Restore vanilla mortality
            }
        }

        if (enable) {
            // 2. Clear DeathCam bit (bit 2 at chr + 0x1C8)
            chrBytes[ChrOffsets::ChrFlags1C8] &= ~0x04;

            // 3. Reset FallTimer (+0x18) & ForceLethalHeight (+0x1D) in CSChrFallModule
            uintptr_t fallMod = *reinterpret_cast<uintptr_t*>(chrModules + ChrOffsets::FallMod);
            if (fallMod) {
                *reinterpret_cast<float*>(fallMod + ChrOffsets::FallTimer) = 0.0f;
                *reinterpret_cast<uint8_t*>(fallMod + ChrOffsets::ForceLethalHeight) = 0;
            }

            // 4. Keep Death Blight (Curse) resistance gauge topped up at Max & clear Curse proc flag
            uintptr_t resistMod = *reinterpret_cast<uintptr_t*>(chrModules + ChrOffsets::ResistMod);
            if (resistMod) {
                int32_t maxCurse = *reinterpret_cast<int32_t*>(resistMod + ChrOffsets::MaxCurseResist);
                if (maxCurse > 0) {
                    *reinterpret_cast<int32_t*>(resistMod + ChrOffsets::CurseResist) = maxCurse;
                }
                *reinterpret_cast<uint32_t*>(resistMod + ChrOffsets::ResistProcFlags) &= ~(1u << 3);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Safe catch during load screens / transitions
    }
}

static void SyncImmortalityFlags() {
    if (!g_ModuleBase) return;
    __try {
        // Global ChrDbgFlags::PlayerNoDead (.data section, writable)
        uint8_t* pGlobalNoDead = reinterpret_cast<uint8_t*>(g_ModuleBase + RVA_CHR_DBG_PLAYER_NODEAD);
        *pGlobalNoDead = g_Immortal ? 1 : 0;

        void* player = GetMainPlayer();
        if (player) {
            ApplyChrImmortalFlags(player, g_Immortal);

            // Also protect Torrent while riding
            void* mount = GetPlayerMount(player);
            if (mount) {
                ApplyChrImmortalFlags(mount, g_Immortal);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Safe catch during load screens / menu
    }
}

// ============================================================================
// Background Controller Thread
// ============================================================================
static bool IsPlayerAttacking() {
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) return true;
    if (GetAsyncKeyState(VK_SHIFT)   & 0x8000) return true; // Heavy attack / skill modifier
    if (GetAsyncKeyState('R')        & 0x8000) return true; // Common attack mapping
    if (g_FreeSpellCast && IsCastKeyPressed()) return true; // Dedicated staffless cast key (V / Mouse 5)
    return false;
}

static void UpdateAnimSpeed(void* player) {
    if (!player) return;
    __try {
        uintptr_t chrModules = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(player) + ChrOffsets::ChrModules);
        if (!chrModules) return;
        uintptr_t behaviorMod = *reinterpret_cast<uintptr_t*>(chrModules + ChrOffsets::BehaviorMod);
        if (!behaviorMod) return;
        float* pAnimSpeed = reinterpret_cast<float*>(behaviorMod + ChrOffsets::AnimSpeed);
        if (!g_SpeedModEnabled) {
            *pAnimSpeed = 1.0f;
        } else if (g_FastAttacksOnly) {
            *pAnimSpeed = IsPlayerAttacking() ? g_AttackSpeedMultiplier : 1.0f;
        } else {
            *pAnimSpeed = g_AttackSpeedMultiplier;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static DWORD WINAPI SimulationSyncThread(LPVOID) {
    bool prevSpeedEnabled = g_SpeedModEnabled;

    while (true) {
        Sleep(5); // Run updates every 5ms

        // Hotkey F2: toggle fast attack speed on/off
        if (GetAsyncKeyState(VK_F2) & 1) {
            g_SpeedModEnabled = !g_SpeedModEnabled;
        }

        // Hotkey F3: toggle attack-only vs all animations
        if (GetAsyncKeyState(VK_F3) & 1) {
            g_FastAttacksOnly = !g_FastAttacksOnly;
        }

        // Hotkey F4: toggle Always Light Load on/off
        if (GetAsyncKeyState(VK_F4) & 1) {
            g_AlwaysLightLoad = !g_AlwaysLightLoad;
        }

        // Hotkey F5: toggle Full Immortality on/off
        if (GetAsyncKeyState(VK_F5) & 1) {
            g_Immortal = !g_Immortal;
        }

        // Hotkey F6: toggle Staffless / Sealless Free Spell & Incantation Casting on/off
        if (GetAsyncKeyState(VK_F6) & 1) {
            g_FreeSpellCast = !g_FreeSpellCast;
            if (!g_FreeSpellCast) {
                g_CastKeyActiveUntilMs = 0;
                g_CastKeyHoldDuration = 0.0f;
            }
        }

        // Hotkey F7: cycle Proximity Mass-Attack radius (65m -> 120m -> 25m)
        if (GetAsyncKeyState(VK_F7) & 1) {
            if (g_MassAttackRadius < 60.0f) {
                g_MassAttackRadius = 65.0f;
            } else if (g_MassAttackRadius < 100.0f) {
                g_MassAttackRadius = 120.0f;
            } else {
                g_MassAttackRadius = 25.0f;
            }
        }

        // Hotkey F8: toggle Fly / Noclip + Walk-Up Camera-Pitch Flight on/off
        if (GetAsyncKeyState(VK_F8) & 1) {
            g_FlyNoclip = !g_FlyNoclip;
            if (g_FlyNoclip) {
                // Brief IsLanding pulse so activating Fly mid-fall snaps cleanly back to walking/standing in mid-air
                g_FlyLandSnapUntilMs = GetTickCount64() + 350;
            } else {
                g_FlyLandSnapUntilMs = 0;
            }
        }

        // Hotkey F9: cycle Fly speed multiplier (1.0x -> 2.5x -> 6.0x -> 1.0x)
        if (GetAsyncKeyState(VK_F9) & 1) {
            if (g_FlySpeedMultiplier < 2.0f) {
                g_FlySpeedMultiplier = 2.5f;
            } else if (g_FlySpeedMultiplier < 5.0f) {
                g_FlySpeedMultiplier = 6.0f;
            } else {
                g_FlySpeedMultiplier = 1.0f;
            }
        }

        // Hotkey Z: trigger Proximity Mass-Attack wave (ignores Ctrl+Z / Alt+Z, 250ms repeat cooldown)
        if ((GetAsyncKeyState(MASS_ATTACK_KEY) & 0x8000) &&
            !(GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
            !(GetAsyncKeyState(VK_MENU) & 0x8000)) {
            ULONGLONG nowMs = GetTickCount64();
            if (nowMs - g_LastMassAttackMs >= MASS_ATTACK_CD_MS) {
                g_LastMassAttackMs = nowMs;
                InterlockedExchange(&g_PendingMassAttack, 1);
            }
        }

        // Synchronize weight thresholds & immortality flags
        SyncPlayerCommonParam();
        SyncImmortalityFlags();

        // Animation speed control (also reset to 1.0f cleanly when F2 turns it off)
        if (g_SpeedModEnabled || prevSpeedEnabled) {
            UpdateAnimSpeed(GetMainPlayer());
            prevSpeedEnabled = g_SpeedModEnabled;
        }
    }
    return 0;
}

// ============================================================================
// Injection Entry Point
// ============================================================================
static DWORD WINAPI InitThread(LPVOID) {
    g_ModuleBase              = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    pGetMountChr              = reinterpret_cast<tGetMountChr>(g_ModuleBase + RVA_RIDE_GET_MOUNT_CHR);
    pGetEquipWepId            = reinterpret_cast<tGetEquipWepId>(g_ModuleBase + RVA_GET_EQUIP_WEP_ID);
    pLookupMagicParam         = reinterpret_cast<tLookupMagicParam>(g_ModuleBase + RVA_LOOKUP_MAGIC_PARAM);
    pChrIsRiding              = reinterpret_cast<tChrIsRiding>(g_ModuleBase + RVA_CHR_IS_RIDING);
    pAtkCalcInputCtor         = reinterpret_cast<tAtkCalcInputCtor>(g_ModuleBase + RVA_ATK_INPUT_CTOR);
    pFillPlayerWeaponAtkInput = reinterpret_cast<tFillPlayerWeaponAtkInput>(g_ModuleBase + RVA_FILL_PLAYER_ATK_INPUT);
    pAttackDataCtor           = reinterpret_cast<tAttackDataCtor>(g_ModuleBase + RVA_ATTACK_DATA_CTOR);
    pBuildAttackDataFromParam = reinterpret_cast<tBuildAttackDataFromParam>(g_ModuleBase + RVA_BUILD_ATK_DATA);
    pChrHitApplyAttack        = reinterpret_cast<tChrHitApplyAttack>(g_ModuleBase + RVA_CHRHIT_APPLY_ATTACK);
    pCanHitTeam               = reinterpret_cast<tCanHitTeam>(g_ModuleBase + RVA_CAN_HIT_TEAM);
    pChrGetPos                = reinterpret_cast<tChrGetPos>(g_ModuleBase + RVA_CHR_GET_POS);
    pSetProxyLinearVel        = reinterpret_cast<tSetProxyLinearVel>(g_ModuleBase + RVA_SET_PROXY_LINEAR_VEL);
    QueryPerformanceFrequency(&g_QpcFreq);

    if (MH_Initialize() == MH_OK) {
        // Damage & Weight hooks
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_PROCESS_DAMAGE),        &hkProcessDamage,         reinterpret_cast<void**>(&oProcessDamage));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_PROCESS_SPECIAL_DMG),   &hkProcessSpecialDmg,     reinterpret_cast<void**>(&oProcessSpecialDmg));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_GET_WEIGHT_TYPE),       &hkGetWeightType,         reinterpret_cast<void**>(&oGetWeightType));

        // Immortality, Anti-Fall, Anti-Killbox, Anti-DeathCam & Hardened Anti-DeathBlight / Instant-Death hooks
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_SET_HP_INTERNAL),       &hkSetHpInternal,         reinterpret_cast<void**>(&oSetHpInternal));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_IS_DEAD),               &hkIsDead,                reinterpret_cast<void**>(&oIsDead));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_FORCE_KILL),            &hkForceKill,             reinterpret_cast<void**>(&oForceKill));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_TRIGGER_FALL_DEATH),    &hkTriggerFallDeath,      reinterpret_cast<void**>(&oTriggerFallDeath));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_APPLY_FALL_DAMAGE),     &hkApplyFallDamage,       reinterpret_cast<void**>(&oApplyFallDamage));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_GET_FALL_HEIGHT),       &hkGetFallHeight,         reinterpret_cast<void**>(&oGetFallHeight));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_RIDE_GET_FALL_HEIGHT),  &hkRideGetFallHeight,     reinterpret_cast<void**>(&oRideGetFallHeight));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_IS_FALL_TIME_EXCEEDED), &hkIsFallTimeExceeded,    reinterpret_cast<void**>(&oIsFallTimeExceeded));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_SET_DEATH_CAM),         &hkSetDeathCam,           reinterpret_cast<void**>(&oSetDeathCam));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_APPLY_RESIST_BUILDUP),  &hkApplyResistBuildup,    reinterpret_cast<void**>(&oApplyResistBuildup));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_PROCESS_SPEFF_BUILDUP), &hkProcessSpEffectBuildup, reinterpret_cast<void**>(&oProcessSpEffectBuildup));

        // Free Spell & Incantation Casting hooks (Staffless / Sealless)
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_IS_VALID_CATALYST),     &hkIsValidCatalyst,       reinterpret_cast<void**>(&oIsValidCatalyst));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_CALC_SPELL_SCALING),    &hkCalcSpellScaling,      reinterpret_cast<void**>(&oCalcSpellScaling));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_GET_EQUIP_WEP_CAT),     &hkGetEquipWeaponCategory, reinterpret_cast<void**>(&oGetEquipWeaponCategory));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_PROCESS_MAGIC_INPUTS),  &hkProcessMagicInputs,    reinterpret_cast<void**>(&oProcessMagicInputs));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_GET_ACTION_DURATION),   &hkGetActionDuration,     reinterpret_cast<void**>(&oGetActionDuration));

        // Fly / Noclip & Walk-Up Camera-Pitch Flight hooks
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_CHR_CTRL_UPDATE),       &hkChrCtrlUpdate,         reinterpret_cast<void**>(&oChrCtrlUpdate));
        MH_CreateHook(reinterpret_cast<void*>(g_ModuleBase + RVA_PHYSICS_COMPUTE_VEL),   &hkComputeLinearVelocity, reinterpret_cast<void**>(&oComputeLinearVelocity));

        MH_EnableHook(MH_ALL_HOOKS);
    }

    // Launch background thread for animation speed, weight, and immortality synchronization
    CreateThread(nullptr, 0, SimulationSyncThread, nullptr, 0, nullptr);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_Immortal = false;
        g_FreeSpellCast = false;
        g_FlyNoclip = false;
        void* player = GetMainPlayer();
        if (player) {
            RestoreFlyStateOnChr(player, nullptr);
            void* mount = GetPlayerMount(player);
            if (mount) RestoreFlyStateOnChr(mount, nullptr);
        }
        SyncImmortalityFlags();
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
    }
    return TRUE;
}

# Elden Ring Runtime Instrumentation & Gameplay Sandbox

An offline, single-player C++20 runtime instrumentation and mechanics sandbox built for FromSoftware's proprietary engine (App 1.16 / Havok Physics). 

Rather than relying on external memory-polling loops that introduce frame jitter and race conditions, this library injects directly into the host process and interfaces with native simulation, combat, input, and physics pipelines via x86-64 inline detours.

> **Disclaimer:** This project is strictly intended for offline, single-player technical research, engine exploration, and gameplay experimentation. It contains no anti-cheat bypasses and is not designed for online play.

---

## Architectural Highlights

### 1. Native Combat & Hit-Resolution Pipeline
Instead of directly mutating entity health values—which bypasses game state triggers, rune/drop awards, and stagger thresholds—custom combat mechanics are routed through the engine's native hit-resolution pipeline:
* **Damage & Stance Interception:** Hooks `CSChrDamageModule` (`ProcessDamage` / `ProcessSpecialDamage`) to intercept `AttackData` payloads, scaling elemental, physical, and poise multipliers prior to native damage mitigation.
* **Native AoE Event Dispatch:** Reconstructs `AttackCalcInput` and `AttackData` structures on the main simulation thread, populates weapon attributes from the active character's loadout, validates hostility against the engine's 79×79 `TeamRelation` matrix, and dispatches hits via `ChrHit_ApplyAttack`.

### 2. Havok Physics & 3D Locomotion Integration
Implements collision-free 3D flight and camera-projected traversal directly through the engine's physics controller rather than manual coordinate teleportation:
* **Collision Layer Filtering:** Modifies `ChrCtrl` flags to transition Havok's `hkpCharacterProxy` into Layer 1 ghost mode, cleanly disabling static map, prop, and capsule collisions while preserving native movement states.
* **Camera-Pitch Velocity Projection:** Hooks `CSChrPhysicsModule::ComputeLinearVelocity` to read the active `ChrCam` basis vectors, projecting horizontal walk/sprint velocity onto the 3D look vector and writing aligned velocity vectors directly to the Havok proxy.

### 3. Input Manipulation & Action State Overrides
* **Catalyst-Agnostic Spell Dispatch:** Hooks `IsWeaponValidCatalystForMagic`, `CalcSpellScaling`, and `PadManipulator::ProcessMagicActionInputs` to inject action request bitmasks (`CSChrActionRequestModule`) and feed hold-duration timers (`GetActionDuration`) for charged and channeled spells without requiring a catalyst equipped.
* **State Machine & Equipment Load:** Overrides HKS `GetWeightType` queries and synchronizes `PlayerCommonParam` thresholds in memory to enforce light-roll animation states regardless of equipped weight.

### 4. Fault Tolerance & Lifecycle Management
* **SEH Memory Guards:** Wraps pointer dereferences across dynamic module hierarchies (`WorldChrMan` $\rightarrow$ `ChrIns` $\rightarrow$ `ChrModules`) in Win32 Structured Exception Handling (`__try` / `__except`) to prevent access violations during loading screens and area transitions.
* **Atomic Thread Synchronization:** Synchronizes background hotkey polling with the main game loop via `InterlockedExchange` and cleans up all active hooks and modified physics flags upon `DLL_PROCESS_DETACH`.

---

## Controls & Runtime Toggles

| Key | Action | Description |
| :--- | :--- | :--- |
| **`F2`** | Toggle Action Speed | Enables/disables animation speed multiplier (`CSChrBehaviorModule`). |
| **`F3`** | Speed Scope | Switches speed scaling between attack inputs only vs. all animations. |
| **`F4`** | Toggle Equip Load | Enforces Light Load state in HKS and `PlayerCommonParam`. |
| **`F5`** | Toggle State Guard | Enables HP floor clamping, fall-death interception, and status immunity. |
| **`F6`** | Toggle Free Casting | Enables unarmed and dedicated-key spell/incantation casting. |
| **`F7`** | Cycle AoE Radius | Cycles native proximity attack dispatch radius (`65m` $\rightarrow$ `120m` $\rightarrow$ `25m`). |
| **`F8`** | Toggle 3D Flight | Toggles Havok proxy noclip and camera-pitch 3D flight. |
| **`F9`** | Cycle Flight Speed | Cycles 3D locomotion velocity multiplier (`1.0x` $\rightarrow$ `2.5x` $\rightarrow$ `6.0x`). |
| **`V` / `Mouse 5`** | Cast Attuned Spell | Triggers attuned magic regardless of currently equipped armaments. |
| **`Z`** | Proximity Wave | Dispatches native weapon-scaled attacks to hostile entities in range. |
| **`PgUp` / `PgDn`** | Vertical Hover | Applies pure vertical velocity while 3D flight is active. |

---

## Tech Stack & Tooling

* **Language & Standard:** C++20 (`MSVC` / `x86-64`)
* **Hooking & OS APIs:** MinHook (inline trampoline hooking), Win32 API (`VirtualProtect`, `QueryPerformanceCounter`, SEH)
* **Reverse Engineering:** IDA Pro, Ghidra (static disassembly, struct layout reconstruction, ABI analysis)
* **Target Internals:** Havok Physics (`hkpCharacterProxy`), Havok Script (HKS), FromSoftware `WorldChrMan` / `CSChrModules`

---

## Build Instructions

1. **Dependencies:** Ensure [MinHook](https://github.com/TsudaKageyu/minhook) is linked in your build configuration (`MinHook.h` and `libMinHook.x64.lib`).
2. **Configuration:** Build as a **64-bit (`x64`) Dynamic-Link Library (`.dll`)** using MSVC with `/std:c++20` and asynchronous exception handling (`/EHa`) enabled for SEH support.
3. **Deployment:** Launch the target application in **offline mode** with anti-cheat disabled, then inject the compiled `.dll` into the running process.

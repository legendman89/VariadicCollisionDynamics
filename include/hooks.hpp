#pragma once

#include <array>

namespace Hook {

    // This allows the evaluator to read the contact's position and normal for step correction.
    struct StepEvaluation
    {
        StepEvaluation(RE::bhkCharacterController* a_controller, const RE::hkpRootCdPoint& a_contact) :
            controller(a_controller), contact(a_contact), previous(current)
        {
            current = this;
        }

        ~StepEvaluation() { current = previous; }

        StepEvaluation(const StepEvaluation&) = delete;

        StepEvaluation& operator=(const StepEvaluation&) = delete;

        const RE::bhkCharacterController* controller;

        const RE::hkpRootCdPoint& contact;

        const StepEvaluation* previous;

        static inline thread_local const StepEvaluation* current{};
    };

    struct NativeStepPosition
    {
        using PositionFunction = void(const RE::bhkCharacterController*, RE::hkVector4&, bool);

        // Address Library IDs for SE and AE, followed by the VR offset.
        static constexpr REL::VariantID kProcessConstraints{ 77244, 79130, 0xE44090 };
        static constexpr REL::VariantID kProcessActualPoints{ 77306, 79186, 0xE466A0 };
        static constexpr REL::VariantID kEvaluateStep{ 76467, 78310, 0xE17C10 };
        static constexpr size_t kPositionSlot = 2;
        static constexpr size_t kTrampolineSize = 14;  // SKSE indirect jump and target pointer
        static constexpr std::array<uint8_t, 3> kPositionCall{ 0xFF, 0x50, kPositionSlot * sizeof(void*) };  // GetPositionImpl via the controller vtable

        static bool EvaluateStep(RE::bhkCharacterController* a_controller, const RE::hkpRootCdPoint& a_contact);

        static void GetPosition(const RE::bhkCharacterController* a_controller, RE::hkVector4& a_position, bool a_applyCenterOffset);

        static void GetRigidBodyPosition(const RE::bhkCharacterController* a_controller, RE::hkVector4& a_position, bool a_applyCenterOffset);

        static void Install();

        static inline bool IsSupported(const REL::Version& a_version)
        {
            return a_version == SKSE::RUNTIME_SSE_1_5_97 || a_version == SKSE::RUNTIME_VR_1_4_15 ||
                   a_version == SKSE::RUNTIME_SSE_1_6_640 || a_version == SKSE::RUNTIME_SSE_1_6_1170 ||
                   a_version == SKSE::RUNTIME_SSE_1_6_1179 || a_version == SKSE::RUNTIME_SSE_1_7_104;
        }

        static inline const RE::hkpRootCdPoint* GetStepContact(const RE::bhkCharacterController* a_controller, bool a_applyCenterOffset, const void* a_returnAddress)
        {
            if (!a_applyCenterOffset || reinterpret_cast<uintptr_t>(a_returnAddress) != positionReturnAddress) {
                return nullptr;
            }

            const auto* evaluation = StepEvaluation::current;
            return evaluation && evaluation->controller == a_controller ? &evaluation->contact : nullptr;
        }

        static inline REL::Relocation<decltype(EvaluateStep)> evaluateStep;
        static inline REL::Relocation<PositionFunction> getPosition, getRigidBodyPosition;
        static inline uintptr_t positionReturnAddress{};
    };

    struct PlayerUpdate {

        static void thunk(RE::PlayerCharacter* player, float delta);

        static inline REL::Relocation<decltype(thunk)> func;

        static void Install();
    };

    struct SneakHandlerProcessButton {

        static void thunk(
            RE::SneakHandler* a_this,
            RE::ButtonEvent* a_event,
            RE::PlayerControlsData* a_data);

        static inline REL::Relocation<decltype(thunk)> func;

        static void Install();
    };

    struct MenuTopicManagerHook
    {
        static void Install();

        static RE::BSEventNotifyControl ProcessMenuOpenCloseEvent(
            RE::MenuTopicManager* a_this,
            const RE::MenuOpenCloseEvent* a_event,
            RE::BSTEventSource<RE::MenuOpenCloseEvent>* a_eventSource);

        static inline REL::Relocation<decltype(ProcessMenuOpenCloseEvent)> func;
    };

    struct ThirdPersonState_SetRotation
    {
        static void thunk(
            RE::ThirdPersonState* a_state,
            float* rotation,
            bool a_flag,
            bool a_someFlag
        );

        static inline REL::Relocation<decltype(thunk)*> func;
        static void Install();
    };


    struct CameraLinearCastHook
    {
        static void thunk(
            std::int64_t* param_1,   // unk120 phantom wrapper
            std::int64_t* param_2,   // bhkWorld
            float* param_3,   // TARGET pos - phantom moves here
            float* param_4,   // CURRENT pos - linear cast starts here  
            float* param_5,   // output
            std::uint64_t* param_6,   // hit actor
            float          param_7    // radius
        );

        static inline REL::Relocation<decltype(thunk)*> func;

        static void Install();
    };

    struct CollisionFilterHook
    {
        static void Install();
       
        static bool playerFilter(RE::bhkCollisionFilter* filter, RE::CFilter filterA, RE::CFilter filterB);

        static inline REL::Relocation<decltype(playerFilter)> playerFunc;
    };

    struct CollidableFilterHook
    {
        static uint8_t* thunk(const RE::hkpCollidableCollidableFilter* a_this, uint8_t* a_result, const RE::hkpCollidable& a_collidableA, const RE::hkpCollidable& a_collidableB);

        static inline REL::Relocation<decltype(thunk)> func;

        static void Install();
    };

    struct MeleeHitHookSE
    {
        static void func(RE::Character* a_aggressor, RE::Actor* a_victim, int64_t a3, char a4);

        static inline REL::Relocation<decltype(func)> originalFunc;

        static void Install();
    };

    struct MeleeHitHookAE
    {
        using HitFunction = void(RE::Actor*, RE::Actor*, int64_t, char);

        static void func(RE::Actor* a_aggressor, RE::Actor* a_victim, int64_t a3, char a4);

        static inline HitFunction* originalFunc = nullptr;

        static void Install();
    };

    struct AdmitAnimationHook
    {
        using AdmitAnimation = bool(void*, RE::BGSActionData*);

        static inline REL::Relocation<AdmitAnimation> originalFunc;

        static bool thunk(void* a_manager, RE::BGSActionData* a_data);

        static void Install();
    };

    void Install();

}

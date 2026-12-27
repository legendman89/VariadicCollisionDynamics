#pragma once

#include "helper.hpp"
#include "settings.hpp"

#include <chrono>

namespace PoseFixes {

    inline constexpr auto kPoseFixApplyDebounce = std::chrono::milliseconds(250);
    inline constexpr RE::FormID kSitCrossLeggedMarker = 0x000C4EFD;
    inline constexpr RE::FormID kSitCrossLeggedMarkerNoSandbox = 0x00108D3C;

    struct SittingIdles
    {
        bool Matches(std::string_view a_name) const;

        const RE::TESIdleForm* current{ nullptr };
        const RE::TESIdleForm* furniture{ nullptr };
    };

    VCD::PoseFlags GetPoseFlags(const RE::Actor* a_actor);

    #define FOREACH_SLIDING_VAR(VAR) \
        VAR(bSliding) \
        VAR(SkyParkourSliding)

    struct PoseFixApplyState
    {
        bool pending{ false };
        bool afterRelease{ false };
        bool playerPending{ false };
        bool npcPending{ false };
        std::chrono::steady_clock::time_point applyAt{};
    };

    inline PoseFixApplyState& GetPoseFixApplyState()
    {
        static PoseFixApplyState state{};
        return state;
    }

    inline bool IsSittingFurnitureName(const char* a_name)
    {
        if (!a_name || a_name[0] == '\0') {
            return false;
        }

        const std::string_view name(a_name);
        return VCD::ContainsInsensitive(name, "bench") ||
            VCD::ContainsInsensitive(name, "chair") ||
            VCD::ContainsInsensitive(name, "stool") ||
            VCD::ContainsInsensitive(name, "throne") ||
            VCD::ContainsInsensitive(name, "ferry seat") ||
            VCD::ContainsInsensitive(name, "grindstone") ||
            VCD::ContainsInsensitive(name, "tanning rack");
    }

    inline bool IsGrindstoneFurnitureName(const char* a_name)
    {
        return a_name && VCD::ContainsInsensitive(a_name, "grindstone");
    }

    inline SittingIdles GetSittingIdles(const RE::Actor& a_actor)
    {
        const auto* high = a_actor.GetHighProcess();
        const auto* middleHigh = a_actor.GetMiddleHighProcess();
        return { high ? high->currentProcessIdle : nullptr, middleHigh ? middleHigh->furnitureIdle : nullptr };
    }

    inline const char* IdleEditorID(const RE::TESIdleForm* a_idle)
    {
        const auto* id = a_idle ? a_idle->GetFormEditorID() : nullptr;
        return id ? id : "";
    }

    inline const char* IdleEventName(const RE::TESIdleForm* a_idle)
    {
        const auto* name = a_idle ? a_idle->animEventName.c_str() : nullptr;
        return name ? name : "";
    }

    inline bool SittingIdles::Matches(std::string_view a_name) const
    {
        for (const auto* idle : { current, furniture }) {
            if (idle && (VCD::ContainsInsensitive(IdleEditorID(idle), a_name) || VCD::ContainsInsensitive(IdleEventName(idle), a_name))) {
                return true;
            }
        }

        return false;
    }

    inline bool IsFloorSitting(const SittingIdles& a_idles, bool a_sitting, RE::FormID a_seatedMarker)
    {
        // The occupied marker can outlast the cross-legged entry idle.
        const bool floorMarker = a_seatedMarker == kSitCrossLeggedMarker || a_seatedMarker == kSitCrossLeggedMarkerNoSandbox;
        const bool floorPose = a_sitting ?
            floorMarker || a_idles.Matches("ChildSitOnKnees") || a_idles.Matches("IdleSitCrossLeggedEnter") :
            a_idles.Matches("ChildSitOnKneesEnter") || a_idles.Matches("IdleChildSitOnKnees");
        return floorPose && !a_idles.Matches("ChildSitOnKneesExit") && !a_idles.Matches("IdleSitCrossLeggedExit") && !a_idles.Matches("IdleChairExitStart");
    }

    inline bool IsSliding(const RE::Actor* a_actor)
    {
        if (!a_actor) 
            return false;

#define DECLARE_SLIDING_VARS(VAR) \
    bool is_ ## VAR = false; \
    const bool got_## VAR = a_actor->GetGraphVariableBool(# VAR, is_ ## VAR);

#define CHECK_SLIDING_VARS(VAR) (got_## VAR && is_ ## VAR) ||

        FOREACH_SLIDING_VAR(DECLARE_SLIDING_VARS)
        
        return (FOREACH_SLIDING_VAR(CHECK_SLIDING_VARS) false);

#undef DECLARE_SLIDING_VARS
#undef CHECK_SLIDING_VARS
    }

    inline float GetSittingScale(const RE::Actor* a_actor, const VCD::PoseFlags& a_poseFlags)
    {
        const auto& settings = Settings::GetSettings();
        if (a_poseFlags.isGrindstone) {
            return settings.grindstoneSittingScale;
        }

        return a_actor == RE::PlayerCharacter::GetSingleton() ? settings.playerSittingScale : settings.npcSittingScale;
    }

    inline float GetPlayerCrouchScale(const VCD::PoseFlags& a_poseFlags)
    {
        const auto& settings = Settings::GetSettings();
        return a_poseFlags.isSliding ? settings.playerSlidingScale : settings.playerSneakingScale;
    }

    inline bool IsReallySitting(const RE::Actor* a_actor)
    {
        return GetPoseFlags(a_actor).isSitting;
    }

	inline VCD::PoseFlags PlayerPose(const RE::Actor* a_actor)
	{
		const auto& settings = Settings::GetSettings();
		auto poseFlags = GetPoseFlags(a_actor);
		if (!settings.fixPlayerSitting) {
			poseFlags.isSitting = false;
			poseFlags.isFloorSitting = false;
			poseFlags.isLedgeSitting = false;
			poseFlags.isGrindstone = false;
		}
		poseFlags.isSneaking = settings.fixPlayerSneaking && poseFlags.isSneaking;
		poseFlags.isSliding = settings.fixPlayerSliding && IsSliding(a_actor);
		return poseFlags;
	}

	inline VCD::PoseFlags NPCPose(const RE::Actor* a_actor)
	{
		const auto& settings = Settings::GetSettings();
		auto poseFlags = GetPoseFlags(a_actor);
		if (!settings.fixNPCSitting) {
			poseFlags.isSitting = false;
			poseFlags.isFloorSitting = false;
			poseFlags.isLedgeSitting = false;
			poseFlags.isGrindstone = false;
		}
		poseFlags.isSneaking = settings.enableNPCDynamics && settings.fixNPCSneaking && poseFlags.isSneaking;
		return poseFlags;
	}

}

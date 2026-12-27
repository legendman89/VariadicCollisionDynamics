#include "posefixes.hpp"

namespace PoseFixes {

    VCD::PoseFlags GetPoseFlags(const RE::Actor* a_actor)
    {
        VCD::PoseFlags pose{};
        if (!a_actor) {
            return pose;
        }

        pose.isSneaking = a_actor->IsSneaking();
        const auto* state = a_actor->AsActorState();
        if (!state) {
            return pose;
        }

        const auto idles = GetSittingIdles(*a_actor);
        const bool sitting = state->IsSitting();
        RE::FormID seatedMarker{};
        if (sitting) {
            const auto* name = VCD::GetOccupiedFurnitureName(a_actor);
            pose.isGrindstone = IsGrindstoneFurnitureName(name);

            // Gort's unnamed Skyrim.esm seat marker has no runtime idle record.
            const auto furniture = a_actor->GetOccupiedFurniture().get();
            const auto* base = furniture ? furniture->GetBaseObject() : nullptr;
            const auto marker = base ? base->GetFormID() : 0;
            pose.isLedgeSitting = marker == 0x000C4827 || idles.Matches("IdleSitLedgeEnter");
            pose.isSitting = pose.isLedgeSitting || IsSittingFurnitureName(name);

            // IsSitting() also includes actors who have already requested to stand.
            if (state->GetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSitting) {
                seatedMarker = marker;
            }
        }

        // Only a specific kneeling idle can override the normal state for a stationary NPC.
        const bool normalNPC = !a_actor->IsPlayerRef() && state->GetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal;
        if (!pose.isSitting && (sitting || normalNPC) && IsFloorSitting(idles, sitting, seatedMarker) && (!normalNPC || !a_actor->IsMoving())) {
            pose.isFloorSitting = true;
            pose.isSitting = true;
        }

        return pose;
    }

}

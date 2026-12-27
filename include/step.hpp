#pragma once

#include "plugin.hpp"

#include <mutex>
#include <shared_mutex>
#include <unordered_map>

namespace Step
{

	inline constexpr float kMinimumStepContactNormalZ = 0.25F;
	inline constexpr float kMaximumStepContactNormalZ = 0.7F;

	struct PlayerStepCenter
	{
		std::mutex mutex;
		const RE::bhkCharacterController* controller{ nullptr };
		const RE::hkpShapePhantom* phantom{ nullptr };
		const RE::hkpShape* convex{ nullptr };
		float side{ 0.0F }, forward{ 0.0F };
	};

	struct NPCStepCenter
	{
		const RE::hkpRigidBody* body{ nullptr };
		const RE::hkpShape* convex{ nullptr };
		RE::FormID formID{ 0 };
		uint32_t bodyID{ 0 };
		float side{ 0.0F }, forward{ 0.0F };
	};

	struct NPCStepCache
	{
		std::shared_mutex mutex;
		std::unordered_map<const RE::bhkCharacterController*, NPCStepCenter> centers;
	};

	inline NPCStepCache& GetNPCStepCache()
	{
		static NPCStepCache cache{};
		return cache;
	}

	inline void ClearNPCCenters()
	{
		auto& cache = GetNPCStepCache();
		std::unique_lock lock(cache.mutex);
		cache.centers.clear();
	}

	inline void ClearNPCCenter(RE::FormID a_formID, const RE::bhkCharacterController* a_controller)
	{
		auto& cache = GetNPCStepCache();
		std::unique_lock lock(cache.mutex);
		const auto it = cache.centers.find(a_controller);
		if (it != cache.centers.end() && it->second.formID == a_formID) {
			cache.centers.erase(it);
		}
	}

	inline PlayerStepCenter& GetPlayerStepCenter()
	{
		static PlayerStepCenter center{};
		return center;
	}

	inline bool IsStaticStepSurface(const RE::hkpCollidable* a_collidable)
	{
		return a_collidable && a_collidable->GetCollisionLayer() == RE::COL_LAYER::kStatic;
	}

	void SetPlayerCenter(RE::bhkCharacterController* a_controller, const RE::hkpShape* a_convex, float a_side, float a_forward);

	void SetNPCCenter(RE::FormID a_formID, RE::bhkCharacterController* a_controller, const RE::hkpShape* a_convex, float a_side, float a_forward);

	bool NeedsCorrection(const RE::hkVector4& a_position, const RE::hkpRootCdPoint& a_contact, RE::hkpWorldObject::BroadPhaseType a_type);

	bool IsNPCConvexContact(const RE::hkpRootCdPoint& a_contact, const NPCStepCenter& a_center);

	void ApplyOffset(RE::hkVector4& a_position, const RE::hkContactPoint& a_contact, const RE::hkRotation& a_rotation, float a_side, float a_forward);

	void AdjustPosition(const RE::bhkCharacterController* a_controller, RE::hkVector4& a_position, const RE::hkpRootCdPoint& a_contact);

	void AdjustNPCPosition(const RE::bhkCharacterController* a_controller, RE::hkVector4& a_position, const RE::hkpRootCdPoint& a_contact);

	inline void ClearPlayerCenter()
	{
		SetPlayerCenter(nullptr, nullptr, 0.0F, 0.0F);
	}
}

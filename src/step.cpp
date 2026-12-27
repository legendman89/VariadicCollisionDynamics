#include "step.hpp"

#include <cmath>

void Step::SetPlayerCenter(RE::bhkCharacterController* a_controller, const RE::hkpShape* a_convex, float a_side, float a_forward)
{
	// Only track a successful player rebuild that moved the convex behind its native center.
	const auto* controller = a_controller && a_forward < 0.0F ? skyrim_cast<RE::bhkCharProxyController*>(a_controller) : nullptr;
	const auto* proxy = controller ? controller->GetCharacterProxy() : nullptr;
	auto& center = GetPlayerStepCenter();

	std::lock_guard lock(center.mutex);
	center.controller = proxy ? a_controller : nullptr;
	center.phantom = proxy ? proxy->shapePhantom : nullptr;
	center.convex = proxy ? a_convex : nullptr;
	center.side = a_side;
	center.forward = a_forward;
}

void Step::SetNPCCenter(RE::FormID a_formID, RE::bhkCharacterController* a_controller, const RE::hkpShape* a_convex, float a_side, float a_forward)
{
	// Resolve the body during the rebuild, never through an actor lookup in the physics callback.
	const auto* controller = a_controller && a_forward < 0.0F ? skyrim_cast<RE::bhkCharRigidBodyController*>(a_controller) : nullptr;
	const auto* body = controller ? controller->GetRigidBody() : nullptr;
	auto& cache = GetNPCStepCache();

	std::unique_lock lock(cache.mutex);
	if (!body || !a_convex) {
		cache.centers.erase(a_controller);
		return;
	}

	auto& center = cache.centers[a_controller];
	center.body = body;
	center.convex = a_convex;
	center.formID = a_formID;
	center.bodyID = body->uid;
	center.side = a_side;
	center.forward = a_forward;
}

// Skyrim native step evaluation was identified via Ghidra.
bool Step::NeedsCorrection(const RE::hkVector4& a_position, const RE::hkpRootCdPoint& a_contact, RE::hkpWorldObject::BroadPhaseType a_type)
{
	// Only consider static ledges within the player tested range of contact normals.
	const auto* self = a_contact.rootCollidableA;
	const auto& normal = a_contact.contact.separatingNormal;
	const auto normalZ = normal.quad.m128_f32[2];
	if (!self || self->broadPhaseHandle.type != static_cast<int8_t>(a_type) ||
		!IsStaticStepSurface(a_contact.rootCollidableB) || !(normalZ >= kMinimumStepContactNormalZ && normalZ < kMaximumStepContactNormalZ)) {
		return false;
	}

	// If Skyrim already sees the contact on the approach side, leave its calculation alone.
	const auto& point = a_contact.contact.position.quad;
	const auto& position = a_position.quad;
	const auto dot = (position.m128_f32[0] - point.m128_f32[0]) * normal.quad.m128_f32[0] +
					 (position.m128_f32[1] - point.m128_f32[1]) * normal.quad.m128_f32[1];
	return dot < 0.0F;
}

// The player controller uses a shape phantom for collision detection.
void Step::AdjustPosition(const RE::bhkCharacterController* a_controller, RE::hkVector4& a_position, const RE::hkpRootCdPoint& a_contact)
{
	if (!NeedsCorrection(a_position, a_contact, RE::hkpWorldObject::BroadPhaseType::kPhantom)) {
		return;
	}

	const auto* self = a_contact.rootCollidableA;
	auto& center = GetPlayerStepCenter();
	std::unique_lock lock(center.mutex, std::try_to_lock);
	if (!lock.owns_lock() || center.controller != a_controller || !center.phantom || self->GetOwner() != center.phantom || !center.convex) {
		return;
	}
	const auto* root = self->GetShape();
	if (!root || root->type != RE::hkpShapeType::kList) {
		return;
	}
	const auto* list = static_cast<const RE::hkpListShape*>(root);
	
	// Only the convex was active in the verified two-child layout. An active bumper makes the source ambiguous.
	if (list->childInfo.size() != 2 || !list->childInfo.data() || (list->enabledChildren[0] & 3U) != 1U || list->childInfo[0].shape != center.convex) {
		return;
	}

	ApplyOffset(a_position, a_contact.contact, center.phantom->motionState.transform.rotation, center.side, center.forward);
}

bool Step::IsNPCConvexContact(const RE::hkpRootCdPoint& a_contact, const NPCStepCenter& a_center)
{
	// ProcessActualPoints puts the character on side A, even when Havok supplied it on side B.
	const auto* self = a_contact.rootCollidableA;
	if (!self || !a_center.body || self->GetOwner() != a_center.body || !a_center.convex || a_center.body->uid != a_center.bodyID) {
		return false;
	}

	const auto* root = self->GetShape();
	if (root == a_center.convex) {
		return true;
	}

	if (!root || root->type != RE::hkpShapeType::kList) {
		return false;
	}

	// A missing shape key is safe only when the rebuilt convex is the sole enabled child.
	const auto* list = static_cast<const RE::hkpListShape*>(root);
	if (list->childInfo.size() != 2 || !list->childInfo.data() || list->childInfo[0].shape != a_center.convex) {
		return false;
	}
	const auto enabled = list->enabledChildren[0] & 3U;
	return (enabled & 1U) && (a_contact.shapeKeyA == 0 || (a_contact.shapeKeyA == RE::HK_INVALID_SHAPE_KEY && enabled == 1U));
}

void Step::AdjustNPCPosition(const RE::bhkCharacterController* a_controller, RE::hkVector4& a_position, const RE::hkpRootCdPoint& a_contact)
{
	if (!NeedsCorrection(a_position, a_contact, RE::hkpWorldObject::BroadPhaseType::kEntity)) {
		return;
	}

	// Never block a physics worker on a rebuild or another actor step evaluation.
	auto& cache = GetNPCStepCache();
	std::shared_lock lock(cache.mutex, std::try_to_lock);
	if (!lock.owns_lock()) {
		return;
	}
	const auto it = cache.centers.find(a_controller);
	if (it == cache.centers.end() || !IsNPCConvexContact(a_contact, it->second)) {
		return;
	}

	// Read the live contact body only after matching the owner and rebuilt shape.
	const auto& center = it->second;
	ApplyOffset(a_position, a_contact.contact, center.body->motion.motionState.transform.rotation, center.side, center.forward);
}

void Step::ApplyOffset(RE::hkVector4& a_position, const RE::hkContactPoint& a_contact, const RE::hkRotation& a_rotation, float a_side, float a_forward)
{
	// Rotate the rebuild displacement in Havok units. Change only the evaluator local X/Y.
	auto& position = a_position.quad;
	const auto& point = a_contact.position.quad;
	const auto& normal = a_contact.separatingNormal;
	const auto dx = a_rotation.col0.quad.m128_f32[0] * a_side + a_rotation.col1.quad.m128_f32[0] * a_forward;
	const auto dy = a_rotation.col0.quad.m128_f32[1] * a_side + a_rotation.col1.quad.m128_f32[1] * a_forward;
	const auto x = position.m128_f32[0] + dx;
	const auto y = position.m128_f32[1] + dy;
	const auto corrected = (x - point.m128_f32[0]) * normal.quad.m128_f32[0] + (y - point.m128_f32[1]) * normal.quad.m128_f32[1];
	if (std::isfinite(corrected) && corrected > 0.0F) {
		position.m128_f32[0] = x;
		position.m128_f32[1] = y;
	}
}

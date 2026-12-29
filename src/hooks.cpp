#include "step.hpp"
#include "draw.hpp"
#include "hooks.hpp"
#include "helper.hpp"
#include "logger.hpp"
#include "manager.hpp"
#include "dynamics.hpp"
#include "settings.hpp"
#include "raycast.hpp"
#include "posefixes.hpp"
#include "collision_layers.hpp"
#include "precision.hpp"

#include <CLibUtilsQTR/DrawDebug.hpp>
#include <CLibUtilsQTR/Hooks.hpp>
#include <array>
#include <cmath>
#include <cstring>
#include <intrin.h>
#include <utility>

using namespace Hook; 
using namespace DebugAPI_IMPL;

bool NativeStepPosition::EvaluateStep(RE::bhkCharacterController* a_controller, const RE::hkpRootCdPoint& a_contact)
{
	const StepEvaluation evaluation(a_controller, a_contact);
	return evaluateStep(a_controller, a_contact);
}

void NativeStepPosition::GetPosition(const RE::bhkCharacterController* a_controller, RE::hkVector4& a_position, bool a_applyCenterOffset)
{
	// Preserve the original position for every caller except the evaluator own center read.
	getPosition(a_controller, a_position, a_applyCenterOffset);
	if (const auto* contact = GetStepContact(a_controller, a_applyCenterOffset, _ReturnAddress())) {
		Step::AdjustPosition(a_controller, a_position, *contact);
	}
}

void NativeStepPosition::GetRigidBodyPosition(const RE::bhkCharacterController* a_controller, RE::hkVector4& a_position, bool a_applyCenterOffset)
{
	getRigidBodyPosition(a_controller, a_position, a_applyCenterOffset);
	if (const auto* contact = GetStepContact(a_controller, a_applyCenterOffset, _ReturnAddress())) {
		Step::AdjustNPCPosition(a_controller, a_position, *contact);
	}
}

void NativeStepPosition::Install()
{
	const auto version = REL::Module::get().version();
	if (!IsSupported(version)) {
		logger::info("Step hooks disabled: unsupported runtime {}.", version.string("."));
		return;
	}

	// SE and VR share the first layout. AE (including GOG 1.6.1179) uses the second.
	evaluateStep = kEvaluateStep;
	const auto positionCall = evaluateStep.address() + REL::Relocate(0x12F, 0x126);
	if (!REL::verify_code(positionCall, kPositionCall)) {
		logger::warn("Step hooks skipped: unexpected position call in the step evaluator.");
		return;
	}

	auto& trampoline = SKSE::GetTrampoline();
	if (trampoline.free_size() < kTrampolineSize) {
		logger::warn("Step hooks skipped: insufficient trampoline space.");
		return;
	}

	// Both calls share one trampoline. The controller base is secondary only on the proxy.
	positionReturnAddress = positionCall + kPositionCall.size();

	const auto playerCall = kProcessConstraints.address() + REL::Relocate(0x56B, 0x545);
	const auto npcCall = kProcessActualPoints.address() + REL::Relocate(0x353, 0x367);

	trampoline.write_call<5>(playerCall, EvaluateStep);
	getPosition = REL::Relocation<uintptr_t>(RE::bhkCharProxyController::VTABLE[1]).write_vfunc(kPositionSlot, GetPosition);
	logger::info("Player step hooks installed.");

	trampoline.write_call<5>(npcCall, EvaluateStep);
	getRigidBodyPosition = REL::Relocation<uintptr_t>(RE::bhkCharRigidBodyController::VTABLE[0]).write_vfunc(kPositionSlot, GetRigidBodyPosition);
	logger::info("NPC rigid-body step hooks installed.");
}

void PlayerUpdate::thunk(RE::PlayerCharacter* player, float delta) {

	func(player, delta);

	if (!player) {
		logger::warn("Player is null, cannot update.");
		return;
	}

	static bool initialized = false;

	if (!initialized) {
		initialized = true;

		const auto playerIsSneaking = player->IsSneaking();

		logger::info("player is sneaking on startup = {}", playerIsSneaking);

		//set playerIsSneaking when first loaded
		if (playerIsSneaking && Settings::GetSettings().fixPlayerSneaking) {
			auto& manager = VCD::Manager::GetSingleton();
			manager.FixSneakingPose(player, PoseFixes::PlayerPose(player), false);
		}
	}


	Dynamics::Update(player);

	Dynamics::UpdateNPCs(player);

	if (!Draw::IsSupported()) {
		return;
	}

	const auto& settings = Settings::GetSettings();
	if (settings.drawCollision || settings.drawNearbyActors) {
		DebugAPI::GetSingleton()->LinesToDraw.clear();
	}

	if (settings.drawCollision) {
		Draw::DrawPlayerBumper();
	}

	if (settings.drawNearbyActors) {
		Draw::DrawNearbyActorBumpers();
	}

	if (settings.drawCameraCollision) {
		Draw::DrawCameraBumper(); 
	}

	if (settings.drawCollision || settings.drawNearbyActors || settings.drawCameraCollision) {
		DebugAPI::GetSingleton()->Update();
	}
}

void PlayerUpdate::Install()
{
	func = REL::Relocation<std::uintptr_t>(RE::PlayerCharacter::VTABLE[0]).write_vfunc(REL::Relocate(0xAD,0xAD,0xAF), thunk);
	logger::info("Player update hook installed.");
}

void SneakHandlerProcessButton::thunk(
	RE::SneakHandler* a_this,
	RE::ButtonEvent* a_event,
	RE::PlayerControlsData* a_data)
{

	if (!a_this || !a_event || !a_data)
		return func(a_this, a_event, a_data);

	if (!Settings::GetSettings().fixPlayerSneaking) {
		return func(a_this, a_event, a_data);
	}

	auto* player = RE::PlayerCharacter::GetSingleton();
	if (!player) return func(a_this, a_event, a_data);

	auto& manager = VCD::Manager::GetSingleton();
	if (player->IsSneaking()) {
		auto standingHeight = manager.GetStandingCapsuleHeight(player);
		if (standingHeight <= 0.0F) {
			standingHeight = player->GetHeight();
		}

		if (!Raycast::canStandUp(standingHeight)) {
			return;
		}
	}

	// isUp() called only once per sneak key press
	if (a_event->IsUp()) {
	
		// let game process button first so isSneaking() returns valid state
		func(a_this, a_event, a_data);

		const bool gameIsSneaking = player->IsSneaking();

		logger::info("ProcessButton fired, gameIsSneaking={}", gameIsSneaking);

		const auto poseFlags = PoseFixes::PlayerPose(player);
		if (gameIsSneaking) {
			logger::info("player is sneaking, shrinking collision");
		}
		else {
			logger::info("player stood up, restoring collision");
		}
		manager.FixSneakingPose(player, poseFlags, false);

		return; // already called func above
	}

	return func(a_this, a_event, a_data);
}

void SneakHandlerProcessButton::Install()
{
	if (VCD::IsDynamicCollisionAdjustmentInstalled()) {
        logger::info("DynamicCollisionAdjustment detected; sneak hook disabled.");
        return;
    }
	
	// AE 1.7.99 added MotionGesture and Sixaxis handlers before ProcessButton.
	const auto processButtonOffset = REL::Module::IsAtLeast(SKSE::RUNTIME_SSE_1_7_99) ? 0x06 : 0x04;
	func = REL::Relocation<std::uintptr_t>(RE::SneakHandler::VTABLE[0]).write_vfunc(processButtonOffset, thunk);
	logger::info("Process sneak button hook installed");
}

// Called on dialogue menu open and close.
RE::BSEventNotifyControl MenuTopicManagerHook::ProcessMenuOpenCloseEvent(
	RE::MenuTopicManager* a_this,
	const RE::MenuOpenCloseEvent* a_event,
	RE::BSTEventSource<RE::MenuOpenCloseEvent>* a_eventSource)
{
	if (!a_this || !a_event ||
		a_event->menuName != RE::DialogueMenu::MENU_NAME) return func(a_this, a_event, a_eventSource);

	if (!Settings::GetSettings().enableCameraDynamics) {
		return func(a_this, a_event, a_eventSource);
	}

	if (a_event->opening) {
		Dynamics::ApplyCameraPreset(VCD::Preset::kCameraDialogue); 
	}

	// menu closed
	else {

		auto player = RE::PlayerCharacter::GetSingleton(); 
		if (!player) {
			return func(a_this, a_event, a_eventSource);
		}

		auto* cell = player->GetParentCell();
		if (!cell) {
			return func(a_this, a_event, a_eventSource);
		}
		// put correct camrea preset back after convo ended
		auto cameraPreset = Dynamics::GetCellCameraPreset(cell);

		Dynamics::ApplyCameraPreset(cameraPreset);
	}
	
	return func(a_this, a_event, a_eventSource);
}

void MenuTopicManagerHook::Install()
{
	REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_MenuTopicManager[0] };

	func = vtbl.write_vfunc(1, ProcessMenuOpenCloseEvent);

	logger::info("Installed MenuTopicManager MenuOpenCloseEvent hook");
}

// Thirdperson state inlines a function to set camera phantom position inside itself
// so hooking this func works to reach that inlined func allows us to decouple camera pos from collision
void ThirdPersonState_SetRotation::thunk(
	RE::ThirdPersonState* a_state,
	float* rotation,
	bool a_flag,
	bool a_someFlag)
{
	func(a_state, rotation, a_flag, a_someFlag);

	if (!a_state) return;

	auto* playerCamera = RE::PlayerCamera::GetSingleton();
	if (!playerCamera) return;

	auto& cameraRTD = playerCamera->GetRuntimeData();
	if (!cameraRTD.unk120) return;

	auto* phantom = cameraRTD.unk120->unk00.get();
	if (!phantom) return;

	auto manager = VCD::Manager::GetSingleton();
	auto hkpPhantom = manager.GetCameraSimpleShapePhantom(phantom);
	if (!hkpPhantom) return;

	auto& translation = hkpPhantom->motionState.transform.translation;
	float worldScale = RE::bhkWorld::GetWorldScale();
	const auto& cameraCollision = VCD::GetCameraCollisionState();

	float yaw = playerCamera->GetRuntimeData2().yaw;

	// Calculate forward and right vectors in world space
	float forwardX = std::sin(yaw);
	float forwardY = std::cos(yaw);
	float rightX = std::cos(yaw);
	float rightY = -std::sin(yaw);

	// Transform local offsets to world space
	float worldOffsetX =
		(rightX * cameraCollision.positionX) +
		(forwardX * cameraCollision.positionY);

	float worldOffsetY =
		(rightY * cameraCollision.positionX) +
		(forwardY * cameraCollision.positionY);

	// Apply the transformed offset
	translation.quad.m128_f32[0] += worldOffsetX * worldScale;
	translation.quad.m128_f32[1] += worldOffsetY * worldScale;
}

void ThirdPersonState_SetRotation::Install()
{
	auto& trampoline = SKSE::GetTrampoline();

	// IDA / Ghidra Address [AE 1408e8640 REL: 50911]

	std::array targets{
		std::make_pair(
			RELOCATION_ID(49960, 50896),  // AE 1408E7810 SE 14084F490
			REL::VariantOffset{ 0x144, 0x1E8, 0x147 }  // Offset to the CALL instruction
		),
		std::make_pair(
			RELOCATION_ID(49966, 50902),  // AE sub_1408E7C50 SE 14084f830  ThirdPersonState::ResetFreeRotation() 
			REL::VariantOffset{ 0x5B, 0x5B, 0x5B }  // Offset to the CALL instruction
		)
	};

	for (auto& [id, offset] : targets) {
		REL::Relocation<std::uintptr_t> target(id, offset);
		func = trampoline.write_call<5>(target.address(), thunk);
	}

	logger::info("ThirdPersonState_SetRotation hook installed");
}

// allows us to decouple camera position from collision for first person camera 
void CameraLinearCastHook::thunk(
	std::int64_t* param_1,   // unk120 phantom wrapper
	std::int64_t* param_2,   // bhkWorld
	float* param_3,          // TARGET pos - phantom moves here
	float* param_4,          // CURRENT pos - linear cast starts here
	float* param_5,          // output
	std::uint64_t* param_6,  // tesobject refr
	float          param_7   // radius
)
{
	auto* playerCamera = RE::PlayerCamera::GetSingleton();
	if (!playerCamera) return	func(
		param_1,
		param_2,
		param_3,
		param_4,
		param_5,
		param_6,
		param_7
	);

	auto& cameraRTD = playerCamera->GetRuntimeData();
	if (!cameraRTD.unk120) return	func(
		param_1,
		param_2,
		param_3,
		param_4,
		param_5,
		param_6,
		param_7
	);

	auto* phantom = cameraRTD.unk120->unk00.get();
	if (!phantom) return 	func(
		param_1,
		param_2,
		param_3,
		param_4,
		param_5,
		param_6,
		param_7
	);

	auto manager = VCD::Manager::GetSingleton();
	auto hkpPhantom = manager.GetCameraSimpleShapePhantom(phantom);
	if (!hkpPhantom) return 	func(
		param_1,
		param_2,
		param_3,
		param_4,
		param_5,
		param_6,
		param_7
	);

	auto* player = RE::PlayerCharacter::GetSingleton();
	if (player) {
		float yaw = playerCamera->GetRuntimeData2().yaw;

		// Forward vector (camera facing direction)
		float forwardX = std::sin(yaw);
		float forwardY = std::cos(yaw);
		// Right vector (perpendicular, 90 degrees)
		float rightX = std::cos(yaw);
		float rightY = -std::sin(yaw);

		const auto& col = VCD::GetCameraCollisionState();

		float worldOffsetX = (forwardX * col.positionY) + (rightX * col.positionX);
		float worldOffsetY = (forwardY * col.positionY) + (rightY * col.positionX);

		// Apply to param_3
		param_3[0] += worldOffsetX;
		param_3[1] += worldOffsetY;
	
	}

	func(
		param_1,
		param_2,
		param_3,
		param_4,
		param_5,
		param_6,
		param_7
	);

}

// AE 33007, 14054F720
void CameraLinearCastHook::Install()
{
	auto& trampoline = SKSE::GetTrampoline();

	// AE UpdatePlayerCameraTransforms = 50832 (FUN_1408e48d0) Offset = 0x38E
	// SE UpdatePlayerCameraTransforms = 49899 (FUN_14084c870) Offset = 0x300
	std::array targets{
		std::make_pair(
			RELOCATION_ID(49899, 50832),  // UpdatePlayerCameraTransforms
			REL::VariantOffset{ 0x300, 0x38E, 0x300}  // Offset to CALL FUN_14054f720
		)
	};

	for (auto& [id, offset] : targets) {
		REL::Relocation<std::uintptr_t> target(id, offset);
		logger::info("CameraLinearCastHook target: {:X}", target.address());
		func = trampoline.write_call<5>(target.address(), thunk);
	}

	logger::info("CameraLinearCastHook installed");
}

// at this write_call address only the player and his camera comes through here
bool CollisionFilterHook::playerFilter(RE::bhkCollisionFilter* filter, RE::CFilter filterA, RE::CFilter filterB)
{
	//char controller is used for Npcs, Player
	constexpr auto actorLayer = RE::COL_LAYER::kCharController;

	//Camera Pick is confirmed used for the cam over kCameraSpheres
	constexpr auto cameraLayer = RE::COL_LAYER::kCameraPick;
	const auto layerA = filterA.GetCollisionLayer();
	const auto layerB = filterB.GetCollisionLayer();

	//player camera collision layer logic here
	if ((layerA == RE::COL_LAYER::kCameraPick || layerB == RE::COL_LAYER::kCameraPick) && Settings::GetSettings().enableCameraDynamics) {
		const auto otherLayer = layerA == RE::COL_LAYER::kCameraPick ? layerB : layerA;
		const auto index = std::to_underlying(otherLayer);
		if (index >= CollisionLayers::kCollisionLayerNames.size()) {
			return playerFunc(filter, filterA, filterB);
		}
		const auto& state = Dynamics::GetPresetState();
		auto& manager = VCD::Manager::GetSingleton();
		const auto* cameraConfig = manager.GetPresetConfig(state.currentCamera);
		if (!cameraConfig) {
			return playerFunc(filter, filterA, filterB);
		}
		const auto& layerName = CollisionLayers::kCollisionLayerNames[index];
		if (CollisionLayers::IsLayerOverridden(cameraConfig->collisionLayers, layerName)) {
			return false;
		}
		return playerFunc(filter, filterA, filterB);
	}

	if (layerA != actorLayer && layerB != actorLayer) {
		return playerFunc(filter, filterA, filterB);
	}
	const auto otherLayer = layerA == actorLayer ? layerB : layerA;
	const auto index = std::to_underlying(otherLayer);

	// Omit the unknown layers.
	if (index >= CollisionLayers::kCollisionLayerNames.size()) {
		return playerFunc(filter, filterA, filterB);
	}
	const auto& state = Dynamics::GetPresetState();
	auto& manager = VCD::Manager::GetSingleton();
	const auto* presetConfig = manager.GetPresetConfig(state.current);
	if (!presetConfig) {
		return playerFunc(filter, filterA, filterB);
	}

	//return false if active preset says the current collision layers should not interact
	const auto& layerName = CollisionLayers::kCollisionLayerNames[index];
	if (CollisionLayers::IsLayerOverridden(presetConfig->collisionLayers, layerName)) {
		return false;
	}
	return playerFunc(filter, filterA, filterB);
}

void CollisionFilterHook::Install()
{
	auto& trampoline = SKSE::GetTrampoline();
																	// SE 140dd67b0 AE 140EB6980 (Call 140eb650)
	REL::Relocation<uintptr_t> playerTarget{ REL::VariantID(76677, 78549, 0xE2B740), 0xBC }; // hkpShapeCollectionFilter::numShapeKeyHitsLimitBreached
	playerFunc = trampoline.write_call<5>(playerTarget.address(), playerFilter);

	logger::info("Collision Filter Hooks installed");
}

//this is used to modify collision layers for NPCs
// player does not come through here
uint8_t* CollidableFilterHook::thunk(const RE::hkpCollidableCollidableFilter* a_this, uint8_t* a_result, const RE::hkpCollidable& a_collidableA, const RE::hkpCollidable& a_collidableB)
{
	auto* result = func(a_this, a_result, a_collidableA, a_collidableB);

	if (!result || !*result || !Settings::GetSettings().enableNPCDynamics) {
		return result;
	}

	const auto layerA = a_collidableA.GetCollisionLayer();
	const auto layerB = a_collidableB.GetCollisionLayer();

	if (layerA == RE::COL_LAYER::kCharController) {
		auto* actorA = CollisionLayers::GetCollisionActor(a_collidableA);
		if (actorA && CollisionLayers::ShouldRejectNPCCollision(actorA, layerB)) {
			*result = false;
		}
	}

	if (layerB == RE::COL_LAYER::kCharController) {
		auto* actorB = CollisionLayers::GetCollisionActor(a_collidableB);
		if (actorB && CollisionLayers::ShouldRejectNPCCollision(actorB, layerA)) {
			*result = false;
		}
	}

	return result;
}

void CollidableFilterHook::Install()
{
	REL::Relocation<uintptr_t> vtbl{ RE::VTABLE_bhkCollisionFilter[1] };
	func = vtbl.write_vfunc(1, thunk);

	logger::info("Installed CollidableFilterHook");
}

//Collision layer "kWeapon" does not take into account hitting/damaging player or NPCS
//I wanted that functionality so with this hook, if kWeapon layer is disabled for active preset of any actor
//Said actor cannot be hit by weapons.
void MeleeHitHookAE::func(RE::Actor* a_aggressor, RE::Actor* a_victim, int64_t a3, char a4)
{
	if (CollisionLayers::ShouldRejectMeleeHit(a_aggressor, a_victim, a3, a4)) {
		return;
	}
	originalFunc(a_aggressor, a_victim, a3, a4);
}

//not the same as SE
void MeleeHitHookAE::Install()
{
	if (!REL::Module::IsAE() || precision::IsInstalled()) {
		return;
	}

	auto& trampoline = SKSE::GetTrampoline();

	REL::Relocation<uintptr_t> target{ REL::RelocationID(0, 38603) };

	//unlike SE sweep and melee hit are both done in 1 function
	// (additional call for projectiles, we ignore it, switching projectile collision layer off is enough)
	constexpr std::array offsets{
		0x40A,  //  sweep hit
		0x45A   //  melee hit
	};

	for (const auto offset : offsets) {
		auto original = trampoline.write_call<5>(target.address() + offset, func);

		if (!originalFunc) {
			originalFunc = reinterpret_cast<HitFunction*>(original);
		}
	}

	logger::info("Installed MeleeHitHookAE");
}

void MeleeHitHookSE::func(RE::Character* a_aggressor, RE::Actor* a_victim, int64_t a3, char a4)
{
	if (CollisionLayers::ShouldRejectMeleeHit(a_aggressor, a_victim, a3, a4)) {
		return;
	}
	originalFunc(a_aggressor, a_victim, a3, a4);
}

void MeleeHitHookSE::Install()
{
	if (REL::Module::IsAE() || precision::IsInstalled()) {
		return;
	}

	auto& trampoline = SKSE::GetTrampoline();

	REL::Relocation<uintptr_t> meleeTarget{ REL::ID(37650) };

	// ID 37689 has offset 0x634740 for VR.
	REL::Relocation<uintptr_t> sweepTarget{ REL::VariantID(37689, 0, 0x634740) };

	//unlike AE there are 2 seperate functions sweep and melee
	originalFunc = trampoline.write_call<5>(meleeTarget.address() + 0x38B, /* melee hit */ func);

	trampoline.write_call<5>(sweepTarget.address() + 0xDD, /* sweep hit */ func);

	logger::info("Installed MeleeHitHookSE");
}

//to block kill moves if player / npc has weapon layer enabled
// kill moves needed to be blocked in addition to the melee hooks above
bool AdmitAnimationHook::thunk(void* a_manager, RE::BGSActionData* a_data)
{
	constexpr std::string_view killmovePrefix = "pa_Kill";

	if (!a_data) {
		return originalFunc(a_manager, a_data);
	}

	const auto& event = a_data->animEvent;

	if (event.empty() || _strnicmp(event.c_str(), killmovePrefix.data(), killmovePrefix.size()) != 0) {
		return originalFunc(a_manager, a_data);
	}

	// The recipient of the killmove
	auto* targetRef = a_data->target.get();
	auto* targetActor = targetRef ? targetRef->As<RE::Actor>() : nullptr;

	if (!targetActor) {
		return originalFunc(a_manager, a_data);
	}

	constexpr auto weaponLayer = RE::COL_LAYER::kWeapon;

	if (targetActor->IsPlayerRef()) {
		// Same lookup playerFilter uses for the player's active preset
		const auto index = std::to_underlying(weaponLayer);
		if (index < CollisionLayers::kCollisionLayerNames.size()) {
			const auto& state = Dynamics::GetPresetState();
			auto& manager = VCD::Manager::GetSingleton();
			const auto* presetConfig = manager.GetPresetConfig(state.current);

			if (presetConfig && CollisionLayers::IsLayerOverridden(presetConfig->collisionLayers, CollisionLayers::kCollisionLayerNames[index])) {
				logger::debug("[Killmove] Blocked '{}' on player (weapon layer overridden)", event.c_str());
				return false;
			}
		}
	}
	else if (Settings::GetSettings().enableNPCDynamics && CollisionLayers::ShouldRejectNPCCollision(targetActor, weaponLayer)) {
		logger::debug("[Killmove] Blocked '{}' on {} (weapon layer overridden)", event.c_str(), targetActor->GetDisplayFullName());
		return false;
	}

	return originalFunc(a_manager, a_data);
}

void AdmitAnimationHook::Install()
{
	auto& trampoline = SKSE::GetTrampoline();

	if (REL::Module::IsAE()) {
		REL::Relocation<uintptr_t> target1{ REL::RelocationID(0, 38949), 0xF8 };

		REL::Relocation<uintptr_t> target2{ REL::RelocationID(0, 38953), 0x3D };

		originalFunc = trampoline.write_call<5>(target1.address(), thunk);

		trampoline.write_call<5>(target2.address(), thunk);
	}
	else {
		
		// ID 37999 has offset 0x644160 for VR.
		REL::Relocation<uintptr_t> target{ REL::VariantID(37999, 0, 0x644160), 0x33 };

		originalFunc = trampoline.write_call<5>(target.address(), thunk);
	}

	logger::info("Installed AdmitAnimationHook");
}

void Hook::Install() {
	SKSE::AllocTrampoline(1 << 8);

	NativeStepPosition::Install();

	CameraLinearCastHook::Install();

	PlayerUpdate::Install();

	SneakHandlerProcessButton::Install();

	MenuTopicManagerHook::Install();

	ThirdPersonState_SetRotation::Install();

	CollisionFilterHook::Install();

	CollidableFilterHook::Install();

	MeleeHitHookSE::Install();

	MeleeHitHookAE::Install();

	AdmitAnimationHook::Install();
}

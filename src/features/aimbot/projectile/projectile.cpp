#include "projectile.h"

#include <algorithm>
#include <cmath>

#include "../../../sdk/imgui_utils/imgui_utils.h"

#include "../../logs/logs.h"
#include "../../backtrack/backtrack.h"
#include "../../prediction/prediction.h"
#include "../../../sdk/definitions/vphysics_interface.h"

#include "../aimbot.h"

CAimbotProjectile::CAimbotProjectile()
{
	// reserve at least 1 second
	m_vecPath.reserve(67);
	m_pTarget = nullptr;
}

CBaseEntity *CAimbotProjectile::GetCurrentTarget()
{
	return m_pTarget;
}

std::vector<Vector> &CAimbotProjectile::GetPath()
{
	return m_vecPath;
}

float CAimbotProjectile::GetInitialZOffset(CTFWeaponBase *pWeapon, const Vector &vecMaxs)
{
	switch (pWeapon->GetWeaponID())
	{
	case TF_WEAPON_ROCKETLAUNCHER:
	case TF_WEAPON_ROCKETLAUNCHER_DIRECTHIT:
		return 10.0f;

	case TF_WEAPON_COMPOUND_BOW:
		return vecMaxs.z;

	case TF_WEAPON_GRENADELAUNCHER:
		return vecMaxs.z * 0.25f;

	default:
		break;
	}

	return vecMaxs.z * 0.5f;
}

bool CAimbotProjectile::SolveBallisticArc(Vector &outAngle, const Vector p0, const Vector p1, float flSpeed,
					  float flGravity)
{
	Vector diff  = p1 - p0;
	float dx     = diff.Length2D();
	float dy     = diff.z;
	float speed2 = flSpeed * flSpeed;
	float g	     = flGravity;

	float root   = speed2 * speed2 - g * (g * dx * dx + 2 * dy * speed2);
	if (root < 0)
		return false;

	float angle, yaw, pitch;
	angle = atan((speed2 - sqrt(root)) / (g * dx));
	yaw   = RAD2DEG(atan2(diff.y, diff.x));
	pitch = RAD2DEG(-angle);

	outAngle.Set(pitch, yaw);
	return true;
}

// Flugzeit vom Abschusspunkt bis vecTo (bei Bogen über die horizontale Geschwindigkeit)
bool CAimbotProjectile::GetFlightTime(const Vector &vecFrom, const Vector &vecTo, float flSpeed, float flGravity, float &flOut)
{
	if (flSpeed <= 0.0f)
		return false;

	const Vector diff = vecTo - vecFrom;

	if (flGravity <= 0.0f)
	{
		flOut = diff.Length() / flSpeed;
		return true;
	}

	const float dx = diff.Length2D();
	if (dx < 1.0f)
	{
		flOut = std::fabs(diff.z) / flSpeed;
		return true;
	}

	Vector angle;
	if (!SolveBallisticArc(angle, vecFrom, vecTo, flSpeed, flGravity))
		return false;

	const float horizontal = flSpeed * std::cos(DEG2RAD(angle.x));
	if (horizontal <= 1.0f)
		return false;

	flOut = dx / horizontal;
	return true;
}

// Yes, I know this isn't predicting right
bool CAimbotProjectile::CheckTrajectory(CBaseEntity *pTarget, const Vector vecStartPos, const Vector vecTargetPos,
					const Vector vecAngle, const ProjectileInfo_t &prjInfo, float flGravity)
{
	if (pTarget == nullptr)
		return false;

	//float flDistance  = (vecTargetPos - vecStartPos).Length();
	//float flTotalTime = flDistance / prjInfo.speed;

	Vector vecVelocity;
	Math::AngleVectors(vecAngle, &vecVelocity);
	vecVelocity *= prjInfo.speed;

	CGameTrace trace;
	CTraceFilterCollideable filter;
	filter.pSkip = pTarget;

	Vector vecMins{-prjInfo.hull.x, -prjInfo.hull.y, -prjInfo.hull.z};
	Vector vecMaxs{prjInfo.hull.x, prjInfo.hull.y, prjInfo.hull.z};

	Vector vecPos	= vecStartPos;

	float flClock	= 0.0f;
	float flDt	= interfaces::GlobalVars->interval_per_tick;
	float flMaxTime = config::aimbot::max_sim_time.Get();

	// so nah am Zielpunkt zählt ein Treffer als Treffer (Rakete in den Boden neben den Füßen = Splash)
	constexpr float flHitTolerance = 16.0f;

	while (flClock < flMaxTime)
	{
		const Vector prevPos = vecPos;

		vecVelocity.z -= flGravity * flDt;
		Vector nextPos = prevPos + vecVelocity * flDt;

		// Passiert dieser Schritt den Zielpunkt, nur bis zum nächsten Punkt am Ziel tracen.
		// Sonst schießt der letzte (bis zu ~16 u lange) Schritt über das Ziel hinaus in den
		// Boden und die Bahn gilt fälschlich als blockiert -> Ziel flackert weg.
		const bool bPasses = (vecTargetPos - nextPos).Dot(vecVelocity) < 0.0f;
		if (bPasses)
		{
			const Vector vecStep = nextPos - prevPos;
			const float flLenSqr = vecStep.Dot(vecStep);
			if (flLenSqr > 0.0f)
			{
				const float t = std::clamp((vecTargetPos - prevPos).Dot(vecStep) / flLenSqr, 0.0f, 1.0f);
				nextPos = prevPos + vecStep * t;
			}
		}

		helper::engine::TraceHull(prevPos, nextPos, vecMins, vecMaxs, MASK_SOLID, &filter, &trace);

		if (trace.fraction < 1.0f)
			return trace.endpos.DistTo(vecTargetPos) <= flHitTolerance;

		if (bPasses)
			break;

		vecPos = nextPos;
		flClock += flDt;
	}

	return true;
}

void CAimbotProjectile::Reset()
{
	m_vecPath.clear();
	m_pTarget = nullptr;
	m_flTimeToTarget = 0.0f;
}

void CAimbotProjectile::ClearDrawState()
{
	std::lock_guard<std::mutex> lock(m_drawMutex);
	m_drawPath.clear();
	m_drawTarget = nullptr;
}

void CAimbotProjectile::PublishDrawState()
{
	std::lock_guard<std::mutex> lock(m_drawMutex);
	m_drawTarget = m_pTarget;
	m_drawAimPos = m_vecAimPos;
	m_drawPath   = m_vecPath;
}

std::vector<PotentialTarget> CAimbotProjectile::GetBestTargets(CTFPlayer *pLocal, CTFWeaponBase *pWeapon)
{
	auto vTargets = AimbotUtils::GetTargets(pWeapon->CanHitTeammates(), pLocal->m_iTeamNum());
	if (vTargets.empty())
		return {};

	float flMaxFov = AimbotUtils::GetAimbotFovScaled();

	std::vector<PotentialTarget> vPotentialTargets{};

	Vector vecLocalCenter = pLocal->GetCenter();
	Vector vecEyePos      = pLocal->GetEyePos();
	Vector vecViewAngles;
	interfaces::Engine->GetViewAngles(vecViewAngles);

	bool bNoFovLimit = config::aimbot::fov.Get() >= 180.0f;

	for (auto* pPlayer : vTargets)
	{
		Vector vecCenter = pPlayer->GetCenter();
		Vector vecDir	 = (vecLocalCenter - vecCenter);

		float flDistance = vecDir.Normalize();

		// no need to try to aim at someone in another country
		if (flDistance > 4096.0f)
			continue;

		Vector vecAngle = Math::CalcAngle(vecEyePos, vecCenter);
		float flFov	= Math::CalcFov(vecViewAngles, vecAngle);

		if (!bNoFovLimit && flFov > flMaxFov)
			continue;

		vPotentialTargets.emplace_back(PotentialTarget{vecDir, vecCenter, flDistance, flFov, pPlayer});
	}

	if (vPotentialTargets.empty())
		return {};

	std::sort(vPotentialTargets.begin(), vPotentialTargets.end(),
		  [&](PotentialTarget a, PotentialTarget b) { return a.fov < b.fov; });

	return vPotentialTargets;
}

void CAimbotProjectile::RunMain(CTFPlayer *pLocal, CTFWeaponBase *pWeapon)
{
	Reset();
	FindTarget(pLocal, pWeapon);
	PublishDrawState(); // auch ohne Ziel, damit Indikator/Pfad verschwinden
}

void CAimbotProjectile::FindTarget(CTFPlayer *pLocal, CTFWeaponBase *pWeapon)
{
	if (!config::aimbot::key.Get().IsEnabled())
		return;

	bool bVisualsEnabled = config::aimbot::draw_predicted_player_path.Get() || config::aimbot::draw_predicted_player_indicator.Get();

	if (!bVisualsEnabled && !config::aimbot::key.Get().IsActive())
		return;

	static ConVar *sv_gravity = interfaces::Cvar->FindVar("sv_gravity");
	if (sv_gravity == nullptr)
		return features::logs.Error("[CAimbotProjectile::RunMain] sv_gravity is null!");

	if (pLocal == nullptr || pWeapon == nullptr)
		return;

	ProjectileInfo_t prjInfo{};
	if (!pWeapon->GetProjectileInfo(prjInfo) || prjInfo.speed <= 0.0f)
		return;

	const float flMaxSimTime = config::aimbot::max_sim_time.Get();
	if (flMaxSimTime <= 0.0f)
		return;

	auto vTargets = GetBestTargets(pLocal, pWeapon);
	if (vTargets.empty())
		return;

	// eigene Augenposition einen Tick voraus (dann geht der Schuss tatsächlich raus)
	Vec3 vecEyePos = pLocal->GetEyePos();
	{
		std::vector<Vec3> vPath;
		features::prediction.BeginPrediction(pLocal, TICKS_TO_TIME(1));
		if (features::prediction.Simulate(vPath) && !vPath.empty())
			vecEyePos = vPath.back() + pLocal->m_vecViewOffset();
		features::prediction.EndPrediction();
	}

	// prjInfo.gravity ist der Faktor des Projektils, die Beschleunigung ist gravity * sv_gravity
	// (Source: GetActualGravity() in physics_main_shared.cpp)
	const float flGravity	= prjInfo.simple_trace ? 0.0f : sv_gravity->GetFloat() * prjInfo.gravity;
	const float flPrimeTime = pWeapon->GetWeaponID() == TF_WEAPON_PIPEBOMBLAUNCHER ? 0.7f : 0.0f;

	// Die Netzwerk-Position des Ziels ist schon um die eingehende Latenz alt, und unser
	// Projektil entsteht erst, wenn der Befehl beim Server ankommt (ausgehende Latenz).
	// Dazu der eine Tick, den wir in CreateMove hinterher sind.
	const float flDelay = Backtrack::GetLatency() + TICKS_TO_TIME(1);
	const float flInterval = interfaces::GlobalVars->interval_per_tick;

	// Spielersimulation ist teuer (mehrere Hull-Traces pro Tick): nur die besten Ziele simulieren
	constexpr int MAX_SIMULATED_TARGETS = 3;
	int nSimulated = 0;

	for (const auto &target : vTargets)
	{
		if (target.entity == nullptr)
			continue;

		// untere Schranke: schon die direkte Strecke dauert zu lange
		if (target.distance / prjInfo.speed > flMaxSimTime)
			continue;

		std::vector<Vector> vPath;
		float flZOffset = 0.0f;

		// frühester Tick, an dem das Projektil gleichzeitig mit dem Ziel ankommt
		// (statt die Flugzeit einmal aus der aktuellen Entfernung zu schätzen)
		int iHitTick = -1;
		float flFlightTime = 0.0f;

		auto CheckTick = [&](size_t i, const Vector &vecOrigin) -> bool
		{
			Vector vecPos = vecOrigin;
			vecPos.z += flZOffset;

			float flTime = 0.0f;
			if (!GetFlightTime(vecEyePos, vecPos, prjInfo.speed, flGravity, flTime))
				return false;

			if (flTime > flMaxSimTime)
				return false;

			const float flTargetTime = static_cast<float>(i) * flInterval;
			if (flTime + flPrimeTime + flDelay <= flTargetTime + flInterval * 0.5f)
			{
				iHitTick     = static_cast<int>(i);
				flFlightTime = flTime;
				return true;
			}

			return false;
		};

		if (target.entity->IsPlayer())
		{
			if (nSimulated >= MAX_SIMULATED_TARGETS)
				break;
			nSimulated++;

			CTFPlayer *pPlayer = static_cast<CTFPlayer *>(target.entity);
			const float flSimTime = flMaxSimTime + flDelay + flPrimeTime;

			flZOffset = GetInitialZOffset(pWeapon, pPlayer->m_vecMaxs());
			vPath.reserve(TIME_TO_TICKS(flSimTime) + 2);

			// Treffer-Check direkt pro Tick: die Simulation endet beim ersten erreichbaren Tick
			features::prediction.BeginPrediction(pPlayer, flSimTime);
			const bool bSimulated = features::prediction.Simulate(vPath, CheckTick);
			features::prediction.EndPrediction();

			if (!bSimulated || vPath.empty())
				continue;
		}
		else
		{
			// stehende Ziele (Gebäude) sind immer erreichbar, wenn die Flugzeit passt
			vPath.emplace_back(target.center);

			float flTime = 0.0f;
			if (GetFlightTime(vecEyePos, target.center, prjInfo.speed, flGravity, flTime) && flTime <= flMaxSimTime)
			{
				iHitTick     = 0;
				flFlightTime = flTime;
			}
		}

		if (iHitTick < 0)
			continue;

		vPath.resize(iHitTick + 1);

		Vector vecAimPos = vPath.back();
		vecAimPos.z += flZOffset;

		if (prjInfo.simple_trace)
		{
			Vector vecDir = vecAimPos - vecEyePos;
			vecDir.Normalize();
			Vector vecAngle = vecDir.ToAngle();

			Vector vecForward, vecRight, vecUp;
			Math::AngleVectors(vecAngle, &vecForward, &vecRight, &vecUp);

			Vector vecSpawnPos = vecEyePos + vecForward * prjInfo.offset.x + vecRight * prjInfo.offset.y +
					     vecUp * prjInfo.offset.z;

			if (!CheckTrajectory(target.entity, vecSpawnPos, vecAimPos, vecAngle, prjInfo, 0.0f))
			{
				if (!FindVisiblePosToShoot(prjInfo, target.entity, vPath.back(), vecEyePos, 0.0f, vecAimPos))
					continue; // we are a failure

				vecDir = vecAimPos - vecEyePos;
				vecDir.Normalize();
				vecAngle = vecDir.ToAngle();
			}

			m_vecAimAngle = vecAngle;
		}
		else
		{
			Vector vecAngle;
			if (!SolveBallisticArc(vecAngle, vecEyePos, vecAimPos, prjInfo.speed, flGravity))
				continue;

			Vector vecForward, vecRight, vecUp;
			Math::AngleVectors(vecAngle, &vecForward, &vecRight, &vecUp);

			Vector vecSpawnPos = vecEyePos + vecForward * prjInfo.offset.x + vecRight * prjInfo.offset.y +
					     vecUp * prjInfo.offset.z;

			if (!CheckTrajectory(target.entity, vecSpawnPos, vecAimPos, vecAngle, prjInfo, flGravity))
			{
				if (!FindVisiblePosToShoot(prjInfo, target.entity, vPath.back(), vecEyePos, flGravity, vecAimPos))
					continue; // we are fucking failures

				if (!SolveBallisticArc(vecAngle, vecEyePos, vecAimPos, prjInfo.speed, flGravity))
					continue; // math isn't mathing for the new aim position
			}

			m_vecAimAngle = vecAngle;
		}

		m_pTarget		 = target.entity;
		m_vecAimPos		 = vecAimPos;
		m_vecPath		 = std::move(vPath);
		m_flTimeToTarget	 = flFlightTime + flPrimeTime;
		CEntities::pAimbotTarget = target.entity;
		return;
	}
}

bool CAimbotProjectile::ApplyPlainAim(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState)
{
	assert(pLocal && "pLocal is null");
	assert(pWeapon && "pWeapon is null");
	assert(pCmd && "pCmd is null");

	pState.running = true;
	pState.angle = m_vecAimAngle;
	pState.shouldSilent = false;

	pCmd->viewangles = m_vecAimAngle;
	interfaces::Engine->SetViewAngles(m_vecAimAngle);

	bool shooting = false;

	if (config::aimbot::autoshoot.Get())
		shooting = helper::localplayer::Shoot(pLocal, pWeapon, pCmd, m_pTarget);

	return shooting;
}

bool CAimbotProjectile::ApplySmoothAssistanceAim(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState)
{
	if (config::aimbot::projectile_method.Get() == (int)AimbotMode::ASSISTANCE && pCmd->mousedx == 0 && pCmd->mousedy == 0)
		return false;

	Vec3 viewAngles; /* = */ interfaces::Engine->GetViewAngles(viewAngles);
	Vec3 smoothed = AimbotUtils::GetSmoothedAngle(viewAngles, m_vecAimAngle);

	pState.running = true;
	pState.angle = smoothed;
	pState.shouldSilent = false;

	pCmd->viewangles = smoothed;
	interfaces::Engine->SetViewAngles(smoothed);

	float fov = Math::CalcFov(smoothed, m_vecAimAngle);

	if (fov > 5.0f)
		return false;

	bool shooting = false;

	if (config::aimbot::autoshoot.Get())
		shooting = helper::localplayer::Shoot(pLocal, pWeapon, pCmd, m_pTarget);

	return shooting;
}

bool CAimbotProjectile::ApplySilentAim(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState)
{
	pState.running = true;
	pState.angle = m_vecAimAngle;

	bool shooting = false;

	if (config::aimbot::autoshoot.Get())
		shooting = helper::localplayer::Shoot(pLocal, pWeapon, pCmd, m_pTarget);

	if (shooting || helper::localplayer::IsAttacking(pLocal, pWeapon, pCmd))
	{
		pCmd->viewangles = m_vecAimAngle;
		pState.shouldSilent = !IsRightAttack(pWeapon) && pWeapon->m_iItemDefinitionIndex() != Pyro_m_DragonsFury;
		return true;
	}

	return false;
}

bool CAimbotProjectile::ApplyAim(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState)
{
	AimbotMode mode = static_cast<AimbotMode>(config::aimbot::projectile_method.Get());
	bool ret = false;

	switch(mode)
	{
        case AimbotMode::PLAIN:
	ret = ApplyPlainAim(pLocal, pWeapon, pCmd, pState);
	break;

        case AimbotMode::SMOOTH:
        case AimbotMode::ASSISTANCE:
	ret = ApplySmoothAssistanceAim(pLocal, pWeapon, pCmd, pState);
	break;

        case AimbotMode::SILENT:
	ret = ApplySilentAim(pLocal, pWeapon, pCmd, pState);
	break;

	case AimbotMode::INVALID:
        case AimbotMode::MAX:
        break;
        }

	return ret;
}

// i know i should just merge them in a single function
// but it makes the code's flow hard to follow
// simple isnt always better but in this case
// it fucking is

// normal weapon
// that is only click and shoot
void CAimbotProjectile::OnGenericWeapons(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState)
{
	bool shooting = false;

	if (config::aimbot::autoshoot.Get())
		shooting = helper::localplayer::Shoot(pLocal, pWeapon, pCmd, m_pTarget);

	if (shooting || helper::localplayer::IsAttacking(pLocal, pWeapon, pCmd))
		ApplyAim(pLocal, pWeapon, pCmd, pState);
}

// weapons that can charge
// like sticky bomb launcher and huntsman
void CAimbotProjectile::OnChargeWeapons(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState)
{
	bool autoshoot = config::aimbot::autoshoot.Get();
	bool shooting = false;

	if (autoshoot)
		shooting = helper::localplayer::Shoot(pLocal, pWeapon, pCmd, m_pTarget);

	if (shooting || helper::localplayer::IsAttacking(pLocal, pWeapon, pCmd))
		ApplyAim(pLocal, pWeapon, pCmd, pState);
}

// very basic and doesn't work right 100% of the time
void CAimbotProjectile::OnRightClickWeapons(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState)
{
	if (config::aimbot::autoshoot.Get())
		pCmd->buttons |= IN_ATTACK2;

	if (pCmd->buttons & IN_ATTACK2)
	{
		ApplyAim(pLocal, pWeapon, pCmd, pState);
		pState.shouldSilent = false; // can't silent with them
	}
}

void CAimbotProjectile::RunAim(CTFPlayer *pLocal, CTFWeaponBase *pWeapon, CUserCmd *pCmd, AimbotState &pState)
{
	if (!config::aimbot::key.Get().IsActive())
		return;

	if (m_pTarget == nullptr || m_vecPath.empty())
		return;

	if (ApplyAim(pLocal, pWeapon, pCmd, pState))
		AimbotUtils::ShootCallback(pCmd, m_pTarget);
}

void CAimbotProjectile::ResetIndicator()
{
	m_vecOldIndicatorPos.Set(0, 0);
	m_pOldIndicatorTarget = nullptr;
}

void CAimbotProjectile::RunIndicator(ImDrawList* pDraw)
{
	if (!config::aimbot::key.Get().IsEnabled())
		return;

	if (interfaces::Engine->IsTakingScreenshot())
		return ResetIndicator();

	if (config::aimbot::draw_predicted_player_indicator.Get() == static_cast<int>(AimbotIndicatorStyle::NONE))
		return ResetIndicator();

	CTFPlayer *pLocal = CEntities::pLocalPlayer;
	if (pLocal == nullptr)
		return ResetIndicator();

	CTFWeaponBase *pWeapon = HandleAs<CTFWeaponBase *>(pLocal->GetActiveWeapon());
	if (pWeapon == nullptr)
		return ResetIndicator();

	CBaseEntity *pTarget;
	Vector vecAimPos;
	{
		std::lock_guard<std::mutex> lock(m_drawMutex);
		pTarget	  = m_drawTarget;
		vecAimPos = m_drawAimPos;
	}

	if (pTarget == nullptr)
		return ResetIndicator();

	if (m_pOldIndicatorTarget != pTarget)
	{
		m_pOldIndicatorTarget = pTarget;
		m_vecOldIndicatorPos  = vecAimPos;
	}

	// zeitbasiert glätten, damit es bei jeder FPS gleich schnell nachzieht
	const float flBlend = 1.0f - std::exp(-15.0f * ImGui::GetIO().DeltaTime);
	m_vecOldIndicatorPos = m_vecOldIndicatorPos.Lerp(vecAimPos, std::clamp(flBlend, 0.0f, 1.0f));

	Vec2 screenPos;
	if (helper::engine::WorldToScreen(m_vecOldIndicatorPos, screenPos))
	{
		constexpr int iSIZE = 5;

		switch (static_cast<AimbotIndicatorStyle>(config::aimbot::draw_predicted_player_indicator.Get()))
		{
		case AimbotIndicatorStyle::NONE:
			break;

		case AimbotIndicatorStyle::CIRCLE:
		{
			pDraw->AddCircleFilled(ImVec2(screenPos.x, screenPos.y), (float)iSIZE, IM_COL32(255, 255, 255, 255));
			break;
		}
		case AimbotIndicatorStyle::SQUARE:
		{
			ImGui::DrawBoxFilled(pDraw, ImVec2(screenPos.x, screenPos.y), ImVec2(iSIZE*2.0f, iSIZE*2.0f), IM_COL32(255, 255, 255, 255), 2.0f);
			break;
		}
		case AimbotIndicatorStyle::TRIANGLE:
		{
			ImVec2 p1, p2, p3;
			p1 = {screenPos.x - iSIZE, screenPos.y + iSIZE};
			p2 = {screenPos.x, screenPos.y - iSIZE};
			p3 = {screenPos.x + iSIZE, screenPos.y + iSIZE};

			pDraw->AddTriangleFilled(p1, p2, p3, IM_COL32(255, 255, 255, 255));
			break;
		}

		default:
			break;
		}
	}
}

float CAimbotProjectile::GetAimDrop(float flGravity, float flTimeSeconds)
{
	return flGravity * flTimeSeconds * flTimeSeconds;
}

void CAimbotProjectile::RunPath(ImDrawList* pDraw)
{
	if (!config::aimbot::draw_predicted_player_path.Get())
		return;

	std::vector<Vector> vPath;
	{
		std::lock_guard<std::mutex> lock(m_drawMutex);
		if (m_drawTarget == nullptr || m_drawPath.empty())
			return;
		vPath = m_drawPath;
	}

	DrawPath(pDraw, vPath);
}

void CAimbotProjectile::DrawPath(ImDrawList* pDraw, const std::vector<Vector> &vPath)
{
	for (size_t i = 1; i < vPath.size(); i++)
	{
		Vec2 vecPrevScreen, vecCurrScreen;

		bool bIsPreviousVisible = helper::engine::WorldToScreen(vPath[i - 1], vecPrevScreen);
		bool bIsCurrentVisible	= helper::engine::WorldToScreen(vPath[i], vecCurrScreen);

		if (bIsPreviousVisible && bIsCurrentVisible)
			pDraw->AddLine(ImVec2(vecPrevScreen.x, vecPrevScreen.y), ImVec2(vecCurrScreen.x, vecCurrScreen.y), IM_COL32(255, 255, 255, 255));
	}
}

bool CAimbotProjectile::IsRightAttack(CTFWeaponBase *pWeapon)
{
	switch (pWeapon->GetWeaponID())
	{
	case TF_WEAPON_LUNCHBOX:
	case TF_WEAPON_BAT_WOOD:
	case TF_WEAPON_BAT_GIFTWRAP:
		return true;

	default:
		return false;
	}

	return false;
}

// this is not good
bool CAimbotProjectile::FindVisiblePosToShoot(const ProjectileInfo_t& prjInfo,
	CBaseEntity* pTarget, const Vec3& predictedPos, const Vec3& shootPos, float flGravity, Vec3& out)
{
	if (pTarget == nullptr)
		return false;

	// they are already in another country
	// no need to bother with them
	if (shootPos.DistTo(predictedPos) > 2000.0f)
		return false;

	Vec3 mins = pTarget->m_vecMins();
	Vec3 maxs = pTarget->m_vecMaxs();

	constexpr int GRID_POINTS = 4;

	float stepX = (maxs.x - mins.x) / (GRID_POINTS - 1);
	float stepY = (maxs.y - mins.y) / (GRID_POINTS - 1);
	float stepZ = (maxs.z - mins.z) / (GRID_POINTS - 1);

	constexpr float HITBOX_SCALE = 0.85f;

	for (int x = 0; x < GRID_POINTS; x++)
	{
		for (int y = 0; y < GRID_POINTS; y++)
		{
			for (int z = 0; z < GRID_POINTS; z++)
			{
				Vec3 offset
				(
					mins.x + (stepX * x),
					mins.y + (stepY * y),
					mins.z + (stepZ * z)
				);

				offset *= HITBOX_SCALE;

				Vec3 testAimPos = predictedPos + offset;

				Vec3 vecAngle;

				if (!SolveBallisticArc(vecAngle, shootPos, testAimPos, prjInfo.speed, flGravity))
					continue;

				Vec3 vecForward, vecRight, vecUp;
				Math::AngleVectors(vecAngle, &vecForward, &vecRight, &vecUp);

				Vec3 vecSpawnPos = shootPos + vecForward * prjInfo.offset.x +
						   vecRight * prjInfo.offset.y +
						   vecUp * prjInfo.offset.z;

				if (CheckTrajectory(pTarget, vecSpawnPos, testAimPos, vecAngle, prjInfo, flGravity))
				{
					out = testAimPos;
					return true;
				}
			}
		}
	}

	// shit
	return false;
}

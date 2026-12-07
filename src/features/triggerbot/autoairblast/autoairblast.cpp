#include "autoairblast.h"
#include "../triggerbot.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "../../backtrack/backtrack.h"

// Nachgebaut nach CTFWeaponBase::DeflectProjectiles() (tf_weaponbase.cpp):
// eine achsenparallele Box mit halber Größe GetDeflectionSize() = (128, 128, 64) * deflection_size_multiplier,
// deren Mitte um das größte Element der Größe vor den Augen liegt. Getroffen wird, was in der Box liegt,
// abwehrbar ist und für den Pyro sichtbar ist (FVisible mit MASK_SOLID).

static Vector GetDeflectionSize(CTFWeaponBase *pWeapon)
{
	const float flMult = AttributeHookValue(1.0f, "deflection_size_multiplier", pWeapon, nullptr, true);
	return Vector(128.0f, 128.0f, 64.0f) * flMult;
}

// Projektile werden vom Server nicht lag-kompensiert: bis unser Befehl ausgeführt wird, sind sie
// um Interp + Ping + einen Tick weiter als das, was wir gerade sehen.
static Vector PredictProjectilePos(CBaseEntity *pProjectile)
{
	const float flTime = Backtrack::GetInterp() + Backtrack::GetLatency() + TICKS_TO_TIME(1);
	return pProjectile->GetCenter() + pProjectile->EstimateAbsVelocity() * flTime;
}

static bool IsTargetProjectile(CTFPlayer *pLocal, CBaseEntity *pEntity)
{
	return pEntity != nullptr && pEntity->IsProjectile() && pEntity->m_iTeamNum() != pLocal->m_iTeamNum();
}

bool AutoAirblast::CanAirblastHit(CTFPlayer *pLocal, CTFWeaponBase *pWeapon, CBaseEntity *pTarget, Vector &vecForward)
{
	const Vector vecSize   = GetDeflectionSize(pWeapon);
	const float flMaxElem  = std::max({vecSize.x, vecSize.y, vecSize.z});
	const Vector vecEye    = pLocal->GetEyePos();
	const Vector vecCenter = vecEye + vecForward * flMaxElem;
	const Vector vecPos    = PredictProjectilePos(pTarget);
	const Vector delta     = vecPos - vecCenter;

	// UTIL_EntitiesInBox prüft die Überlappung mit der Projektil-BBox, daher etwas Toleranz
	constexpr float MARGIN = 4.0f;
	if (std::fabs(delta.x) > vecSize.x + MARGIN || std::fabs(delta.y) > vecSize.y + MARGIN ||
	    std::fabs(delta.z) > vecSize.z + MARGIN)
		return false;

	CGameTrace trace;
	CTraceFilterWorldAndPropsOnly filter;
	helper::engine::Trace(vecEye, vecPos, MASK_SOLID, &filter, &trace);

	return trace.fraction >= 1.0f || trace.m_pEnt == pTarget;
}

static void LegitAirblast(CTFPlayer *pLocal, CTFWeaponBase *pWeapon, CUserCmd *pCmd)
{
	Vector viewForward;
	Math::AngleVectors(pCmd->viewangles, &viewForward);

	int nCount = 0;
	CBaseEntity **projectiles = CEntities::GetProjectiles(&nCount);

	for (int i = 0; i < nCount; i++)
	{
		CBaseEntity *pProjectile = projectiles[i];

		if (!IsTargetProjectile(pLocal, pProjectile))
			continue;

		if (!features::autoairblast.CanAirblastHit(pLocal, pWeapon, pProjectile, viewForward))
			continue;

		pCmd->buttons |= IN_ATTACK2;
		return;
	}
}

static void RageAirblast(CTFPlayer *pLocal, CTFWeaponBase *pWeapon, CUserCmd *pCmd)
{
	const Vector vecEye = pLocal->GetEyePos();

	int nCount = 0;
	CBaseEntity **projectiles = CEntities::GetProjectiles(&nCount);

	// das nächste erreichbare Projektil zuerst
	bool bFound = false;
	Vector vecBestAngle;
	float flBestDist = FLT_MAX;

	for (int i = 0; i < nCount; i++)
	{
		CBaseEntity *pProjectile = projectiles[i];

		if (!IsTargetProjectile(pLocal, pProjectile))
			continue;

		const Vector vecPos = PredictProjectilePos(pProjectile);
		const float flDist  = vecEye.DistTo(vecPos);
		if (flDist >= flBestDist)
			continue;

		Vector vecAngle = Math::CalcAngle(vecEye, vecPos);
		Vector vecForward;
		Math::AngleVectors(vecAngle, &vecForward);

		if (!features::autoairblast.CanAirblastHit(pLocal, pWeapon, pProjectile, vecForward))
			continue;

		bFound	     = true;
		vecBestAngle = vecAngle;
		flBestDist   = flDist;
	}

	if (!bFound)
		return;

	pCmd->viewangles = vecBestAngle;
	pCmd->buttons |= IN_ATTACK2;
}

void AutoAirblast::Run(CTFPlayer *pLocal, CTFWeaponBase *pWeapon, CUserCmd *pCmd, bool *pSendPacket)
{
	(void)pSendPacket;

	if (!pWeapon->CanAirblast())
		return;

	// mit den Augen unter Wasser bricht DeflectProjectiles ab (WL_Eyes = 3)
	if (pLocal->m_nWaterLevel() >= 3)
		return;

	if (config::autoairblast::enabled.Get() == static_cast<int>(GenericMode::LEGIT))
		LegitAirblast(pLocal, pWeapon, pCmd);
	else
		RageAirblast(pLocal, pWeapon, pCmd);
}

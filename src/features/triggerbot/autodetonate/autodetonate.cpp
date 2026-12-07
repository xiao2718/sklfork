#include "autodetonate.h"

#include "../../entitylist/entitylist.h"
#include "../../logs/logs.h"

#include "../../../sdk/classes/projectiles.h"
#include "../../../sdk/classes/weaponbase.h"

#include "../../../sdk/definitions/ctracefilters.h"
#include "../../../sdk/definitions/cgametrace.h"

#include "../../../sdk/helpers/engine/engine.h"

constexpr int MAX_STICKIES = 14; // Scottish Resistance

using sticky_list = std::array<CTFGrenadePipebombProjectile*, MAX_STICKIES>;

static sticky_list get_stickies(CTFWeaponBase* weapon)
{
	sticky_list projectiles {nullptr};

	int count = 0;
	const int weapon_index = weapon->entindex();

	int num_projectiles = 0;
	CBaseEntity** entities = CEntities::GetProjectiles(&num_projectiles);

	for (int e = 0; e < num_projectiles && count < MAX_STICKIES; e++)
	{
		CBaseEntity* entity = entities[e];

		if (!entity)
			continue;

		if (entity->GetClassID() != ETFClassID::CTFGrenadePipebombProjectile)
			continue;

		if (entity->IsEnemy())
			continue;

		auto* proj = reinterpret_cast<CTFGrenadePipebombProjectile*>(entity);
		auto launcher = proj->m_hLauncher().Get();

		if (!launcher || launcher->GetIndex() != weapon_index)
			continue;

		projectiles[count] = proj;
		count++;
	}

	return projectiles;
}

// Source (CTFPipebombLauncher::DetonateRemotePipebombs): ein Sticky lässt sich erst zünden,
// wenn curtime - m_flCreationTime >= GetLiveTime() (tf_grenadelauncher_livetime * sticky_arm_time)
static bool is_armed(CTFGrenadePipebombProjectile* sticky, CTFWeaponBase* weapon, float curtime)
{
	static ConVar* tf_grenadelauncher_livetime = interfaces::Cvar->FindVar("tf_grenadelauncher_livetime");

	float live_time = tf_grenadelauncher_livetime ? tf_grenadelauncher_livetime->GetFloat() : 0.8f;
	live_time = AttributeHookValue(live_time, "sticky_arm_time", weapon, nullptr, true);

	return curtime - sticky->m_flCreationTime() >= live_time;
}

static bool is_valid_target(CBaseEntity* entity, CTFPlayer* local)
{
	return entity && !entity->IsDormant() && entity->IsAlive() && (entity->IsPlayer() || entity->IsBuilding()) && (entity->m_iTeamNum() != local->m_iTeamNum());
}

static void run_stickybomb_launcher(CUserCmd* cmd, CTFPlayer* local, CTFWeaponBase* weapon, const sticky_list& stickies)
{
	constexpr int SCOTTISH_RESISTANCE_INDEX = 130;

	const int def_index = weapon->m_iItemDefinitionIndex();
	const bool is_scottish = def_index == SCOTTISH_RESISTANCE_INDEX;

	const float curtime = TICKS_TO_TIME(local->GetTickBase());

	for (const auto& sticky : stickies)
	{
		if (!sticky)
			return; // everything after this is nullptr

		if (!is_armed(sticky, weapon, curtime))
			continue; // noch nicht scharf, andere können es schon sein

		CBaseEntity* list[64] = {nullptr};
		CFlaggedEntitiesEnum entities {list, 64, 0};

		const Vec3 origin = sticky->GetAbsOrigin();
		const float damage_radius = sticky->GetDamageRadius();

		// let the engine cook
		interfaces::partition->EnumerateElementsInSphere(PARTITION_CLIENT_NON_STATIC_EDICTS, origin, damage_radius, false, &entities);

		const int count = entities.GetCount();

		for (int i = 0; i < count; i++)
		{
			CBaseEntity* entity = list[i];

			if (entity == local || !is_valid_target(entity, local))
				continue;

			// Radius-Schaden braucht eine freie Linie zur Körpermitte (nicht zu den Füßen,
			// die liegen oft hinter der Bodenkante)
			CGameTrace trace;
			CTraceFilterHitscan filter;
			filter.pSkip = sticky;

			helper::engine::Trace(origin, entity->GetCenter(), MASK_SHOT_HULL, &filter, &trace);

			if (trace.fraction < 1.0f && trace.m_pEnt != entity)
				continue;

			cmd->buttons |= IN_ATTACK2;

			if (is_scottish)
				cmd->viewangles = Math::CalcAngle(local->GetEyePos(), sticky->GetCenter());

			return;
		}
	}
}

void AutoDetonate::Run(CUserCmd* cmd, CTFPlayer* local)
{
	if (!local) return;

	CTFPipebombLauncher* pipebomb = reinterpret_cast<CTFPipebombLauncher*>(local->GetEntityFromLoadoutSlot(LOADOUT_POSITION_SECONDARY));

	if (!pipebomb || pipebomb->m_iPipebombCount() <= 0)
		return;

	auto stickies = get_stickies(pipebomb);
	if (stickies[0] == nullptr)
		return;

	run_stickybomb_launcher(cmd, local, pipebomb, stickies);
}

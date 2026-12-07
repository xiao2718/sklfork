#include "entitylist.h"

#include "../../sdk/interfaces/interfaces.h"
#include "../../sdk/signatures/signatures.h"

ADD_SIG_RIP(g_TF_PR, "client.so", "E8 ? ? ? ? 48 89 1D ? ? ? ? 48 8B 5D F8 C9 C3", 5, 7)

constexpr size_t MAX_PLAYERS = 100; // every player array needs to have 100 indexes as we can be playing on a 100 player server

CTFPlayer* CEntities::pLocalPlayer = nullptr;
CTFWeaponBase* CEntities::pLocalWeapon = nullptr;
CBaseEntity* CEntities::pAimbotTarget = nullptr;
CTFPlayerResource** CEntities::pPlayerResource = nullptr;

static CTFPlayer* s_arrPlayers[MAX_PLAYERS] = {};
static size_t s_nPlayerCount = 0;

static CTFPlayer* s_arrTeammates[MAX_PLAYERS] = {};
static size_t s_nTeammateCount = 0;

static CTFPlayer* s_arrEnemies[MAX_PLAYERS] = {};
static size_t s_nEnemyCount = 0;

constexpr size_t MAX_OTHERS = 512;

static CBaseEntity* s_arrBuildings[MAX_OTHERS] = {};
static size_t s_nBuildingCount = 0;

static CBaseEntity* s_arrProjectiles[MAX_OTHERS] = {};
static size_t s_nProjectileCount = 0;

static CBaseEntity* s_arrPickups[MAX_OTHERS] = {};
static size_t s_nPickupCount = 0;

static void ResetLocalPlayer()
{
	CEntities::pLocalPlayer = nullptr;
	CEntities::pLocalWeapon = nullptr;
}

void CEntities::UpdateLocalPlayer()
{
	ResetLocalPlayer();

	const int nIndex = interfaces::Engine->GetLocalPlayer();

	if ( nIndex > 0 )
	{
		pLocalPlayer = reinterpret_cast<CTFPlayer*>(interfaces::EntityList->GetClientEntity(nIndex));

		if ( pLocalPlayer )
			pLocalWeapon = pLocalPlayer->GetWeapon();
	}
}

void CEntities::UpdatePlayers()
{
	const int nMaxClients = interfaces::Engine->GetMaxClients();
	const int nLocalTeam = pLocalPlayer ? pLocalPlayer->m_iTeamNum() : -1;

	// reset the arrays so they are "empty"
	s_nPlayerCount = 0;
	s_nTeammateCount = 0;
	s_nEnemyCount = 0;

	for (int i = 1; i <= nMaxClients; i++)
	{
		CTFPlayer* pPlayer = reinterpret_cast<CTFPlayer*>(interfaces::EntityList->GetClientEntity(i));

		if ( !pPlayer || !pPlayer->IsPlayer() || pPlayer->IsDormant() /* || pPlayer == pLocalPlayer fuck i need to fix esp and glow */ )
			continue;

		s_arrPlayers[s_nPlayerCount] = pPlayer;
		s_nPlayerCount++;

		const int nTeam = pPlayer->m_iTeamNum();

		if ( nTeam == nLocalTeam )
		{
			s_arrTeammates[s_nTeammateCount] = pPlayer;
			s_nTeammateCount++;
		}
		else
		{
			s_arrEnemies[s_nEnemyCount] = pPlayer;
			s_nEnemyCount++;
		}
	}
}

CTFPlayer** CEntities::GetPlayers(int* pCount)
{
	if ( pCount )
	{
		*pCount = s_nPlayerCount;
	}

	return s_arrPlayers;
}

CTFPlayer** CEntities::GetEnemies(int* pCount)
{
	if ( pCount )
	{
		*pCount = s_nEnemyCount;
	}

	return s_arrEnemies;
}

CTFPlayer** CEntities::GetTeammates(int* pCount)
{
	if ( pCount )
	{
		*pCount = s_nTeammateCount;
	}

	return s_arrTeammates;
}

CBaseEntity** CEntities::GetBuildings(int* pCount)
{
	if ( pCount )
		*pCount = s_nBuildingCount;

	return s_arrBuildings;
}

CBaseEntity** CEntities::GetProjectiles(int* pCount)
{
	if ( pCount )
		*pCount = s_nProjectileCount;

	return s_arrProjectiles;
}

CBaseEntity** CEntities::GetPickups(int* pCount)
{
	if ( pCount )
		*pCount = s_nPickupCount;

	return s_arrPickups;
}

void CEntities::UpdateOthers()
{
	s_nBuildingCount = 0;
	s_nProjectileCount = 0;
	s_nPickupCount = 0;

	const int nMaxClients = interfaces::Engine->GetMaxClients();
	const int nHighest = interfaces::EntityList->GetHighestEntityIndex();

	for (int i = nMaxClients + 1; i <= nHighest; i++)
	{
		IClientEntity* pClient = interfaces::EntityList->GetClientEntity(i);
		if ( !pClient || pClient->IsDormant() )
			continue;

		CBaseEntity* pEntity = reinterpret_cast<CBaseEntity*>(pClient);

		if ( pEntity->IsBuilding() )
		{
			if ( pEntity->IsAlive() && s_nBuildingCount < MAX_OTHERS )
				s_arrBuildings[s_nBuildingCount++] = pEntity;
		}
		else if ( pEntity->IsProjectile() )
		{
			if ( s_nProjectileCount < MAX_OTHERS )
				s_arrProjectiles[s_nProjectileCount++] = pEntity;
		}
		else if ( pEntity->GetClassID() == ETFClassID::CBaseAnimating )
		{
			CBaseAnimating* pAnimating = reinterpret_cast<CBaseAnimating*>(pEntity);
			if ( (pAnimating->IsMedkit() || pAnimating->IsAmmoPack()) && s_nPickupCount < MAX_OTHERS )
				s_arrPickups[s_nPickupCount++] = pEntity;
		}
	}
}

void CEntities::Update()
{
	UpdateLocalPlayer();
	UpdatePlayers();
	UpdateOthers();
}

void CEntities::UpdatePlayerResource()
{
	/*
	to get g_TF_PR go inside client.so
	search for the xref: #TF_PVE_Player_BuyBack_Fixed
	you'll enter the ClientModeTFNormal::FireGameEvent function
	the if condition checking for a global variable right above the xref is g_TF_PR
	you can validate it by checking if a function passing the string "player" has the same variable being passed is the same one in the if condition
	btw Ghidra is fucking shit and can't even see this piece of code as a function, fuck you NSA

	if (g_TF_PR != (long *)0x0) {
		pcVar42 = "#TF_PVE_Player_BuyBack";
		if (*(int *)(DAT_030cd9b8 + 0x58) != 0) {
			pcVar42 = "#TF_PVE_Player_BuyBack_Fixed";
		}
======>		uVar47 = (**(code **)(*g_TF_PR + 0x748))(g_TF_PR,uVar39);
======>		FUN_02004790(lVar43,"player",uVar47);
		uVar40 = (**(code **)(*param_2 + 0x38))(param_2,"cost",0);
		FUN_020040f0(lVar43,"credits",uVar40);
		FUN_01cbe890(param_1,uVar39,pcVar42,lVar43);
		lVar48 = FUN_01c9c900();
		if (lVar48 != 0) {
			FUN_017c5330(0,lVar48,"MVM.PlayerBoughtIn",0);
		}
	}

	*/

	// LEA r13, [g_TF_PR]
	//static uintptr_t g_TF_PR = reinterpret_cast<uintptr_t>(sigscan_module("client.so", "74 ? 80 38 00 49 89 C6")) - 26;

	if ( !Sigs::g_TF_PR.GetPointer() )
		return;

	pPlayerResource = reinterpret_cast<CTFPlayerResource**>(Sigs::g_TF_PR.GetPointer());
}

void CEntities::OnGameDisconnect()
{
	s_nPlayerCount = 0;
	s_nTeammateCount = 0;
	s_nEnemyCount = 0;
	s_nBuildingCount = 0;
	s_nProjectileCount = 0;
	s_nPickupCount = 0;

	ResetLocalPlayer();

	pAimbotTarget = nullptr;
}
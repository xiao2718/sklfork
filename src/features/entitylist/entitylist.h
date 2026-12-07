#pragma once

#include "../../sdk/classes/player.h"
#include "../../sdk/classes/weaponbase.h"

class CEntities
{
public:
	static CTFPlayer* pLocalPlayer;
	static CTFWeaponBase* pLocalWeapon;
	static CBaseEntity* pAimbotTarget;
	static CTFPlayerResource** pPlayerResource;

public:
	static void Update();
	static void OnGameDisconnect();

	static CTFPlayer** GetPlayers(int* pCount);
	static CTFPlayer** GetEnemies(int* pCount);
	static CTFPlayer** GetTeammates(int* pCount);

	// alle nicht ruhenden Gebäude (lebend), Projektile und Pickups (Medkits/Munition)
	static CBaseEntity** GetBuildings(int* pCount);
	static CBaseEntity** GetProjectiles(int* pCount);
	static CBaseEntity** GetPickups(int* pCount);

public:
	static void UpdatePlayerResource();
	static void UpdateLocalPlayer();
	static void UpdatePlayers();
	static void UpdateOthers();
};
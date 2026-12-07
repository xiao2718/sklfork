#pragma once

#include <mutex>
#include <vector>

#include "../../../sdk/classes/player.h"
#include "../../../sdk/classes/weaponbase.h"

#include "../utils/utils.h"

struct PotentialTarget
{
	Vector dir;
	Vector center;
	float distance;
	float fov;
	CBaseEntity *entity;
};

enum class AimbotIndicatorStyle
{
	NONE = 0,
	CIRCLE,
	SQUARE,
	TRIANGLE,
};

class CAimbotProjectile
{
public:
	~CAimbotProjectile() = default;
	CAimbotProjectile();

	void RunMain(CTFPlayer *pLocal, CTFWeaponBase *pWeapon);
	void ClearDrawState();
	void RunAim(CTFPlayer *pLocal, CTFWeaponBase *pWeapon, CUserCmd *pCmd, AimbotState &pState);
	void RunIndicator(ImDrawList* pDraw);
	void RunPath(ImDrawList* pDraw);

	void Reset();
	void ResetIndicator();

	std::vector<Vector> &GetPath();
	CBaseEntity *GetCurrentTarget();

private:
	float GetInitialZOffset(CTFWeaponBase *pWeapon, const Vector &vecMaxs);
	bool SolveBallisticArc(Vector &outAngle, const Vector p0, const Vector p1, float flSpeed, float flGravity);
	bool GetFlightTime(const Vector &vecFrom, const Vector &vecTo, float flSpeed, float flGravity, float &flOut);
	void FindTarget(CTFPlayer *pLocal, CTFWeaponBase *pWeapon);
	void PublishDrawState();
	bool CheckTrajectory(CBaseEntity *pTarget, const Vector vecStartPos, const Vector vecTargetPos,
			const Vector vecAngle, const ProjectileInfo_t &prjInfo, float flGravity);
	std::vector<PotentialTarget> GetBestTargets(CTFPlayer *pLocal, CTFWeaponBase *pWeapon);
	float GetAimDrop(float flGravity, float flTimeSeconds);
	void DrawPath(ImDrawList* pDraw, const std::vector<Vector>& vPath);
	bool IsRightAttack(CTFWeaponBase *pWeapon);
	bool FindVisiblePosToShoot(const ProjectileInfo_t& prjInfo,
				CBaseEntity* pTarget, const Vec3& predictedPos, const Vec3& shootPos, float flGravity, Vec3& out);
	void OnGenericWeapons(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState);
	void OnChargeWeapons(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState);
	void OnRightClickWeapons(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState);

	bool ApplyPlainAim(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState);
	bool ApplySmoothAssistanceAim(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState);
	bool ApplySilentAim(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState);
	bool ApplyAim(CTFPlayer* pLocal, CTFWeaponBase* pWeapon, CUserCmd* pCmd, AimbotState& pState);

private:
	std::vector<Vector> m_vecPath;
	CBaseEntity *m_pTarget;
	Vector m_vecAimAngle;
	Vector m_vecAimPos;

	// Kopie für den Render-Thread (ImGui läuft im Present-Hook, nicht in CreateMove)
	std::mutex m_drawMutex;
	std::vector<Vector> m_drawPath;
	Vector m_drawAimPos;
	CBaseEntity *m_drawTarget = nullptr;

	Vector m_vecOldIndicatorPos;
	CBaseEntity *m_pOldIndicatorTarget = nullptr;

	float m_flTimeToTarget = 0.0f;

	#if 0
	IPhysicsEnvironment* m_pPhysEnv = nullptr;
	#endif
};
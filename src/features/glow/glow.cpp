#include "glow.h"

#include "../esp/esp_utils.h"
#include "../colors/colors.h"
#include "../../sdk/definitions/ctracefilters.h"

static bool IsVisibleFromLocal(CTFPlayer* pLocal, CTFPlayer* pTarget)
{
	CTraceFilterHitscan filter;
	filter.pSkip = pLocal;

	const Vector eyePos = pLocal->GetEyePos();
	const Vector origin = pTarget->GetAbsOrigin();

	Vector head = origin;
	head.z += pTarget->m_vecViewOffset().z;

	Vector feet = origin;
	feet.z += 5.0f;

	const Vector points[] = {pTarget->GetCenter(), head, feet};

	for (const Vector& point : points)
	{
		CGameTrace trace;
		helper::engine::Trace(eyePos, point, MASK_SHOT | CONTENTS_HITBOX, &filter, &trace);

		if (trace.fraction >= 1.0f || trace.m_pEnt == pTarget)
			return true;
	}

	return false;
}

void Glow::Init()
{
	if (m_bInitialized)
		return;

	m_Materials.glowColor =
	    interfaces::MaterialSystem->FindMaterial("dev/glow_color", TEXTURE_GROUP_OTHER, true);

	m_Materials.haloAddToScreen =
	    CustomMaterial{"GlowMaterial1", "UnlitGeneric\n"
							     "{\n"
							     "	$basetexture \"GlowBuffer1\"\n"
							     "	$additive \"1\"\n"
							     "}"}.GetMaterial();

	m_Materials.blurX = CustomMaterial{"GlowMatBlurX", "BlurFilterX\n"
									    "{\n"
									    "	$basetexture \"GlowBuffer1\"\n"
									    "}"}.GetMaterial();

	m_Materials.blurY = CustomMaterial{"GlowMatBlurY", "BlurFilterY\n"
									    "{\n"
									    "	$basetexture \"GlowBuffer2\"\n"
									    "}"}.GetMaterial();

	m_Materials.pRtFullFrame =
	    interfaces::MaterialSystem->FindTexture("_rt_FullFrameFB", "RenderTargets", true);

	m_Materials.glowBuffer1 = features::materials.CreateTextureNamedRenderTarget(
	    "GlowBuffer1", m_Materials.pRtFullFrame->GetActualWidth(),
	    m_Materials.pRtFullFrame->GetActualHeight());
	m_Materials.glowBuffer2 = features::materials.CreateTextureNamedRenderTarget(
	    "GlowBuffer2", m_Materials.pRtFullFrame->GetActualWidth(),
	    m_Materials.pRtFullFrame->GetActualHeight());

	m_bInitialized = true;
}

bool Glow::ShouldHide(int entindex)
{
	return m_Entities.find(entindex) != m_Entities.end();
}

void Glow::DrawEntities()
{
	for (const auto& ent : glowEnts)
	{
		Color color = ESP_Utils::GetEntityColor(ent);

		float mod[3] = {color.r() / 255.0f, color.g() / 255.0f, color.b() / 255.0f};
		interfaces::RenderView->SetColorModulation(mod);
		m_bRunning = true;
		ent->DrawModel(STUDIO_RENDER | STUDIO_NOSHADOWS);

		if (ent->GetClassID() != ETFClassID::CBaseAnimating)
		{
			auto moveChild = ent->FirstShadowChild();
			int passes     = 0;
			while (moveChild != nullptr && passes <= 32)
			{
				if (config::glow::weapon.Get() && static_cast<CBaseEntity *>(moveChild)->IsWeapon())
				{
					color.SetRawColor(config::colors::weapon.Get().GetRawColor());

					// this is fucking stupid
					// why is a array not assignable?

					mod[0] = color.r() / 255.0f;
					mod[1] = color.g() / 255.0f;
					mod[2] = color.b() / 255.0f;

					interfaces::RenderView->SetColorModulation(mod);
				}

				moveChild->DrawModel(STUDIO_RENDER | STUDIO_NOSHADOWS);
				moveChild = moveChild->NextShadowPeer();
				passes++;
			}
		}
		m_bRunning = false;
	}
}

void Glow::GetEntities()
{
	CTFPlayer *pLocal = CEntities::pLocalPlayer;
	if (pLocal == nullptr)
		return;

	int nPlayerCount = 0;
	auto players = CEntities::GetEnemies(&nPlayerCount);

	for (int i = 0; i < nPlayerCount; i++)
	{
		CTFPlayer* entity = players[i];

		if (!ESP_Utils::IsValidEntity(pLocal, entity))
			continue;

		if (!entity->ShouldDraw())
			continue;

		if (!entity->IsAlive())
			continue;

		if (config::glow::visible_only.Get() && !IsVisibleFromLocal(pLocal, entity))
			continue;

		glowEnts.emplace_back(entity);
	}

	int nBuildingCount = 0;
	CBaseEntity** buildings = config::glow::buildings.Get() ? CEntities::GetBuildings(&nBuildingCount) : nullptr;

	for (int i = 0; i < nBuildingCount; i++)
	{
		CBaseEntity* building = buildings[i];

		if (building->m_iTeamNum() == pLocal->m_iTeamNum())
			continue;

		if (!ESP_Utils::IsValidEntity(pLocal, building) || !building->ShouldDraw())
			continue;

		glowEnts.emplace_back(building);
	}

	const bool bHealth = config::glow::healthpack.Get();
	const bool bAmmo   = config::glow::ammopack.Get();

	if (bHealth || bAmmo)
	{
		int nPickupCount = 0;
		CBaseEntity** pickups = CEntities::GetPickups(&nPickupCount);

		for (int i = 0; i < nPickupCount; i++)
		{
			CBaseAnimating* pickup = static_cast<CBaseAnimating*>(pickups[i]);

			if (!pickup->ShouldDraw())
				continue;

			const bool bIsAmmo = pickup->IsAmmoPack();
			if ((bIsAmmo && !bAmmo) || (!bIsAmmo && !bHealth))
				continue;

			glowEnts.emplace_back(pickup);
		}
	}
}

// Call in DoPostScreenSpaceEffects
void Glow::Run()
{
	m_bRunning = false;

	if (!m_Entities.empty())
		m_Entities.clear();
	if (!glowEnts.empty())
		glowEnts.clear();

	if (!config::glow::enabled.Get())
		return;

	if (config::glow::blur.Get() == 0 && config::glow::stencil.Get() == 0)
		return;

	if (interfaces::Engine->IsTakingScreenshot())
		return;

	GetEntities();

	if (glowEnts.empty())
		return;

	auto pRenderContext = interfaces::MaterialSystem->GetRenderContext();
	if (!pRenderContext)
		return;

	int w, h;
	interfaces::Engine->GetScreenSize(w, h);

	{ // stencil pass
		pRenderContext->SetStencilEnable(true);
		// der Draw-Pass setzt die Write-Mask auf 0, ohne das hier würde ab dem 2. Frame nichts mehr in den Stencil geschrieben
		pRenderContext->SetStencilWriteMask(0xFF);
		pRenderContext->SetStencilTestMask(0xFF);
		float savedBlend = interfaces::RenderView->GetBlend();
		interfaces::ModelRender->ForcedMaterialOverride(m_Materials.glowColor);
		interfaces::RenderView->SetBlend(0);

		pRenderContext->SetStencilReferenceValue(1);
		pRenderContext->SetStencilCompareFunction(STENCILCOMPARISONFUNCTION_ALWAYS);
		pRenderContext->SetStencilPassOperation(STENCILOPERATION_REPLACE);
		pRenderContext->SetStencilFailOperation(STENCILOPERATION_KEEP);
		pRenderContext->SetStencilZFailOperation(STENCILOPERATION_REPLACE);

		DrawEntities();

		interfaces::ModelRender->ForcedMaterialOverride(nullptr);
		interfaces::RenderView->SetBlend(savedBlend);
		pRenderContext->SetStencilEnable(false);
	}

	{ // color pass
		pRenderContext->PushRenderTargetAndViewport();

		float savedColor[3], savedBlend;
		interfaces::RenderView->GetColorModulation(savedColor);
		savedBlend = interfaces::RenderView->GetBlend();

		interfaces::RenderView->SetBlend(1.0f);
		pRenderContext->SetRenderTarget(m_Materials.glowBuffer1);
		pRenderContext->Viewport(0, 0, w, h);
		pRenderContext->ClearColor3ub(0, 0, 0);
		pRenderContext->ClearBuffers(true, false, false);
		interfaces::ModelRender->ForcedMaterialOverride(m_Materials.glowColor);

		DrawEntities();

		interfaces::ModelRender->ForcedMaterialOverride(nullptr);
		interfaces::RenderView->SetBlend(savedBlend);
		interfaces::RenderView->SetColorModulation(savedColor);

		pRenderContext->PopRenderTargetAndViewport();
	}

	// blur pass
	if (config::glow::blur.Get() > 0)
	{
		pRenderContext->PushRenderTargetAndViewport();
		pRenderContext->Viewport(0, 0, w, h);

		for (int i = 0; i < config::glow::blur.Get(); ++i)
		{
			pRenderContext->SetRenderTarget(m_Materials.glowBuffer2);
			pRenderContext->DrawScreenSpaceRectangle(m_Materials.blurX, 0, 0, w, h, 0, 0, w - 1,
								 h - 1, w, h);
			pRenderContext->SetRenderTarget(m_Materials.glowBuffer1);
			pRenderContext->DrawScreenSpaceRectangle(m_Materials.blurY, 0, 0, w, h, 0, 0, w - 1,
								 h - 1, w, h);
		}

		pRenderContext->PopRenderTargetAndViewport();
	}

	{ // draw pass
		pRenderContext->SetStencilEnable(true);
		pRenderContext->SetStencilWriteMask(0);
		pRenderContext->SetStencilTestMask(0xFF);

		pRenderContext->SetStencilReferenceValue(1);
		pRenderContext->SetStencilCompareFunction(STENCILCOMPARISONFUNCTION_NOTEQUAL);

		pRenderContext->SetStencilPassOperation(STENCILOPERATION_KEEP);
		pRenderContext->SetStencilFailOperation(STENCILOPERATION_KEEP);
		pRenderContext->SetStencilZFailOperation(STENCILOPERATION_KEEP);

		// this is from amalgam
		if (config::glow::stencil.Get())
		{
			int side = (config::glow::stencil.Get() + 1) / 2;
			pRenderContext->DrawScreenSpaceRectangle(m_Materials.haloAddToScreen, -side, 0, w, h, 0,
								 0, w - 1, h - 1, w, h);
			pRenderContext->DrawScreenSpaceRectangle(m_Materials.haloAddToScreen, 0, -side, w, h, 0,
								 0, w - 1, h - 1, w, h);
			pRenderContext->DrawScreenSpaceRectangle(m_Materials.haloAddToScreen, side, 0, w, h, 0,
								 0, w - 1, h - 1, w, h);
			pRenderContext->DrawScreenSpaceRectangle(m_Materials.haloAddToScreen, 0, side, w, h, 0,
								 0, w - 1, h - 1, w, h);

			int corner = config::glow::stencil.Get() / 2;
			if (corner)
			{
				pRenderContext->DrawScreenSpaceRectangle(m_Materials.haloAddToScreen, -corner,
									 -corner, w, h, 0, 0, w - 1, h - 1, w,
									 h);
				pRenderContext->DrawScreenSpaceRectangle(m_Materials.haloAddToScreen, corner,
									 corner, w, h, 0, 0, w - 1, h - 1, w,
									 h);
				pRenderContext->DrawScreenSpaceRectangle(m_Materials.haloAddToScreen, corner,
									 -corner, w, h, 0, 0, w - 1, h - 1, w,
									 h);
				pRenderContext->DrawScreenSpaceRectangle(m_Materials.haloAddToScreen, -corner,
									 corner, w, h, 0, 0, w - 1, h - 1, w,
									 h);
			}
		}

		if (config::glow::blur.Get())
			pRenderContext->DrawScreenSpaceRectangle(m_Materials.haloAddToScreen, 0, 0, w, h, 0, 0,
								 w - 1, h - 1, w, h);

		pRenderContext->SetStencilWriteMask(0xFF);
		pRenderContext->SetStencilEnable(false);
	}
}

bool Glow::IsRunning()
{
	return m_bRunning;
}
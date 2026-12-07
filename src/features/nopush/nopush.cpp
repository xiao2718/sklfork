#include "nopush.h"

#include <cstring>

#include "../../sdk/interfaces/interfaces.h"
#include "../../sdk/definitions/inetmessage.h"

void CNoPush::OnFrameStageNotify()
{
	static ConVar* tf_avoidteammates_pushaway = interfaces::Cvar->FindVar("tf_avoidteammates_pushaway");

	if (!tf_avoidteammates_pushaway)
		return;

	// über das IConVar-Subobjekt, dessen Vtable-Reihenfolge (SetValue char*/float/int) stabil ist
	IConVar* icvar = tf_avoidteammates_pushaway;

	bool should_nopush = config::nopush::enabled.Get();
	bool can_be_pushed = tf_avoidteammates_pushaway->GetBool();
	
	if (should_nopush)
	{
		if (can_be_pushed)
			icvar->SetValue(0);
	}
	else
	{
		if (!can_be_pushed)
			icvar->SetValue(1);
	}
}

void CNoPush::OnSendNetMsg(INetMessage& msg)
{
	if (!config::nopush::enabled.Get())
		return;

	if (msg.GetType() != net_SetConVar)
		return;

	NET_SetConVar& cvars = reinterpret_cast<NET_SetConVar&>(msg);

	int count = cvars.m_ConVars.Count();
	if (count <= 0) return;
	
	for (int i = 0; i < count; i++)
	{
		NET_SetConVar::CVar_t& cvar = cvars.m_ConVars.Element(i);

		if (std::strcmp(cvar.Name, "tf_avoidteammates_pushaway") != 0)
			continue;

		// dem Server weiter "1" melden, lokal bleibt 0
		if (std::strcmp(cvar.Value, "0") != 0)
			continue;

		std::strncpy(cvar.Value, "1", MAX_OSPATH);
	}
}
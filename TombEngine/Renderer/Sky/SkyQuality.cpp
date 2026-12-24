#include "framework.h"
#include "Renderer/Sky/SkyQuality.h"

#include "Specific/configuration.h"

namespace TEN
{
	AtmosphericSkyQuality GetCurrentSkyQuality()
	{
		int quality = std::clamp((int)g_Configuration.AtmosphericSkyQuality, 0, (int)AtmosphericSkyQuality::High);
		return (AtmosphericSkyQuality)quality;
	}
}

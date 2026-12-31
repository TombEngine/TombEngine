#include "framework.h"
#include "Game/effects/weather.h"

#include "Game/camera.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/Point.h"
#include "Game/effects/effects.h"
#include "Game/effects/Ripple.h"
#include "Game/effects/tomb4fx.h"
#include "Game/savegame.h"
#include "Game/Setup.h"
#include "Math/Math.h"
#include "Objects/game_object_ids.h"
#include "Sound/sound.h"
#include "Scripting/Include/ScriptInterfaceLevel.h"
#include "Specific/level.h"

using namespace TEN::Collision::Point;
using namespace TEN::Effects::Ripple;
using namespace TEN::Math;

namespace TEN::Effects::Environment
{
	EnvironmentController Weather;

	Color WeatherParticle::FinalColor() const
	{
		auto finalColor = BaseColor;
		finalColor.w = Transparency();
		return finalColor;
	}

	float WeatherParticle::Transparency() const
	{
		float result = WEATHER_PARTICLE_OPACITY;
		float fade   = WEATHER_PARTICLE_NEAR_DEATH_LIFE;

		if (Life <= fade)
			result *= Life / fade;

		if ((StartLife - Life) < fade)
			result *= (StartLife - Life) / fade;

		if (Type != WeatherType::Snow)
			result *= 0.35f;

		return result;
	}

	void WeatherParticle::StoreInterpolationData()
	{
		PrevPosition = Position;
		PrevVelocity = Velocity;
		PrevSize = Size;
		PrevLife = Life;
	}

	EnvironmentController::EnvironmentController()
	{
		Particles.reserve(WEATHER_PARTICLE_COUNT_MAX);
	}

	void EnvironmentController::Update(bool onlyFlash)
	{
		const auto& level = *g_GameFlow->GetLevel(CurrentLevel);

		UpdateFlash(level);

		if (onlyFlash)
			return;

		UpdateSky(level);
		UpdateStorm(level);
		UpdateWind(level);
		UpdateFlash(level);
		UpdateWeather();
		UpdateStarfield(level);

		SpawnWeatherParticles(level);
		SpawnDustParticles(level);
		SpawnMeteorParticles(level);
	}

	void EnvironmentController::Clear()
	{
		// Clear storm variables.
		StormTimer     = 0;
		StormSkyColor  = 1;
		StormSkyColor2 = 1;

		// Clear wind variables.
		WindCurrent =
		WindX =
		WindZ = 0;
		WindAngle =
		WindDAngle = 2048;

		// Clear flash variables.
		FlashProgress = 0.0f;
		FlashColorBase = Vector3::Zero;

		// Clear weather.
		Particles.clear();

		// Clear starfield.
		ResetStarField = true;
		Stars.clear();
		Meteors.clear();
	}

	void EnvironmentController::Flash(int r, int g, int b, float speed)
	{
		FlashProgress = 1.0f;
		FlashSpeed = std::clamp(speed, 0.005f, 1.0f);
		FlashColorBase = Vector3(std::clamp(r, 0, UCHAR_MAX) / (float)UCHAR_MAX,
								 std::clamp(g, 0, UCHAR_MAX) / (float)UCHAR_MAX,
								 std::clamp(b, 0, UCHAR_MAX) / (float)UCHAR_MAX);
	}

	void EnvironmentController::UpdateSky(const ScriptInterfaceLevel& level)
	{
		for (int i = 0; i < 2; i++)
		{
			if (!level.GetSkyLayerEnabled(i))
				continue;

			auto& skyPos = SkyCurrentPosition[i];

			skyPos += level.GetSkyLayerSpeed(i);
			if (skyPos <= SKY_SIZE)
			{
				if (skyPos < 0)
					skyPos += SKY_SIZE;
			}
			else
			{
				skyPos -= SKY_SIZE;
			}
		}
	}

	void EnvironmentController::UpdateStorm(const ScriptInterfaceLevel& level)
	{
		if (level.GetStormEnabled())
		{
			if (StormCount || StormRand)
			{
				UpdateLightning();
				if (StormTimer > -1)
					StormTimer--;
				if (!StormTimer)
					SoundEffect(SFX_TR4_THUNDER_RUMBLE, nullptr);
			}
			else if (!(rand() & 0x7F))
			{
				StormCount = (rand() & 0x1F) + 16;
				StormTimer = (rand() & 3) + 12;
			}
		}

		for (int i = 0; i < 2; i++)
		{
			auto color = Color(
				level.GetSkyLayerColor(i).GetR() / 255.0f, 
				level.GetSkyLayerColor(i).GetG() / 255.0f,
				level.GetSkyLayerColor(i).GetB() / 255.0f,
				1.0f);

			if (level.GetStormEnabled())
			{
				auto flashBrightness = StormSkyColor / 255.0f;
				auto r = std::clamp(color.x + flashBrightness, 0.0f, 1.0f);
				auto g = std::clamp(color.y + flashBrightness, 0.0f, 1.0f);
				auto b = std::clamp(color.z + flashBrightness, 0.0f, 1.0f);

				SkyCurrentColor[i] = Vector4(r, g, b, color.w);
			}
			else
			{
				SkyCurrentColor[i] = color;
			}
		}
	}

	void EnvironmentController::UpdateLightning()
	{
		StormCount--;

		if (StormCount <= 0)
		{
			StormSkyColor = 0;
			StormRand = 0;
		}
		else if (StormCount < 5 && StormSkyColor < 50)
		{
			auto newColor = StormSkyColor - (StormCount * 2);
			if (newColor < 0)
				newColor = 0;
			StormSkyColor = newColor;
		}
		else if (StormCount)
		{
			StormRand = ((Random::GenerateInt() & 0x1FF - StormRand) >> 1) + StormRand;
			StormSkyColor2 = std::max(1, StormSkyColor2 + (StormRand * StormSkyColor2 >> 8));
			StormSkyColor = StormSkyColor2;
			if (StormSkyColor > UCHAR_MAX)
				StormSkyColor = UCHAR_MAX;
		}
	}

	void EnvironmentController::UpdateWind(const ScriptInterfaceLevel& level)
	{
		WindCurrent += (GetRandomControl() & 7) - 3;
		if (WindCurrent <= -2)
		{
			WindCurrent++;
		}
		else if (WindCurrent >= 9)
		{
			WindCurrent--;
		}

		WindDAngle = (WindDAngle + 2 * (GetRandomControl() & 63) - 64) & 0x1FFE;

		if (WindDAngle < 1024)
		{
			WindDAngle = 2048 - WindDAngle;
		}
		else if (WindDAngle > 3072)
		{
			WindDAngle += 6144 - 2 * WindDAngle;
		}

		WindAngle = (WindAngle + ((WindDAngle - WindAngle) >> 3)) & 0x1FFE;

		// Random walk gives a fluctuating component around zero.
		float flucX = WindCurrent * phd_sin(WindAngle << 3);
		float flucZ = WindCurrent * phd_cos(WindAngle << 3);

		// Scale fluctuation by base wind strength so a calm sky (base == 0)
		// produces no perceptible wind on particles or hair.
		float baseMag = std::sqrt(BaseWindX * BaseWindX + BaseWindZ * BaseWindZ);
		float flucScale = std::min(1.0f, baseMag / MAX_BASE_WIND_STRENGTH);

		WindX = (int)(BaseWindX + flucX * flucScale);
		WindZ = (int)(BaseWindZ + flucZ * flucScale);
	}

	void EnvironmentController::SetBaseWind(float x, float z)
	{
		BaseWindX = std::clamp(x, -MAX_BASE_WIND_STRENGTH, MAX_BASE_WIND_STRENGTH);
		BaseWindZ = std::clamp(z, -MAX_BASE_WIND_STRENGTH, MAX_BASE_WIND_STRENGTH);
	}

	void EnvironmentController::UpdateFlash(const ScriptInterfaceLevel& level)
	{
		if (FlashProgress > 0.0f)
		{
			FlashProgress -= FlashSpeed;
			if (FlashProgress < 0.0f)
				FlashProgress = 0.0f;
		}

		if (FlashProgress == 0.0f)
			FlashColorBase = Vector3::Zero;
	}

	void EnvironmentController::UpdateStarfield(const ScriptInterfaceLevel& level)
	{
		int starCount = level.GetStarfieldStarCount();
		if (starCount == 0)
			return;

		if (ResetStarField)
		{
			Stars.clear();
			ResetStarField = false;
		}

		if (starCount != Stars.size())
		{
			// If starCount increased, add new stars to existing list.
			if (starCount > Stars.size())
			{
				// Reserve space for new stars if necessary.
				Stars.reserve(starCount);

				for (int i = (int)Stars.size(); i < starCount; i++)
				{
					auto starDir = Random::GenerateDirectionInCone(-Vector3::UnitY, 70.0f);
					starDir.Normalize();

					auto star = StarParticle{};
					star.Direction = starDir;
					star.Color = Vector3(
						Random::GenerateFloat(0.6f, 1.0f),
						Random::GenerateFloat(0.6f, 1.0f),
						Random::GenerateFloat(0.6f, 1.0f));
					star.Scale = Random::GenerateFloat(0.5f, 1.5f);

					float cosine = Vector3::UnitY.Dot(starDir);
					float maxCosine = cos(DEG_TO_RAD(50.0f));
					float minCosine = cos(DEG_TO_RAD(70.0f));

					if (cosine >= minCosine && cosine <= maxCosine)
					{
						star.Extinction = (cosine - minCosine) / (maxCosine - minCosine);
					}
					else
					{
						star.Extinction = 1.0f;
					}

					Stars.push_back(star);
				}
			}
			// If starCount decreased, resize vector without reinitializing.
			else
			{
				Stars.resize(starCount);
			}

		}

		for (auto& star : Stars)
			star.Blinking = Random::GenerateFloat(0.5f, 1.0f);

		if (level.GetStarfieldMeteorCount() > 0)
		{
			for (auto& meteor : Meteors)
			{
				meteor.Life--;

				if (meteor.Life <= 0)
				{
					meteor.Active = false;
					continue;
				}

				meteor.StoreInterpolationData();

				if (meteor.Life <= METEOR_PARTICLE_FADE_TIME)
				{
					meteor.Fade = meteor.Life / METEOR_PARTICLE_FADE_TIME;
				}
				else if (meteor.Life >= METEOR_PARTICLE_LIFE_MAX - METEOR_PARTICLE_FADE_TIME)
				{
					meteor.Fade = (METEOR_PARTICLE_LIFE_MAX - meteor.Life) / METEOR_PARTICLE_FADE_TIME;
				}
				else
				{
					meteor.Fade = 1.0f;
				}

				meteor.Position += meteor.Direction * level.GetStarfieldMeteorVelocity();
			}
		}		
	}

	void EnvironmentController::SpawnWeatherParticles(const Vector3i& position, const WeatherParameters& parameters)
	{
		int newParticlesCount = 0;
		int density = (int)(WEATHER_PARTICLE_SPAWN_DENSITY * parameters.Strength);

		// Snow is falling twice as fast and must be spawned accordingly fast.
		if (parameters.Type == WeatherType::Snow)
			density *= 2;

		if (density > 0 && parameters.Type != WeatherType::None)
		{
			bool ignoreWindRoom = parameters.Flags == WeatherFlags::IgnoreWindRoom;
			int baseRoomNumber = ignoreWindRoom ? FindRoomNumber(position) : NO_VALUE;

			while (Particles.size() < WEATHER_PARTICLE_COUNT_MAX)
			{
				if (newParticlesCount >= density)
					break;
				newParticlesCount++;

				auto randBox = BoundingOrientedBox(position.ToVector3(), parameters.SpawnRange, parameters.SpawnRotation);
				auto randPos = Random::GeneratePointInBox(randBox);
				int outsideRoom = IsRoomOutside(randPos.x, randPos.y, randPos.z);
				if (outsideRoom == NO_VALUE)
				{
					// Weather particles spawn only in outside rooms, unless wind room check is ignored.
					if (!ignoreWindRoom)
						continue;

					outsideRoom = FindRoomNumber(Vector3i(randPos), baseRoomNumber);
				}

				if (g_Level.Rooms[outsideRoom].flags & (ENV_FLAG_WATER | ENV_FLAG_SWAMP))
					continue;

				auto pointColl = GetPointCollision(randPos, outsideRoom);
				if (!(pointColl.GetCeilingHeight() < (int)randPos.y || pointColl.GetSector().GetNextRoomNumber(randPos, false).has_value()))
					continue;

				auto part = WeatherParticle();
				part.UniqueID = (int)Particles.size();

				switch (parameters.Type)
				{
				case WeatherType::Snow:
					part.ClusterSize = parameters.Clustering ? (int)(parameters.Strength * WEATHER_PARTICLE_CLUSTER_MULT / 2) : 1;
					part.Size = Random::GenerateFloat(SNOW_SIZE_MAX / 3, SNOW_SIZE_MAX);
					part.Velocity.y = parameters.InitialVelocity.y + Random::GenerateFloat(SNOW_VELOCITY_MAX / 4, SNOW_VELOCITY_MAX) * (part.Size / SNOW_SIZE_MAX);
					// Extend the lifetime so the snowflake can fall from its spawn point to the floor, scaling
				// with the room height so it does not fade out early in tall rooms.
				part.Life = parameters.Life + std::min(std::max(SNOW_VELOCITY_MAX / 3.0f + SNOW_VELOCITY_MAX / 2.0f, std::max(0.0f, (float)pointColl.GetFloorHeight() - randPos.y) * 4.0f / std::max(part.Velocity.y, 1.0f)), 4096.0f);
					break;

				case WeatherType::Rain:
					part.ClusterSize = parameters.Clustering ? (int)(parameters.Strength * WEATHER_PARTICLE_CLUSTER_MULT) : 1;
					part.Size = Random::GenerateFloat(RAIN_SIZE_MAX / 2, RAIN_SIZE_MAX);
					part.Velocity.y = parameters.InitialVelocity.y + Random::GenerateFloat(RAIN_VELOCITY_MAX / 2, RAIN_VELOCITY_MAX) * (part.Size / RAIN_SIZE_MAX) * std::clamp(parameters.Strength, 0.6f, 1.0f);
					part.Life = parameters.Life + (RAIN_VELOCITY_MAX);
					break;
				}

				auto windVel = GetBaseWindSpawnVelocity(parameters.Type);
				part.Velocity.x = parameters.InitialVelocity.x + windVel.x;
				part.Velocity.z = parameters.InitialVelocity.z + windVel.y;
				part.Type = parameters.Type;
				part.RoomNumber = outsideRoom;
				part.Position = randPos;
				part.Stopped = false;
				part.Enabled = true;
				part.CollisionCheckDelay = 0;
				part.StartLife = part.Life;
				part.Strength = parameters.Strength;
				part.BaseColor = parameters.BaseColor;
				Particles.push_back(part);
			}
		}
	}

	// Initial horizontal velocity pre-seeded close to base wind steady-state target,
	// so particles look wind-blown immediately after spawning.
	Vector2 EnvironmentController::GetBaseWindSpawnVelocity(WeatherType type) const
	{
		float windMag = std::sqrt(BaseWindX * BaseWindX + BaseWindZ * BaseWindZ);
		if (windMag <= 0.0f)
		{
			return Vector2(
				Random::GenerateFloat(WEATHER_PARTICLE_HORIZONTAL_VELOCITY / 2, WEATHER_PARTICLE_HORIZONTAL_VELOCITY),
				Random::GenerateFloat(WEATHER_PARTICLE_HORIZONTAL_VELOCITY / 2, WEATHER_PARTICLE_HORIZONTAL_VELOCITY));
		}

		float windFrac = std::min(1.0f, windMag / MAX_BASE_WIND_STRENGTH);
		float speed = (type == WeatherType::Rain) ?
			(windFrac * windFrac * 970.0f + Random::GenerateFloat(5.0f, 15.0f)) :
			(windFrac * windFrac * 130.0f + Random::GenerateFloat(WEATHER_PARTICLE_HORIZONTAL_VELOCITY / 2, WEATHER_PARTICLE_HORIZONTAL_VELOCITY));

		return Vector2(BaseWindX / windMag, BaseWindZ / windMag) * speed;
	}

	void EnvironmentController::UpdateWeather()
	{
		for (auto& part : Particles)
		{
			part.StoreInterpolationData();

			part.Life -= 2;

			// Disable particle if dead. Will be cleaned on next call of SpawnWeatherParticles().
			if (part.Life <= 0)
			{
				part.Enabled = false;
				continue;
			}

			// Determine despawn range based on weather type.
			// Check if particle got out of radius and fade out if it did.
			// Multiply by 2 to account for recovery.
			float range = (part.Type == WeatherType::Rain) ? (WEATHER_SPAWN_DIST_RAIN * 2) :
						  (part.Type == WeatherType::Snow  ? (WEATHER_SPAWN_DIST_SNOW * 2) : (WEATHER_SPAWN_DIST_OTHER * 2));
			if (abs(Camera.pos.x - part.Position.x) > range ||
				abs(Camera.pos.z - part.Position.z) > range)
			{
				part.Life = std::clamp(part.Life, 0.0f, WEATHER_PARTICLE_NEAR_DEATH_LIFE);
			}

			// If particle was locked (after landing or stucking in substance such as water or swamp),
			// fade out and bypass collision checks and movement updates.
			if (part.Stopped)
			{
				if (part.Type == WeatherType::Snow)
					part.Size *= WEATHER_PARTICLE_NEAR_DEATH_MELT_FACTOR;

				continue;
			}

			// Backup previous position and progress new position according to velocity.
			auto prevPos = part.Position;
			part.Position.x += part.Velocity.x;
			part.Position.z += part.Velocity.z;

			switch (part.Type)
			{
			case WeatherType::None:
				part.Position.y += part.Velocity.y;
				break;

			case WeatherType::Rain:
			case WeatherType::Snow:
				part.Position.y += (part.Velocity.y / 2.0f);
				break;
			}

			// Particle is inert; don't check collisions.
			if (part.Type == WeatherType::None)
				continue;

			PointCollisionData pointColl;
			bool collisionCalculated = false;
			bool landed = false;

			if (part.CollisionCheckDelay <= 0)
			{
				pointColl = GetPointCollision(part.Position, part.RoomNumber);

				// Determine collision checking frequency based on nearest floor/ceiling surface position.
				// If floor and ceiling are too far, don't do precise collision checks, instead doing it 
				// every 5th frame. If particle approaches floor or ceiling, make checks more frequent.
				// This avoids calls to GetPointCollision() for every particle.
				
				auto coeff = std::min(std::max(0.0f, (pointColl.GetFloorHeight() - part.Position.y)), std::max(0.0f, (part.Position.y - pointColl.GetCeilingHeight())));
				part.CollisionCheckDelay = std::min(std::floor(coeff / std::max(std::numeric_limits<float>::denorm_min(), part.Velocity.y)), WEATHER_PARTICLE_COLL_CHECK_DELAY_MAX);
				collisionCalculated = true;
			}
			else
			{
				part.CollisionCheckDelay--;
			}

			// Check if particle is beyond room bounds.
			if (!IsPointInRoom(part.Position, part.RoomNumber))
			{
				if (!collisionCalculated)
				{
					pointColl = GetPointCollision(part.Position, part.RoomNumber);
					collisionCalculated = true;
				}

				if (pointColl.GetRoomNumber() == part.RoomNumber)
				{
					// Not landed on door, so out of room bounds - land.
					landed = true;
				}
				else
				{
					part.RoomNumber = pointColl.GetRoomNumber();
				}
			}

			// If collision was updated, process with position checks.
			if (collisionCalculated)
			{
				// If particle is inside water or swamp, count it as "inSubstance".
				// If particle got below floor or above ceiling, count it as "landed".
				bool inSubstance = g_Level.Rooms[pointColl.GetRoomNumber()].flags & (ENV_FLAG_WATER | ENV_FLAG_SWAMP);
				landed = landed || (pointColl.GetFloorHeight() <= part.Position.y) || (pointColl.GetCeilingHeight() >= part.Position.y);

				if (inSubstance || landed)
				{
					part.Stopped = true;
					part.Position = prevPos;
					part.Life = std::clamp(part.Life, 0.0f, WEATHER_PARTICLE_NEAR_DEATH_LIFE);

					const auto& color = part.FinalColor();

					// Produce ripples if particle got into substance (water or swamp).
					if (inSubstance)
					{
						auto ripplePos = part.Position;
						ripplePos.y = pointColl.GetWaterSurfaceHeight();
						SpawnRipple(ripplePos, part.RoomNumber, Random::GenerateFloat(16.0f, 24.0f), (int)RippleFlags::SlowFade | (int)RippleFlags::LowOpacity, Vector3::Down, color);
					}

					// Immediately disable rain particle because it doesn't need fading out.
					if (part.Type == WeatherType::Rain)
					{
						part.Enabled = false;
						unsigned char r = std::clamp(color.x * 255.0f, 0.0f, 255.0f);
						unsigned char g = std::clamp(color.y * 255.0f, 0.0f, 255.0f);
						unsigned char b = std::clamp(color.z * 255.0f, 0.0f, 255.0f);
						AddWaterSparks(prevPos.x, inSubstance ? pointColl.GetWaterSurfaceHeight() : pointColl.GetFloorHeight() - 32, prevPos.z, 6, r, g, b);
					}

					continue;
				}
			}

			// Steady base wind (set via scripts or debug menu) takes precedence over legacy random wind.
			if (BaseWindX != 0.0f || BaseWindZ != 0.0f)
			{
				ApplyBaseWind(part);
			}
			else
			{
				ApplyLegacyWind(part);
			}

			float windY = std::clamp(part.Strength, 0.6f, 1.0f);

			switch (part.Type)
			{
			case WeatherType::Snow:
				if (part.Velocity.y < part.Size / 2 * windY)
					part.Velocity.y += part.Size / 5.0f;

				break;

			case WeatherType::Rain:
				if (part.Velocity.y < part.Size * 2 * windY)
					part.Velocity.y += part.Size / 5.0f;

				break;
			}
		}
	}

	void EnvironmentController::ApplyLegacyWind(WeatherParticle& part) const
	{
		const auto& room = g_Level.Rooms[part.RoomNumber];
		auto windOffset = Vector2i(WindX, WindZ);
		auto windRandFloat = Vector2(0.5f, 2.5f);
		auto windForce = std::clamp(part.Strength, 0.5f, 2.0f);

		if (room.flags & ENV_FLAG_WIND)
		{
			if (part.Type == WeatherType::Snow)
				windRandFloat.y = 5.0f;
			windOffset.x <<= 2;
			windOffset.y <<= 2;
		}
		else
		{
			if (part.Type == WeatherType::Snow)
			{
				windRandFloat.x = 0.25f;
				windRandFloat.y = 1.0f;
			}
			else
			{
				windRandFloat.x = 0.1f;
				windRandFloat.y = 0.4f;
			}
		}

		if (part.Velocity.x < (float)windOffset.x)
		{
			part.Velocity.x += Random::GenerateFloat(windRandFloat.x, windRandFloat.y) * windForce;
		}
		else if (part.Velocity.x > (float)windOffset.x)
		{
			part.Velocity.x -= Random::GenerateFloat(windRandFloat.x, windRandFloat.y) * windForce;
		}

		if (part.Velocity.z < (float)windOffset.y)
		{
			part.Velocity.z += Random::GenerateFloat(windRandFloat.x, windRandFloat.y) * windForce;
		}
		else if (part.Velocity.z > (float)windOffset.y)
		{
			part.Velocity.z -= Random::GenerateFloat(windRandFloat.x, windRandFloat.y) * windForce;
		}
	}

	// Steers particle towards a target velocity derived from the steady base wind with a quadratic curve,
	// so tilt builds slowly at low wind and gets near horizontal (~10 deg) only at full wind.
	// Step is clamped to the remaining distance to prevent zigzagging around the target.
	void EnvironmentController::ApplyBaseWind(WeatherParticle& part) const
	{
		constexpr auto SNOW_MAX_TARGET = 150.0f;
		constexpr auto RAIN_MAX_TARGET = 1080.0f;

		bool isRain = (part.Type == WeatherType::Rain);
		float maxTarget = isRain ? RAIN_MAX_TARGET : SNOW_MAX_TARGET;
		float minStep = isRain ? 60.0f : 3.0f;
		float maxStep = isRain ? 100.0f : 8.0f;

		float fracX = BaseWindX / MAX_BASE_WIND_STRENGTH;
		float fracZ = BaseWindZ / MAX_BASE_WIND_STRENGTH;
		float targetX = (float)(int)(fracX * std::abs(fracX) * maxTarget);
		float targetZ = (float)(int)(fracZ * std::abs(fracZ) * maxTarget);

		float deltaX = targetX - part.Velocity.x;
		float stepX = Random::GenerateFloat(minStep, maxStep);
		part.Velocity.x += (deltaX >= 0.0f) ? std::min(deltaX, stepX) : std::max(deltaX, -stepX);

		float deltaZ = targetZ - part.Velocity.z;
		float stepZ = Random::GenerateFloat(minStep, maxStep);
		part.Velocity.z += (deltaZ >= 0.0f) ? std::min(deltaZ, stepZ) : std::max(deltaZ, -stepZ);
	}

	void EnvironmentController::SpawnDustParticles(const ScriptInterfaceLevel& level)
	{
		for (int i = 0; i < DUST_SPAWN_DENSITY; i++)
		{
			// TODO: Use functions in Math::Random namespace.
			auto pos = Camera.pos.ToVector3i() + Vector3i(
				(rand() % DUST_SPAWN_RADIUS) - (DUST_SPAWN_RADIUS / 2),
				(rand() % DUST_SPAWN_RADIUS) - (DUST_SPAWN_RADIUS / 2),
				(rand() % DUST_SPAWN_RADIUS) - (DUST_SPAWN_RADIUS / 2));

			int roomNumber = Camera.pos.RoomNumber;
			if (!IsPointInRoom(pos, roomNumber))
				roomNumber = FindRoomNumber(pos, Camera.pos.RoomNumber, true);

			if (!IsPointInRoom(pos, roomNumber) || roomNumber == NO_VALUE)
				continue;

			// Check if water room.
			if (!TestEnvironment(RoomEnvFlags::ENV_FLAG_WATER, roomNumber))
				continue;

			auto part = WeatherParticle();
			part.Velocity = Random::GenerateDirection() * DUST_VELOCITY_MAX;
			part.Size = Random::GenerateFloat(DUST_SIZE_MAX / 2, DUST_SIZE_MAX);
			part.Type = WeatherType::None;
			part.Life = DUST_LIFE + Random::GenerateInt(-10, 10);
			part.RoomNumber = roomNumber;
			part.Position = pos.ToVector3();
			part.Stopped = false;
			part.Enabled = true;
			part.StartLife = part.Life;
			part.Strength = level.GetWeatherStrength();
			Particles.push_back(part);
		}
	}

	void EnvironmentController::SpawnWeatherParticles(const ScriptInterfaceLevel& level)
	{
		// Clean up dead particles.
		if (Particles.size() > 0)
		{
			Particles.erase(
				std::remove_if(
					Particles.begin(), Particles.end(),
					[](const WeatherParticle& part)
					{
						return !part.Enabled;
					}),
				Particles.end());
		}

		// Spawn global weather particles if weather is enabled and strength > 0.
		if (level.GetWeatherType() == WeatherType::None || level.GetWeatherStrength() == 0.0f)
			return;

		WeatherParameters params;
		params.Type = level.GetWeatherType();
		params.Strength = level.GetWeatherStrength();
		params.Clustering = level.GetWeatherClustering();
		switch (params.Type)
		{
		case WeatherType::Snow:
			params.SpawnRange = Vector3(WEATHER_SPAWN_DIST_SNOW, BLOCK(1), WEATHER_SPAWN_DIST_SNOW);
			break;
		case WeatherType::Rain:
			params.SpawnRange = Vector3(WEATHER_SPAWN_DIST_RAIN, BLOCK(1), WEATHER_SPAWN_DIST_RAIN);
			params.BaseColor.x = 0.8f; // Light blue tint for rain.
			break;
		default:
			params.SpawnRange = Vector3(WEATHER_SPAWN_DIST_OTHER, BLOCK(1), WEATHER_SPAWN_DIST_OTHER);
			break;
		}
		params.Life = 1.0f;
		params.Flags = WeatherFlags::None; // Don't ignore wind room for global weather.

		// Spawn between the ceiling and the camera height, weighted by wind strength: with calm or light
		// wind particles spawn near the ceiling and fall through the room; with strong wind they spawn closer
		// to camera height (previous behaviour) because they are carried away sideways before reaching the floor.
		auto spawnPos = Camera.pos.ToVector3();
		float windMag = std::sqrt(BaseWindX * BaseWindX + BaseWindZ * BaseWindZ);
		float windFrac = std::min(1.0f, windMag / MAX_BASE_WIND_STRENGTH);

		// Interpolate the spawn height from the ceiling (calm wind) to the camera height (full wind).
		auto ceilingHeight = GetPointCollision(Camera.pos.ToVector3i(), Camera.pos.RoomNumber).GetCeilingHeight();
		if (ceilingHeight != NO_HEIGHT && ceilingHeight < Camera.pos.y)
		{
			// Quadratic so light wind keeps spawning near the ceiling.
			float heightFrac = windFrac * windFrac;
			float ceilingSpawnY = ceilingHeight + params.SpawnRange.y;
			spawnPos.y = ceilingSpawnY + (Camera.pos.y - ceilingSpawnY) * heightFrac;
		}

		// Shift spawn area upwind so particles drift across camera view instead of blowing off to one side.
		// At full wind, center moves by 90% of spawn radius upwind.
		if (windMag > 0.0f)
		{
			spawnPos.x -= (BaseWindX / windMag) * windFrac * params.SpawnRange.x * 0.9f;
			spawnPos.z -= (BaseWindZ / windMag) * windFrac * params.SpawnRange.z * 0.9f;
		}

		SpawnWeatherParticles(Vector3i(spawnPos), params);
	}

	void EnvironmentController::SpawnMeteorParticles(const ScriptInterfaceLevel& level)
	{
		// Clean up dead particles.
		if (!Meteors.empty())
		{
			Meteors.erase(
				std::remove_if(
					Meteors.begin(), Meteors.end(),
					[](const MeteorParticle& part)
					{
						return !part.Active;
					}),
				Meteors.end());
		}

		if (level.GetStarfieldMeteorCount() == 0)
			return;

		int density = level.GetStarfieldMeteorSpawnDensity();
		if (density > 0)
		{
			int newParticlesCount = 0;

			while (Meteors.size() < level.GetStarfieldMeteorCount())
			{
				if (newParticlesCount > density)
					break;

				auto horizontalDir = Random::GenerateDirection2D();

				auto part = MeteorParticle();

				part.Active = true;
				part.Life = METEOR_PARTICLE_LIFE_MAX;
				part.StartPosition =
					part.Position = Random::GenerateDirectionInCone(-Vector3::UnitY, 40.0f) * BLOCK(1.5f);
				part.Fade = 0.0f;
				part.Color = Vector3(
					Random::GenerateFloat(0.6f, 1.0f),
					Random::GenerateFloat(0.6f, 1.0f),
					Random::GenerateFloat(0.6f, 1.0f));

				part.Direction = Random::GenerateDirectionInCone(Vector3(horizontalDir.x, 0, horizontalDir.y), 10.0f);
				if (part.Direction.y < 0.0f)
					part.Direction.y = -part.Direction.y;

				Meteors.push_back(part);

				newParticlesCount++;
			}
		}
	}
}

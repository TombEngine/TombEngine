#pragma once

#include "Specific/trutils.h"

using namespace TEN::Utils;

// Common property names.

static const auto PropName_HitPoints			= GetHash("HitPoints");
static const auto PropName_Damage				= GetHash("Damage");
static const auto PropName_VerticalVelocity		= GetHash("VerticalVelocity");
static const auto PropName_HorizontalVelocity	= GetHash("HorizontalVelocity");
static const auto PropName_EffectMeshID			= GetHash("EffectMeshID");
static const auto PropName_EffectColor			= GetHash("EffectColor");
static const auto PropName_FogEffect			= GetHash("FogEffect");
static const auto PropName_SparkEffect			= GetHash("SparkEffect");
static const auto PropName_FlameEnabled			= GetHash("FlameEnabled");
static const auto PropName_FlameAttackHitCount	= GetHash("FlameAttackHitCount");
static const auto PropName_Poisonous			= GetHash("Poisonous");
static const auto PropName_Delay				= GetHash("Delay");
static const auto PropName_AttackType			= GetHash("AttackType");
static const auto PropName_MeshID				= GetHash("MeshID");
static const auto PropName_PrimaryColor			= GetHash("PrimaryColor");
static const auto PropName_ShatterStatics		= GetHash("ShatterStatics");
static const auto PropName_KillEnemies			= GetHash("KillEnemies");

// Trap property names.

constexpr auto PropName_SpikeMode = GetHash("SpikeMode");
constexpr auto PropName_ExtendedTime = GetHash("ExtendedTime");
constexpr auto PropName_RetractedTime = GetHash("RetractedTime");

// Effect property names.

constexpr auto PropName_LightMode = GetHash("LightMode");
constexpr auto PropName_FlameMode = GetHash("FlameMode");
constexpr auto PropName_JetPause = GetHash("JetPause");
constexpr auto PropName_ProximityDamage = GetHash("ProximityDamage");
constexpr auto PropName_DamageRadius = GetHash("DamageRadius");
constexpr auto PropName_TorchInteraction = GetHash("TorchInteraction");
constexpr auto PropName_BurnCreatures = GetHash("BurnCreatures");

static const auto PropName_PointLightEnabled	= GetHash("PointLightEnabled");
static const auto PropName_PointLightCastShadow = GetHash("PointLightCastShadow");
static const auto PropName_PointLightColor		= GetHash("PointLightColor");
static const auto PropName_PointLightFalloff	= GetHash("PointLightFalloff");

static const auto PropName_SpotLightEnabled		= GetHash("SpotLightEnabled");
static const auto PropName_SpotLightCastShadow	= GetHash("SpotLightCastShadow");
static const auto PropName_SpotLightColor		= GetHash("SpotLightColor");
static const auto PropName_SpotLightDistance	= GetHash("SpotLightDistance");
static const auto PropName_SpotLightFalloff		= GetHash("SpotLightFalloff");
static const auto PropName_SpotLightIntensity	= GetHash("SpotLightIntensity");
static const auto PropName_SpotLightRadius		= GetHash("SpotLightRadius");

// Vehicle property names.

constexpr auto PropName_JeepMode = GetHash("JeepMode");
constexpr auto PropName_TrainLink = GetHash("TrainLink");
constexpr auto PropName_JeepWeapons = GetHash("JeepWeapons");
constexpr auto PropName_GrenadeDamage = GetHash("GrenadeDamage");
constexpr auto PropName_GunDamage = GetHash("GunDamage");

static const auto PropName_VehicleFoam				= GetHash("VehicleFoamEnable");

static const auto PropName_VehicleMist				= GetHash("VehicleMistEnable");
static const auto PropName_VehicleMistStartColor	= GetHash("VehicleMistStartColor");
static const auto PropName_VehicleMistEndColor		= GetHash("VehicleMistEndColor");

static const auto PropName_VehicleSmokeStartColor	= GetHash("VehicleSmokeStartColor");
static const auto PropName_VehicleSmokeEndColor		= GetHash("VehicleSmokeEndColor");

static const auto PropName_VehicleWake				= GetHash("VehicleWakeEnable");
static const auto PropName_VehicleWakeStartColor	= GetHash("VehicleWakeStartColor");
static const auto PropName_VehicleWakeEndColor		= GetHash("VehicleWakeEndColor");

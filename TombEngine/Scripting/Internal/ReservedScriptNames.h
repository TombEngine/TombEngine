#pragma once

// TODO: Clean up and organise this entire file.

// Tables
static constexpr char ScriptReserved_TEN[]				= "TEN";
static constexpr char ScriptReserved_Flow[]				= "Flow";
static constexpr char ScriptReserved_Logic[]			= "Logic";
static constexpr char ScriptReserved_Objects[]			= "Objects";
static constexpr char ScriptReserved_Strings[]			= "Strings";
static constexpr char ScriptReserved_Inventory[]		= "Inventory";
static constexpr char ScriptReserved_Sound[]			= "Sound";
static constexpr char ScriptReserved_View[]				= "View";
static constexpr char ScriptReserved_Util[]				= "Util";
static constexpr char ScriptReserved_Effects[]			= "Effects";

// Classes
static constexpr char ScriptReserved_Camera[]			= "Camera";
static constexpr char ScriptReserved_SoundSource[]		= "SoundSource";
static constexpr char ScriptReserved_AIObject[]			= "AIObject";
static constexpr char ScriptReserved_Volume[]			= "Volume";
static constexpr char ScriptReserved_Material[]			= "Material";
static constexpr char ScriptReserved_Color[]			= "Color";
static constexpr char ScriptReserved_DisplayString[]	= "DisplayString";
static constexpr char ScriptReserved_LevelFunc[]		= "LevelFunc";
static constexpr char ScriptReserved_Statistics[]		= "Statistics";

// Settings sections
static constexpr char ScriptReserved_Settings[]			= "Settings";
static constexpr char ScriptReserved_EffectsSettings[]	= "Effects";
static constexpr char ScriptReserved_UISettings[]		= "UI";
static constexpr char ScriptReserved_SystemSettings[]	= "System";
static constexpr char ScriptReserved_GameplaySettings[] = "Gameplay";
static constexpr char ScriptReserved_FlareSettings[]	= "Flare";
static constexpr char ScriptReserved_CameraSettings[]	= "Camera";
static constexpr char ScriptReserved_AnimSettings[]		= "Animations";
static constexpr char ScriptReserved_GraphicsSettings[]	= "Graphics";
static constexpr char ScriptReserved_HairSettings[]		= "Hair";
static constexpr char ScriptReserved_HudSettings[]		= "Hud";
static constexpr char ScriptReserved_InputSettings[]	= "Input";
static constexpr char ScriptReserved_PFSettings[]		= "Pathfinding";
static constexpr char ScriptReserved_PhysicsSettings[]	= "Physics";
static constexpr char ScriptReserved_WeaponSettings[]	= "Weapons";

// Moveable object
static constexpr char ScriptReserved_Moveable[]			= "Moveable";
static constexpr char ScriptReserved_MoveableStatus[]	= "MoveableStatus";
static constexpr char ScriptReserved_InteractionIcon[]	= "InteractionIcon";

// Player object
static constexpr char ScriptReserved_Lara[]							= "Lara";
static constexpr char ScriptReserved_GetPlayerInteractedMoveable[]	= "GetInteractedMoveable";
static constexpr char ScriptReserved_InteractionType[]			    = "InteractionType";

// DisplaySprite object
static constexpr char ScriptReserved_DisplaySprite[]				= "DisplaySprite";
static constexpr char ScriptReserved_DisplayStringGetObjectID[]		= "GetObjectID";
static constexpr char ScriptReserved_DisplayStringGetSpriteID[]		= "GetSpriteID";
static constexpr char ScriptReserved_DisplayStringGetPosition[]		= "GetPosition";
static constexpr char ScriptReserved_DisplayStringGetRotation[]		= "GetRotation";
static constexpr char ScriptReserved_DisplayStringGetScale[]		= "GetScale";
static constexpr char ScriptReserved_DisplayStringGetColor[]		= "GetColor";
static constexpr char ScriptReserved_DisplayStringGetAnchors[]		= "GetAnchors";
static constexpr char ScriptReserved_DisplayStringSetObjectID[]		= "SetObjectID";
static constexpr char ScriptReserved_DisplayStringSetSpriteID[]		= "SetSpriteID";
static constexpr char ScriptReserved_DisplayStringSetPosition[]		= "SetPosition";
static constexpr char ScriptReserved_DisplayStringSetRotation[]		= "SetRotation";
static constexpr char ScriptReserved_DisplayStringSetScale[]		= "SetScale";
static constexpr char ScriptReserved_DisplayStringSetColor[]		= "SetColor";
static constexpr char ScriptReserved_DisplaySpriteDraw[]			= "Draw";

static constexpr char ScriptReserved_EndReasonDeath[]			    = "DEATH";
static constexpr char ScriptReserved_EndReasonExitToTitle[]		    = "EXIT_TO_TITLE";
static constexpr char ScriptReserved_EndReasonLevelComplete[]	    = "LEVEL_COMPLETE";
static constexpr char ScriptReserved_EndReasonLoadGame[]		    = "LOAD_GAME";
static constexpr char ScriptReserved_EndReasonOther[]			    = "OTHER";

// Callback points

static constexpr char ScriptReserved_PreStart[]			= "PRE_START";
static constexpr char ScriptReserved_PostStart[]		= "POST_START";
static constexpr char ScriptReserved_PreEnd[]			= "PRE_END";
static constexpr char ScriptReserved_PostEnd[]			= "POST_END";
static constexpr char ScriptReserved_PreSave[]			= "PRE_SAVE";
static constexpr char ScriptReserved_PostSave[]			= "POST_SAVE";
static constexpr char ScriptReserved_PreLoad[]			= "PRE_LOAD";
static constexpr char ScriptReserved_PostLoad[]			= "POST_LOAD";
static constexpr char ScriptReserved_PreLoop[]			= "PRE_LOOP";
static constexpr char ScriptReserved_PostLoop[]			= "POST_LOOP";
static constexpr char ScriptReserved_PreUseItem[]		= "PRE_USE_ITEM";
static constexpr char ScriptReserved_PostUseItem[]		= "POST_USE_ITEM";
static constexpr char ScriptReserved_PrePickup[]		= "PRE_PICKUP";
static constexpr char ScriptReserved_PostPickup[]		= "POST_PICKUP";
static constexpr char ScriptReserved_PreVehicleEnter[]	= "PRE_VEHICLE_ENTER";
static constexpr char ScriptReserved_PostVehicleEnter[]	= "POST_VEHICLE_ENTER";
static constexpr char ScriptReserved_PreVehicleLeave[]	= "PRE_VEHICLE_LEAVE";
static constexpr char ScriptReserved_PostVehicleLeave[]	= "POST_VEHICLE_LEAVE";
static constexpr char ScriptReserved_PreFreeze[]		= "PRE_FREEZE";
static constexpr char ScriptReserved_PostFreeze[]		= "POST_FREEZE";
static constexpr char ScriptReserved_AudioTrackStart[]	= "AUDIO_TRACK_START";
static constexpr char ScriptReserved_AudioTrackStop[]	= "AUDIO_TRACK_STOP";

// Built-in LevelFuncs
static constexpr char ScriptReserved_OnStart[]			= "OnStart";
static constexpr char ScriptReserved_OnLoad[]			= "OnLoad";
static constexpr char ScriptReserved_OnLoop[]			= "OnLoop";
static constexpr char ScriptReserved_OnSave[]			= "OnSave";
static constexpr char ScriptReserved_OnEnd[]			= "OnEnd";
static constexpr char ScriptReserved_OnUseItem[]		= "OnUseItem";
static constexpr char ScriptReserved_OnPickup[]			= "OnPickup";
static constexpr char ScriptReserved_OnVehicleEnter[]	= "OnVehicleEnter";
static constexpr char ScriptReserved_OnVehicleLeave[]	= "OnVehicleLeave";
static constexpr char ScriptReserved_OnFreeze[]			= "OnFreeze";

// Event types (volume events + global events)
static constexpr char ScriptReserved_EventOnVolumeEnter[]	= "VOLUME_ENTER";
static constexpr char ScriptReserved_EventOnVolumeInside[]	= "VOLUME_INSIDE";
static constexpr char ScriptReserved_EventOnVolumeLeave[]	= "VOLUME_LEAVE";
static constexpr char ScriptReserved_EventOnStart[]			= "START";
static constexpr char ScriptReserved_EventOnLoad[]			= "LOAD";
static constexpr char ScriptReserved_EventOnLoop[]			= "LOOP";
static constexpr char ScriptReserved_EventOnSave[]			= "SAVE";
static constexpr char ScriptReserved_EventOnEnd[]			= "END";
static constexpr char ScriptReserved_EventOnUseItem[]		= "USE_ITEM";
static constexpr char ScriptReserved_EventOnPickup[]		= "PICKUP";
static constexpr char ScriptReserved_EventOnVehicleEnter[]	= "VEHICLE_ENTER";
static constexpr char ScriptReserved_EventOnVehicleLeave[]	= "VEHICLE_LEAVE";
static constexpr char ScriptReserved_EventOnFreeze[]		= "FREEZE";

// Member functions
static constexpr char ScriptReserved_New[]					    	= "New";
static constexpr char ScriptReserved_Init[]					    	= "Init";
static constexpr char ScriptReserved_Enable[]				    	= "Enable";
static constexpr char ScriptReserved_Disable[]				    	= "Disable";
static constexpr char ScriptReserved_GetCollidable[]		    	= "GetCollidable";
static constexpr char ScriptReserved_SetCollidable[]		    	= "SetCollidable";
static constexpr char ScriptReserved_MakeInvisible[]		    	= "MakeInvisible";
static constexpr char ScriptReserved_GetVisible[]			    	= "GetVisible";
static constexpr char ScriptReserved_SetVisible[]			    	= "SetVisible";
static constexpr char ScriptReserved_Explode[]				    	= "Explode";
static constexpr char ScriptReserved_Shatter[]				    	= "Shatter";
static constexpr char ScriptReserved_SetPoison[]				    = "SetPoison";
static constexpr char ScriptReserved_GetPoison[]				    = "GetPoison";
static constexpr char ScriptReserved_SetAir[]					    = "SetAir";
static constexpr char ScriptReserved_GetAir[]				    	= "GetAir";
static constexpr char ScriptReserved_GetWet[]					    = "GetWet";
static constexpr char ScriptReserved_SetWet[]					    = "SetWet";
static constexpr char ScriptReserved_GetStamina[]				    = "GetStamina";
static constexpr char ScriptReserved_SetStamina[]				    = "SetStamina";
static constexpr char ScriptReserved_GetExposure[]				    = "GetExposure";
static constexpr char ScriptReserved_SetExposure[]				    = "SetExposure";
static constexpr char ScriptReserved_GetAirborne[]				    = "GetAirborne";
static constexpr char ScriptReserved_SetAirborne[]			    	= "SetAirborne";
static constexpr char ScriptReserved_GetLocked[]			    	= "GetLocked";
static constexpr char ScriptReserved_SetLocked[]				    = "SetLocked";
static constexpr char ScriptReserved_GetAmmoType[]				    = "GetAmmoType";
static constexpr char ScriptReserved_SetAmmoType[]				    = "SetAmmoType";
static constexpr char ScriptReserved_GetAmmoCount[]				    = "GetAmmoCount";
static constexpr char ScriptReserved_GetWeaponMode[]			    = "GetWeaponMode";
static constexpr char ScriptReserved_SetWeaponMode[]			    = "SetWeaponMode";
static constexpr char ScriptReserved_GetHolsterWeaponTypes[]	    = "GetHolsterWeaponTypes";
static constexpr char ScriptReserved_SetHolsterWeaponTypes[]	    = "SetHolsterWeaponTypes";
static constexpr char ScriptReserved_ResetHair[]				    = "ResetHair";
static constexpr char ScriptReserved_SpawnGunFlash[]			    = "SpawnGunFlash";
static constexpr char ScriptReserved_ClearGunFlashes[]			    = "ClearGunFlashes";
static constexpr char ScriptReserved_GetVehicle[]				    = "GetVehicle";
static constexpr char ScriptReserved_GetTarget[]				    = "GetTarget";
static constexpr char ScriptReserved_GetType[]					    = "GetType";
static constexpr char ScriptReserved_GetWaterSkinStatus[]		    = "GetWaterSkinStatus";
static constexpr char ScriptReserved_SetWaterSkinStatus[]		    = "SetWaterSkinStatus";
static constexpr char ScriptReserved_UndrawWeapon[]					= "UndrawWeapon";
static constexpr char ScriptReserved_GetHandStatus[]				= "GetHandStatus";
static constexpr char ScriptReserved_GetWeaponType[]				= "GetWeaponType";
static constexpr char ScriptReserved_PlayerDiscardTorch[]			= "DiscardTorch";
static constexpr char ScriptReserved_SetHandStatus[]				= "SetHandStatus";
static constexpr char ScriptReserved_SetWeaponType[]				= "SetWeaponType";
static constexpr char ScriptReserved_GetLaserSight[]				= "GetLaserSight";
static constexpr char ScriptReserved_SetLaserSight[]				= "SetLaserSight";
static constexpr char ScriptReserved_PlayerIsTorchLit[]				= "IsTorchLit";
static constexpr char ScriptReserved_GetSkin[]					    = "GetSkin";
static constexpr char ScriptReserved_SetSkin[]					    = "SetSkin";
static constexpr char ScriptReserved_GetScale[]					    = "GetScale";
static constexpr char ScriptReserved_SetScale[]					    = "SetScale";
static constexpr char ScriptReserved_GetColor[]					    = "GetColor";
static constexpr char ScriptReserved_SetColor[]					    = "SetColor";
static constexpr char ScriptReserved_GetArea[]					    = "GetArea";
static constexpr char ScriptReserved_SetArea[]					    = "SetArea";
static constexpr char ScriptReserved_SetFlags[]					    = "SetFlags";
static constexpr char ScriptReserved_GetFlags[]				    	= "GetFlags";
static constexpr char ScriptReserved_SetTranslated[]			    = "SetTranslated";
static constexpr char ScriptReserved_GetPosition[]				    = "GetPosition";
static constexpr char ScriptReserved_GetBounds[]				    = "GetBounds";
static constexpr char ScriptReserved_GetJointPosition[]			    = "GetJointPosition";
static constexpr char ScriptReserved_GetJointRotation[]			    = "GetJointRotation";
static constexpr char ScriptReserved_SetJointRotation[]			    = "SetJointRotation";
static constexpr char ScriptReserved_GetJointOffset[]			    = "GetJointOffset";
static constexpr char ScriptReserved_SetJointOffset[]			    = "SetJointOffset";
static constexpr char ScriptReserved_GetJointScale[]			    = "GetJointScale";
static constexpr char ScriptReserved_SetJointScale[]			    = "SetJointScale";
static constexpr char ScriptReserved_GetAdditionalJointRotation[]	= "GetAdditionalJointRotation";
static constexpr char ScriptReserved_SetAdditionalJointRotation[]	= "SetAdditionalJointRotation";
static constexpr char ScriptReserved_SetPosition[]			    	= "SetPosition";
static constexpr char ScriptReserved_GetRotation[]				    = "GetRotation";
static constexpr char ScriptReserved_SetRotation[]				    = "SetRotation";
static constexpr char ScriptReserved_GetRotationY[]			    	= "GetRotationY";
static constexpr char ScriptReserved_SetRotationY[]			    	= "SetRotationY";
static constexpr char ScriptReserved_GetSolid[]				    	= "GetSolid";
static constexpr char ScriptReserved_SetSolid[]				    	= "SetSolid";
static constexpr char ScriptReserved_GetName[]				    	= "GetName";
static constexpr char ScriptReserved_SetName[]				    	= "SetName";
static constexpr char ScriptReserved_GetSlot[]				    	= "GetSlot";
static constexpr char ScriptReserved_SetSlot[]				    	= "SetSlot";
static constexpr char ScriptReserved_GetObjectID[]			    	= "GetObjectID";
static constexpr char ScriptReserved_SetObjectID[]			    	= "SetObjectID";
static constexpr char ScriptReserved_GetSoundID[]			    	= "GetSoundID";
static constexpr char ScriptReserved_SetSoundID[]			    	= "SetSoundID";
static constexpr char ScriptReserved_GetHP[]				    	= "GetHP";
static constexpr char ScriptReserved_SetHP[]				    	= "SetHP";
static constexpr char ScriptReserved_GetSlotHP[]			    	= "GetSlotHP";
static constexpr char ScriptReserved_GetVelocity[]				    = "GetVelocity";
static constexpr char ScriptReserved_SetVelocity[]			    	= "SetVelocity";
static constexpr char ScriptReserved_GetFrameNumber[]		    	= "GetFrame";
static constexpr char ScriptReserved_GetEndFrame[]			    	= "GetEndFrame";
static constexpr char ScriptReserved_SetFrameNumber[]		    	= "SetFrame";
static constexpr char ScriptReserved_GetAnimSlot[]			    	= "GetAnimSlot";
static constexpr char ScriptReserved_GetAnimNumber[]		    	= "GetAnim";
static constexpr char ScriptReserved_SetAnimNumber[]		    	= "SetAnim";
static constexpr char ScriptReserved_GetStateNumber[]			    = "GetState";
static constexpr char ScriptReserved_GetTargetStateNumber[]	    	= "GetTargetState";
static constexpr char ScriptReserved_SetStateNumber[]		    	= "SetState";
static constexpr char ScriptReserved_GetOCB[]				    	= "GetOCB";
static constexpr char ScriptReserved_SetOCB[]				    	= "SetOCB";
static constexpr char ScriptReserved_GetStatus[]			    	= "GetStatus";
static constexpr char ScriptReserved_SetStatus[]			    	= "SetStatus";
static constexpr char ScriptReserved_GetAIBits[]			       	= "GetAIBits";
static constexpr char ScriptReserved_SetAIBits[]			    	= "SetAIBits";
static constexpr char ScriptReserved_GetItemFlags[]			    	= "GetItemFlags";
static constexpr char ScriptReserved_SetItemFlags[]			    	= "SetItemFlags";
static constexpr char ScriptReserved_GetLocationAI[]		    	= "GetLocationAI";
static constexpr char ScriptReserved_SetLocationAI[]		    	= "SetLocationAI";
static constexpr char ScriptReserved_GetMeshCount[]			    	= "GetMeshCount";
static constexpr char ScriptReserved_GetMeshVisible[]		    	= "GetMeshVisible";
static constexpr char ScriptReserved_SetMeshVisible[]		    	= "SetMeshVisible";
static constexpr char ScriptReserved_ShatterMesh[]			    	= "ShatterMesh";
static constexpr char ScriptReserved_GetMeshSwapped[]		    	= "GetMeshSwapped";
static constexpr char ScriptReserved_SwapMesh[]				    	= "SwapMesh";
static constexpr char ScriptReserved_UnswapMesh[]			    	= "UnswapMesh";
static constexpr char ScriptReserved_GetSkinnedMesh[]		    	= "GetSkinnedMesh";
static constexpr char ScriptReserved_SwapSkinnedMesh[]		    	= "SwapSkinnedMesh";
static constexpr char ScriptReserved_UnswapSkinnedMesh[]	    	= "UnswapSkinnedMesh";
static constexpr char ScriptReserved_ClearSkinnedMesh[]		    	= "ClearSkinnedMesh";
static constexpr char ScriptReserved_GetHitStatus[]			    	= "GetHitStatus";
static constexpr char ScriptReserved_GetActive[]			    	= "GetActive";
static constexpr char ScriptReserved_GetRoom[]				    	= "GetRoom";
static constexpr char ScriptReserved_GetRoomNumber[]		    	= "GetRoomNumber";
static constexpr char ScriptReserved_SetRoomNumber[]		    	= "SetRoomNumber";
static constexpr char ScriptReserved_GetStrength[]			    	= "GetStrength";
static constexpr char ScriptReserved_SetStrength[]			    	= "SetStrength";
static constexpr char ScriptReserved_GetValid[]				    	= "GetValid";
static constexpr char ScriptReserved_SetEffect[]			    	= "SetEffect";
static constexpr char ScriptReserved_GetEffect[]			    	= "GetEffect";
static constexpr char ScriptReserved_SetCustomEffect[]		    	= "SetCustomEffect";
static constexpr char ScriptReserved_Destroy[]				    	= "Destroy";
static constexpr char ScriptReserved_GetKey[]				    	= "GetKey";
static constexpr char ScriptReserved_SetKey[]				       	= "SetKey";
static constexpr char ScriptReserved_GetOnKilled[]			    	= "GetOnKilled";
static constexpr char ScriptReserved_SetOnKilled[]			       	= "SetOnKilled";
static constexpr char ScriptReserved_GetOnHit[]				    	= "GetOnHit";
static constexpr char ScriptReserved_SetOnHit[]				    	= "SetOnHit";
static constexpr char ScriptReserved_SetOnLoop[]			    	= "SetOnLoop";
static constexpr char ScriptReserved_ToVec2[]					    = "ToVec2";
static constexpr char ScriptReserved_AttachObjCamera[]			    = "AttachObjCamera";
static constexpr char ScriptReserved_Attach[]					    = "Attach";
static constexpr char ScriptReserved_Detach[]					    = "Detach";
static constexpr char ScriptReserved_IsAttached[]				    = "IsAttached";
static constexpr char ScriptReserved_GetParent[]				    = "GetParent";
static constexpr char ScriptReserved_AnimFromObject[]			    = "AnimFromObject";
static constexpr char ScriptReserved_ClearActivators[]			    = "ClearActivators";
static constexpr char ScriptReserved_IsMoveableInside[]			    = "IsMoveableInside";
static constexpr char ScriptReserved_GetFlag[]					    = "GetFlag";
static constexpr char ScriptReserved_SetFlag[]					    = "SetFlag";
static constexpr char ScriptReserved_IsTagPresent[]				    = "IsTagPresent";

static constexpr char ScriptReserved_GetOnCollidedWithObject[]	    = "GetOnCollidedWithObject";
static constexpr char ScriptReserved_SetOnCollidedWithObject[]	    = "SetOnCollidedWithObject";
static constexpr char ScriptReserved_GetOnCollidedWithRoom[]	    = "GetOnCollidedWithRoom";
static constexpr char ScriptReserved_SetOnCollidedWithRoom[]	    = "SetOnCollidedWithRoom";
static constexpr char ScriptReserved_ShowInteractionHighlight[]     = "ShowInteractionHighlight";
static constexpr char ScriptReserved_HideInteractionHighlight[]     = "HideInteractionHighlight";

// Flow Functions
static constexpr char ScriptReserved_AddLevel[]					= "AddLevel";
static constexpr char ScriptReserved_GetLevel[]					= "GetLevel";
static constexpr char ScriptReserved_GetCurrentLevel[]			= "GetCurrentLevel";
static constexpr char ScriptReserved_GetCurrentLevelIndex[]		= "GetCurrentLevelIndex";
static constexpr char ScriptReserved_GetTotalLevelCount[]		= "GetTotalLevelCount";
static constexpr char ScriptReserved_SetIntroImagePath[]		= "SetIntroImagePath";
static constexpr char ScriptReserved_SetIntroVideoPath[]		= "SetIntroVideoPath";
static constexpr char ScriptReserved_SetTitleScreenImagePath[]	= "SetTitleScreenImagePath";
static constexpr char ScriptReserved_GetSettings[]				= "GetSettings";
static constexpr char ScriptReserved_SetSettings[]				= "SetSettings";
static constexpr char ScriptReserved_GetStatistics[]			= "GetStatistics";
static constexpr char ScriptReserved_SetStatistics[]			= "SetStatistics";
static constexpr char ScriptReserved_EndLevel[]					= "EndLevel";
static constexpr char ScriptReserved_GetGameStatus[]			= "GetGameStatus";
static constexpr char ScriptReserved_SetFreezeMode[]			= "SetFreezeMode";
static constexpr char ScriptReserved_GetFreezeMode[]			= "GetFreezeMode";
static constexpr char ScriptReserved_SetControlMode[]			= "SetControlMode";
static constexpr char ScriptReserved_GetControlMode[]			= "GetControlMode";
static constexpr char ScriptReserved_SaveGame[]					= "SaveGame";
static constexpr char ScriptReserved_LoadGame[]					= "LoadGame";
static constexpr char ScriptReserved_DeleteSaveGame[]			= "DeleteSaveGame";
static constexpr char ScriptReserved_DoesSaveGameExist[]		= "DoesSaveGameExist";
static constexpr char ScriptReserved_GetSaveHeaders[]			= "GetSaveHeaders";
static constexpr char ScriptReserved_GetSecretCount[]			= "GetSecretCount";
static constexpr char ScriptReserved_SetSecretCount[]			= "SetSecretCount";
static constexpr char ScriptReserved_GetTotalSecretCount[]		= "GetTotalSecretCount";
static constexpr char ScriptReserved_SetTotalSecretCount[]		= "SetTotalSecretCount";
static constexpr char ScriptReserved_GetGlobalGameTime[]		= "GetGlobalGameTime";
static constexpr char ScriptReserved_AddSecret[]				= "AddSecret";
static constexpr char ScriptReserved_EnableFlyCheat[]			= "EnableFlyCheat";
static constexpr char ScriptReserved_EnableMassPickup[]			= "EnableMassPickup";
static constexpr char ScriptReserved_EnableLaraInTitle[]		= "EnableLaraInTitle";
static constexpr char ScriptReserved_EnableLevelSelect[]		= "EnableLevelSelect";
static constexpr char ScriptReserved_EnableHomeLevel[]			= "EnableHomeLevel";
static constexpr char ScriptReserved_EnableLoadSave[]			= "EnableLoadSave";
static constexpr char ScriptReserved_EnablePointFilter[]		= "EnablePointFilter";

// Creature Functions
static constexpr char ScriptReserved_Creature[]				= "Creature";
static constexpr char ScriptReserved_GetMood[]				= "GetMood";
static constexpr char ScriptReserved_SetMood[]				= "SetMood";
static constexpr char ScriptReserved_GetCreatureTarget[]	= "GetTarget";
static constexpr char ScriptReserved_GetTargetPosition[]	= "GetTargetPosition";
static constexpr char ScriptReserved_SetCreatureTarget[]	= "SetTarget";
static constexpr char ScriptReserved_GetAlerted[]			= "GetAlerted";
static constexpr char ScriptReserved_SetAlerted[]			= "SetAlerted";
static constexpr char ScriptReserved_GetFriendly[]			= "GetFriendly";
static constexpr char ScriptReserved_SetFriendly[]			= "SetFriendly";
static constexpr char ScriptReserved_GetHurtByPlayer[]		= "GetHurtByPlayer";
static constexpr char ScriptReserved_SetHurtByPlayer[]		= "SetHurtByPlayer";
static constexpr char ScriptReserved_GetPoisoned[]			= "GetPoisoned";
static constexpr char ScriptReserved_SetPoisoned[]			= "SetPoisoned";
static constexpr char ScriptReserved_GetAtGoal[]			= "GetAtGoal";
static constexpr char ScriptReserved_SetAtGoal[]			= "SetAtGoal";
static constexpr char ScriptReserved_GetJumping[]			= "GetJumping";
static constexpr char ScriptReserved_GetMonkeying[]			= "GetMonkeying";
static constexpr char ScriptReserved_MoodType[]				= "MoodType";

// Flow Functions
static constexpr char ScriptReserved_SetStrings[]			= "SetStrings";
static constexpr char ScriptReserved_GetString[]			= "GetString";
static constexpr char ScriptReserved_IsStringPresent[]		= "IsStringPresent";
static constexpr char ScriptReserved_SetLanguageNames[]		= "SetLanguageNames";

// Flow Tables
static constexpr char ScriptReserved_WeatherType[]			= "WeatherType";
static constexpr char ScriptReserved_LaraType[]				= "LaraType";
static constexpr char ScriptReserved_WeaponType[]			= "WeaponType";
static constexpr char ScriptReserved_AmmoType[]				= "AmmoType";
static constexpr char ScriptReserved_TextureMaterialType[]	= "TextureMaterialType";
static constexpr char ScriptReserved_WeaponMode[]			= "WeaponMode";
static constexpr char ScriptReserved_WeaponFlashMode[]		= "WeaponFlashMode";
static constexpr char ScriptReserved_RotationAxis[]			= "RotationAxis";
static constexpr char ScriptReserved_ItemAction[]			= "ItemAction";
static constexpr char ScriptReserved_ErrorMode[]			= "ErrorMode";
static constexpr char ScriptReserved_FastReload[]			= "FastReload";
static constexpr char ScriptReserved_InventoryItem[]		= "InventoryItem";
static constexpr char ScriptReserved_HandStatus[]			= "HandStatus";
static constexpr char ScriptReserved_WaterStatus[]			= "WaterStatus";
static constexpr char ScriptReserved_GameStatus[]			= "GameStatus";
static constexpr char ScriptReserved_FreezeMode[]			= "FreezeMode";
static constexpr char ScriptReserved_ControlMode[]			= "ControlMode";
static constexpr char ScriptReserved_PathfindingMode[]		= "PathfindingMode";

// Functions
static constexpr char ScriptReserved_IsNameInUse[]					= "IsNameInUse";
static constexpr char ScriptReserved_ShowString[]					= "ShowString";
static constexpr char ScriptReserved_HideString[]					= "HideString";
static constexpr char ScriptReserved_IsStringDisplaying[]			= "IsStringDisplaying";
static constexpr char ScriptReserved_GiveInvItem[]					= "GiveItem";
static constexpr char ScriptReserved_TakeInvItem[]					= "TakeItem";
static constexpr char ScriptReserved_GetInvItemCount[]				= "GetItemCount";
static constexpr char ScriptReserved_SetInvItemCount[]				= "SetItemCount";
static constexpr char ScriptReserved_GetUsedItem[]					= "GetUsedItem";
static constexpr char ScriptReserved_SetUsedItem[]					= "SetUsedItem";
static constexpr char ScriptReserved_ClearUsedItem[]				= "ClearUsedItem";
static constexpr char ScriptReserved_UseItem[]						= "UseItem";
static constexpr char ScriptReserved_GetFocusedItem[]				= "GetFocusedItem";
static constexpr char ScriptReserved_SetFocusedItem[]				= "SetFocusedItem";
static constexpr char ScriptReserved_ResetInventory[]				= "ResetToDefault";
static constexpr char ScriptReserved_ConvertObjectToInvItem[]		= "ConvertObjectToInventoryItem";
static constexpr char ScriptReserved_ConvertInvItemToObject[]		= "ConvertInventoryItemToObject";
static constexpr char ScriptReserved_GetSlotName[]					= "GetSlotName";
static constexpr char ScriptReserved_GetMoveableByName[]			= "GetMoveableByName";
static constexpr char ScriptReserved_GetStaticByName[]				= "GetStaticByName";
static constexpr char ScriptReserved_GetMoveablesBySlot[]			= "GetMoveablesBySlot";
static constexpr char ScriptReserved_GetStaticsBySlot[]				= "GetStaticsBySlot";
static constexpr char ScriptReserved_GetCameraByName[]				= "GetCameraByName";
static constexpr char ScriptReserved_GetSinkByName[]				= "GetSinkByName";
static constexpr char ScriptReserved_GetAIObjectByName[]			= "GetAIObjectByName";
static constexpr char ScriptReserved_GetSoundSourceByName[]			= "GetSoundSourceByName";
static constexpr char ScriptReserved_GetVolumeByName[]				= "GetVolumeByName";
static constexpr char ScriptReserved_GetRoomsByTag[]				= "GetRoomsByTag";
static constexpr char ScriptReserved_GetRoomByName[]				= "GetRoomByName";
static constexpr char ScriptReserved_GetRoomByNumber[]				= "GetRoomByNumber";
static constexpr char ScriptReserved_GetMaterialByName[]			= "GetMaterialByName";
static constexpr char ScriptReserved_GetMaterialsByObject[]			= "GetMaterialsByObject";
static constexpr char ScriptReserved_CalculateHorizontalDistance[]	= "CalculateHorizontalDistance";
static constexpr char ScriptReserved_PercentToScreen[]				= "PercentToScreen";
static constexpr char ScriptReserved_ScreenToPercent[]				= "ScreenToPercent";
static constexpr char ScriptReserved_GetAspectRatio[]				= "GetAspectRatio";
static constexpr char ScriptReserved_HasLineOfSight[]				= "HasLineOfSight";
static constexpr char ScriptReserved_DrawDebugSphere[]				= "DrawDebugSphere";

static constexpr char ScriptReserved_AddCallback[]					= "AddCallback";
static constexpr char ScriptReserved_RemoveCallback[]				= "RemoveCallback";
static constexpr char ScriptReserved_HasCallback[]					= "HasCallback";
static constexpr char ScriptReserved_HandleEvent[]					= "HandleEvent";
static constexpr char ScriptReserved_EnableEvent[]					= "EnableEvent";
static constexpr char ScriptReserved_DisableEvent[]					= "DisableEvent";

static constexpr char ScriptReserved_EmitParticle[]					= "EmitParticle";
static constexpr char ScriptReserved_EmitAdvancedParticle[]			= "EmitAdvancedParticle";
static constexpr char ScriptReserved_EmitLightningArc[]				= "EmitLightningArc";
static constexpr char ScriptReserved_EmitShockwave[]				= "EmitShockwave";
static constexpr char ScriptReserved_EmitLight[]					= "EmitLight";
static constexpr char ScriptReserved_EmitSpotLight[]				= "EmitSpotLight";
static constexpr char ScriptReserved_EmitFogBulb[]					= "EmitFogBulb";
static constexpr char ScriptReserved_EmitBlood[]					= "EmitBlood";
static constexpr char ScriptReserved_EmitAirBubble[]				= "EmitAirBubble";
static constexpr char ScriptReserved_EmitFire[]						= "EmitFire";
static constexpr char ScriptReserved_EmitWeather[]					= "EmitWeather";
static constexpr char ScriptReserved_EmitWaterfallMist[]			= "EmitWaterfallMist";
static constexpr char ScriptReserved_EmitFlow[]						= "EmitFlow";
static constexpr char ScriptReserved_EmitStreamer[]					= "EmitStreamer";
static constexpr char ScriptReserved_EmitSplash[]					= "EmitSplash";
static constexpr char ScriptReserved_MakeExplosion[]				= "MakeExplosion";
static constexpr char ScriptReserved_MakeEarthquake[]				= "MakeEarthquake";
static constexpr char ScriptReserved_GetWind[]						= "GetWind";

static constexpr char ScriptReserved_ParticleGroup[]						= "ParticleGroup";
static constexpr char ScriptReserved_ParticleGroupStart[]					= "Start";
static constexpr char ScriptReserved_ParticleGroupStop[]					= "Stop";
static constexpr char ScriptReserved_ParticleGroupPause[]					= "Pause";
static constexpr char ScriptReserved_ParticleGroupResume[]					= "Resume";
static constexpr char ScriptReserved_ParticleGroupEmitBurst[]				= "EmitBurst";
static constexpr char ScriptReserved_ParticleGroupGetActiveCount[]			= "GetActiveCount";
static constexpr char ScriptReserved_ParticleGroupSetEmissionRate[]			= "SetEmissionRate";
static constexpr char ScriptReserved_ParticleGroupSetPosition[]				= "SetPosition";
static constexpr char ScriptReserved_ParticleGroupGetPosition[]				= "GetPosition";
static constexpr char ScriptReserved_ParticleGroupSetInitialVelocity[]		= "SetInitialVelocity";
static constexpr char ScriptReserved_ParticleGroupSetVelocityRandom[]		= "SetInitialVelocityRandom";
static constexpr char ScriptReserved_ParticleGroupSetInitialAcceleration[]	= "SetInitialAcceleration";
static constexpr char ScriptReserved_ParticleGroupSetLifetime[]				= "SetLifetime";
static constexpr char ScriptReserved_ParticleGroupSetLifetimeRange[]		= "SetLifetimeRange";
static constexpr char ScriptReserved_ParticleGroupSetInitialSize[]			= "SetInitialSize";
static constexpr char ScriptReserved_ParticleGroupSetInitialSizeRange[]		= "SetInitialSizeRange";
static constexpr char ScriptReserved_ParticleGroupSetInitialColor[]			= "SetInitialColor";
static constexpr char ScriptReserved_ParticleGroupSetInitialColorRange[]	= "SetInitialColorRange";
static constexpr char ScriptReserved_ParticleGroupSetInitialRotation[]		= "SetInitialRotation";
static constexpr char ScriptReserved_ParticleGroupSetInitialRotVel[]		= "SetInitialRotationVelocity";
static constexpr char ScriptReserved_ParticleGroupSetBlendMode[]			= "SetBlendMode";
static constexpr char ScriptReserved_ParticleGroupSetObjectID[]				= "SetObjectID";
static constexpr char ScriptReserved_ParticleGroupSetSubIndex[]				= "SetSubIndex";
static constexpr char ScriptReserved_ParticleGroupGetSubIndex[]				= "GetSubIndex";
static constexpr char ScriptReserved_ParticleGroupGetObjectID[]				= "GetObjectID";
static constexpr char ScriptReserved_ParticleGroupIsMeshGroup[]				= "IsMeshGroup";
static constexpr char ScriptReserved_ParticleGroupIsActive[]				= "IsActive";
static constexpr char ScriptReserved_ParticleGroupIsValid[]					= "IsValid";
static constexpr char ScriptReserved_ParticleGroupSetInitialOrientation[]	= "SetInitialOrientation";
static constexpr char ScriptReserved_ParticleGroupSetContactRadius[]		= "SetContactRadius";
static constexpr char ScriptReserved_ParticleGroupGetParticle[]				= "GetParticle";
static constexpr char ScriptReserved_ParticleGroupSetParticle[]				= "SetParticle";
static constexpr char ScriptReserved_ParticleGroupForEachParticle[]			= "ForEachParticle";

static constexpr char ScriptReserved_FlashScreen[]					= "FlashScreen";
static constexpr char ScriptReserved_SaveScreenshot[]				= "SaveScreenshot";
static constexpr char ScriptReserved_FadeIn[]						= "FadeIn";
static constexpr char ScriptReserved_FadeOut[]						= "FadeOut";
static constexpr char ScriptReserved_FadeOutComplete[]				= "FadeOutComplete";
static constexpr char ScriptReserved_SetCineBars[]					= "SetCineBars";
static constexpr char ScriptReserved_SetFOV[]						= "SetFOV";
static constexpr char ScriptReserved_GetFOV[]						= "GetFOV";
static constexpr char ScriptReserved_SetCameraRoll[]				= "SetRoll";
static constexpr char ScriptReserved_GetCameraRoll[]				= "GetRoll";
static constexpr char ScriptReserved_GetCameraType[]				= "GetCameraType";
static constexpr char ScriptReserved_GetCameraRoom[]				= "GetCameraRoom";

static constexpr char ScriptReserved_GetPostProcess[]				= "GetPostProcess";
static constexpr char ScriptReserved_SetPostProcess[]				= "SetPostProcess";
static constexpr char ScriptReserved_GetPostProcessTint[]			= "GetPostProcessTint";
static constexpr char ScriptReserved_SetPostProcessTint[]			= "SetPostProcessTint";
static constexpr char ScriptReserved_GetDOF[]						= "GetDOF";
static constexpr char ScriptReserved_SetDOF[]						= "SetDOF";

static constexpr char ScriptReserved_GetCameraPosition[]			= "GetCameraPosition";
static constexpr char ScriptReserved_GetCameraTarget[]				= "GetCameraTarget";

// Input

static constexpr char ScriptReserved_Input[]						= "Input";
static constexpr char ScriptReserved_InputActionID[]				= "ActionID";
static constexpr char ScriptReserved_InputAxisID[]					= "AxisID";
static constexpr char ScriptReserved_InputDevice[]					= "InputDevice";
static constexpr char ScriptReserved_InputClearAllKeys[]			= "ClearAllKeys";
static constexpr char ScriptReserved_InputClearKey[]				= "ClearKey";
static constexpr char ScriptReserved_InputGetAnalogKeyValue[]		= "GetAnalogKeyValue";
static constexpr char ScriptReserved_InputGetAnalogAxisValue[]		= "GetAnalogAxisValue";
static constexpr char ScriptReserved_InputGetLastInputDevice[]		= "GetLastInputDevice";
static constexpr char ScriptReserved_InputGetMouseDisplayPosition[]	= "GetMouseDisplayPosition";
static constexpr char ScriptReserved_InputIsKeyHeld[]				= "IsKeyHeld";
static constexpr char ScriptReserved_InputIsKeyHit[]				= "IsKeyHit";
static constexpr char ScriptReserved_InputIsKeyPulsed[]				= "IsKeyPulsed";
static constexpr char ScriptReserved_InputIsKeyReleased[]			= "IsKeyReleased";
static constexpr char ScriptReserved_InputVibrate[]					= "Vibrate";
static constexpr char ScriptReserved_InputPushKey[]					= "PushKey";
static constexpr char ScriptReserved_GetActionBinding[]				= "GetActionBinding";
static constexpr char ScriptReserved_GetActionTimeActive[]			= "GetActionTimeActive";

static constexpr char ScriptReserved_FlipMap[]						= "FlipMap";
static constexpr char ScriptReserved_GetFlipMapStatus[]				= "GetFlipMapStatus";
static constexpr char ScriptReserved_PlayVideo[]					= "PlayVideo";
static constexpr char ScriptReserved_StopVideo[]					= "StopVideo";
static constexpr char ScriptReserved_IsVideoPlaying[]				= "IsVideoPlaying";
static constexpr char ScriptReserved_GetVideoPosition[]				= "GetVideoPosition";
static constexpr char ScriptReserved_SetVideoPosition[]				= "SetVideoPosition";
static constexpr char ScriptReserved_GetVideoDominantColor[]		= "GetVideoDominantColor";
static constexpr char ScriptReserved_PlayFlyby[]					= "PlayFlyby";
static constexpr char ScriptReserved_GetFlybyPosition[]				= "GetFlybyPosition";
static constexpr char ScriptReserved_GetFlybyRotation[]				= "GetFlybyRotation";

static constexpr char ScriptReserved_PlayCamera[]					= "Play";
static constexpr char ScriptReserved_ResetObjCamera[]				= "ResetObjCamera";
static constexpr char ScriptReserved_PrintLog[]						= "PrintLog";
static constexpr char ScriptReserved_PickMoveable[]					= "PickMoveableByDisplayPosition";
static constexpr char ScriptReserved_PickStatic[]					= "PickStaticByDisplayPosition";
static constexpr char ScriptReserved_GetDisplayPosition[]			= "GetDisplayPosition";
static constexpr char ScriptReserved_GetWaterStatus[]				= "GetWaterStatus";
static constexpr char ScriptReserved_PlayerInteract[]				= "Interact";
static constexpr char ScriptReserved_PlayerTestInteraction[]		= "TestInteraction";

// Tables
static constexpr char ScriptReserved_ObjID[]					= "ObjID";
static constexpr char ScriptReserved_BlendID[]					= "BlendID";
static constexpr char ScriptReserved_EffectID[]					= "EffectID";
static constexpr char ScriptReserved_CameraType[]				= "CameraType";
static constexpr char ScriptReserved_PostProcessMode[]			= "PostProcessMode";
static constexpr char ScriptReserved_DOFMode[]					= "DOFMode";
static constexpr char ScriptReserved_LogLevel[]					= "LogLevel";
static constexpr char ScriptReserved_RoomFlagID[]				= "RoomFlagID";
static constexpr char ScriptReserved_RoomReverb[]				= "RoomReverb";
static constexpr char ScriptReserved_DisplayStringOption[]		= "DisplayStringOption";
static constexpr char ScriptReserved_CallbackPoint[]			= "CallbackPoint";
static constexpr char ScriptReserved_EndReason[]				= "EndReason";
static constexpr char ScriptReserved_EventType[]				= "EventType";
static constexpr char ScriptReserved_AlignMode[]				= "AlignMode";
static constexpr char ScriptReserved_ScaleMode[]				= "ScaleMode";
static constexpr char ScriptReserved_ParticleAnimationType[]	= "ParticleAnimationType";
static constexpr char ScriptReserved_FeatherMode[]				= "StreamerFeatherMode";

static constexpr char ScriptReserved_LevelVars[]	            = "LevelVars";
static constexpr char ScriptReserved_GameVars[]		            = "GameVars";
static constexpr char ScriptReserved_GlobalVars[]	            = "GlobalVars";
static constexpr char ScriptReserved_LevelFuncs[]	            = "LevelFuncs";
static constexpr char ScriptReserved_Engine[]		            = "Engine";
static constexpr char ScriptReserved_External[]		            = "External";

// AudioTracks
static constexpr char ScriptReserved_SoundTrackType[]				= "SoundTrackType";
static constexpr char ScriptReserved_SetAmbientTrack[]				= "SetAmbientTrack";
static constexpr char ScriptReserved_PlayAudioTrack[]				= "PlayAudioTrack";
static constexpr char ScriptReserved_StopAudioTrack[]				= "StopAudioTrack";
static constexpr char ScriptReserved_StopAudioTracks[]				= "StopAudioTracks";
static constexpr char ScriptReserved_GetAudioTrackLoudness[]		= "GetAudioTrackLoudness";
static constexpr char ScriptReserved_GetCurrentSubtitle[]			= "GetCurrentSubtitle";
static constexpr char ScriptReserved_PlaySound[]					= "PlaySound";
static constexpr char ScriptReserved_StopSound[]					= "StopSound";
static constexpr char ScriptReserved_IsSoundPlaying[]				= "IsSoundPlaying";
static constexpr char ScriptReserved_IsAudioTrackPlaying[]			= "IsAudioTrackPlaying";
static constexpr char ScriptReserved_AudioTrack[]					= "AudioTrack";
static constexpr char ScriptReserved_AudioTrackPlayTrack[]			= "Play";
static constexpr char ScriptReserved_AudioTrackStopTrack[]			= "Stop";
static constexpr char ScriptReserved_AudioTrackPause[]				= "Pause";
static constexpr char ScriptReserved_AudioTrackResume[]				= "Resume";
static constexpr char ScriptReserved_AudioTrackClear[]				= "Clear";
static constexpr char ScriptReserved_AudioTrackSetTrack[]			= "SetTrack";
static constexpr char ScriptReserved_AudioTrackIsPlaying[]			= "IsPlaying";
static constexpr char ScriptReserved_AudioTrackGetTrack[]			= "GetTrack";
static constexpr char ScriptReserved_AudioTrackGetLoudness[]		= "GetLoudness";
static constexpr char ScriptReserved_AudioTrackSetVolume[]			= "SetVolume";
static constexpr char ScriptReserved_AudioTrackGetVolume[]			= "GetVolume";
static constexpr char ScriptReserved_AudioTrackShuffleStart[]		= "SetShuffleStart";
static constexpr char ScriptReserved_AudioTrackSetDampBGM[]			= "SetDampBGM";
static constexpr char ScriptReserved_AudioTrackGetDampBGM[]			= "GetDampBGM";
static constexpr char ScriptReserved_AudioTrackSetPosition[]		= "SetPosition";
static constexpr char ScriptReserved_AudioTrackGetPosition[]		= "GetPosition";
static constexpr char ScriptReserved_AudioTrackGetNormPos[]			= "GetNormalizedPosition";
static constexpr char ScriptReserved_AudioTrackGetType[]			= "GetType";
static constexpr char ScriptReserved_AudioTrackSetType[]			= "SetType";
static constexpr char ScriptReserved_AudioTrackSetCrossFadeLength[]	= "SetCrossFadeLength";

// Constants
static constexpr char ScriptReserved_LogLevelInfo[]		= "INFO";
static constexpr char ScriptReserved_LogLevelWarning[]	= "WARNING";
static constexpr char ScriptReserved_LogLevelError[]	= "ERROR";

// Internal
static constexpr char ScriptReserved_LaraObject[] = "LaraObject";

// =========
// COLLISION
// =========

constexpr char ScriptReserved_Collision[]					= "Collision";
constexpr char ScriptReserved_Probe[]						= "Probe";
constexpr char ScriptReserved_ProbeGetCeilingHeight[]		= "GetCeilingHeight";
constexpr char ScriptReserved_ProbeGetCeilingMaterialType[]	= "GetCeilingMaterialType";
constexpr char ScriptReserved_ProbeGetCeilingNormal[]		= "GetCeilingNormal";
constexpr char ScriptReserved_ProbeGetFloorHeight[]			= "GetFloorHeight";
constexpr char ScriptReserved_ProbeGetFloorMaterialType[]	= "GetFloorMaterialType";
constexpr char ScriptReserved_ProbeGetFloorNormal[]			= "GetFloorNormal";
constexpr char ScriptReserved_ProbeGetPosition[]			= "GetPosition";
constexpr char ScriptReserved_ProbeGetRoom[]				= "GetRoom";
constexpr char ScriptReserved_ProbeGetRoomName[]			= "GetRoomName";
constexpr char ScriptReserved_ProbeGetRoomNumber[]			= "GetRoomNumber";
constexpr char ScriptReserved_ProbeGetWaterSurfaceHeight[]	= "GetWaterSurfaceHeight";
constexpr char ScriptReserved_ProbeIsClimbableWall[]		= "IsClimbableWall";
constexpr char ScriptReserved_ProbeIsDeathTile[]			= "IsDeathTile";
constexpr char ScriptReserved_ProbeIsInsideSolidGeometry[]	= "IsInsideSolidGeometry";
constexpr char ScriptReserved_ProbeIsMonkeySwing[]			= "IsMonkeySwing";
constexpr char ScriptReserved_ProbeIsSteepCeiling[]			= "IsSteepCeiling";
constexpr char ScriptReserved_ProbeIsSteepFloor[]			= "IsSteepFloor";
constexpr char ScriptReserved_ProbeIsWall[]					= "IsWall";
constexpr char ScriptReserved_ProbePreview[]				= "Preview";

// Ray

constexpr char ScriptReserved_Ray[]							= "Ray";
constexpr char ScriptReserved_RayGetMoveable[]				= "GetMoveable";
constexpr char ScriptReserved_RayGetMoveables[]				= "GetMoveables";
constexpr char ScriptReserved_RayGetMoveablePosition[]		= "GetMoveablePosition";
constexpr char ScriptReserved_RayGetMoveableDistance[]		= "GetMoveableDistance";
constexpr char ScriptReserved_RayGetRoom[]					= "GetRoom";
constexpr char ScriptReserved_RayGetRoomDistance[]			= "GetRoomDistance";
constexpr char ScriptReserved_RayGetRoomNormal[]			= "GetRoomNormal";
constexpr char ScriptReserved_RayGetRoomPosition[]			= "GetRoomPosition";
constexpr char ScriptReserved_RayGetStatic[]				= "GetStatic";
constexpr char ScriptReserved_RayGetStatics[]				= "GetStatics";
constexpr char ScriptReserved_RayGetStaticDistance[]		= "GetStaticDistance";
constexpr char ScriptReserved_RayGetStaticPosition[]		= "GetStaticPosition";
constexpr char ScriptReserved_RayHitMoveable[]				= "HitMoveable";
constexpr char ScriptReserved_RayHitRoom[]					= "HitRoom";
constexpr char ScriptReserved_RayHitStatic[]				= "HitStatic";
constexpr char ScriptReserved_IntersectionType[]			= "IntersectionType";
constexpr char ScriptReserved_FloorMaterialType[]			= "FloorMaterialType";
constexpr char ScriptReserved_MaterialType[]				= "MaterialType";

// =======
// OBJECTS
// =======

// Room

constexpr char ScriptReserved_Room[]				= "Room";
constexpr char ScriptReserved_RoomGetActive[]		= "GetActive";
constexpr char ScriptReserved_RoomGetColor[]		= "GetColor";
constexpr char ScriptReserved_RoomGetFlag[]			= "GetFlag";
constexpr char ScriptReserved_RoomGetName[]			= "GetName";
constexpr char ScriptReserved_RoomGetReverbType[]	= "GetReverbType";
constexpr char ScriptReserved_RoomGetRoomNumber[]	= "GetRoomNumber";
constexpr char ScriptReserved_RoomIsTagPresent[]	= "IsTagPresent";
constexpr char ScriptReserved_RoomSetFlag[]			= "SetFlag";
constexpr char ScriptReserved_RoomSetName[]			= "SetName";
constexpr char ScriptReserved_RoomSetReverbType[]	= "SetReverbType";

// Sink

constexpr char ScriptReserved_Sink[]				= "Sink";
constexpr char ScriptReserved_SinkGetName[]			= "GetName";
constexpr char ScriptReserved_SinkGetPosition[]		= "GetPosition";
constexpr char ScriptReserved_SinkGetStrength[]		= "GetStrength";
constexpr char ScriptReserved_SinkSetName[]			= "SetName";
constexpr char ScriptReserved_SinkSetPosition[]		= "SetPosition";
constexpr char ScriptReserved_SinkSetStrength[]		= "SetStrength";

// Static

constexpr char ScriptReserved_Static[]				= "Static";
constexpr char ScriptReserved_StaticDisable[]		= "Disable";
constexpr char ScriptReserved_StaticEnable[]		= "Enable";
constexpr char ScriptReserved_StaticGetActive[]		= "GetActive";
constexpr char ScriptReserved_StaticGetColor[]		= "GetColor";
constexpr char ScriptReserved_StaticGetHP[]			= "GetHP";
constexpr char ScriptReserved_StaticGetName[]		= "GetName";
constexpr char ScriptReserved_StaticGetSlot[]		= "GetSlot";
constexpr char ScriptReserved_StaticGetPosition[]	= "GetPosition";
constexpr char ScriptReserved_StaticGetRotation[]	= "GetRotation";
constexpr char ScriptReserved_StaticGetScale[]		= "GetScale";
constexpr char ScriptReserved_StaticGetSolid[]		= "GetSolid";
constexpr char ScriptReserved_StaticGetCollidable[]	= "GetCollidable";
constexpr char ScriptReserved_StaticSetColor[]		= "SetColor";
constexpr char ScriptReserved_StaticSetHP[]			= "SetHP";
constexpr char ScriptReserved_StaticSetName[]		= "SetName";
constexpr char ScriptReserved_StaticSetSlot[]		= "SetSlot";
constexpr char ScriptReserved_StaticSetPosition[]	= "SetPosition";
constexpr char ScriptReserved_StaticSetRotation[]	= "SetRotation";
constexpr char ScriptReserved_StaticSetScale[]		= "SetScale";
constexpr char ScriptReserved_StaticSetSolid[]		= "SetSolid";
constexpr char ScriptReserved_StaticSetCollidable[]	= "SetCollidable";
constexpr char ScriptReserved_StaticShatter[]		= "Shatter";

// Properties (shared between Moveable, Static, and Material)

constexpr char ScriptReserved_GetProperty[]				    = "GetProperty";
constexpr char ScriptReserved_SetProperty[]				    = "SetProperty";
constexpr char ScriptReserved_ResetProperty[]			    = "ResetProperty";
constexpr char ScriptReserved_IsPropertyPresent[]		    = "IsPropertyPresent";
constexpr char ScriptReserved_HasInstanceProperty[]		    = "HasInstanceProperty";

// Properties (global type-level, on Objects table)

constexpr char ScriptReserved_GetMoveableProperty[]		    = "GetMoveableProperty";
constexpr char ScriptReserved_SetMoveableProperty[]		    = "SetMoveableProperty";
constexpr char ScriptReserved_GetStaticProperty[]		    = "GetStaticProperty";
constexpr char ScriptReserved_SetStaticProperty[]		    = "SetStaticProperty";

// DrawItem
constexpr char ScriptReserved_DisplayItem[]					= "DisplayItem";
constexpr char ScriptReserved_DisplayItemGetMeshBits[]		= "GetMeshBits";
constexpr char ScriptReserved_DisplayItemSetMeshBits[]		= "SetMeshBits";
constexpr char ScriptReserved_DisplayItemGetCamera[]		= "GetCameraPosition";
constexpr char ScriptReserved_DisplayItemSetCamera[]		= "SetCameraPosition";
constexpr char ScriptReserved_DisplayItemGetTarget[]		= "GetTargetPosition";
constexpr char ScriptReserved_DisplayItemSetTarget[]		= "SetTargetPosition";
constexpr char ScriptReserved_DisplayItemResetCamera[]		= "ResetCamera";
constexpr char ScriptReserved_DisplayItemDraw[]				= "Draw";
constexpr char ScriptReserved_DisplayItemGetAmbientLight[]	= "GetAmbientLight";
constexpr char ScriptReserved_DisplayItemSetAmbientLight[]	= "SetAmbientLight";

// 2D Context
constexpr auto ScriptReserved_SetScreenPosition             = "SetScreenPosition";
constexpr auto ScriptReserved_GetScreenPosition             = "GetScreenPosition";
constexpr auto ScriptReserved_SetAlignMode                  = "SetAlignMode";
constexpr auto ScriptReserved_GetAlignMode                  = "GetAlignMode";

// =====
// TYPES
// =====

// Rotation

constexpr char ScriptReserved_Rotation[]			= "Rotation";
constexpr char ScriptReserved_RotationDirection[]	= "Direction";
constexpr char ScriptReserved_RotationLerp[]		= "Lerp";
constexpr char ScriptReserved_RotationSigned[]		= "Signed";

// Vec2

constexpr char ScriptReserved_Vec2[]				= "Vec2";
constexpr char ScriptReserved_Vec2Cross[]			= "Cross";
constexpr char ScriptReserved_Vec2Distance[]		= "Distance";
constexpr char ScriptReserved_Vec2Dot[]				= "Dot";
constexpr char ScriptReserved_Vec2Length[]			= "Length";
constexpr char ScriptReserved_Vec2Lerp[]			= "Lerp";
constexpr char ScriptReserved_Vec2SetLength[]		= "ToLength";
constexpr char ScriptReserved_Vec2Normalize[]		= "Normalize";
constexpr char ScriptReserved_Vec2Rotate[]			= "Rotate";
constexpr char ScriptReserved_Vec2Translate[]		= "Translate";

// Vec3

constexpr char ScriptReserved_Vec3[]				= "Vec3";
constexpr char ScriptReserved_Vec3Cross[]			= "Cross";
constexpr char ScriptReserved_Vec3Distance[]		= "Distance";
constexpr char ScriptReserved_Vec3Direction[]		= "Direction";
constexpr char ScriptReserved_Vec3Dot[]				= "Dot";
constexpr char ScriptReserved_Vec3Length[]			= "Length";
constexpr char ScriptReserved_Vec3Lerp[]			= "Lerp";
constexpr char ScriptReserved_Vec3Normalize[]		= "Normalize";
constexpr char ScriptReserved_Vec3Rotate[]			= "Rotate";
constexpr char ScriptReserved_Vec3Translate[]		= "Translate";

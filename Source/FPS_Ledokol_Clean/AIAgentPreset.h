// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GOAPGoal.h"
#include "GOAPAction.h"
#include "AIAgentPreset.generated.h"

/**
 * Primary Data Asset defining an enemy archetype (UPDA_AIAgentPreset),
 * e.g. Rifleman, Shotgunner, Heavy Gunner.
 */
UCLASS(Blueprintable, BlueprintType)
class FPS_LEDOKOL_CLEAN_API UAIAgentPreset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** Archetype display name (e.g. Rifleman, Shotgunner). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Preset")
	FName PresetName;

	/** Goals this AI archetype can pursue, evaluated by priority. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Preset")
	TArray<TObjectPtr<UGOAPGoal>> GoalSet;

	/** Actions available to this AI archetype during A* planning. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Preset")
	TArray<TObjectPtr<UGOAPAction>> ActionSet;
};

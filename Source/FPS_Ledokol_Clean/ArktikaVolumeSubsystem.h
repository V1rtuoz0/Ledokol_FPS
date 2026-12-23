#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "ArktikaVolumeSubsystem.generated.h"

// Each gameplay world may have a different audio device (including PIE).
UCLASS()
class UArktikaVolumeSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    static float ReadVolume();
    static void SetVolume(UWorld* World, float Value, bool bSave);
};

#pragma once

#include "CoreMinimal.h"

class UGameInstance;

namespace ArktikaCheckpoint
{
    enum class ETravel { Restore, Restart, Keep };
    bool HasCheckpoint(UGameInstance* GI);
    FString CheckpointMap(UGameInstance* GI);
    bool Prepare(UGameInstance* GI, const FString& Map, ETravel Mode);
}

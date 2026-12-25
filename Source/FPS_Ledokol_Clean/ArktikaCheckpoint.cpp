#include "ArktikaCheckpoint.h"
#include "ArktikaSaveGame.h"
#include "Engine/GameInstance.h"

namespace ArktikaCheckpoint
{
    bool HasCheckpoint(UGameInstance* GI)
    {
        const UArktikaSaveSubsystem* SaveSubsystem = GI ? GI->GetSubsystem<UArktikaSaveSubsystem>() : nullptr;
        return SaveSubsystem && SaveSubsystem->HasCheckpoint();
    }

    FString CheckpointMap(UGameInstance* GI)
    {
        const UArktikaSaveSubsystem* SaveSubsystem = GI ? GI->GetSubsystem<UArktikaSaveSubsystem>() : nullptr;
        return SaveSubsystem ? SaveSubsystem->GetCheckpointMapPath() : FString();
    }

    bool Prepare(UGameInstance* GI, const FString& Map, ETravel Mode)
    {
        UArktikaSaveSubsystem* SaveSubsystem = GI ? GI->GetSubsystem<UArktikaSaveSubsystem>() : nullptr;
        if (!SaveSubsystem)
        {
            return false;
        }

        EArktikaTravelMode SaveMode = EArktikaTravelMode::Keep;
        switch (Mode)
        {
        case ETravel::Restore: SaveMode = EArktikaTravelMode::Restore; break;
        case ETravel::Restart: SaveMode = EArktikaTravelMode::Restart; break;
        case ETravel::Keep:    SaveMode = EArktikaTravelMode::Keep;    break;
        }
        return SaveSubsystem->PrepareLevelTravel(Map, SaveMode);
    }
}

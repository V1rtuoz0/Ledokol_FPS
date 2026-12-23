#include "ArktikaCheckpoint.h"
#include "Engine/GameInstance.h"
#include "Misc/PackageName.h"
#include "UObject/UnrealType.h"

namespace ArktikaCheckpoint
{
    // GI_Arktika owns the Blueprint-only checkpoint and ST_CheckpointData.
    bool HasCheckpoint(UGameInstance* GI)
    {
        const auto* Flag = FindFProperty<FBoolProperty>(GI->GetClass(), TEXT("HasCheckpoint"));
        return Flag && Flag->GetPropertyValue_InContainer(GI);
    }

    FString CheckpointMap(UGameInstance* GI)
    {
        if (!HasCheckpoint(GI)) return {};
        const auto* Data = FindFProperty<FStructProperty>(GI->GetClass(), TEXT("CheckpointData"));
        if (!Data) return {};
        const void* Value = Data->ContainerPtrToValuePtr<void>(GI);
        for (TFieldIterator<FProperty> It(Data->Struct); It; ++It)
        {
            // Blueprint struct members have a generated numeric and GUID suffix.
            if (It->GetName() != TEXT("LevelName") && !It->GetName().StartsWith(TEXT("LevelName_"))) continue;
            FString Level;
            if (auto* Name = CastField<FNameProperty>(*It)) Level = Name->GetPropertyValue_InContainer(Value).ToString();
            if (auto* Str = CastField<FStrProperty>(*It)) Level = Str->GetPropertyValue_InContainer(Value);
            if (Level.IsEmpty()) return {};
            const FString Map = TEXT("/Game/Root/Levels/") + FPackageName::GetShortName(Level);
            if (!Map.Contains(TEXT("MainMenu")) && FPackageName::DoesPackageExist(Map)) return Map;
        }
        return {};
    }
}

bool ArktikaCheckpoint::Prepare(UGameInstance* GI, const FString& Map, ETravel Mode)
{
    if (!GI || Map.IsEmpty() || !FPackageName::DoesPackageExist(Map)) return false;
    auto* Restore = FindFProperty<FBoolProperty>(GI->GetClass(), TEXT("LoadFromCheckpoint"));
    if (!Restore) return false;
    if (Mode == ETravel::Restart)
    {
        auto* Clear = GI->FindFunction(TEXT("ClearCheckpoint"));
        if (!Clear || Clear->NumParms != 0) return false;
        GI->ProcessEvent(Clear, nullptr);
    }
    Restore->SetPropertyValue_InContainer(GI, Mode == ETravel::Restore);
    return true;
}

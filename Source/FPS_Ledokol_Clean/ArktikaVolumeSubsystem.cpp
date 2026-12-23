#include "ArktikaVolumeSubsystem.h"
#include "AudioDevice.h"
#include "Engine/World.h"
#include "Misc/ConfigCacheIni.h"

namespace
{
    constexpr TCHAR AudioSection[] = TEXT("Arktika.Audio");
    constexpr TCHAR VolumeKey[] = TEXT("MasterVolume");
}

bool UArktikaVolumeSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

void UArktikaVolumeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    SetVolume(&InWorld, ReadVolume(), false);
}

float UArktikaVolumeSubsystem::ReadVolume()
{
    float Value = 1.f;
    GConfig->GetFloat(AudioSection, VolumeKey, Value, GGameUserSettingsIni);
    return FMath::Clamp(Value, 0.f, 1.f);
}

void UArktikaVolumeSubsystem::SetVolume(UWorld* World, float Value, bool bSave)
{
    Value = FMath::Clamp(Value, 0.f, 1.f);
    if (FAudioDeviceHandle Device = World->GetAudioDevice())
    {
        Device->SetTransientPrimaryVolume(Value);
    }
    if (bSave)
    {
        GConfig->SetFloat(AudioSection, VolumeKey, Value, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
}

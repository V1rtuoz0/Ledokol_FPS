#include "ArktikaDamageFeedback.h"
#include "ArktikaMenuController.h"
#include "ArktikaPlayerInterfaces.h"
#include "WeaponFeedback.h"
#include "EngineUtils.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "Rendering/DrawElements.h"
#include "Sound/SoundBase.h"

bool UArktikaDamageFeedback::DoesSupportWorldType(EWorldType::Type Type) const
{
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

void UArktikaDamageFeedback::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    auto* PC = World.GetFirstPlayerController();
    if (!PC || !PC->IsLocalController() || PC->IsA<AArktikaMenuController>()) return;
    if (auto* Overlay = CreateWidget<UArktikaHitOverlay>(PC))
    {
        Overlay->SetVisibility(ESlateVisibility::HitTestInvisible);
        Overlay->AddToViewport(-1);
    }

    BotClass = LoadClass<APawn>(nullptr, TEXT("/Game/Root/AI/BP_AICharacter.BP_AICharacter_C"));
    Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    for (const FString Name : {TEXT("M_BotBlood"), TEXT("MI_Blood_02"), TEXT("MI_Blood_03"), TEXT("MI_BloodDrop_01")})
    {
        const FString Path = TEXT("/Game/Root/Assets/WeaponFX/Blood/") + Name + TEXT(".") + Name;
        Blood.Add(LoadObject<UMaterialInterface>(nullptr, *Path));
    }
    if (!BotClass || !Plane || Blood.Contains(nullptr)) return;
    for (TActorIterator<APawn> It(&World, BotClass); It; ++It) WatchBot(*It);
    SpawnHandle = World.AddOnActorSpawnedHandler(
        FOnActorSpawned::FDelegate::CreateUObject(this, &ThisClass::WatchBot));
}

void UArktikaDamageFeedback::Deinitialize()
{
    if (SpawnHandle.IsValid()) GetWorld()->RemoveOnActorSpawnedHandler(SpawnHandle);
    Super::Deinitialize();
}

void UArktikaDamageFeedback::WatchBot(AActor* Actor)
{
    if (Actor->IsA(BotClass))
        Actor->OnTakePointDamage.AddUniqueDynamic(this, &ThisClass::OnBotHit);
}

void UArktikaDamageFeedback::OnBotHit(AActor* Target, float Damage, AController* Shooter,
    FVector Location, UPrimitiveComponent*, FName, FVector, const UDamageType*, AActor* Causer)
{
    auto* PC = GetWorld()->GetFirstPlayerController();
    if (!PC || !PC->GetPawn() || Damage <= 0.f || !IsValid(Target)) return;
    if (Shooter != PC && (Shooter || !IsValid(Causer) ||
        (Causer != PC->GetPawn() && !Causer->IsOwnedBy(PC->GetPawn()) && Causer->GetInstigator() != PC->GetPawn()))) return;

    auto* FX = Target->FindComponentByClass<UWeaponFeedbackComponent>();
    if (!FX)
    {
        FX = NewObject<UWeaponFeedbackComponent>(Target);
        FX->RegisterComponent();
    }
    // Shotgun pellets on one bot share a burst. Different targets still react independently.
    if (FX->BloodFrame == GFrameCounter) return;
    FX->BloodFrame = GFrameCounter;
    FVector Eye;
    FRotator View;
    PC->GetPlayerViewPoint(Eye, View);
    const FVector TowardEye = (Eye - Location).GetSafeNormal();
    const FVector Origin = Location + TowardEye * 4.f;
    for (int32 I = 0; I < 5; ++I)
    {
        const bool bDrop = I > 0;
        FVector Velocity = bDrop ? FMath::VRandCone(TowardEye, 1.4f) * FMath::FRandRange(115.f, 245.f)
                                 : TowardEye * 42.f;
        if (bDrop) Velocity.Z += 65.f;
        const int32 Before = FX->Sprites.Num();
        FX->Sprite(Plane, Blood[bDrop ? 3 : FMath::RandHelper(3)], Origin, Velocity,
            bDrop ? FMath::FRandRange(.14f,.25f) : .19f,
            bDrop ? FMath::FRandRange(3.f,7.f) : 18.f, bDrop ? 0.f : 23.f, 1, 1, bDrop ? 980.f : 90.f);
        if (FX->Sprites.Num() == Before) break;
        auto& S = FX->Sprites.Last();
        S.bBlood = true;
        S.SpinDegrees = FMath::FRandRange(-180.f,180.f);
        S.Material->SetScalarParameterValue("Fade", 1.f);
        S.Material->SetVectorParameterValue("Tint", FLinearColor(FMath::FRandRange(.17f,.43f),.004f,.003f));
        S.Mesh->SetWorldRotation(FRotationMatrix::MakeFromZ(TowardEye).Rotator());
    }
}

namespace
{
    USoundBase* NextDamageSound(const TArray<TObjectPtr<USoundBase>>& Sounds, int32& Last)
    {
        if (Sounds.IsEmpty()) return nullptr;
        const bool bSkipLast = Sounds.Num() > 1 && Sounds.IsValidIndex(Last);
        int32 Index = FMath::RandHelper(Sounds.Num() - int32(bSkipLast));
        if (bSkipLast && Index >= Last) ++Index;
        Last = Index;
        return Sounds[Index];
    }
}

void UArktikaHitOverlay::NativeOnInitialized()
{
    Super::NativeOnInitialized();
    auto LoadTake = [](TArray<TObjectPtr<USoundBase>>& Sounds, const TCHAR* Prefix, int32 Number)
    {
        const FString Name = FString::Printf(TEXT("%s_%02d"), Prefix, Number);
        const FString Path = TEXT("/Game/Root/Sounds/PlayerDamage/") + Name + TEXT(".") + Name;
        if (auto* Sound = LoadObject<USoundBase>(nullptr, *Path)) Sounds.Add(Sound);
    };
    for (int32 I = 1; I <= 5; ++I) LoadTake(PainSounds, TEXT("ManPain"), I);
    for (int32 I : {1, 4}) LoadTake(BreakSounds, TEXT("ShieldBreak"), I);
    SamplePlayer();
}

void UArktikaHitOverlay::NativeDestruct()
{
    UnbindPlayerEvents();
    Super::NativeDestruct();
}

void UArktikaHitOverlay::UnbindPlayerEvents()
{
    if (UArktikaPlayerEventComponent* Events = BoundEventComponent.Get())
    {
        Events->OnHealthChanged.RemoveDynamic(this, &ThisClass::HandleHealthChanged);
        Events->OnArmorChanged.RemoveDynamic(this, &ThisClass::HandleArmorChanged);
        Events->OnArmorBroken.RemoveDynamic(this, &ThisClass::HandleArmorBroken);
    }
    BoundEventComponent.Reset();
}

void UArktikaHitOverlay::HandleArmorBroken()
{
    if (LastHP <= 0.f) return;
    bArmorBrokenThisStep = true;
    Blue = 1.f;
    if (auto* Sound = NextDamageSound(BreakSounds, LastBreak))
    {
        UGameplayStatics::PlaySound2D(this, Sound, 0.75f);
    }
}

void UArktikaHitOverlay::HandleArmorChanged(float NewArmor, float, float)
{
    LastArmor = NewArmor;
}

void UArktikaHitOverlay::HandleHealthChanged(float NewHealth, float, float Delta)
{
    const bool bJustBrokeArmor = bArmorBrokenThisStep && (Blue > 0.f);
    bArmorBrokenThisStep = false;
    LastHP = NewHealth;

    if (NewHealth <= 0.f)
    {
        Blue = Red = 0.f;
        return;
    }

    const float Loss = -Delta;
    if (Loss > KINDA_SMALL_NUMBER)
    {
        Red = FMath::Max(Red, FMath::Min(1.f, 0.72f + Loss * 0.012f));
        // Prioritize the plate breaking on a penetrating hit. Keep voice lines clear during bursts.
        if (!bJustBrokeArmor && LastArmor <= 0.f && SoundDelay <= 0.f)
        {
            if (auto* Voice = NextDamageSound(PainSounds, LastPain))
            {
                UGameplayStatics::PlaySound2D(this, Voice, 0.85f);
                SoundDelay = FMath::Max(0.75f, Voice->GetDuration() + 0.1f);
            }
        }
    }
}

void UArktikaHitOverlay::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
    Super::NativeTick(Geometry, DeltaTime);
    if (UGameplayStatics::IsGamePaused(this))
    {
        Blue = Red = 0.f;
        bArmorBrokenThisStep = false;
        return;
    }
    Blue = FMath::Max(0.f, Blue - DeltaTime / 0.24f);
    Red = FMath::Max(0.f, Red - DeltaTime / 0.55f);
    SoundDelay = FMath::Max(0.f, SoundDelay - DeltaTime);
    bArmorBrokenThisStep = false;
    SamplePlayer();
}

void UArktikaHitOverlay::SamplePlayer()
{
    APawn* Pawn = GetOwningPlayerPawn();
    const bool bNew = !Player.IsValid() || Player.Get() != Pawn;
    if (!bNew)
    {
        return;
    }

    UnbindPlayerEvents();
    Blue = Red = SoundDelay = 0.f;
    bArmorBrokenThisStep = false;
    Player = Pawn;
    if (!IsValid(Pawn)) return;

    if (UArktikaPlayerEventComponent* Events = Pawn->FindComponentByClass<UArktikaPlayerEventComponent>())
    {
        BoundEventComponent = Events;
        Events->OnHealthChanged.AddUniqueDynamic(this, &ThisClass::HandleHealthChanged);
        Events->OnArmorChanged.AddUniqueDynamic(this, &ThisClass::HandleArmorChanged);
        Events->OnArmorBroken.AddUniqueDynamic(this, &ThisClass::HandleArmorBroken);
        LastHP = Events->GetCachedHealth();
        LastArmor = Events->GetCachedArmor();
    }
}

int32 UArktikaHitOverlay::NativePaint(const FPaintArgs& Args, const FGeometry& Geometry,
    const FSlateRect& Clip, FSlateWindowElementList& Elements, int32 Layer,
    const FWidgetStyle& Style, bool bEnabled) const
{
    Layer = Super::NativePaint(Args, Geometry, Clip, Elements, Layer, Style, bEnabled);
    const FVector2f Size(Geometry.GetLocalSize());
    auto DrawEdges = [&](FLinearColor Color, float Depth)
    {
        ++Layer;
        for (auto Axis : {Orient_Vertical, Orient_Horizontal})
        {
            TArray<FSlateGradientStop> Stops;
            for (float T : {0.f, Depth * 0.35f, Depth, 1.f - Depth, 1.f - Depth * 0.35f, 1.f})
            {
                auto Tint = Color;
                Tint.A *= FMath::Square(FMath::Max(0.f, 1.f - FMath::Min(T, 1.f - T) / Depth));
                Stops.Emplace(Size * T, Tint);
            }
            FSlateDrawElement::MakeGradient(Elements, Layer, Geometry.ToPaintGeometry(), MoveTemp(Stops), Axis);
        }
    };
    if (Red > 0.f) DrawEdges(FLinearColor(0.62f, 0.008f, 0.005f, 0.76f * Red * Red), 0.23f);
    if (Blue > 0.f) DrawEdges(FLinearColor(0.32f, 0.67f, 1.f, 0.82f * Blue * Blue), 0.095f);
    return Layer;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArktikaHitTest, "Arktika.UI.DamageFeedback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FArktikaHitTest::RunTest(const FString& Parameters)
{
    UWorld* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    if (!TestNotNull(TEXT("Gameplay world"), World)) return false;
    TArray<UUserWidget*> Widgets;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UArktikaHitOverlay::StaticClass());
    if (!TestEqual(TEXT("One overlay"), Widgets.Num(), 1)) return false;
    auto* UI = CastChecked<UArktikaHitOverlay>(Widgets[0]);
    UI->SamplePlayer();
    UArktikaPlayerEventComponent* Events = UI->BoundEventComponent.Get();
    if (!TestNotNull(TEXT("Player event bridge bound"), Events)) return false;
    TestEqual(TEXT("Player pain takes"), UI->PainSounds.Num(), 5);
    TestEqual(TEXT("Plate break takes"), UI->BreakSounds.Num(), 2);
    const float HP = UI->LastHP, Plates = UI->LastArmor;
    const float MaxHP = Events->GetCachedMaxHealth();
    const float MaxArmor = Events->GetCachedMaxArmor();
    auto SetStats = [&](float H, float A)
    {
        Events->NotifyArmorChanged(A, MaxArmor);
        Events->NotifyHealthChanged(H, MaxHP);
    };
    ON_SCOPE_EXIT
    {
        Events->InitializeVitalSnapshot(HP, MaxHP, Plates, MaxArmor, false);
        UI->LastHP = HP;
        UI->LastArmor = Plates;
        UI->Blue = UI->Red = UI->SoundDelay = 0.f;
        UI->bArmorBrokenThisStep = false;
        UI->LastPain = UI->LastBreak = INDEX_NONE;
    };
    Events->InitializeVitalSnapshot(100.f, MaxHP, 40.f, MaxArmor, false);
    UI->LastHP = 100.f;
    UI->LastArmor = 40.f;
    UI->LastPain = UI->LastBreak = INDEX_NONE;
    UI->Blue = UI->Red = UI->SoundDelay = 0.f;
    SetStats(100, 20);
    TestTrue(TEXT("Absorbed"), UI->Blue == 0 && UI->Red == 0);
    TestTrue(TEXT("No audio on absorption"), UI->LastPain == INDEX_NONE && UI->LastBreak == INDEX_NONE);
    SetStats(100, 0);
    TestTrue(TEXT("Broken"), UI->Blue > 0 && UI->Red == 0);
    const int32 FirstBreak = UI->LastBreak;
    TestTrue(TEXT("Shield only"), FirstBreak != INDEX_NONE && UI->LastPain == INDEX_NONE);
    UI->Blue = 0;
    SetStats(90, 0);
    TestTrue(TEXT("Wounded"), UI->Blue == 0 && UI->Red > 0 && UI->SoundDelay > 0);
    const int32 FirstPain = UI->LastPain;
    SetStats(88, 0);
    TestTrue(TEXT("Voice cooldown"), FirstPain != INDEX_NONE && UI->LastPain == FirstPain);
    UI->SoundDelay = 0.f;
    UI->Red = 0;
    SetStats(95, 10);
    TestTrue(TEXT("Healing"), UI->Red == 0 && UI->Blue == 0);
    SetStats(85, 0);
    TestTrue(TEXT("Penetration"), UI->Red > 0 && UI->Blue > 0);
    TestTrue(TEXT("Break takes priority"), UI->LastBreak != FirstBreak && UI->LastPain == FirstPain);
    SetStats(80, 0);
    TestTrue(TEXT("Next voice differs"), UI->LastPain != FirstPain);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBotImpactTest, "Arktika.UI.BotImpact",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FBotImpactTest::RunTest(const FString& Parameters)
{
    UWorld* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    if (!TestNotNull(TEXT("Gameplay world"), World)) return false;
    auto* Sub = World->GetSubsystem<UArktikaDamageFeedback>();
    if (!Sub || !TestTrue(TEXT("Bot and materials loaded"), Sub->SpawnHandle.IsValid())) return false;
    auto* PC = World->GetFirstPlayerController();
    TActorIterator<APawn> It(World, Sub->BotClass);
    if (!TestTrue(TEXT("Level contains bot"), !!It)) return false;
    APawn* Bot = *It;
    const FVector Point = Bot->GetActorLocation();
    auto Hit = [&](float Amount, AController* Source)
    {
        Bot->OnTakePointDamage.Broadcast(Bot, Amount, Source, Point, nullptr, NAME_None,
            FVector::ForwardVector, nullptr, nullptr);
    };
    Hit(0.f, PC);
    Hit(10.f, nullptr);
    auto* FX = Bot->FindComponentByClass<UWeaponFeedbackComponent>();
    TestTrue(TEXT("Ignore zero damage and unknown source"), !FX || FX->Sprites.IsEmpty());
    Hit(10.f, PC);
    Hit(10.f, PC);
    FX = Bot->FindComponentByClass<UWeaponFeedbackComponent>();
    if (!TestNotNull(TEXT("Impact component"), FX)) return false;
    TestEqual(TEXT("One burst per target per frame"), FX->Sprites.Num(), 5);
    FX->TickComponent(.04f, LEVELTICK_All, nullptr);
    for (auto& S : FX->Sprites)
        TestTrue(TEXT("Visible blood sprite near hit"), S.bBlood && S.Mesh.IsValid() &&
            S.Mesh->IsVisible() && FVector::Dist(Point, S.Mesh->GetComponentLocation()) < 20.f);
    FX->TickComponent(.3f, LEVELTICK_All, nullptr);
    TestTrue(TEXT("Burst cleaned up"), FX->Sprites.IsEmpty());
    return true;
}
#endif

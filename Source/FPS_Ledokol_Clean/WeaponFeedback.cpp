#include "WeaponFeedback.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/StaticMesh.h"
#include "Components/AudioComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/DecalComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Sound/SoundBase.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

namespace
{
TAutoConsoleVariable<float> CVarPlayerMuzzleLightScale(
    TEXT("Arktika.PlayerMuzzleLightScale"), 1.0f,
    TEXT("Player muzzle point light only: 0 = particles only, 1 = full profile intensity."));

TAutoConsoleVariable<int32> CVarMuzzleLightFade(
    TEXT("Arktika.MuzzleLightFade"), 1,
    TEXT("Muzzle light on subsequent shots: 0 = hard cutoff, 1 = quadratic fade."));

UWeaponFeedbackProfile* ResolveFeedback(UDataAsset* Config, UWeaponFeedbackProfile* Catalog)
{
    if (!Config || !Catalog) return nullptr;
    if (Catalog->Config == Config) return Catalog;
    return Catalog->Profiles.FindRef(Config);
}
bool PlayParticles(UWorld* World, UNiagaraSystem* System, FVector Position, FVector Direction)
{
    if (!System || !World->IsGameWorld()) return false;
    UNiagaraFunctionLibrary::SpawnSystemAtLocation(World,System,Position,
        FRotationMatrix::MakeFromZ(Direction).Rotator(), FVector::OneVector, true, true, ENCPoolMethod::AutoRelease);
    return true;
}
UWeaponFeedbackComponent* Feedback(AActor* Weapon)
{
    if (auto* Existing = Weapon->FindComponentByClass<UWeaponFeedbackComponent>()) return Existing;
    auto* New = NewObject<UWeaponFeedbackComponent>(Weapon);
    New->RegisterComponent();
    return New;
}
}

void UWeaponFeedbackLibrary::WeaponCue(AActor* Weapon, UDataAsset* Config, UWeaponFeedbackProfile* Profile, EWeaponCue Cue)
{
    Profile=ResolveFeedback(Config,Profile);
    if (IsValid(Weapon) && Profile && Weapon->GetNetMode()!=NM_DedicatedServer)
        Feedback(Weapon)->Play(Profile,Cue);
}

void UWeaponFeedbackLibrary::ColorTracer(AActor* Tracer, UDataAsset* Config, UWeaponFeedbackProfile* Profile)
{
    Profile=ResolveFeedback(Config,Profile);
    if (!IsValid(Tracer) || !Profile) return;
    auto* Owner=Tracer->GetOwner();
    auto* FX=Owner ? Owner->FindComponentByClass<UWeaponFeedbackComponent>() : nullptr;
    if (Profile->TracerEvery<=0 || (FX && (FX->ShotCount-1)%Profile->TracerEvery!=0))
    {
        Tracer->SetActorHiddenInGame(true);
        return;
    }
    if (Profile->Tracer)
        if (auto* Mesh=Tracer->FindComponentByClass<UStaticMeshComponent>())
            Mesh->SetMaterial(0,Profile->Tracer);
}

void UWeaponFeedbackLibrary::WeaponImpact(AActor* Weapon, UDataAsset* Config, UWeaponFeedbackProfile* Profile, const FHitResult& Hit)
{
    Profile=ResolveFeedback(Config,Profile);
    if (!IsValid(Weapon) || !Profile || !Hit.bBlockingHit || !Hit.GetComponent()
        || Weapon->GetNetMode()==NM_DedicatedServer || Cast<APawn>(Hit.GetActor())) return;
    const auto Surface=UGameplayStatics::GetSurfaceType(Hit);
    const auto* Set=&Profile->Metal;
    switch (Surface)
    {
        case SurfaceType2: Set=&Profile->ThinMetal; break;
        case SurfaceType3: Set=&Profile->Concrete; break;
        case SurfaceType4: Set=&Profile->Wood; break;
        case SurfaceType5: Set=&Profile->Glass; break;
        case SurfaceType6: return;
        case SurfaceType7: Set=&Profile->Brick; break;
        case SurfaceType8: Set=&Profile->Asphalt; break;
        case SurfaceType9: Set=&Profile->Ground; break;
        default: break; // Untagged ship geometry defaults to steel.
    }
    const FVector N=Hit.ImpactNormal;
    auto* FX=Feedback(Weapon);
    if (FX->ImpactCount++ < Profile->MaxImpactsPerShot)
        FX->Burst(Profile,Hit.ImpactPoint+N,N,Set==&Profile->Metal || Set==&Profile->ThinMetal);
    if (Set->IsEmpty()) return;
    FRotator Rotation=(-N).Rotation();
    Rotation.Roll=FMath::FRandRange(-180.f,180.f);
    const float Radius=Profile->DecalWidth*FMath::FRandRange(.43f,.57f);
    auto* Material=(*Set)[FMath::RandHelper(Set->Num())].Get();
    const FVector Size(1,Radius,Radius);
    if (Hit.GetComponent()->Mobility==EComponentMobility::Movable)
        UGameplayStatics::SpawnDecalAttached(Material,Size,Hit.GetComponent(),Hit.BoneName,Hit.ImpactPoint,Rotation,EAttachLocation::KeepWorldPosition,30);
    else
        UGameplayStatics::SpawnDecalAtLocation(Weapon,Material,Size,Hit.ImpactPoint,Rotation,30);
}

UWeaponFeedbackComponent::UWeaponFeedbackComponent()
{
    PrimaryComponentTick.bCanEverTick=true;
    PrimaryComponentTick.bStartWithTickEnabled=false;
    PrimaryComponentTick.TickGroup=TG_PostUpdateWork;
}

void UWeaponFeedbackComponent::Play(UWeaponFeedbackProfile* P,EWeaponCue Cue)
{
    if (Cue==EWeaponCue::Release) { bClicked=false; return; }
    if (Cue==EWeaponCue::Empty)
    {
        if (!bClicked && P->Empty) UGameplayStatics::PlaySound2D(this,P->Empty,.7f);
        bClicked=true;
        return;
    }
    if (Action.IsValid()) Action->FadeOut(.06f,0);
    Action.Reset();
    if (Cue!=EWeaponCue::Fire && Cue!=EWeaponCue::FireAI)
    {
        USoundBase* Sound=nullptr;
        switch(Cue)
        {
            case EWeaponCue::Draw: Sound=P->Draw; break;
            case EWeaponCue::Holster: Sound=P->Holster; bClicked=false; break;
            case EWeaponCue::Reload: Sound=P->Reload; break;
            case EWeaponCue::ReloadEmpty: Sound=P->ReloadEmpty; break;
            case EWeaponCue::ReloadOpen: Sound=P->ReloadOpen; break;
            case EWeaponCue::ReloadClose: Sound=P->ReloadClose; break;
            case EWeaponCue::ReloadChamber: Sound=P->ReloadChamber; break;
            case EWeaponCue::ReloadInsert:
                if (!P->ReloadInsert.IsEmpty()) Sound=P->ReloadInsert[FMath::RandHelper(P->ReloadInsert.Num())];
                break;
            default: break;
        }
        if (Sound) Action=UGameplayStatics::SpawnSound2D(this,Sound,.7f);
        return;
    }
    ShotCount++;
    ImpactCount=0;
    ShellFPS=P->ShellFPS;
    auto* Gun=GetOwner()->FindComponentByClass<USkeletalMeshComponent>();
    const bool AI=Cue==EWeaponCue::FireAI;
    const auto& Shots=AI?P->FireAI:P->Fire;
    if (!Shots.IsEmpty())
    {
        int32 Index=FMath::RandHelper(Shots.Num());
        if (Index==LastShot && Shots.Num()>1) Index=(Index+1+FMath::RandHelper(Shots.Num()-1))%Shots.Num();
        LastShot=Index;
        const float Pitch=FMath::FRandRange(.97f,1.03f);
        if (AI) UGameplayStatics::PlaySoundAtLocation(this,Shots[Index],GetOwner()->GetActorLocation(),.7f,Pitch);
        else UGameplayStatics::PlaySound2D(this,Shots[Index],.7f,Pitch);
    }
    if (!Gun || !Gun->DoesSocketExist(P->Muzzle)) return;
    const FVector Tip=Gun->GetSocketLocation(P->Muzzle);
    const FVector Port=Gun->DoesSocketExist(P->Ejection)?Gun->GetSocketLocation(P->Ejection):Tip-Gun->GetForwardVector()*12;
    const auto Aim=GetOwner()->GetOwner()?GetOwner()->GetOwner()->GetActorRotation():Gun->GetComponentRotation();
    if (!PlayParticles(GetWorld(), P->FlashFX, Tip, Aim.Vector()))
        Sprite(P->Quad,P->Flash,Tip,FVector::ZeroVector,.075f,P->FlashSize,0,2,2);
    if (!PlayParticles(GetWorld(), P->SmokeFX, Tip, FVector::UpVector))
        Sprite(P->Quad,P->Smoke,Tip,FVector(0,0,17)+Aim.Vector()*16,1,7,21,5,5);
    Sprite(P->Quad,P->Shell,Port,Aim.RotateVector(FVector(-40,210,130)),1.6f,P->ShellSize,0,8,4,980,true);
    // Keep the muzzle particles and casing independent of the optional local light.
    const float Scale = AI ? 1.f : FMath::Clamp(CVarPlayerMuzzleLightScale.GetValueOnGameThread(), 0.f, 1.f);
    const float Lumens = P->LightLumens * Scale;
    if (Lumens <= 0.f || P->LightSeconds <= 0.f)
    {
        if (Light.IsValid()) Light->SetIntensity(0.f);
        LightTime = 0.f;
        SetComponentTickEnabled(!Sprites.IsEmpty());
        return;
    }
    if (!Light.IsValid())
    {
        Light=NewObject<UPointLightComponent>(GetOwner());
        Light->SetCastShadows(false);
        // Keep the brief muzzle flash out of Lumen and volumetric fog history.
        Light->SetAffectGlobalIllumination(false);
        Light->SetIndirectLightingIntensity(0.0f);
        Light->SetVolumetricScatteringIntensity(0.0f);
        Light->SetIntensityUnits(ELightUnits::Lumens);
        Light->SetLightColor(FLinearColor(1,.48f,.19f));
        Light->RegisterComponent();
    }
    Light->SetWorldLocation(Tip);
    Light->SetAttenuationRadius(P->LightRadius);
    LightPeakLumens = Lumens;
    LightDuration = P->LightSeconds;
    LightTime = LightDuration;
    LightStartFrame = GFrameCounter;
    bFadeLight = CVarMuzzleLightFade.GetValueOnGameThread() != 0;
    Light->SetIntensity(LightPeakLumens);
    SetComponentTickEnabled(true);
}

void UWeaponFeedbackComponent::Burst(UWeaponFeedbackProfile* P,const FVector& Position,const FVector& Normal,bool bMetal)
{
    if(bMetal && !PlayParticles(GetWorld(), P->SparksFX, Position, Normal))
        for(int i=0;i<4;i++)
            Sprite(P->Quad,P->Sparks,Position,FMath::VRandCone(Normal,1.3f)*FMath::FRandRange(70.f,240.f),.14f,5,0,4,2,460);
    if (!PlayParticles(GetWorld(), P->DustFX, Position, Normal))
        Sprite(P->Quad,P->Smoke,Position,Normal*23,.45f,5,13,5,5);
}

void UWeaponFeedbackComponent::Sprite(UStaticMesh* Quad,UMaterialInterface* Material,FVector Position,
    FVector Velocity,float Life,float Size,float Growth,int Columns,int Rows,float Gravity,bool bShell)
{
    if (!Quad || !Material || Sprites.Num()>=48) return;
    auto* Mesh=NewObject<UStaticMeshComponent>(GetOwner());
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->SetCastShadow(false);
    Mesh->SetReceivesDecals(false);
    Mesh->SetStaticMesh(Quad);
    Mesh->SetWorldLocation(Position);
    Mesh->SetWorldScale3D(FVector(Size/100));
    auto* MID=Mesh->CreateDynamicMaterialInstance(0,Material);
    if (!MID) return;
    MID->SetVectorParameterValue("Tiles",FLinearColor(1.f/Columns,1.f/Rows,0));
    if (Growth>0) MID->SetScalarParameterValue("Fade",.23f);
    Mesh->RegisterComponent();
    Sprites.Add(FSprite{Mesh,MID,Velocity,0,Life,Size,Growth,Gravity,Columns,Rows,bShell});
    SetComponentTickEnabled(true);
}

void UWeaponFeedbackComponent::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta,Type,Tick);
    // A shot can arrive before PostUpdateWork. Show its peak for the firing frame.
    if (LightTime > 0.f && GFrameCounter != LightStartFrame)
    {
        LightTime = FMath::Max(0.f, LightTime - Delta);
        if (Light.IsValid() && (bFadeLight || LightTime == 0.f))
        {
            Light->SetIntensity(LightPeakLumens * FMath::Square(LightTime / LightDuration));
        }
    }
    const auto* Camera=UGameplayStatics::GetPlayerCameraManager(this,0);
    for(int32 i=Sprites.Num()-1;i>=0;--i)
    {
        auto& S=Sprites[i];
        auto* Mesh=S.Mesh.Get();
        auto* MID=S.Material.Get();
        S.Age+=Delta;
        if(!Mesh || !MID || S.Age>=S.Life)
        {
            if (Mesh) Mesh->DestroyComponent();
            Sprites.RemoveAtSwap(i);
            continue;
        }
        const float T=S.Age/S.Life;
        const FVector Start=Mesh->GetComponentLocation();
        S.Velocity.Z-=Delta*S.Gravity;
        FVector End=Start+S.Velocity*Delta;
        if (S.bShell && S.Gravity>0)
        {
            FHitResult Hit;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(PMShell),false,GetOwner());
            Query.AddIgnoredActor(GetOwner()->GetOwner());
            if (GetWorld()->LineTraceSingleByChannel(Hit,Start,End,ECC_WorldStatic,Query))
            {
                End=Hit.ImpactPoint+Hit.ImpactNormal*.6;
                S.Velocity=S.Velocity.MirrorByVector(Hit.ImpactNormal)*.32;
                if(S.Velocity.SizeSquared()<2500) { S.Gravity=0; S.Velocity=FVector::ZeroVector; }
            }
        }
        Mesh->SetWorldLocation(End);
        if(Camera)
        {
            const auto Facing = FRotationMatrix::MakeFromZ(Camera->GetCameraLocation()-End);
            if (S.bBlood)
                Mesh->SetWorldRotation(Facing.ToQuat() * FQuat(FVector::UpVector, FMath::DegreesToRadians(S.SpinDegrees)));
            else Mesh->SetWorldRotation(Facing.Rotator());
        }
        Mesh->SetWorldScale3D(FVector((S.Size+T*S.Growth)/100));
        if (S.bBlood)
        {
            MID->SetScalarParameterValue("Fade", FMath::Min(1.f, (1.f-T)*1.6f));
            continue;
        }
        const int Frames=S.Columns*S.Rows;
        const int Frame=S.bShell?(S.Gravity>0?int(S.Age*ShellFPS)%Frames:0):FMath::Min(Frames-1,int(T*Frames));
        MID->SetVectorParameterValue("Offset",FLinearColor(float(Frame%S.Columns)/S.Columns,float(Frame/S.Columns)/S.Rows,0));
        MID->SetScalarParameterValue("Fade",S.Growth>0?.23f*(1-T):FMath::Min(1.f,(1-T)*5));
    }
    if (Sprites.IsEmpty() && LightTime<=0) SetComponentTickEnabled(false);
}

void UWeaponFeedbackComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if(Action.IsValid()) Action->Stop();
    if(Light.IsValid()) Light->DestroyComponent();
    for(auto& S:Sprites) if(S.Mesh.IsValid()) S.Mesh->DestroyComponent();
    Sprites.Reset();
    Super::EndPlay(Reason);
}

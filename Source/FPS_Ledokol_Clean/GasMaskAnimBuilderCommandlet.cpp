#include "GasMaskAnimBuilderCommandlet.h"

#if WITH_EDITOR
#include "GasMaskAnimInstance.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"

#include "Factories/AnimBlueprintFactory.h"
#include "Factories/BlendSpaceFactoryNew.h"

#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_Slot.h"
#include "AnimGraphNode_StateMachine.h"
#include "AnimGraphNode_StateResult.h"
#include "AnimGraphNode_TransitionResult.h"
#include "AnimStateEntryNode.h"
#include "AnimStateNode.h"
#include "AnimStateTransitionNode.h"
#include "AnimationGraph.h"
#include "AnimationStateGraph.h"
#include "AnimationStateMachineGraph.h"
#include "AnimationTransitionGraph.h"
#include "K2Node_CallFunction.h"
#include "K2Node_TransitionRuleGetter.h"
#include "K2Node_VariableGet.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Components/ActorComponent.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogGasMaskAnimBuilder, Log, All);

UGasMaskAnimBuilderCommandlet::UGasMaskAnimBuilderCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

#if WITH_EDITOR
namespace GasMaskAnimBuilderInternal
{
	struct FBoolTerm
	{
		FName VarName;
		bool bNegate = false;
	};

	static bool SavePackageToDisk(UPackage* Package, UObject* Asset)
	{
		if (!Package || !Asset)
		{
			return false;
		}

		Package->MarkPackageDirty();
		FAssetRegistryModule::AssetCreated(Asset);

		const FString PackageFilename = FPackageName::LongPackageNameToFilename(
			Package->GetName(),
			FPackageName::GetAssetPackageExtension());

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.Error = GError;
		SaveArgs.bForceByteSwapping = false;
		SaveArgs.bWarnOfLongFilename = false;
		SaveArgs.SaveFlags = SAVE_NoError;

		const bool bSaved = UPackage::SavePackage(Package, Asset, *PackageFilename, SaveArgs);
		if (!bSaved)
		{
			UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Failed to save package: %s"), *PackageFilename);
		}
		else
		{
			UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("Saved package: %s"), *PackageFilename);
		}
		return bSaved;
	}

	struct FAssetBackupRecord
	{
		FString TargetFilename;
		FString BackupFilename;
		bool bExistedBefore = false;
	};

	static FString PackagePathToFilename(const FString& PackagePath)
	{
		return FPackageName::LongPackageNameToFilename(
			PackagePath,
			FPackageName::GetAssetPackageExtension());
	}

	static UPackage* PrepareCleanPackage(const FString& PackagePath, const FString& AssetName)
	{
		UPackage* Pkg = CreatePackage(*PackagePath);
		if (!Pkg)
		{
			return nullptr;
		}

		// Move any existing in-memory object out of the target package into the transient package
		// so we can build & validate the replacement in memory WITHOUT deleting any file on disk!
		if (UObject* ExistingObj = StaticFindObjectFast(UObject::StaticClass(), Pkg, FName(*AssetName)))
		{
			const FName StaleName = MakeUniqueObjectName(GetTransientPackage(), ExistingObj->GetClass(), FName(*(AssetName + TEXT("_Stale"))));
			ExistingObj->ClearFlags(RF_Public | RF_Standalone);
			ExistingObj->SetFlags(RF_Transient);
			ExistingObj->Rename(*StaleName.ToString(), GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_AllowPackageLinkerMismatch);
		}
		return Pkg;
	}

	static bool BackupTargetFiles(const TArray<FString>& PackagePaths, TArray<FAssetBackupRecord>& OutBackups)
	{
		OutBackups.Reset();
		IFileManager& FM = IFileManager::Get();

		for (const FString& PkgPath : PackagePaths)
		{
			FAssetBackupRecord Rec;
			Rec.TargetFilename = PackagePathToFilename(PkgPath);
			Rec.BackupFilename = Rec.TargetFilename + TEXT(".gasmask_bak");
			Rec.bExistedBefore = FM.FileExists(*Rec.TargetFilename);

			if (Rec.bExistedBefore)
			{
				const uint32 CopyRes = FM.Copy(*Rec.BackupFilename, *Rec.TargetFilename, /*Replace=*/true, /*EvenIfReadOnly=*/true);
				if (CopyRes != COPY_OK)
				{
					UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Failed to create safety backup '%s' (err=%u). Aborting before any disk writes."),
						*Rec.BackupFilename, CopyRes);
					// Clean up any partial backups already created
					for (const FAssetBackupRecord& Prev : OutBackups)
					{
						if (Prev.bExistedBefore && FM.FileExists(*Prev.BackupFilename))
						{
							FM.Delete(*Prev.BackupFilename, false, true);
						}
					}
					OutBackups.Reset();
					return false;
				}
			}

			OutBackups.Add(MoveTemp(Rec));
		}
		return true;
	}

	static void RollbackTargetFiles(const TArray<FAssetBackupRecord>& Backups)
	{
		IFileManager& FM = IFileManager::Get();
		for (const FAssetBackupRecord& Rec : Backups)
		{
			if (Rec.bExistedBefore)
			{
				if (FM.FileExists(*Rec.BackupFilename))
				{
					FM.Move(*Rec.TargetFilename, *Rec.BackupFilename, /*Replace=*/true, /*EvenIfReadOnly=*/true);
					UE_LOG(LogGasMaskAnimBuilder, Warning, TEXT("Rolled back asset from backup: %s"), *Rec.TargetFilename);
				}
			}
			else if (FM.FileExists(*Rec.TargetFilename))
			{
				FM.Delete(*Rec.TargetFilename, false, true);
			}
		}
	}

	static void CleanupBackups(const TArray<FAssetBackupRecord>& Backups)
	{
		IFileManager& FM = IFileManager::Get();
		for (const FAssetBackupRecord& Rec : Backups)
		{
			if (Rec.bExistedBefore && FM.FileExists(*Rec.BackupFilename))
			{
				FM.Delete(*Rec.BackupFilename, false, true);
			}
		}
	}

	static UAnimSequence* LoadInPlaceAnim(const FString& AnimName, TMap<FString, UAnimSequence*>& AnimCache, TSet<FString>& OutUsedAnims)
	{
		checkf(!AnimName.Contains(TEXT("Jump"), ESearchCase::IgnoreCase),
			TEXT("Jump animation '%s' must be excluded!"), *AnimName);

		const FString LowerKey = AnimName.ToLower();
		if (UAnimSequence** Cached = AnimCache.Find(LowerKey))
		{
			OutUsedAnims.Add(LowerKey);
			return *Cached;
		}

		const FString ObjPath = FString::Printf(
			TEXT("/Game/Root/AI/GasMask/Gas_Anim/In_Place_Anims/%s.%s"), *AnimName, *AnimName);
		UAnimSequence* Seq = LoadObject<UAnimSequence>(nullptr, *ObjPath);
		if (!Seq)
		{
			UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Could not load animation: %s"), *ObjPath);
			return nullptr;
		}
		AnimCache.Add(LowerKey, Seq);
		OutUsedAnims.Add(LowerKey);
		return Seq;
	}

	static bool Preload8WayRow(const FString& Prefix, TMap<FString, UAnimSequence*>& AnimCache, TSet<FString>& OutUsedAnims)
	{
		static const TCHAR* Suffixes[] = {
			TEXT("Backward"),
			TEXT("Backward_Left"),
			TEXT("Left"),
			TEXT("Forward_Left"),
			TEXT("Forward"),
			TEXT("Forward_Right"),
			TEXT("Right"),
			TEXT("Backward_Right")
		};

		bool bAllOk = true;
		for (const TCHAR* Suffix : Suffixes)
		{
			const FString AnimName = FString::Printf(TEXT("%s_%s"), *Prefix, Suffix);
			if (!LoadInPlaceAnim(AnimName, AnimCache, OutUsedAnims))
			{
				bAllOk = false;
			}
		}
		return bAllOk;
	}

	static void Add8WayRow(
		UBlendSpace* BS,
		float SpeedY,
		const FString& Prefix,
		TMap<FString, UAnimSequence*>& AnimCache,
		TSet<FString>& OutUsedAnims)
	{
		struct FDirEntry
		{
			float Angle;
			const TCHAR* Suffix;
		};

		static const FDirEntry Dirs[] = {
			{ -180.0f, TEXT("Backward") },
			{ -135.0f, TEXT("Backward_Left") },
			{  -90.0f, TEXT("Left") },
			{  -45.0f, TEXT("Forward_Left") },
			{    0.0f, TEXT("Forward") },
			{   45.0f, TEXT("Forward_Right") },
			{   90.0f, TEXT("Right") },
			{  135.0f, TEXT("Backward_Right") },
			{  180.0f, TEXT("Backward") }
		};

		for (const FDirEntry& Entry : Dirs)
		{
			const FString AnimName = FString::Printf(TEXT("%s_%s"), *Prefix, Entry.Suffix);
			if (UAnimSequence* Seq = LoadInPlaceAnim(AnimName, AnimCache, OutUsedAnims))
			{
				BS->AddSample(Seq, FVector(Entry.Angle, SpeedY, 0.0f));
			}
		}
	}

	static void AddIdleRow(UBlendSpace* BS, float SpeedY, const FString& IdleAnimName, TMap<FString, UAnimSequence*>& AnimCache, TSet<FString>& OutUsedAnims)
	{
		UAnimSequence* IdleSeq = LoadInPlaceAnim(IdleAnimName, AnimCache, OutUsedAnims);
		if (!IdleSeq)
		{
			return;
		}

		static const float Angles[] = { -180.0f, -135.0f, -90.0f, -45.0f, 0.0f, 45.0f, 90.0f, 135.0f, 180.0f };
		for (float Angle : Angles)
		{
			BS->AddSample(IdleSeq, FVector(Angle, SpeedY, 0.0f));
		}
	}

	static UBlendSpace* Create2DBlendSpace(
		const FString& PackagePath,
		const FString& AssetName,
		USkeleton* Skeleton,
		USkeletalMesh* PreviewMesh,
		float MaxSpeed,
		int32 SpeedGridNum)
	{
		UPackage* Pkg = PrepareCleanPackage(PackagePath, AssetName);
		if (!Pkg)
		{
			UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Failed to prepare package: %s"), *PackagePath);
			return nullptr;
		}

		UBlendSpaceFactoryNew* Factory = NewObject<UBlendSpaceFactoryNew>();
		Factory->TargetSkeleton = Skeleton;
		Factory->PreviewSkeletalMesh = PreviewMesh;

		UBlendSpace* BS = Cast<UBlendSpace>(Factory->FactoryCreateNew(
			UBlendSpace::StaticClass(),
			Pkg,
			FName(*AssetName),
			RF_Public | RF_Standalone,
			nullptr,
			GWarn));

		if (!BS)
		{
			UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Failed to create BlendSpace: %s"), *PackagePath);
			return nullptr;
		}

		FBlendParameter& ParamX = const_cast<FBlendParameter&>(BS->GetBlendParameter(0));
		ParamX.DisplayName = TEXT("Direction");
		ParamX.Min = -180.0f;
		ParamX.Max = 180.0f;
		ParamX.GridNum = 8;
		ParamX.bSnapToGrid = true;
		ParamX.bWrapInput = true;

		FBlendParameter& ParamY = const_cast<FBlendParameter&>(BS->GetBlendParameter(1));
		ParamY.DisplayName = TEXT("Speed");
		ParamY.Min = 0.0f;
		ParamY.Max = MaxSpeed;
		ParamY.GridNum = SpeedGridNum;
		ParamY.bSnapToGrid = true;
		ParamY.bWrapInput = false;

		BS->InterpolationParam[0].InterpolationTime = 0.15f;
		BS->InterpolationParam[1].InterpolationTime = 0.15f;
		BS->bLoop = true;

		return BS;
	}

	static void AddCommentBox(
		UEdGraph* Graph,
		const FString& CommentText,
		int32 PosX,
		int32 PosY,
		int32 Width,
		int32 Height,
		const FLinearColor& Color)
	{
		if (!Graph)
		{
			return;
		}
		FGraphNodeCreator<UEdGraphNode_Comment> Creator(*Graph);
		UEdGraphNode_Comment* CommentNode = Creator.CreateNode();
		CommentNode->NodeComment = CommentText;
		CommentNode->NodePosX = PosX;
		CommentNode->NodePosY = PosY;
		CommentNode->NodeWidth = Width;
		CommentNode->NodeHeight = Height;
		CommentNode->CommentColor = Color;
		Creator.Finalize();
	}

	static UEdGraphPin* MakeBoolGetterPin(UEdGraph* Graph, FName VarName, int32 PosX, int32 PosY)
	{
		FGraphNodeCreator<UK2Node_VariableGet> Creator(*Graph);
		UK2Node_VariableGet* GetNode = Creator.CreateNode();
		GetNode->VariableReference.SetSelfMember(VarName);
		GetNode->NodePosX = PosX;
		GetNode->NodePosY = PosY;
		Creator.Finalize();
		return GetNode->GetValuePin();
	}

	static UEdGraphPin* MakeNotBoolPin(UEdGraph* Graph, UEdGraphPin* InputPin, int32 PosX, int32 PosY)
	{
		FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
		UK2Node_CallFunction* NotNode = Creator.CreateNode();
		NotNode->FunctionReference.SetExternalMember(
			GET_FUNCTION_NAME_CHECKED(UKismetMathLibrary, Not_PreBool),
			UKismetMathLibrary::StaticClass());
		NotNode->NodePosX = PosX;
		NotNode->NodePosY = PosY;
		Creator.Finalize();

		const UEdGraphSchema* Schema = Graph->GetSchema();
		if (UEdGraphPin* APin = NotNode->FindPin(TEXT("A"), EGPD_Input))
		{
			Schema->TryCreateConnection(InputPin, APin);
		}
		return NotNode->GetReturnValuePin();
	}

	static UEdGraphPin* MakeAndBoolPin(UEdGraph* Graph, UEdGraphPin* PinA, UEdGraphPin* PinB, int32 PosX, int32 PosY)
	{
		FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
		UK2Node_CallFunction* AndNode = Creator.CreateNode();
		AndNode->FunctionReference.SetExternalMember(
			GET_FUNCTION_NAME_CHECKED(UKismetMathLibrary, BooleanAND),
			UKismetMathLibrary::StaticClass());
		AndNode->NodePosX = PosX;
		AndNode->NodePosY = PosY;
		Creator.Finalize();

		const UEdGraphSchema* Schema = Graph->GetSchema();
		if (UEdGraphPin* APin = AndNode->FindPin(TEXT("A"), EGPD_Input))
		{
			Schema->TryCreateConnection(PinA, APin);
		}
		if (UEdGraphPin* BPin = AndNode->FindPin(TEXT("B"), EGPD_Input))
		{
			Schema->TryCreateConnection(PinB, BPin);
		}
		return AndNode->GetReturnValuePin();
	}

	static UEdGraphPin* MakeTimeRemainingLessPin(
		UEdGraph* Graph,
		UAnimGraphNode_Base* SourceAssetPlayer,
		UAnimStateNode* SourceState,
		float ThresholdFraction,
		int32 PosX,
		int32 PosY)
	{
		FGraphNodeCreator<UK2Node_TransitionRuleGetter> GetterCreator(*Graph);
		UK2Node_TransitionRuleGetter* GetterNode = GetterCreator.CreateNode();
		GetterNode->GetterType = ETransitionGetter::AnimationAsset_GetTimeFromEndFraction;
		GetterNode->AssociatedAnimAssetPlayerNode = SourceAssetPlayer;
		GetterNode->AssociatedStateNode = SourceState;
		GetterNode->NodePosX = PosX;
		GetterNode->NodePosY = PosY;
		GetterCreator.Finalize();

		FGraphNodeCreator<UK2Node_CallFunction> LessCreator(*Graph);
		UK2Node_CallFunction* LessNode = LessCreator.CreateNode();
		LessNode->FunctionReference.SetExternalMember(
			GET_FUNCTION_NAME_CHECKED(UKismetMathLibrary, Less_DoubleDouble),
			UKismetMathLibrary::StaticClass());
		LessNode->NodePosX = PosX + 280;
		LessNode->NodePosY = PosY;
		LessCreator.Finalize();

		const UEdGraphSchema* Schema = Graph->GetSchema();
		if (UEdGraphPin* APin = LessNode->FindPin(TEXT("A"), EGPD_Input))
		{
			Schema->TryCreateConnection(GetterNode->GetOutputPin(), APin);
		}
		if (UEdGraphPin* BPin = LessNode->FindPin(TEXT("B"), EGPD_Input))
		{
			BPin->DefaultValue = FString::SanitizeFloat(ThresholdFraction);
		}
		return LessNode->GetReturnValuePin();
	}

	static UAnimStateNode* CreateSequenceState(
		UAnimationStateMachineGraph* SMGraph,
		const FString& StateName,
		UAnimSequence* Sequence,
		bool bLoop,
		int32 PosX,
		int32 PosY,
		UAnimGraphNode_SequencePlayer** OutPlayerNode = nullptr)
	{
		FGraphNodeCreator<UAnimStateNode> StateCreator(*SMGraph);
		UAnimStateNode* StateNode = StateCreator.CreateNode();
		StateNode->NodePosX = PosX;
		StateNode->NodePosY = PosY;
		StateCreator.Finalize();
		StateNode->OnRenameNode(StateName);

		UAnimationStateGraph* StateGraph = CastChecked<UAnimationStateGraph>(StateNode->BoundGraph);
		FGraphNodeCreator<UAnimGraphNode_SequencePlayer> SeqCreator(*StateGraph);
		UAnimGraphNode_SequencePlayer* SeqNode = SeqCreator.CreateNode();
		SeqNode->NodePosX = -260;
		SeqNode->NodePosY = 0;
		SeqCreator.Finalize();

		SeqNode->SetAnimationAsset(Sequence);
		SeqNode->Node.SetLoopAnimation(bLoop);
		SeqNode->ReconstructNode();

		UEdGraphPin* PoseOut = SeqNode->FindPin(TEXT("Pose"), EGPD_Output);
		UEdGraphPin* ResultIn = StateNode->GetPoseSinkPinInsideState();
		if (PoseOut && ResultIn)
		{
			StateGraph->GetSchema()->TryCreateConnection(PoseOut, ResultIn);
		}

		if (OutPlayerNode)
		{
			*OutPlayerNode = SeqNode;
		}
		return StateNode;
	}

	static UAnimStateNode* CreateBlendSpaceState(
		UAnimationStateMachineGraph* SMGraph,
		const FString& StateName,
		UBlendSpace* BlendSpace,
		int32 PosX,
		int32 PosY)
	{
		FGraphNodeCreator<UAnimStateNode> StateCreator(*SMGraph);
		UAnimStateNode* StateNode = StateCreator.CreateNode();
		StateNode->NodePosX = PosX;
		StateNode->NodePosY = PosY;
		StateCreator.Finalize();
		StateNode->OnRenameNode(StateName);

		UAnimationStateGraph* StateGraph = CastChecked<UAnimationStateGraph>(StateNode->BoundGraph);
		FGraphNodeCreator<UAnimGraphNode_BlendSpacePlayer> BSCreator(*StateGraph);
		UAnimGraphNode_BlendSpacePlayer* BSNode = BSCreator.CreateNode();
		BSNode->NodePosX = -260;
		BSNode->NodePosY = 0;
		BSCreator.Finalize();

		BSNode->SetAnimationAsset(BlendSpace);
		BSNode->Node.SetLoop(true);
		BSNode->ReconstructNode();

		const UEdGraphSchema* Schema = StateGraph->GetSchema();
		UEdGraphPin* DirPin = MakeBoolGetterPin(StateGraph, TEXT("Direction"), -520, -40);
		UEdGraphPin* SpdPin = MakeBoolGetterPin(StateGraph, TEXT("Speed"), -520, 60);

		if (UEdGraphPin* XPin = BSNode->FindPin(TEXT("X"), EGPD_Input))
		{
			Schema->TryCreateConnection(DirPin, XPin);
		}
		if (UEdGraphPin* YPin = BSNode->FindPin(TEXT("Y"), EGPD_Input))
		{
			Schema->TryCreateConnection(SpdPin, YPin);
		}

		UEdGraphPin* PoseOut = BSNode->FindPin(TEXT("Pose"), EGPD_Output);
		UEdGraphPin* ResultIn = StateNode->GetPoseSinkPinInsideState();
		if (PoseOut && ResultIn)
		{
			Schema->TryCreateConnection(PoseOut, ResultIn);
		}

		return StateNode;
	}

	static UAnimStateTransitionNode* AddTransitionWithTerms(
		UAnimationStateMachineGraph* SMGraph,
		UAnimStateNode* FromState,
		UAnimStateNode* ToState,
		const TArray<FBoolTerm>& AndTerms,
		float CrossfadeDuration = 0.2f,
		int32 PriorityOrder = 2,
		UAnimGraphNode_Base* TimeRemainingSourcePlayer = nullptr,
		float TimeRemainingThreshold = -1.0f)
	{
		FGraphNodeCreator<UAnimStateTransitionNode> TransCreator(*SMGraph);
		UAnimStateTransitionNode* TransNode = TransCreator.CreateNode();
		TransNode->NodePosX = (FromState->NodePosX + ToState->NodePosX) / 2;
		TransNode->NodePosY = (FromState->NodePosY + ToState->NodePosY) / 2;
		TransCreator.Finalize();

		TransNode->CreateConnections(FromState, ToState);
		TransNode->CrossfadeDuration = CrossfadeDuration;
		TransNode->PriorityOrder = PriorityOrder;
		TransNode->Bidirectional = false;

		UAnimationTransitionGraph* TransGraph = CastChecked<UAnimationTransitionGraph>(TransNode->BoundGraph);
		const UEdGraphSchema* Schema = TransGraph->GetSchema();

		TArray<UEdGraphPin*> CondPins;
		int32 RowY = -120;

		if (TimeRemainingSourcePlayer && TimeRemainingThreshold > 0.0f)
		{
			CondPins.Add(MakeTimeRemainingLessPin(
				TransGraph,
				TimeRemainingSourcePlayer,
				FromState,
				TimeRemainingThreshold,
				-760,
				RowY));
			RowY += 100;
		}

		for (const FBoolTerm& Term : AndTerms)
		{
			UEdGraphPin* VarPin = MakeBoolGetterPin(TransGraph, Term.VarName, -760, RowY);
			if (Term.bNegate)
			{
				VarPin = MakeNotBoolPin(TransGraph, VarPin, -540, RowY);
			}
			CondPins.Add(VarPin);
			RowY += 90;
		}

		UEdGraphPin* FinalCond = nullptr;
		int32 AndX = -320;
		for (int32 i = 0; i < CondPins.Num(); ++i)
		{
			if (!FinalCond)
			{
				FinalCond = CondPins[i];
			}
			else
			{
				FinalCond = MakeAndBoolPin(TransGraph, FinalCond, CondPins[i], AndX, -40 + i * 60);
				AndX += 180;
			}
		}

		if (TransGraph->MyResultNode && FinalCond)
		{
			TransGraph->MyResultNode->NodePosX = AndX + 120;
			TransGraph->MyResultNode->NodePosY = 0;
			if (UEdGraphPin* CanEnterPin = TransGraph->MyResultNode->FindPin(TEXT("bCanEnterTransition"), EGPD_Input))
			{
				Schema->TryCreateConnection(FinalCond, CanEnterPin);
			}
		}

		return TransNode;
	}
}
#endif

int32 UGasMaskAnimBuilderCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
	using namespace GasMaskAnimBuilderInternal;

	UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("=== Starting Safe GasMask BlendSpace & AnimBlueprint Generation ==="));

	const FString BSStandingPath = TEXT("/Game/Root/AI/GasMask/Gas_Anim/BS_GasMask_Locomotion");
	const FString BSCrouchPath = TEXT("/Game/Root/AI/GasMask/Gas_Anim/BS_GasMask_CrouchLocomotion");
	const FString ABPPackagePath = TEXT("/Game/Root/AI/GasMask/ABP_GasMask");
	const TArray<FString> TargetPackagePaths = { BSStandingPath, BSCrouchPath, ABPPackagePath };

	const bool bDryRun = FParse::Param(*Params, TEXT("DryRun"));
	const bool bOverwriteExisting = FParse::Param(*Params, TEXT("OverwriteExisting")) || FParse::Param(*Params, TEXT("Force"));
	const bool bRepairSCS = FParse::Param(*Params, TEXT("RepairSCS"));

	// =========================================================================
	// Optional Mode: -RepairSCS
	// Repairs Blueprint SCS component templates whose ObjectFlags erroneously include
	// RF_ClassDefaultObject (e.g. 'Default__GOAPPlannerComponent' causing packaged EDL crash
	// "ExportObject.TemplateObject: 'Default__ActorComponent' is not a child of class: 'GOAPPlannerComponent'"),
	// and fixes missing EdGraphNode NodeGuids for deterministic cooking.
	// =========================================================================
	if (bRepairSCS)
	{
		UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("=== Starting Blueprint SCS Template & Deterministic-Cook Repair (-RepairSCS) ==="));
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		AssetRegistry.SearchAllAssets(true);

		TArray<FAssetData> AllAssets;
		AssetRegistry.GetAssetsByPath(FName(TEXT("/Game")), AllAssets, true);

		int32 CheckedBPs = 0;
		int32 FixedBPs = 0;
		int32 CompileFailures = 0;

		for (const FAssetData& AD : AllAssets)
		{
			const FName AssetClass = AD.AssetClassPath.GetAssetName();
			if (AssetClass != TEXT("Blueprint") && AssetClass != TEXT("WidgetBlueprint") && AssetClass != TEXT("AnimBlueprint"))
			{
				continue;
			}

			UBlueprint* BP = Cast<UBlueprint>(AD.GetAsset());
			if (!BP)
			{
				continue;
			}
			++CheckedBPs;

			bool bModified = false;
			bool bStructuralChange = false;

			// 1. Repair corrupted SCS component templates in-place (preserving VariableName, VariableGuid & all graph wires!)
			if (BP->SimpleConstructionScript && BP->GeneratedClass)
			{
				UBlueprintGeneratedClass* BPGC = Cast<UBlueprintGeneratedClass>(BP->GeneratedClass);
				for (USCS_Node* Node : BP->SimpleConstructionScript->GetAllNodes())
				{
					if (!Node || !Node->ComponentClass || !Node->ComponentTemplate)
					{
						continue;
					}

					UActorComponent* OldTemplate = Node->ComponentTemplate;
					const UObject* OldArch = OldTemplate->GetArchetype();
					const bool bHasCDOFlag = OldTemplate->HasAnyFlags(RF_ClassDefaultObject);
					const bool bBadName = OldTemplate->GetName().StartsWith(TEXT("Default__"));
					const bool bBadArch = !OldArch || !OldArch->IsA(Node->ComponentClass);

					if (bHasCDOFlag || bBadName || bBadArch)
					{
						const FName CleanName = *(Node->GetVariableName().ToString() + USimpleConstructionScript::ComponentTemplateNameSuffix);
						UE_LOG(LogGasMaskAnimBuilder, Warning,
							TEXT("[RepairSCS] %s: Replacing corrupted SCS template '%s' (Flags=0x%08X, Arch='%s') -> '%s' (Class=%s)"),
							*BP->GetPathName(),
							*OldTemplate->GetName(),
							static_cast<uint32>(OldTemplate->GetFlags()),
							*GetNameSafe(OldArch),
							*CleanName.ToString(),
							*Node->ComponentClass->GetName());

						UActorComponent* NewTemplate = NewObject<UActorComponent>(
							BPGC,
							Node->ComponentClass,
							CleanName,
							RF_ArchetypeObject | RF_Public | RF_Transactional);

						UEngine::CopyPropertiesForUnrelatedObjects(OldTemplate, NewTemplate);

						Node->Modify();
						Node->ComponentTemplate = NewTemplate;

						// Purge the corrupted template completely out of BPGC so it cannot be serialized into the ExportMap
						OldTemplate->ClearFlags(RF_Public | RF_Standalone | RF_ClassDefaultObject | RF_ArchetypeObject);
						OldTemplate->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
						OldTemplate->MarkAsGarbage();

						bModified = true;
						bStructuralChange = true;
					}
				}
			}

			// 2. Ensure all EdGraphNodes have valid NodeGuids for deterministic cooking
			TArray<UEdGraph*> AllGraphs;
			BP->GetAllGraphs(AllGraphs);
			for (UEdGraph* Graph : AllGraphs)
			{
				if (!Graph)
				{
					continue;
				}
				for (UEdGraphNode* Node : Graph->Nodes)
				{
					if (Node && !Node->NodeGuid.IsValid())
					{
						Node->Modify();
						Node->CreateNewGuid();
						bModified = true;
						UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("[RepairSCS] %s: Assigned missing NodeGuid on %s"), *BP->GetPathName(), *Node->GetName());
					}
				}
			}

			if (bModified)
			{
				if (bStructuralChange)
				{
					FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
				}
				else
				{
					FBlueprintEditorUtils::MarkBlueprintAsModified(BP);
				}

				FCompilerResultsLog CompileResults;
				FKismetEditorUtilities::CompileBlueprint(BP, EBlueprintCompileOptions::None, &CompileResults);
				if (BP->Status == BS_Error || CompileResults.NumErrors > 0)
				{
					UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("[RepairSCS] Compile FAILED for %s (%d errors) — NOT saving!"), *BP->GetPathName(), CompileResults.NumErrors);
					++CompileFailures;
					continue;
				}

				if (!bDryRun)
				{
					if (SavePackageToDisk(BP->GetOutermost(), BP))
					{
						++FixedBPs;
						UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("[RepairSCS] Repaired, compiled (0 errors), and saved: %s"), *BP->GetPathName());
					}
					else
					{
						++CompileFailures;
					}
				}
				else
				{
					++FixedBPs;
					UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("[RepairSCS][DryRun] Verified repair & compile (0 errors) for: %s"), *BP->GetPathName());
				}
			}
		}

		UE_LOG(LogGasMaskAnimBuilder, Display,
			TEXT("=== RepairSCS Complete: Checked=%d, Fixed=%d, Failures=%d ==="),
			CheckedBPs, FixedBPs, CompileFailures);
		return CompileFailures > 0 ? 1 : 0;
	}

	// =========================================================================
	// 0. Non-Destructive Guard: refuse to overwrite existing assets unless explicit flag is passed
	// =========================================================================
	if (!bDryRun && !bOverwriteExisting)
	{
		TArray<FString> ExistingTargets;
		for (const FString& PkgPath : TargetPackagePaths)
		{
			const FString Filename = PackagePathToFilename(PkgPath);
			if (IFileManager::Get().FileExists(*Filename))
			{
				ExistingTargets.Add(PkgPath);
			}
		}

		if (ExistingTargets.Num() > 0)
		{
			UE_LOG(LogGasMaskAnimBuilder, Warning,
				TEXT("Aborting safely to protect existing assets (%s). Pass -OverwriteExisting (or -DryRun to validate in memory without writing)."),
				*FString::Join(ExistingTargets, TEXT(", ")));
			return 0;
		}
	}

	// =========================================================================
	// 1. Pre-Load & Validate Skeleton, Mesh, and ALL Source Animations BEFORE creating any package
	// =========================================================================
	USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, TEXT("/Game/Root/AI/GasMask/GasMask_Skeleton.GasMask_Skeleton"));
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Root/AI/GasMask/GasMask.GasMask"));
	if (!Skeleton || !Mesh)
	{
		UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Missing GasMask Skeleton or SkeletalMesh! No files were modified."));
		return 1;
	}

	TMap<FString, UAnimSequence*> AnimCache;
	TSet<FString> UsedAnims;

	bool bAllAnimsLoaded = true;
	bAllAnimsLoaded &= Preload8WayRow(TEXT("Walk"), AnimCache, UsedAnims);
	bAllAnimsLoaded &= Preload8WayRow(TEXT("Run"), AnimCache, UsedAnims);
	bAllAnimsLoaded &= Preload8WayRow(TEXT("Sprint"), AnimCache, UsedAnims);
	bAllAnimsLoaded &= Preload8WayRow(TEXT("Walk_Crouching"), AnimCache, UsedAnims);

	UAnimSequence* SeqIdle = LoadInPlaceAnim(TEXT("idle"), AnimCache, UsedAnims);
	UAnimSequence* SeqIdleAiming = LoadInPlaceAnim(TEXT("idle_aiming"), AnimCache, UsedAnims);
	UAnimSequence* SeqTurnLeft = LoadInPlaceAnim(TEXT("turn_90_left"), AnimCache, UsedAnims);
	UAnimSequence* SeqTurnRight = LoadInPlaceAnim(TEXT("turn_90_right"), AnimCache, UsedAnims);
	UAnimSequence* SeqCrouchIdle = LoadInPlaceAnim(TEXT("idle_crouching"), AnimCache, UsedAnims);
	UAnimSequence* SeqCrouchIdleAiming = LoadInPlaceAnim(TEXT("idle_crouching_aiming"), AnimCache, UsedAnims);
	UAnimSequence* SeqCrouchTurnLeft = LoadInPlaceAnim(TEXT("crouching_turn_90_left"), AnimCache, UsedAnims);
	UAnimSequence* SeqCrouchTurnRight = LoadInPlaceAnim(TEXT("crouching_turn_90_right"), AnimCache, UsedAnims);

	if (!bAllAnimsLoaded || !SeqIdle || !SeqIdleAiming || !SeqTurnLeft || !SeqTurnRight ||
		!SeqCrouchIdle || !SeqCrouchIdleAiming || !SeqCrouchTurnLeft || !SeqCrouchTurnRight)
	{
		UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Failed loading one or more In_Place_Anims animations. Aborting before any asset creation/modification."));
		return 1;
	}

	// =========================================================================
	// 2. Audit In_Place_Anims coverage BEFORE creating/saving any package
	// =========================================================================
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	AssetRegistryModule.Get().ScanPathsSynchronous({ TEXT("/Game/Root/AI/GasMask/Gas_Anim/In_Place_Anims") }, true);
	TArray<FAssetData> InPlaceAssets;
	AssetRegistryModule.Get().GetAssetsByPath(FName(TEXT("/Game/Root/AI/GasMask/Gas_Anim/In_Place_Anims")), InPlaceAssets, false);

	int32 TotalNonJump = 0;
	int32 ExcludedJump = 0;
	TArray<FString> UnusedNonJump;
	for (const FAssetData& AD : InPlaceAssets)
	{
		const FString Name = AD.AssetName.ToString();
		if (Name.Contains(TEXT("Jump"), ESearchCase::IgnoreCase))
		{
			ExcludedJump++;
			continue;
		}
		TotalNonJump++;
		if (!UsedAnims.Contains(Name.ToLower()))
		{
			UnusedNonJump.Add(Name);
		}
	}

	UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("In_Place_Anims Audit: Used=%d, TotalNonJump=%d, ExcludedJump=%d"),
		UsedAnims.Num(), TotalNonJump, ExcludedJump);
	if (UnusedNonJump.Num() > 0)
	{
		for (const FString& Missing : UnusedNonJump)
		{
			UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Unused non-Jump In_Place_Anims animation: %s"), *Missing);
		}
		UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Animation audit failed. No files were modified."));
		return 1;
	}

	// =========================================================================
	// 3. Build Standing 2D BlendSpace in memory: BS_GasMask_Locomotion
	//    X = Direction [-180..180] (8-way wrapped), Y = Speed [0..600]
	//    Rows: 0=Idle, 200=Walk (8-dir), 400=Run (8-dir), 600=Sprint (8-dir)
	// =========================================================================
	UBlendSpace* BSStanding = Create2DBlendSpace(
		BSStandingPath,
		TEXT("BS_GasMask_Locomotion"),
		Skeleton,
		Mesh,
		600.0f,
		6);
	if (!BSStanding)
	{
		return 1;
	}

	AddIdleRow(BSStanding, 0.0f, TEXT("idle"), AnimCache, UsedAnims);
	Add8WayRow(BSStanding, 200.0f, TEXT("Walk"), AnimCache, UsedAnims);
	Add8WayRow(BSStanding, 400.0f, TEXT("Run"), AnimCache, UsedAnims);
	Add8WayRow(BSStanding, 600.0f, TEXT("Sprint"), AnimCache, UsedAnims);
	BSStanding->ValidateSampleData();
	BSStanding->ResampleData();

	// =========================================================================
	// 4. Build Crouching 2D BlendSpace in memory: BS_GasMask_CrouchLocomotion
	//    X = Direction [-180..180] (8-way wrapped), Y = Speed [0..250]
	//    Rows: 0=idle_crouching, 250=Walk_Crouching (8-dir)
	// =========================================================================
	UBlendSpace* BSCrouch = Create2DBlendSpace(
		BSCrouchPath,
		TEXT("BS_GasMask_CrouchLocomotion"),
		Skeleton,
		Mesh,
		250.0f,
		2);
	if (!BSCrouch)
	{
		return 1;
	}

	AddIdleRow(BSCrouch, 0.0f, TEXT("idle_crouching"), AnimCache, UsedAnims);
	Add8WayRow(BSCrouch, 250.0f, TEXT("Walk_Crouching"), AnimCache, UsedAnims);
	BSCrouch->ValidateSampleData();
	BSCrouch->ResampleData();

	// =========================================================================
	// 5. Build Animation Blueprint in memory: /Game/Root/AI/GasMask/ABP_GasMask
	//    (ZERO disk files deleted or overwritten until compile succeeds!)
	// =========================================================================
	UPackage* ABPPkg = PrepareCleanPackage(ABPPackagePath, TEXT("ABP_GasMask"));
	if (!ABPPkg)
	{
		UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Failed to prepare ABP_GasMask package!"));
		return 1;
	}

	UAnimBlueprintFactory* ABPFactory = NewObject<UAnimBlueprintFactory>();
	ABPFactory->BlueprintType = BPTYPE_Normal;
	ABPFactory->ParentClass = UGasMaskAnimInstance::StaticClass();
	ABPFactory->TargetSkeleton = Skeleton;
	ABPFactory->PreviewSkeletalMesh = Mesh;
	ABPFactory->bTemplate = false;

	UAnimBlueprint* AnimBP = Cast<UAnimBlueprint>(ABPFactory->FactoryCreateNew(
		UAnimBlueprint::StaticClass(),
		ABPPkg,
		FName(TEXT("ABP_GasMask")),
		RF_Public | RF_Standalone,
		nullptr,
		GWarn));

	if (!AnimBP)
	{
		UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("Failed to create ABP_GasMask!"));
		return 1;
	}

	// Locate AnimGraph and Root node
	UEdGraph* AnimGraph = nullptr;
	for (UEdGraph* G : AnimBP->FunctionGraphs)
	{
		if (G && G->GetFName() == TEXT("AnimGraph"))
		{
			AnimGraph = G;
			break;
		}
	}
	if (!AnimGraph)
	{
		UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("AnimGraph not found in ABP_GasMask!"));
		return 1;
	}

	UAnimGraphNode_Root* RootNode = nullptr;
	for (UEdGraphNode* Node : AnimGraph->Nodes)
	{
		if (UAnimGraphNode_Root* Candidate = Cast<UAnimGraphNode_Root>(Node))
		{
			RootNode = Candidate;
			break;
		}
	}
	if (!RootNode)
	{
		UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("AnimGraph Root node not found!"));
		return 1;
	}

	// Position Root cleanly and wire: Locomotion -> Slot 'DefaultSlot' (Reload/HitReact montages) -> Output Pose
	RootNode->NodePosX = 200;
	RootNode->NodePosY = 0;

	FGraphNodeCreator<UAnimGraphNode_StateMachine> SMCreator(*AnimGraph);
	UAnimGraphNode_StateMachine* SMNode = SMCreator.CreateNode();
	SMNode->NodePosX = -480;
	SMNode->NodePosY = 0;
	SMCreator.Finalize();
	SMNode->OnRenameNode(TEXT("Locomotion"));

	FGraphNodeCreator<UAnimGraphNode_Slot> SlotCreator(*AnimGraph);
	UAnimGraphNode_Slot* SlotNode = SlotCreator.CreateNode();
	SlotNode->Node.SlotName = FName(TEXT("DefaultSlot"));
	SlotNode->Node.bAlwaysUpdateSourcePose = false;
	SlotNode->NodePosX = -140;
	SlotNode->NodePosY = 0;
	SlotCreator.Finalize();

	UEdGraphPin* SMPoseOut = SMNode->FindPin(TEXT("Pose"), EGPD_Output);
	UEdGraphPin* SlotSourceIn = SlotNode->FindPin(TEXT("Source"), EGPD_Input);
	UEdGraphPin* SlotPoseOut = SlotNode->FindPin(TEXT("Pose"), EGPD_Output);
	UEdGraphPin* RootPoseIn = RootNode->FindPin(TEXT("Result"), EGPD_Input);

	const bool bLinkedSMToSlot = (SMPoseOut && SlotSourceIn) && AnimGraph->GetSchema()->TryCreateConnection(SMPoseOut, SlotSourceIn);
	const bool bLinkedSlotToRoot = (SlotPoseOut && RootPoseIn) && AnimGraph->GetSchema()->TryCreateConnection(SlotPoseOut, RootPoseIn);
	if (!bLinkedSMToSlot || !bLinkedSlotToRoot)
	{
		UE_LOG(LogGasMaskAnimBuilder, Error,
			TEXT("Failed to wire AnimGraph chain Locomotion -> DefaultSlot -> Root (SM->Slot=%d, Slot->Root=%d). Aborting before any disk writes."),
			bLinkedSMToSlot ? 1 : 0, bLinkedSlotToRoot ? 1 : 0);
		return 1;
	}

	AddCommentBox(
		AnimGraph,
		TEXT("GasMask AnimGraph: Locomotion StateMachine (Standing/Crouching/Aim/Turn) -> DefaultSlot (Reload & Hit_React Montages) -> Output Pose."),
		SMNode->NodePosX - 60,
		SMNode->NodePosY - 100,
		1040,
		280,
		FLinearColor(0.15f, 0.45f, 0.75f, 1.0f));

	// Document EventGraph
	if (AnimBP->UbergraphPages.Num() > 0 && AnimBP->UbergraphPages[0])
	{
		AddCommentBox(
			AnimBP->UbergraphPages[0],
			TEXT("Animation variables (Speed, Direction, bIsMoving, bIsCrouching, bIsAiming, bIsSprinting, bShouldTurnLeft, bShouldTurnRight, bIsDead) are updated natively every frame in C++ UGasMaskAnimInstance::NativeUpdateAnimation."),
			-100,
			-100,
			900,
			220,
			FLinearColor(0.2f, 0.55f, 0.35f, 1.0f));
	}

	// =========================================================================
	// 6. Populate "Locomotion" State Machine (10 States + Bidirectional Rules)
	// =========================================================================
	UAnimationStateMachineGraph* SMGraph = SMNode->EditorStateMachineGraph;
	check(SMGraph && SMGraph->EntryNode);

	SMGraph->EntryNode->NodePosX = -520;
	SMGraph->EntryNode->NodePosY = -260;

	// Standing Row (top, Y = -260)
	UAnimGraphNode_SequencePlayer* TurnLeftPlayer = nullptr;
	UAnimGraphNode_SequencePlayer* TurnRightPlayer = nullptr;
	UAnimStateNode* StTurnLeft = CreateSequenceState(SMGraph, TEXT("TurnLeft90"), SeqTurnLeft, false, -960, -460, &TurnLeftPlayer);
	UAnimStateNode* StTurnRight = CreateSequenceState(SMGraph, TEXT("TurnRight90"), SeqTurnRight, false, -960, -80, &TurnRightPlayer);
	UAnimStateNode* StIdle = CreateSequenceState(SMGraph, TEXT("Idle"), SeqIdle, true, -240, -260);
	UAnimStateNode* StIdleAiming = CreateSequenceState(SMGraph, TEXT("IdleAiming"), SeqIdleAiming, true, 240, -460);
	UAnimStateNode* StStandingLoco = CreateBlendSpaceState(SMGraph, TEXT("StandingLocomotion"), BSStanding, 720, -260);

	// Crouching Row (bottom, Y = +320)
	UAnimGraphNode_SequencePlayer* CrouchTurnLeftPlayer = nullptr;
	UAnimGraphNode_SequencePlayer* CrouchTurnRightPlayer = nullptr;
	UAnimStateNode* StCrouchTurnLeft = CreateSequenceState(SMGraph, TEXT("CrouchTurnLeft90"), SeqCrouchTurnLeft, false, -960, 180, &CrouchTurnLeftPlayer);
	UAnimStateNode* StCrouchTurnRight = CreateSequenceState(SMGraph, TEXT("CrouchTurnRight90"), SeqCrouchTurnRight, false, -960, 520, &CrouchTurnRightPlayer);
	UAnimStateNode* StCrouchIdle = CreateSequenceState(SMGraph, TEXT("CrouchIdle"), SeqCrouchIdle, true, -240, 320);
	UAnimStateNode* StCrouchIdleAiming = CreateSequenceState(SMGraph, TEXT("CrouchIdleAiming"), SeqCrouchIdleAiming, true, 240, 520);
	UAnimStateNode* StCrouchLoco = CreateBlendSpaceState(SMGraph, TEXT("CrouchLocomotion"), BSCrouch, 720, 320);

	// Connect Entry -> Idle
	SMGraph->GetSchema()->TryCreateConnection(SMGraph->EntryNode->GetOutputPin(), StIdle->GetInputPin());

	// Comment Boxes inside State Machine
	AddCommentBox(SMGraph, TEXT("Standing States (Idle, Aiming, 8-Way Walk/Run/Sprint BlendSpace)"), -340, -560, 1280, 440, FLinearColor(0.2f, 0.55f, 0.85f, 1.0f));
	AddCommentBox(SMGraph, TEXT("Crouching States (Cover/Crouch Idle, Aiming, 8-Way Crouch Walk BlendSpace)"), -340, 210, 1280, 440, FLinearColor(0.75f, 0.45f, 0.15f, 1.0f));
	AddCommentBox(SMGraph, TEXT("Standing & Crouching 90-Degree Turn-In-Place"), -1060, -560, 380, 1210, FLinearColor(0.55f, 0.25f, 0.75f, 1.0f));

	// Shorthand terms
	const FBoolTerm Moving   { TEXT("bIsMoving"), false };
	const FBoolTerm NotMov   { TEXT("bIsMoving"), true  };
	const FBoolTerm Crouch   { TEXT("bIsCrouching"), false };
	const FBoolTerm Stand    { TEXT("bIsCrouching"), true  };
	const FBoolTerm Aiming   { TEXT("bIsAiming"), false };
	const FBoolTerm NotAim   { TEXT("bIsAiming"), true  };
	const FBoolTerm TurnL    { TEXT("bShouldTurnLeft"), false };
	const FBoolTerm TurnR    { TEXT("bShouldTurnRight"), false };

	// --- A. Standing Internal Bidirectional Transitions ---
	// Idle <-> StandingLocomotion
	AddTransitionWithTerms(SMGraph, StIdle, StStandingLoco, { Moving, Stand }, 0.20f, 1);
	AddTransitionWithTerms(SMGraph, StStandingLoco, StIdle, { NotMov, NotAim, Stand }, 0.20f, 2);

	// Idle <-> IdleAiming
	AddTransitionWithTerms(SMGraph, StIdle, StIdleAiming, { Aiming, NotMov, Stand }, 0.15f, 2);
	AddTransitionWithTerms(SMGraph, StIdleAiming, StIdle, { NotAim, NotMov, Stand }, 0.20f, 2);

	// IdleAiming <-> StandingLocomotion
	AddTransitionWithTerms(SMGraph, StIdleAiming, StStandingLoco, { Moving, Stand }, 0.15f, 1);
	AddTransitionWithTerms(SMGraph, StStandingLoco, StIdleAiming, { NotMov, Aiming, Stand }, 0.15f, 2);

	// Idle <-> TurnLeft90 / TurnRight90 & IdleAiming <-> TurnLeft90 / TurnRight90 + Interrupts
	AddTransitionWithTerms(SMGraph, StIdle, StTurnLeft, { TurnL, NotMov, Stand }, 0.12f, 2);
	AddTransitionWithTerms(SMGraph, StIdle, StTurnRight, { TurnR, NotMov, Stand }, 0.12f, 2);
	AddTransitionWithTerms(SMGraph, StIdleAiming, StTurnLeft, { TurnL, NotMov, Stand }, 0.12f, 2);
	AddTransitionWithTerms(SMGraph, StIdleAiming, StTurnRight, { TurnR, NotMov, Stand }, 0.12f, 2);

	AddTransitionWithTerms(SMGraph, StTurnLeft, StStandingLoco, { Moving, Stand }, 0.12f, 1);
	AddTransitionWithTerms(SMGraph, StTurnLeft, StCrouchIdle, { Crouch }, 0.15f, 1);
	AddTransitionWithTerms(SMGraph, StTurnLeft, StIdle, { NotAim }, 0.15f, 2, TurnLeftPlayer, 0.15f);
	AddTransitionWithTerms(SMGraph, StTurnLeft, StIdleAiming, { Aiming }, 0.15f, 2, TurnLeftPlayer, 0.15f);

	AddTransitionWithTerms(SMGraph, StTurnRight, StStandingLoco, { Moving, Stand }, 0.12f, 1);
	AddTransitionWithTerms(SMGraph, StTurnRight, StCrouchIdle, { Crouch }, 0.15f, 1);
	AddTransitionWithTerms(SMGraph, StTurnRight, StIdle, { NotAim }, 0.15f, 2, TurnRightPlayer, 0.15f);
	AddTransitionWithTerms(SMGraph, StTurnRight, StIdleAiming, { Aiming }, 0.15f, 2, TurnRightPlayer, 0.15f);

	// --- B. Standing <-> Crouching Bidirectional Transitions ---
	// Idle <-> CrouchIdle
	AddTransitionWithTerms(SMGraph, StIdle, StCrouchIdle, { Crouch, NotMov, NotAim }, 0.20f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchIdle, StIdle, { Stand, NotMov, NotAim }, 0.20f, 1);

	// Idle <-> CrouchIdleAiming
	AddTransitionWithTerms(SMGraph, StIdle, StCrouchIdleAiming, { Crouch, NotMov, Aiming }, 0.18f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchIdleAiming, StIdle, { Stand, NotMov, NotAim }, 0.20f, 1);

	// IdleAiming <-> CrouchIdleAiming
	AddTransitionWithTerms(SMGraph, StIdleAiming, StCrouchIdleAiming, { Crouch, NotMov, Aiming }, 0.18f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchIdleAiming, StIdleAiming, { Stand, NotMov, Aiming }, 0.18f, 1);

	// IdleAiming <-> CrouchIdle
	AddTransitionWithTerms(SMGraph, StIdleAiming, StCrouchIdle, { Crouch, NotMov, NotAim }, 0.20f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchIdle, StIdleAiming, { Stand, NotMov, Aiming }, 0.18f, 1);

	// StandingLocomotion <-> CrouchLocomotion
	AddTransitionWithTerms(SMGraph, StStandingLoco, StCrouchLoco, { Crouch, Moving }, 0.20f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchLoco, StStandingLoco, { Stand, Moving }, 0.20f, 1);

	// Diagonal Movement <-> Opposite Stance Idle (both directions)
	AddTransitionWithTerms(SMGraph, StStandingLoco, StCrouchIdle, { Crouch, NotMov, NotAim }, 0.20f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchIdle, StStandingLoco, { Stand, Moving }, 0.20f, 1);

	AddTransitionWithTerms(SMGraph, StStandingLoco, StCrouchIdleAiming, { Crouch, NotMov, Aiming }, 0.18f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchIdleAiming, StStandingLoco, { Stand, Moving }, 0.18f, 1);

	AddTransitionWithTerms(SMGraph, StCrouchLoco, StIdle, { Stand, NotMov, NotAim }, 0.20f, 1);
	AddTransitionWithTerms(SMGraph, StIdle, StCrouchLoco, { Crouch, Moving }, 0.20f, 1);

	AddTransitionWithTerms(SMGraph, StCrouchLoco, StIdleAiming, { Stand, NotMov, Aiming }, 0.18f, 1);
	AddTransitionWithTerms(SMGraph, StIdleAiming, StCrouchLoco, { Crouch, Moving }, 0.18f, 1);

	// --- C. Crouching Internal Bidirectional Transitions ---
	// CrouchIdle <-> CrouchLocomotion
	AddTransitionWithTerms(SMGraph, StCrouchIdle, StCrouchLoco, { Moving, Crouch }, 0.20f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchLoco, StCrouchIdle, { NotMov, NotAim, Crouch }, 0.20f, 2);

	// CrouchIdle <-> CrouchIdleAiming
	AddTransitionWithTerms(SMGraph, StCrouchIdle, StCrouchIdleAiming, { Aiming, NotMov, Crouch }, 0.15f, 2);
	AddTransitionWithTerms(SMGraph, StCrouchIdleAiming, StCrouchIdle, { NotAim, NotMov, Crouch }, 0.20f, 2);

	// CrouchIdleAiming <-> CrouchLocomotion
	AddTransitionWithTerms(SMGraph, StCrouchIdleAiming, StCrouchLoco, { Moving, Crouch }, 0.15f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchLoco, StCrouchIdleAiming, { NotMov, Aiming, Crouch }, 0.15f, 2);

	// CrouchIdle <-> CrouchTurnLeft90 / CrouchTurnRight90 & CrouchIdleAiming <-> CrouchTurn* + Interrupts
	AddTransitionWithTerms(SMGraph, StCrouchIdle, StCrouchTurnLeft, { TurnL, NotMov, Crouch }, 0.12f, 2);
	AddTransitionWithTerms(SMGraph, StCrouchIdle, StCrouchTurnRight, { TurnR, NotMov, Crouch }, 0.12f, 2);
	AddTransitionWithTerms(SMGraph, StCrouchIdleAiming, StCrouchTurnLeft, { TurnL, NotMov, Crouch }, 0.12f, 2);
	AddTransitionWithTerms(SMGraph, StCrouchIdleAiming, StCrouchTurnRight, { TurnR, NotMov, Crouch }, 0.12f, 2);

	AddTransitionWithTerms(SMGraph, StCrouchTurnLeft, StCrouchLoco, { Moving, Crouch }, 0.12f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchTurnLeft, StIdle, { Stand }, 0.15f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchTurnLeft, StCrouchIdle, { NotAim }, 0.15f, 2, CrouchTurnLeftPlayer, 0.15f);
	AddTransitionWithTerms(SMGraph, StCrouchTurnLeft, StCrouchIdleAiming, { Aiming }, 0.15f, 2, CrouchTurnLeftPlayer, 0.15f);

	AddTransitionWithTerms(SMGraph, StCrouchTurnRight, StCrouchLoco, { Moving, Crouch }, 0.12f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchTurnRight, StIdle, { Stand }, 0.15f, 1);
	AddTransitionWithTerms(SMGraph, StCrouchTurnRight, StCrouchIdle, { NotAim }, 0.15f, 2, CrouchTurnRightPlayer, 0.15f);
	AddTransitionWithTerms(SMGraph, StCrouchTurnRight, StCrouchIdleAiming, { Aiming }, 0.15f, 2, CrouchTurnRightPlayer, 0.15f);

	// =========================================================================
	// 7. Compile ABP_GasMask in memory BEFORE touching ANY file on disk
	// =========================================================================
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(AnimBP);

	FCompilerResultsLog CompileResults;
	FKismetEditorUtilities::CompileBlueprint(AnimBP, EBlueprintCompileOptions::None, &CompileResults);

	UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("ABP_GasMask Compile Result: Status=%d, Errors=%d, Warnings=%d"),
		static_cast<int32>(AnimBP->Status), CompileResults.NumErrors, CompileResults.NumWarnings);

	for (const TSharedRef<FTokenizedMessage>& Msg : CompileResults.Messages)
	{
		UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("  [CompileMsg] %s"), *Msg->ToText().ToString());
	}

	if (CompileResults.NumErrors > 0 || AnimBP->Status == BS_Error)
	{
		UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("ABP_GasMask failed to compile cleanly! Aborting before any disk writes (existing assets untouched)."));
		return 1;
	}

	if (bDryRun)
	{
		UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("=== DRY RUN SUCCESS: Validated & compiled BS_GasMask_Locomotion, BS_GasMask_CrouchLocomotion, and ABP_GasMask (with DefaultSlot) in memory; 0 disk files modified. ==="));
		return 0;
	}

	// =========================================================================
	// 8. Transactional Backup -> Save All 3 Packages -> Rollback on Failure
	// =========================================================================
	TArray<FAssetBackupRecord> Backups;
	if (!BackupTargetFiles(TargetPackagePaths, Backups))
	{
		return 1;
	}

	const bool bSavedAll =
		SavePackageToDisk(BSStanding->GetOutermost(), BSStanding) &&
		SavePackageToDisk(BSCrouch->GetOutermost(), BSCrouch) &&
		SavePackageToDisk(ABPPkg, AnimBP);

	if (!bSavedAll)
	{
		UE_LOG(LogGasMaskAnimBuilder, Error, TEXT("One or more packages failed to save; rolling back all targets from backups!"));
		RollbackTargetFiles(Backups);
		return 1;
	}

	CleanupBackups(Backups);

	UE_LOG(LogGasMaskAnimBuilder, Display, TEXT("=== SUCCESS: Built BS_GasMask_Locomotion, BS_GasMask_CrouchLocomotion, and ABP_GasMask with DefaultSlot (%d non-Jump anims used, %d Jump anims excluded) ==="),
		UsedAnims.Num(), ExcludedJump);
	return 0;
#else
	return 0;
#endif
}

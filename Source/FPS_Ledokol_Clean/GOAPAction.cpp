// Fill out your copyright notice in the Description page of Project Settings.

#include "GOAPAction.h"

bool UGOAPProceduralCheck::CheckProceduralPrecondition_Implementation(
	AAIController* AIController,
	const TMap<FGameplayTag, bool>& CurrentWorldState) const
{
	return true;
}

UAnimMontage* UGOAPAction::GetEffectiveMontage() const
{
	return ActionPayload.AnimMontage ? ActionPayload.AnimMontage.Get() : ActionMontage.Get();
}

// Copyright 2026 Khor Studios
#pragma once

#include "QuestXPlayerTypes.h"

namespace QuestXPlayer
{
	const TCHAR* Route(EOperation Operation);
	bool IsCommand(EOperation Operation);
	FString BootstrapBody(const FString& CharacterName);
	// Validate the full wire body, including persisted commands on retry. Do not reserialize it.
	bool Prepare(EOperation Operation, const FString& Body, FRequest& Out);
	bool Decode(const FRequest& Request, int32 HttpStatus, const FString& Body, FResponse& Out, FError& Error);
}

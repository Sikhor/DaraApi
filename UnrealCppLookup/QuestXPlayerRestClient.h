// Copyright 2026 Khor Studios
#pragma once

#include "QuestXPlayerTypes.h"

class APlayerController;

namespace QuestXPlayer
{
// One client per controller, game thread only. Local rejection can complete inline.
// Cancel on EndPlay. A canceled write may still have committed on the server.
// The owner must retain the exact command body until its outcome is known.
class FRestClient final
{
public:
	using FCompletion = TFunction<void(FGuid, const FResponse*, const FError*)>;
	explicit FRestClient(APlayerController* Owner);
	~FRestClient();
	FRestClient(const FRestClient&) = delete;
	FRestClient& operator=(const FRestClient&) = delete;

	// Response pointers are valid for the duration of the callback only.
	FGuid Bootstrap(FCompletion Done);
	FGuid Send(EOperation Operation, const FString& ExactBody, FCompletion Done);
	void Cancel(FGuid LocalId);
	void CancelAll();

#if WITH_DEV_AUTOMATION_TESTS
	// Offline path has no token provider and can never fall through to HTTP.
	using FReply = TFunction<void(int32, const FString&)>;
	using FTestTransport = TFunction<void(const FString&, const FString&, FReply)>;
	FRestClient(FString TestCharacter, FString TestBase, FTestTransport Transport);
#endif

private:
	struct FState;
	TSharedRef<FState> State;
};
}

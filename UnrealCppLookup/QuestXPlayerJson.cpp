// Copyright 2026 Khor Studios
#include "QuestXPlayerJson.h"

#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

namespace QuestXPlayer
{
namespace Wire
{
using FValue = TSharedPtr<FJsonValue>;
using FObject = TSharedPtr<FJsonObject>;

// UE's DOM replaces duplicate keys. Check before deserializing, including nested candidate objects.
static FObject Parse(const FString& Text)
{
	auto Reader = TJsonReaderFactory<>::Create(Text);
	struct FScope { bool bObject; TSet<FString> Keys; };
	TArray<FScope> Stack;
	EJsonNotation Token;
	while (Reader->ReadNext(Token))
	{
		if (Token == EJsonNotation::Error) return {};
		if (Token == EJsonNotation::ObjectEnd || Token == EJsonNotation::ArrayEnd)
		{
			if (Stack.IsEmpty()) return {};
			Stack.Pop(EAllowShrinking::No);
			continue;
		}
		if (!Stack.IsEmpty() && Stack.Last().bObject)
		{
			bool bDuplicate = false;
			Stack.Last().Keys.Add(Reader->GetIdentifier(), &bDuplicate);
			if (bDuplicate) return {};
		}
		if (Token == EJsonNotation::ObjectStart || Token == EJsonNotation::ArrayStart)
		{
			if (Stack.Num() >= 32) return {};
			Stack.Add(FScope{Token == EJsonNotation::ObjectStart, {}});
		}
	}
	FObject Result;
	if (!Stack.IsEmpty() || !Reader->GetErrorMessage().IsEmpty() ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Result)) return {};
	return Result;
}

static bool Timestamp(const FString& S, FDateTime& Out)
{
	if (S.Len() != 27 || S[4]!='-' || S[7]!='-' || S[10]!='T' || S[13]!=':' ||
		S[16]!=':' || S[19]!='.' || S[26]!='Z') return false;
	int32 Micros = 0;
	for (int32 I=0; I<26; ++I)
	{
		if (I==4 || I==7 || I==10 || I==13 || I==16 || I==19) continue;
		if (S[I]<'0' || S[I]>'9') return false;
		if (I>=20) Micros = Micros*10 + S[I]-'0';
	}
	if (!FDateTime::ParseIso8601(*(S.Left(19)+TEXT("Z")), Out)) return false;
	Out += FTimespan(int64(Micros)*10);
	return true;
}

// Check overflow before every multiply, including INT64_MIN's asymmetric magnitude.
template<typename T>
bool Decimal(const FString& S, T& Out)
{
	const bool bNegative = std::is_signed_v<T> && S.StartsWith(TEXT("-"));
	const int32 Start = bNegative ? 1 : 0;
	if (S.Len() <= Start || (S[Start]=='0' && S.Len()!=1)) return false;
	const uint64 Limit = uint64(TNumericLimits<T>::Max()) + uint64(bNegative);
	uint64 N = 0;
	for (int32 I=Start; I<S.Len(); ++I)
	{
		const uint64 Digit = uint64(S[I]-'0');
		if (Digit>9 || N>(Limit-Digit)/10) return false;
		N = N*10+Digit;
	}
	if constexpr (std::is_signed_v<T>)
	{
		Out = bNegative ? -int64(N-1)-1 : int64(N);
	}
	else Out = N;
	return true;
}

struct FFields
{
	FObject Obj;
	int32 Count = 0;
	bool Valid = true;

	bool Complete() const { return Valid && Count == Obj->Values.Num(); }

	template<typename T>
	void Read(const TCHAR* Key, T& Out, int32 Max = 255)
	{
		++Count;
		// FString map lookup alone can accept a key with different casing.
		const FSetElementId Id = Obj->Values.FindId(Key);
		if (!Id.IsValidId()) { Valid = false; return; }
		const auto& Pair = Obj->Values.Get(Id);
		if (!Pair.Key.Equals(Key,ESearchCase::CaseSensitive) || !Pair.Value ||
			!Value(Pair.Value, Out, Max)) Valid = false;
	}

	void QuestType(FString& Out)
	{
		TOptional<FString> Type;
		Read(TEXT("questType"), Type);
		Out = Type.Get(FString());
	}

	template<typename T>
	static bool Value(const FValue& V, TOptional<T>& Out, int32 Max)
	{
		if (V->IsNull()) { Out.Reset(); return true; }
		return Value(V, Out.Emplace(), Max);
	}

	template<typename T>
	static bool Value(const FValue& V, TArray<T>& Out, int32 Max)
	{
		if (V->Type != EJson::Array) return false;
		Out.Reserve(V->AsArray().Num());
		for (const auto& Entry : V->AsArray())
		{
			if (!Entry || !Value(Entry, Out.AddDefaulted_GetRef(), Max)) return false;
		}
		return true;
	}

	template<typename T>
	static bool Value(const FValue& V, T& Out, int32 Max)
	{
		if constexpr (std::is_same_v<T, bool>)
		{
			return V->Type == EJson::Boolean && V->TryGetBool(Out);
		}
		else if constexpr (std::is_same_v<T, uint64> || std::is_same_v<T, int64>)
		{
			return V->Type == EJson::String && Decimal(V->AsString(), Out);
		}
		else if constexpr (std::is_arithmetic_v<T>)
		{
			if (V->Type != EJson::Number) return false;
			const double N = V->AsNumber();
			if (!FMath::IsFinite(N)) return false;
			if constexpr (std::is_integral_v<T>)
			{
				if (N < double(TNumericLimits<T>::Lowest()) || N > double(TNumericLimits<T>::Max()) || N != double(T(N))) return false;
			}
			Out = T(N);
			return true;
		}
		else if constexpr (std::is_same_v<T, FString>)
		{
			if (V->Type != EJson::String) return false;
			Out = V->AsString();
			int32 Length = 0;
			for (TCHAR C : Out)
			{
				if (C == 0) return false;
				if ((uint32(C) & 0xFC00) != 0xDC00) ++Length;
			}
			return Length <= Max;
		}
		else if constexpr (std::is_same_v<T, FGuid>)
		{
			return V->Type == EJson::String && FGuid::ParseExact(V->AsString(), EGuidFormats::DigitsWithHyphensLower, Out)
				&& Out.IsValid() && V->AsString().Equals(Out.ToString(EGuidFormats::DigitsWithHyphensLower), ESearchCase::CaseSensitive);
		}
		else if constexpr (std::is_same_v<T, FDateTime>)
		{
			return V->Type == EJson::String && Timestamp(V->AsString(), Out);
		}
		else
		{
			if (V->Type != EJson::Object || !V->AsObject()) return false;
			FFields Nested{V->AsObject()};
			Nested.Fields(Out);
			return Nested.Complete();
		}
	}

	static bool StatusValid(const FString& Status, const TOptional<uint64>& Activation)
	{
		if (Status.Equals(TEXT("Pending"),ESearchCase::CaseSensitive)) return !Activation.IsSet();
		if (Status.Equals(TEXT("Active"),ESearchCase::CaseSensitive)) return Activation.IsSet();
		return OneOf(Status,{TEXT("Completed"), TEXT("Skipped"), TEXT("Missed")});
	}

	static bool ClockValid(const FString& S)
	{
		FDateTime Time;
		return Timestamp(TEXT("2000-01-01T") + S + TEXT(".000000Z"), Time);
	}

	static bool OneOf(const FString& Value, std::initializer_list<const TCHAR*> Choices)
	{
		for (auto Choice : Choices)
		{
			if (Value.Equals(Choice, ESearchCase::CaseSensitive)) return true;
		}
		return false;
	}

	void Fields(FJournal& Data)
	{
		Read(TEXT("showInJournal"), Data.ShowInJournal);
		Read(TEXT("canAbandon"), Data.CanAbandon);
		Read(TEXT("autoTrack"), Data.AutoTrack);
	}

	void Fields(FRepeat& Data)
	{
		Read(TEXT("repeatType"), Data.RepeatType, 16);
		Read(TEXT("repeatCooldownSeconds"), Data.RepeatCooldownSeconds);
		Read(TEXT("resetTimeUTC"), Data.ResetTimeUTC);
		Read(TEXT("resetWeekday"), Data.ResetWeekday);
		if (Data.ResetWeekday > 6 ||
			!ClockValid(Data.ResetTimeUTC)) Valid = false;
	}

	void Fields(FTiming& Data)
	{
		Read(TEXT("timeLimitSeconds"), Data.TimeLimitSeconds);
		Read(TEXT("allowRetry"), Data.AllowRetry);
		Read(TEXT("retryCooldownSeconds"), Data.RetryCooldownSeconds);
	}

	void Fields(FAvailability& Data)
	{
		Read(TEXT("availabilityType"), Data.AvailabilityType, 32);
		Read(TEXT("availableFrom"), Data.AvailableFrom);
		Read(TEXT("availableUntil"), Data.AvailableUntil);
		Read(TEXT("expireOnAvailabilityEnd"), Data.ExpireOnAvailabilityEnd);
	}

	void Fields(FGroup& Data)
	{
		Read(TEXT("recommendedPlayers"), Data.RecommendedPlayers);
		Read(TEXT("requiredGroupSize"), Data.RequiredGroupSize);
		Read(TEXT("canShare"), Data.CanShare);
		Read(TEXT("creditPolicy"), Data.CreditPolicy, 32);
		Read(TEXT("creditRadius"), Data.CreditRadius);
		Read(TEXT("requireContribution"), Data.RequireContribution);
	}

	void Fields(FFailure& Data)
	{
		Read(TEXT("failOnDeath"), Data.FailOnDeath);
		Read(TEXT("failOnGroupLeave"), Data.FailOnGroupLeave);
		Read(TEXT("failOnZoneLeave"), Data.FailOnZoneLeave);
		Read(TEXT("failOnTargetDeath"), Data.FailOnTargetDeath);
		Read(TEXT("failureTargetId"), Data.FailureTargetId);
		Read(TEXT("failureZoneId"), Data.FailureZoneId);
	}

	void Fields(FReward& Data)
	{
		Read(TEXT("rewardId"), Data.RewardId);
		Read(TEXT("order"), Data.Order);
	}

	void Fields(FFactionReward& Data)
	{
		Read(TEXT("factionId"), Data.FactionId);
		Read(TEXT("reputationChange"), Data.ReputationChange);
	}

	void Fields(FRewards& Data)
	{
		Read(TEXT("questXP"), Data.QuestXP);
		Read(TEXT("guaranteed"), Data.Guaranteed);
		Read(TEXT("selectable"), Data.Selectable);
		Read(TEXT("factionRewards"), Data.FactionRewards);
	}

	void Fields(FObjective& Data)
	{
		Read(TEXT("questStepId"), Data.QuestStepId);
		Read(TEXT("stage"), Data.Stage);
		Read(TEXT("objectiveGroup"), Data.ObjectiveGroup);
		Read(TEXT("name"), Data.Name);
		Read(TEXT("description"), Data.Description);
		Read(TEXT("successMsg"), Data.SuccessMsg);
		Read(TEXT("action"), Data.Action, 32);
		Read(TEXT("targetId"), Data.TargetId);
		Read(TEXT("receiverId"), Data.ReceiverId);
		Read(TEXT("zoneId"), Data.ZoneId);
		Read(TEXT("areaId"), Data.AreaId);
		Read(TEXT("requiredAmount"), Data.RequiredAmount);
		Read(TEXT("isOptional"), Data.IsOptional);
		Read(TEXT("isBonus"), Data.IsBonus);
		Read(TEXT("isHidden"), Data.IsHidden);
		Read(TEXT("bonusXP"), Data.BonusXP);
		Read(TEXT("bonusRewardId"), Data.BonusRewardId);
		if (Data.QuestStepId <= 0 ||
			Data.RequiredAmount <= 0) Valid = false;
	}

	void Fields(FProgress& Data)
	{
		Read(TEXT("questStepId"), Data.QuestStepId);
		Read(TEXT("status"), Data.Status, 16);
		Read(TEXT("requiredAmount"), Data.RequiredAmount);
		Read(TEXT("currentAmount"), Data.CurrentAmount);
		Read(TEXT("activationRevision"), Data.ActivationRevision);
		Read(TEXT("completedAt"), Data.CompletedAt);
		if (Data.QuestStepId <= 0 ||
			Data.RequiredAmount <= 0 ||
			Data.CurrentAmount < 0 ||
			Data.CurrentAmount > Data.RequiredAmount ||
			!StatusValid(Data.Status, Data.ActivationRevision)) Valid = false;
	}

	void Fields(FCompletion& Data)
	{
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("completionCount"), Data.CompletionCount);
		Read(TEXT("lastCompletedAt"), Data.LastCompletedAt);
	}

	void Fields(FCooldown& Data)
	{
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("attemptId"), Data.AttemptId);
		Read(TEXT("reason"), Data.Reason, 16);
		Read(TEXT("availableAt"), Data.AvailableAt);
		if (Data.AttemptId <= 0) Valid = false;
	}

	void Fields(FObjectiveChange& Data)
	{
		Read(TEXT("attemptId"), Data.AttemptId);
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("questVersion"), Data.QuestVersion);
		Read(TEXT("questStepId"), Data.QuestStepId);
		Read(TEXT("previousAmount"), Data.PreviousAmount);
		Read(TEXT("currentAmount"), Data.CurrentAmount);
		Read(TEXT("requiredAmount"), Data.RequiredAmount);
		Read(TEXT("previousStatus"), Data.PreviousStatus, 16);
		Read(TEXT("status"), Data.Status, 16);
		Read(TEXT("activationRevision"), Data.ActivationRevision);
		Read(TEXT("completedAt"), Data.CompletedAt);
		if (Data.AttemptId <= 0 ||
			Data.QuestVersion <= 0 ||
			Data.QuestStepId <= 0 ||
			Data.RequiredAmount <= 0 ||
			Data.CurrentAmount < 0 ||
			Data.CurrentAmount > Data.RequiredAmount ||
			!StatusValid(Data.Status, Data.ActivationRevision)) Valid = false;
	}

	void Fields(FAttemptChange& Data)
	{
		Read(TEXT("attemptId"), Data.AttemptId);
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("questVersion"), Data.QuestVersion);
		Read(TEXT("status"), Data.Status, 32);
		Read(TEXT("activeStage"), Data.ActiveStage);
		Read(TEXT("updatedAt"), Data.UpdatedAt);
		Read(TEXT("finishedAt"), Data.FinishedAt);
		Read(TEXT("expiresAt"), Data.ExpiresAt);
		Read(TEXT("failureReason"), Data.FailureReason, 64);
		Read(TEXT("repeatAvailableAt"), Data.RepeatAvailableAt);
		if (Data.AttemptId <= 0 ||
			Data.QuestVersion <= 0) Valid = false;
	}

	void Fields(FGrant& Data)
	{
		Read(TEXT("grantId"), Data.GrantId);
		Read(TEXT("attemptId"), Data.AttemptId);
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("questVersion"), Data.QuestVersion);
		Read(TEXT("kind"), Data.Kind, 32);
		Read(TEXT("rewardId"), Data.RewardId);
		Read(TEXT("amount"), Data.Amount);
		Read(TEXT("status"), Data.Status, 32);
		Read(TEXT("choiceIds"), Data.ChoiceIds);
		if (Data.AttemptId <= 0 ||
			Data.QuestVersion <= 0 ||
			!OneOf(Data.Kind, {TEXT("Guaranteed"), TEXT("Choice"), TEXT("Bonus"), TEXT("XP"), TEXT("Currency"), TEXT("Faction")}) ||
			!OneOf(Data.Status, {TEXT("AwaitingChoice"), TEXT("PendingDelivery"), TEXT("Granted"), TEXT("DeliveryFailed")})) Valid = false;
	}

	void Fields(FIgnored& Data)
	{
		Read(TEXT("attemptId"), Data.AttemptId);
		Read(TEXT("questStepId"), Data.QuestStepId);
		Read(TEXT("reasonCode"), Data.ReasonCode, 64);
		if (Data.AttemptId <= 0 ||
			Data.QuestStepId <= 0) Valid = false;
	}

	void Fields(FCompletedQuest& Data)
	{
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("questName"), Data.QuestName);
		Read(TEXT("questVersion"), Data.QuestVersion);
		QuestType(Data.QuestType);
		Read(TEXT("questCategory"), Data.QuestCategory, 64);
		Read(TEXT("zoneId"), Data.ZoneId);
		Read(TEXT("firstCompletedAt"), Data.FirstCompletedAt);
		Read(TEXT("lastCompletedAt"), Data.LastCompletedAt);
		Read(TEXT("completionCount"), Data.CompletionCount);
		Read(TEXT("repeatType"), Data.RepeatType, 16);
		Read(TEXT("repeatAvailable"), Data.RepeatAvailable);
		Read(TEXT("repeatAvailableAt"), Data.RepeatAvailableAt);
		Read(TEXT("activeAttemptId"), Data.ActiveAttemptId);
		if (Data.QuestVersion <= 0) Valid = false;
	}

	void Fields(FHistoryEntry& Data)
	{
		Read(TEXT("attemptId"), Data.AttemptId);
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("questName"), Data.QuestName);
		Read(TEXT("questVersion"), Data.QuestVersion);
		QuestType(Data.QuestType);
		Read(TEXT("zoneId"), Data.ZoneId);
		Read(TEXT("result"), Data.Result, 16);
		Read(TEXT("acceptedAt"), Data.AcceptedAt);
		Read(TEXT("finishedAt"), Data.FinishedAt);
		Read(TEXT("failureReason"), Data.FailureReason, 64);
		if (Data.AttemptId <= 0 ||
			Data.QuestVersion <= 0) Valid = false;
	}

	void Fields(FAttempt& Data)
	{
		Read(TEXT("attemptId"), Data.AttemptId);
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("questVersion"), Data.QuestVersion);
		Read(TEXT("status"), Data.Status, 32);
		Read(TEXT("acceptedAt"), Data.AcceptedAt);
		Read(TEXT("updatedAt"), Data.UpdatedAt);
		Read(TEXT("expiresAt"), Data.ExpiresAt);
		Read(TEXT("activeStage"), Data.ActiveStage);
		Read(TEXT("objectives"), Data.Objectives);
		if (Data.AttemptId <= 0 ||
			Data.QuestVersion <= 0 ||
			Data.Status != TEXT("Active")) Valid = false;
	}

	void Fields(FOffer& Data)
	{
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("questVersion"), Data.QuestVersion);
		Read(TEXT("questName"), Data.QuestName);
		QuestType(Data.QuestType);
		Read(TEXT("questCategory"), Data.QuestCategory, 64);
		Read(TEXT("questLevel"), Data.QuestLevel);
		Read(TEXT("shortDescription"), Data.ShortDescription, 512);
		Read(TEXT("status"), Data.Status, 32);
		Read(TEXT("canStart"), Data.CanStart);
		Read(TEXT("reasonCode"), Data.ReasonCode, 64);
		Read(TEXT("repeatAvailableAt"), Data.RepeatAvailableAt);
		Read(TEXT("missingRequirementGroups"), Data.MissingRequirementGroups);
		Read(TEXT("rewards"), Data.Rewards);
		if (Data.QuestVersion <= 0) Valid = false;
	}

	void Fields(FDefinition& Data)
	{
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("questVersion"), Data.QuestVersion);
		Read(TEXT("questName"), Data.QuestName);
		QuestType(Data.QuestType);
		Read(TEXT("questCategory"), Data.QuestCategory, 64);
		Read(TEXT("questLevel"), Data.QuestLevel);
		Read(TEXT("questDifficulty"), Data.QuestDifficulty, 32);
		Read(TEXT("questPriority"), Data.QuestPriority);
		Read(TEXT("questOrder"), Data.QuestOrder);
		Read(TEXT("questGiver"), Data.QuestGiver);
		Read(TEXT("questZoneId"), Data.QuestZoneId);
		Read(TEXT("timelineId"), Data.TimelineId);
		Read(TEXT("restrictedClass"), Data.RestrictedClass);
		Read(TEXT("questDescription"), Data.QuestDescription, 1023);
		Read(TEXT("shortDescription"), Data.ShortDescription, 512);
		Read(TEXT("successMsg"), Data.SuccessMsg);
		Read(TEXT("completionDescription"), Data.CompletionDescription, 2048);
		Read(TEXT("failureMessage"), Data.FailureMessage, 1024);
		Read(TEXT("journal"), Data.Journal);
		Read(TEXT("repeat"), Data.Repeat);
		Read(TEXT("timing"), Data.Timing);
		Read(TEXT("availability"), Data.Availability);
		Read(TEXT("group"), Data.Group);
		Read(TEXT("failure"), Data.Failure);
		Read(TEXT("objectives"), Data.Objectives);
		Read(TEXT("rewards"), Data.Rewards);
		if (Data.QuestVersion <= 0) Valid = false;
	}

	void Fields(FCandidate& Data)
	{
		Read(TEXT("attemptId"), Data.AttemptId);
		Read(TEXT("questId"), Data.QuestId);
		Read(TEXT("questVersion"), Data.QuestVersion);
		Read(TEXT("questStepId"), Data.QuestStepId);
		Read(TEXT("activationRevision"), Data.ActivationRevision);
		if (Data.AttemptId <= 0 ||
			Data.QuestVersion <= 0 ||
			Data.QuestStepId <= 0) Valid = false;
	}

};
static bool NonBlank(const FString& S) { return !S.TrimStartAndEnd().IsEmpty(); }

static bool Event(FFields& Fields)
{
	FDateTime Time;
	FString Action, Target, Receiver, Source, Zone, Area;
	int32 Quantity = 0;
	TArray<FCandidate> Candidates;
	Fields.Read(TEXT("occurredAt"), Time);
	Fields.Read(TEXT("action"), Action, 32);
	Fields.Read(TEXT("targetId"), Target);
	Fields.Read(TEXT("receiverId"), Receiver);
	Fields.Read(TEXT("quantity"), Quantity);
	Fields.Read(TEXT("zoneId"), Zone);
	Fields.Read(TEXT("areaId"), Area);
	Fields.Read(TEXT("sourceTransactionId"), Source);
	Fields.Read(TEXT("candidates"), Candidates);
	if (!Fields.Complete() || Quantity < 1 || Candidates.IsEmpty() || Candidates.Num()>256) return false;
	if (!FFields::OneOf(Action, {TEXT("Kill"), TEXT("Loot"), TEXT("Bring"), TEXT("Show")}) &&
		(Quantity!=1 || !FFields::OneOf(Action, {TEXT("Interview"), TEXT("Return"), TEXT("Interact"), TEXT("Discover"), TEXT("Dance")}))) return false;
	if (FFields::OneOf(Action, {TEXT("Bring"), TEXT("Show"), TEXT("Return")}) && !NonBlank(Receiver)) return false;
	if (FFields::OneOf(Action, {TEXT("Loot"), TEXT("Bring")}) && !NonBlank(Source)) return false;
	TSet<TPair<uint64,int32>> Seen;
	for (const FCandidate& C : Candidates)
	{
		bool bDuplicate = false;
		Seen.Add(MakeTuple(C.AttemptId, C.QuestStepId), &bDuplicate);
		if (bDuplicate || !NonBlank(C.QuestId)) return false;
	}
	return true;
}

static bool Page(FFields& Fields, bool bHistory)
{
	if (Fields.Obj->HasField(TEXT("pageSize")))
	{
		TOptional<int32> Size;
		Fields.Read(TEXT("pageSize"), Size);
		if (Size && (*Size < 1 || *Size > 100)) return false;
	}
	auto Filter = [&Fields](const TCHAR* Key, int32 Max = 255)
	{
		TOptional<FString> S;
		if (Fields.Obj->HasField(Key)) Fields.Read(Key, S, Max);
		return S;
	};
	Filter(TEXT("cursor"), MAX_int32);
	if (bHistory)
	{
		Filter(TEXT("questId"));
		auto Result = Filter(TEXT("result"), 16);
		if (Result && !FFields::OneOf(*Result, {TEXT("Completed"), TEXT("Abandoned"), TEXT("Failed"), TEXT("Expired")})) return false;
	}
	else
	{
		Filter(TEXT("search"));
		Filter(TEXT("questType"));
		Filter(TEXT("zoneId"));
		TOptional<bool> Repeat;
		if (Fields.Obj->HasField(TEXT("repeatAvailable"))) Fields.Read(TEXT("repeatAvailable"), Repeat);
	}
	return Fields.Complete();
}

// Never expose a partial snapshot when a definition, step or amount is inconsistent.
static bool Matches(const FDefinition& D, const FAttempt& A)
{
	if (!D.QuestId.Equals(A.QuestId,ESearchCase::CaseSensitive) || D.QuestVersion != A.QuestVersion ||
		D.Objectives.IsEmpty() || D.Objectives.Num()!=A.Objectives.Num()) return false;
	TMap<int32,int32> Required;
	for (const auto& S : D.Objectives) Required.Add(S.QuestStepId, S.RequiredAmount);
	for (const auto& P : A.Objectives)
	{
		int32 Amount = 0;
		if (!Required.RemoveAndCopyValue(P.QuestStepId, Amount) || Amount != P.RequiredAmount) return false;
	}
	return Required.IsEmpty();
}

static bool Snapshot(FResponse& R)
{
	if (R.Definitions.Num()!=R.Attempts.Num()) return false;
	TMap<FString, const FDefinition*> Definitions;
	for (const auto& D : R.Definitions) Definitions.Add(D.QuestId, &D);
	TSet<uint64> Attempts;
	for (const auto& A : R.Attempts)
	{
		const FDefinition* D = nullptr;
		if (!Definitions.RemoveAndCopyValue(A.QuestId, D) || !Matches(*D,A) || Attempts.Contains(A.AttemptId)) return false;
		Attempts.Add(A.AttemptId);
	}
	return Definitions.IsEmpty();
}
}

const TCHAR* Route(EOperation Operation)
{
	switch (Operation)
	{
	case EOperation::Bootstrap: return TEXT("/api/QuestXPlayer/Bootstrap");
	case EOperation::GetForQuestGiver: return TEXT("/api/QuestXPlayer/GetForQuestGiver");
	case EOperation::Start: return TEXT("/api/QuestXPlayer/Start");
	case EOperation::ApplyEvent: return TEXT("/api/QuestXPlayer/ApplyEvent");
	case EOperation::Abandon: return TEXT("/api/QuestXPlayer/Abandon");
	case EOperation::Fail: return TEXT("/api/QuestXPlayer/Fail");
	case EOperation::ClaimReward: return TEXT("/api/QuestXPlayer/ClaimReward");
	case EOperation::ReconcileTimers: return TEXT("/api/QuestXPlayer/ReconcileTimers");
	case EOperation::GetCompleted: return TEXT("/api/QuestXPlayer/GetCompleted");
	case EOperation::GetHistory: return TEXT("/api/QuestXPlayer/GetHistory");
	default: return nullptr;
	}
}

bool IsCommand(EOperation Operation)
{
	return Operation >= EOperation::Start && Operation <= EOperation::ReconcileTimers;
}

FString BootstrapBody(const FString& CharacterName)
{
	FString Body;
	auto Writer = TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Body);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("characterName"), CharacterName);
	Writer->WriteObjectEnd();
	Writer->Close();
	return Body;
}

bool Prepare(EOperation Operation, const FString& Body, FRequest& Out)
{
	using namespace Wire;
	Out = {};
	if (!Route(Operation) || Body.Len()>65536 || FTCHARToUTF8(*Body, Body.Len()).Length()>65536) return false;
	auto Obj = Parse(Body);
	if (!Obj) return false;
	FRequest R;
	R.Operation = Operation;
	FFields Fields{Obj};
	Fields.Read(TEXT("characterName"), R.CharacterName);
	if (!NonBlank(R.CharacterName)) return false;
	if (IsCommand(Operation))
	{
		Fields.Read(Operation == EOperation::ApplyEvent ? TEXT("eventId") : TEXT("commandId"), R.Id);
		Fields.Read(TEXT("sequence"), R.Sequence);
		Fields.Read(TEXT("expectedRevision"), R.ExpectedRevision);
		if (!R.Sequence) return false;
	}
	if (Operation == EOperation::Start || Operation == EOperation::GetForQuestGiver)
	{
		Fields.Read(TEXT("questGiver"), R.QuestGiver);
		Fields.Read(TEXT("zoneId"), R.ZoneId);
		if (Operation == EOperation::Start)
		{
			Fields.Read(TEXT("questId"), R.QuestId);
			Fields.Read(TEXT("offeredVersion"), R.OfferedVersion);
			if (!R.OfferedVersion || !NonBlank(R.QuestId)) return false;
		}
		else
		{
			bool Locked = false;
			Fields.Read(TEXT("includeLocked"), Locked);
		}
	}
	if (Operation == EOperation::Abandon || Operation == EOperation::Fail || Operation == EOperation::ClaimReward)
	{
		uint64 AttemptId = 0;
		Fields.Read(TEXT("attemptId"), AttemptId);
		if (!AttemptId) return false;
		if (Operation == EOperation::ClaimReward)
		{
			FGuid Grant;
			FString Selected;
			Fields.Read(TEXT("grantId"), Grant);
			Fields.Read(TEXT("selectedRewardId"), Selected);
			if (!NonBlank(Selected)) return false;
		}
		else
		{
			uint32 Version = 0;
			Fields.Read(TEXT("questId"), R.QuestId);
			Fields.Read(TEXT("questVersion"), Version);
			if (!Version || !NonBlank(R.QuestId)) return false;
			if (Operation == EOperation::Fail)
			{
				FString Reason, Target;
				Fields.Read(TEXT("reason"), Reason, 64);
				Fields.Read(TEXT("targetId"), Target);
				Fields.Read(TEXT("zoneId"), R.ZoneId);
				if (!FFields::OneOf(Reason, {TEXT("CharacterDeath"), TEXT("NPCDeath"), TEXT("LeftArea"),
					TEXT("GroupLeave"), TEXT("ObjectiveFailed"), TEXT("ScriptedFailure")}) ||
					(Reason == TEXT("NPCDeath") && !NonBlank(Target))) return false;
			}
		}
	}
	if (Operation == EOperation::ApplyEvent && !Event(Fields)) return false;
	if ((Operation == EOperation::GetCompleted || Operation == EOperation::GetHistory)
		&& !Page(Fields, Operation == EOperation::GetHistory)) return false;
	if (!Fields.Complete()) return false;
	R.Body = Body;
	Out = MoveTemp(R);
	return true;
}

static bool ResponseFields(const FRequest& Req, Wire::FFields& Fields, FResponse& R)
{
	const EOperation Op = Req.Operation;
	R.Operation = Op;
	Fields.Read(TEXT("serverTime"), R.ServerTime);
	Fields.Read(TEXT("revision"), R.Revision);
	if (IsCommand(Op) || Op == EOperation::Bootstrap)
	{
		Fields.Read(TEXT("nextSequence"), R.NextSequence);
		Fields.Read(TEXT("nextExpirationAt"), R.NextExpirationAt);
		if (!R.NextSequence) return false;
	}
	if (IsCommand(Op))
	{
		Fields.Read(Op == EOperation::ApplyEvent ? TEXT("eventId") : TEXT("commandId"), R.Id);
		Fields.Read(TEXT("sequence"), R.Sequence);
		Fields.Read(TEXT("previousRevision"), R.PreviousRevision);
		Fields.Read(TEXT("replayed"), R.Replayed);
		if (Req.Id!=R.Id || Req.Sequence!=R.Sequence || Req.ExpectedRevision!=R.PreviousRevision ||
			R.NextSequence!=R.Sequence+1 || R.Revision<R.PreviousRevision || R.Revision-R.PreviousRevision>1) return false;
	}
	switch (Op)
	{
	case EOperation::Bootstrap:
		Fields.Read(TEXT("characterName"), R.CharacterName);
		Fields.Read(TEXT("definitions"), R.Definitions);
		Fields.Read(TEXT("attempts"), R.Attempts);
		Fields.Read(TEXT("completionFacts"), R.CompletionFacts);
		Fields.Read(TEXT("cooldowns"), R.Cooldowns);
		Fields.Read(TEXT("pendingRewards"), R.PendingRewards);
		Fields.Read(TEXT("expiredAttempts"), R.ExpiredAttempts);
		return Fields.Complete() && Req.CharacterName.Equals(R.CharacterName,ESearchCase::CaseSensitive) && Wire::Snapshot(R);
	case EOperation::GetForQuestGiver:
		Fields.Read(TEXT("questGiver"), R.QuestGiver);
		Fields.Read(TEXT("zoneId"), R.ZoneId);
		Fields.Read(TEXT("quests"), R.Quests);
		return Fields.Complete() && Req.QuestGiver.Equals(R.QuestGiver,ESearchCase::CaseSensitive)
			&& Req.ZoneId.Equals(R.ZoneId,ESearchCase::CaseSensitive);
	case EOperation::Start:
		Fields.Read(TEXT("definition"), R.Definition.Emplace());
		Fields.Read(TEXT("attempt"), R.Attempt.Emplace());
		Fields.Read(TEXT("expiredAttempts"), R.ExpiredAttempts);
		Fields.Read(TEXT("cooldowns"), R.Cooldowns);
		return Fields.Complete() && Req.QuestId.Equals(R.Definition->QuestId,ESearchCase::CaseSensitive)
			&& Req.OfferedVersion == R.Definition->QuestVersion && Wire::Matches(*R.Definition,*R.Attempt);
	case EOperation::ApplyEvent:
		Fields.Read(TEXT("outcome"), R.Outcome, 32);
		Fields.Read(TEXT("objectiveChanges"), R.ObjectiveChanges);
		Fields.Read(TEXT("completionChanges"), R.CompletionChanges);
		Fields.Read(TEXT("rewardChanges"), R.RewardChanges);
		Fields.Read(TEXT("ignoredCandidates"), R.IgnoredCandidates);
		if (!Wire::FFields::OneOf(R.Outcome,{TEXT("Applied"), TEXT("NoMatch")})) return false;
		[[fallthrough]];
	case EOperation::Abandon:
	case EOperation::Fail:
	case EOperation::ReconcileTimers:
		Fields.Read(TEXT("attemptChanges"), R.AttemptChanges);
		Fields.Read(TEXT("cooldowns"), R.Cooldowns);
		break;
	case EOperation::ClaimReward:
		Fields.Read(TEXT("rewardChanges"), R.RewardChanges);
		break;
	case EOperation::GetCompleted:
	case EOperation::GetHistory:
		if (Op == EOperation::GetCompleted) Fields.Read(TEXT("items"), R.Completed);
		else Fields.Read(TEXT("items"), R.History);
		Fields.Read(TEXT("nextCursor"), R.NextCursor, MAX_int32);
		Fields.Read(TEXT("hasMore"), R.HasMore);
		if (R.HasMore != R.NextCursor.IsSet() || (R.NextCursor && R.NextCursor->IsEmpty())) return false;
		break;
	default: return false;
	}
	return Fields.Complete();
}

bool Decode(const FRequest& Request, int32 HttpStatus, const FString& Body, FResponse& Out, FError& Error)
{
	Out = {};
	Error = {};
	Error.HttpStatus = HttpStatus;
	Error.ErrorCode = HttpStatus==0 ? TEXT("TRANSPORT_FAILED") : TEXT("INVALID_RESPONSE");
	Error.Retryable = HttpStatus==0 || HttpStatus>=500;
	Error.OutcomeUnknown = IsCommand(Request.Operation);
	auto Obj = Wire::Parse(Body);
	if (!Obj) return false;
	Wire::FFields Fields{Obj};
	bool Success = false;
	Fields.Read(TEXT("success"), Success);
	if (Success && HttpStatus==200)
	{
		FResponse Parsed;
		if (!ResponseFields(Request, Fields, Parsed)) return false;
		Out = MoveTemp(Parsed);
		Error = {};
		return true;
	}
	if (!Success && HttpStatus>=400)
	{
		FError Parsed;
		Parsed.HttpStatus = HttpStatus;
		Parsed.Retryable = HttpStatus>=500;
		Fields.Read(TEXT("errorCode"), Parsed.ErrorCode, 64);
		Fields.Read(TEXT("message"), Parsed.Message, MAX_int32);
		if (Obj->HasField(TEXT("currentRevision")))
		{
			Fields.Read(TEXT("currentRevision"), Parsed.CurrentRevision.Emplace());
			Fields.Read(TEXT("nextSequence"), Parsed.NextSequence.Emplace());
			Fields.Read(TEXT("retryable"), Parsed.Retryable);
			Fields.Read(TEXT("recovery"), Parsed.Recovery);
		}
		if (Fields.Complete() && !Parsed.ErrorCode.IsEmpty())
		{
			Parsed.OutcomeUnknown = IsCommand(Request.Operation) && HttpStatus>=500;
			Error = MoveTemp(Parsed);
		}
	}
	return false;
}
}

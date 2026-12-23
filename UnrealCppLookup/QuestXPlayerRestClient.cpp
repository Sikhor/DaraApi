// Copyright 2026 Khor Studios
#include "QuestXPlayerRestClient.h"

#include "QuestXPlayerJson.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Interfaces/IHttpRequest.h"
#if WITH_SERVER_CODE
#include "DaraOWSCharacterWithAbilities.h"
#include "DaraTokenSubsystem.h"
#include "Engine/World.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/ConfigCacheIni.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogQuestXPlayer, Log, All);

namespace QuestXPlayer
{
#if WITH_SERVER_CODE
// The same gate protects HTTP and token issuance, including one-process PIE.
bool IsQuestServerWorld(const UWorld* World);
#endif
struct FRestClient::FState
{
	TWeakObjectPtr<APlayerController> Controller;
	TMap<FGuid,FHttpRequestPtr> Active;
#if WITH_DEV_AUTOMATION_TESTS
	bool bOffline = false;
	FString Character;
	FString Base;
	FTestTransport Transport;
#endif

	FString Identity() const
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (bOffline) return Character;
#endif
#if WITH_SERVER_CODE
		APlayerController* PC = Controller.Get();
		if (PC && PC->HasAuthority() && IsQuestServerWorld(PC->GetWorld()))
		{
			const auto* Pawn = Cast<ADaraOWSCharacterWithAbilities>(PC->GetPawn());
			if (IsValid(Pawn) && Pawn->GetWorld()==PC->GetWorld() && Pawn->HasAuthority() && Pawn->GetController()==PC)
			{
				return Pawn->CharacterName;
			}
		}
#endif
		return {};
	}
};

FRestClient::FRestClient(APlayerController* Owner) : State(MakeShared<FState>())
{
	State->Controller = Owner;
}

#if WITH_DEV_AUTOMATION_TESTS
FRestClient::FRestClient(FString TestCharacter, FString TestBase, FTestTransport Transport)
	: State(MakeShared<FState>())
{
	State->bOffline = true;
	State->Character = MoveTemp(TestCharacter);
	State->Base = MoveTemp(TestBase);
	State->Transport = MoveTemp(Transport);
}
#endif

FRestClient::~FRestClient() { CancelAll(); }

void FRestClient::Cancel(FGuid LocalId)
{
	check(IsInGameThread());
	FHttpRequestPtr Http;
	if (State->Active.RemoveAndCopyValue(LocalId,Http) && Http) Http->CancelRequest();
}

void FRestClient::CancelAll()
{
	check(IsInGameThread());
	TArray<FGuid> Ids;
	State->Active.GetKeys(Ids);
	for (FGuid Id : Ids) Cancel(Id);
}

FGuid FRestClient::Bootstrap(FCompletion Done)
{
	return Send(EOperation::Bootstrap, BootstrapBody(State->Identity()), MoveTemp(Done));
}

// The base is the HTTPS origin plus optional reverse proxy prefix, never a route.
static bool Endpoint(FString Base, EOperation Operation, FString& Url)
{
	Base.TrimStartAndEndInline();
	if (!Base.StartsWith(TEXT("https://")) || Base.Contains(TEXT("?")) || Base.Contains(TEXT("#"))
		|| Base.Contains(TEXT("@")) || Base.Contains(TEXT("\\")) || Base.Contains(TEXT("/api/QuestXPlayer"))) return false;
	for (TCHAR C : Base) if (C<32 || FChar::IsWhitespace(C)) return false;
	while (Base.EndsWith(TEXT("/"))) Base.LeftChopInline(1,EAllowShrinking::No);
	if (Base.Len()<=8 || Base[8]=='/' || FGenericPlatformHttp::GetUrlDomain(Base).IsEmpty()) return false;
	Url = Base + Route(Operation);
	return true;
}

#if WITH_SERVER_CODE
FString PlayerBaseUrl(const FString& GameIni)
{
	FString Base;
	if (GConfig) GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"),TEXT("QuestXAPIPath"),Base,GameIni);
	return Base.TrimStartAndEnd();
}
#endif

FGuid FRestClient::Send(EOperation Operation, const FString& ExactBody, FCompletion Done)
{
	check(IsInGameThread());
	const FGuid Id = FGuid::NewGuid();
	const auto Current = State;
	auto Reject = [&](const TCHAR* Code)
	{
		FError Error;
		Error.ErrorCode = Code;
		if (Done) Done(Id,nullptr,&Error);
		return Id;
	};
	const FString Name = Current->Identity();
	if (Name.IsEmpty()) return Reject(TEXT("SERVER_IDENTITY_REQUIRED"));
	FRequest Request;
	if (!Prepare(Operation,ExactBody,Request)) return Reject(TEXT("INVALID_REQUEST"));
	if (!Name.Equals(Request.CharacterName,ESearchCase::CaseSensitive)) return Reject(TEXT("CHARACTER_MISMATCH"));

	FString Base;
#if WITH_DEV_AUTOMATION_TESTS
	if (Current->bOffline) Base = Current->Base;
	else
#endif
	{
#if WITH_SERVER_CODE
		Base = PlayerBaseUrl(GGameIni);
		if (Base.IsEmpty())
		{
			UE_LOG(LogQuestXPlayer,Warning,TEXT("Missing QuestXAPIPath in DefaultGame.ini (GeneralProjectSettings)."));
			return Reject(TEXT("API_NOT_CONFIGURED"));
		}
#endif
	}
	FString Url;
	if (!Endpoint(Base,Operation,Url))
	{
		UE_LOG(LogQuestXPlayer,Verbose,TEXT("QuestXAPIPath must be an HTTPS base URL without a player route, credentials or query."));
		return Reject(TEXT("INVALID_ENDPOINT"));
	}

	const TWeakPtr<FState> Weak = Current;
	auto Finish = [Weak,Id,Request=MoveTemp(Request),Callback=MoveTemp(Done)]
		(int32 Status, const FString& Body, const TCHAR* LocalError = nullptr)
	{
		const auto Live = Weak.Pin();
		if (!Live || !Live->Active.Remove(Id) || !Callback) return;
		FResponse Result;
		FError Error;
		if (!Live->Identity().Equals(Request.CharacterName,ESearchCase::CaseSensitive))
		{
			Error.ErrorCode = TEXT("STALE_CHARACTER");
			Error.OutcomeUnknown = IsCommand(Request.Operation);
		}
		else if (LocalError)
		{
			Error.ErrorCode = LocalError;
			Error.Retryable = Error.ErrorCode == TEXT("TIMEOUT") || Error.ErrorCode == TEXT("TRANSPORT_FAILED");
			Error.OutcomeUnknown = IsCommand(Request.Operation) &&
				(Error.Retryable || Error.ErrorCode == TEXT("UNEXPECTED_REDIRECT"));
		}
		else if (Decode(Request,Status,Body,Result,Error))
		{
			Callback(Id,&Result,nullptr);
			return;
		}
		// Never log the body, character, authorization header or token.
		if (Status>0)
		{
			UE_LOG(LogQuestXPlayer,Warning,TEXT("%s returned HTTP %d (%s)."),Route(Request.Operation),Status,*Error.ErrorCode);
		}
		else if (LocalError)
		{
			UE_LOG(LogQuestXPlayer,Warning,TEXT("%s failed locally (%s)."),Route(Request.Operation),LocalError);
		}
		Callback(Id,nullptr,&Error);
	};

	Current->Active.Add(Id,nullptr);
#if WITH_DEV_AUTOMATION_TESTS
	if (Current->bOffline)
	{
		if (!Current->Transport) Finish(0,{},TEXT("NO_FIXTURE"));
		else Current->Transport(Url,ExactBody,[Finish](int32 Status,const FString& Body){ Finish(Status,Body); });
		return Id;
	}
#endif
#if WITH_SERVER_CODE
	// Curl reads this setting at startup. Never send a bearer credential
	// through a server configured to skip certificate verification.
	bool bVerifyPeer = false;
	if (!GConfig || !GConfig->GetBool(TEXT("/Script/Engine.NetworkSettings"),TEXT("n.VerifyPeer"),bVerifyPeer,GEngineIni)
		|| !bVerifyPeer)
	{
		UE_LOG(LogQuestXPlayer,Warning,TEXT("QuestX requires n.VerifyPeer=1 in Engine.NetworkSettings. Restart Unreal after changing it."));
		Finish(0,{},TEXT("TLS_VERIFICATION_REQUIRED"));
		return Id;
	}
	const auto* Tokens = Current->Controller->GetWorld()->GetSubsystem<UDaraTokenSubsystem>();
	const FString Token = Tokens ? Tokens->CreateQuestXPlayerToken() : FString();
	if (Token.IsEmpty())
	{
		Finish(0,{},TEXT("TOKEN_UNAVAILABLE"));
		return Id;
	}
	const FHttpRequestRef Http = FHttpModule::Get().CreateRequest();
	Current->Active[Id] = Http;
	Http->SetURL(Url);
	Http->SetVerb(TEXT("POST"));
	Http->SetTimeout(15.0f);
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	Http->SetHeader(TEXT("Content-Type"),TEXT("application/json"));
	Http->SetHeader(TEXT("Accept"),TEXT("application/json"));
	Http->SetHeader(TEXT("Authorization"),TEXT("Bearer ") + Token);
	Http->SetContentAsString(ExactBody);
	Http->OnProcessRequestComplete().BindLambda([Finish,Url](FHttpRequestPtr Sent,FHttpResponsePtr Response,bool bConnected)
	{
		if (!bConnected || !Response)
		{
			Finish(0,{},Sent && Sent->GetFailureReason()==EHttpFailureReason::TimedOut ? TEXT("TIMEOUT") : TEXT("TRANSPORT_FAILED"));
		}
		else if (!Response->GetEffectiveURL().Equals(Url,ESearchCase::CaseSensitive))
		{
			Finish(0,{},TEXT("UNEXPECTED_REDIRECT"));
		}
		else Finish(Response->GetResponseCode(),Response->GetContentAsString());
	});
	if (!Http->ProcessRequest()) Finish(0,{},TEXT("TRANSPORT_FAILED"));
#else
	Finish(0,{},TEXT("SERVER_ONLY"));
#endif
	return Id;
}
}

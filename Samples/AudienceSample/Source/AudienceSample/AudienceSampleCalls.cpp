#include "AudienceSampleCalls.h"

#include "UObject/UnrealType.h"

namespace
{
/** One call to a UFunction by name, with its parameters set by name. The same steps a Blueprint node's call takes. */
class FReflectedCall
{
public:
	FReflectedCall(UObject& InTarget, const TCHAR* FunctionName) : Target(&InTarget)
	{
		Function = InTarget.FindFunction(FName(FunctionName));
		if (!Function)
		{
			Error = FString::Printf(TEXT("%s has no function named %s"), *InTarget.GetClass()->GetName(), FunctionName);
			return;
		}
		const int32 Size = FMath::Max<int32>(Function->ParmsSize, 1);
		Params = FMemory::Malloc(Size, 16);
		FMemory::Memzero(Params, Size);
		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			It->InitializeValue_InContainer(Params);
		}
	}

	~FReflectedCall()
	{
		if (Function && Params)
		{
			for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
			{
				It->DestroyValue_InContainer(Params);
			}
			FMemory::Free(Params);
		}
	}

	FReflectedCall(const FReflectedCall&) = delete;
	FReflectedCall& operator=(const FReflectedCall&) = delete;

	const FString& GetError() const { return Error; }

	void SetString(const TCHAR* Param, const FString& Value)
	{
		if (FStrProperty* Property = Find<FStrProperty>(Param))
		{
			*Property->ContainerPtrToValuePtr<FString>(Params) = Value;
		}
	}

	/** An integer, or an enum given as its number. */
	void SetNumber(const TCHAR* Param, int64 Value)
	{
		FProperty* Property = FindProperty(Param);
		if (!Property)
		{
			return;
		}
		void* Address = Property->ContainerPtrToValuePtr<void>(Params);
		if (FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			EnumProperty->GetUnderlyingProperty()->SetIntPropertyValue(Address, Value);
		}
		else if (FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
		{
			Numeric->SetIntPropertyValue(Address, Value);
		}
		else
		{
			Fail(Param, TEXT("is not a number"));
		}
	}

	void SetFloat(const TCHAR* Param, double Value)
	{
		if (FNumericProperty* Numeric = Find<FNumericProperty>(Param))
		{
			Numeric->SetFloatingPointPropertyValue(Numeric->ContainerPtrToValuePtr<void>(Params), Value);
		}
	}

	void SetStringMap(const TCHAR* Param, const TMap<FString, FString>& Value)
	{
		FMapProperty* Property = Find<FMapProperty>(Param);
		if (!Property)
		{
			return;
		}
		if (!CastField<FStrProperty>(Property->KeyProp) || !CastField<FStrProperty>(Property->ValueProp))
		{
			Fail(Param, TEXT("is not a map of strings"));
			return;
		}
		*Property->ContainerPtrToValuePtr<TMap<FString, FString>>(Params) = Value;
	}

	void SetDelegate(const TCHAR* Param, UObject& Receiver, FName HandlerName)
	{
		if (FDelegateProperty* Property = Find<FDelegateProperty>(Param))
		{
			Property->ContainerPtrToValuePtr<FScriptDelegate>(Params)->BindUFunction(&Receiver, HandlerName);
		}
	}

	bool Invoke()
	{
		if (!Function || !Error.IsEmpty())
		{
			return false;
		}
		Target->ProcessEvent(Function, Params);
		return true;
	}

	bool ReturnedTrue()
	{
		FBoolProperty* Property = CastField<FBoolProperty>(Function->GetReturnProperty());
		return Property && Property->GetPropertyValue(Property->ContainerPtrToValuePtr<void>(Params));
	}

	bool ReadStatus(FImmutableAudienceStatus& Out)
	{
		FStructProperty* Property = CastField<FStructProperty>(Function->GetReturnProperty());
		if (!Property || !Property->Struct || Property->Struct->GetFName() != FName(TEXT("ImmutableAudienceStatus")))
		{
			return false;
		}
		Out = *Property->ContainerPtrToValuePtr<FImmutableAudienceStatus>(Params);
		return true;
	}

private:
	FProperty* FindProperty(const TCHAR* Param)
	{
		if (!Function)
		{
			return nullptr;
		}
		FProperty* Property = Function->FindPropertyByName(FName(Param));
		if (!Property)
		{
			Fail(Param, TEXT("does not exist"));
		}
		return Property;
	}

	template <typename T>
	T* Find(const TCHAR* Param)
	{
		FProperty* Property = FindProperty(Param);
		if (!Property)
		{
			return nullptr;
		}
		T* Typed = CastField<T>(Property);
		if (!Typed)
		{
			Fail(Param, TEXT("has another type than expected"));
		}
		return Typed;
	}

	void Fail(const TCHAR* Param, const TCHAR* Why)
	{
		if (Error.IsEmpty())
		{
			Error = FString::Printf(TEXT("parameter %s of %s %s"), Param, *Function->GetName(), Why);
		}
	}

	UObject* Target;
	UFunction* Function = nullptr;
	void* Params = nullptr;
	FString Error;
};

bool Finish(FReflectedCall& Call, bool bReturnsBool, FString& RouteError)
{
	if (!Call.Invoke())
	{
		RouteError = Call.GetError();
		return false;
	}
	return bReturnsBool ? Call.ReturnedTrue() : true;
}
}  // namespace

bool FAudienceSdkCalls::Init()
{
	if (!bBlueprintPath)
	{
		return Sdk.Init();
	}
	FReflectedCall Call(Sdk, TEXT("Init"));
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::InitWithKey(const FString& PublishableKey, EImmutableConsentLevel Consent)
{
	if (!bBlueprintPath)
	{
		return Sdk.InitWithKey(PublishableKey, Consent);
	}
	FReflectedCall Call(Sdk, TEXT("InitWithKey"));
	Call.SetString(TEXT("PublishableKey"), PublishableKey);
	Call.SetNumber(TEXT("Consent"), static_cast<int64>(Consent));
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::Shutdown()
{
	if (!bBlueprintPath)
	{
		Sdk.Shutdown();
		return true;
	}
	FReflectedCall Call(Sdk, TEXT("Shutdown"));
	return Finish(Call, false, RouteError);
}

bool FAudienceSdkCalls::Reset()
{
	if (!bBlueprintPath)
	{
		Sdk.Reset();
		return true;
	}
	FReflectedCall Call(Sdk, TEXT("Reset"));
	return Finish(Call, false, RouteError);
}

bool FAudienceSdkCalls::SetConsent(EImmutableConsentLevel Level)
{
	if (!bBlueprintPath)
	{
		Sdk.SetConsent(Level);
		return true;
	}
	FReflectedCall Call(Sdk, TEXT("SetConsent"));
	Call.SetNumber(TEXT("Level"), static_cast<int64>(Level));
	return Finish(Call, false, RouteError);
}

bool FAudienceSdkCalls::EraseAndStop()
{
	if (!bBlueprintPath)
	{
		Sdk.EraseAndStop();
		return true;
	}
	FReflectedCall Call(Sdk, TEXT("EraseAndStop"));
	return Finish(Call, false, RouteError);
}

bool FAudienceSdkCalls::Flush()
{
	if (!bBlueprintPath)
	{
		Sdk.Flush();
		return true;
	}
	FReflectedCall Call(Sdk, TEXT("Flush"));
	return Finish(Call, false, RouteError);
}

bool FAudienceSdkCalls::FlushAsync(UObject& Receiver, FName HandlerName)
{
	if (!bBlueprintPath)
	{
		// The lambda overload, which Blueprint cannot reach, forwarding to the same handler.
		FImmutableAudienceOnFlushComplete Done;
		Done.BindUFunction(&Receiver, HandlerName);
		Sdk.FlushAsync([Done](bool bSuccess, const FString& Error) mutable { Done.ExecuteIfBound(bSuccess, Error); });
		return true;
	}
	FReflectedCall Call(Sdk, TEXT("FlushAsync"));
	Call.SetDelegate(TEXT("OnComplete"), Receiver, HandlerName);
	return Finish(Call, false, RouteError);
}

bool FAudienceSdkCalls::GetStatus(FImmutableAudienceStatus& Out)
{
	if (!bBlueprintPath)
	{
		Out = Sdk.GetStatus();
		return true;
	}
	FReflectedCall Call(Sdk, TEXT("GetStatus"));
	if (!Call.Invoke())
	{
		RouteError = Call.GetError();
		return false;
	}
	if (!Call.ReadStatus(Out))
	{
		RouteError = TEXT("GetStatus did not return an ImmutableAudienceStatus");
		return false;
	}
	return true;
}

bool FAudienceSdkCalls::Track(const FString& EventName, const TMap<FString, FString>& Properties)
{
	if (!bBlueprintPath)
	{
		return Sdk.Track(EventName, Properties);
	}
	FReflectedCall Call(Sdk, TEXT("Track"));
	Call.SetString(TEXT("EventName"), EventName);
	Call.SetStringMap(TEXT("Properties"), Properties);
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::TrackJson(const FString& EventName, const FString& PropertiesJson)
{
	if (!bBlueprintPath)
	{
		return Sdk.TrackJson(EventName, PropertiesJson);
	}
	FReflectedCall Call(Sdk, TEXT("TrackJson"));
	Call.SetString(TEXT("EventName"), EventName);
	Call.SetString(TEXT("PropertiesJson"), PropertiesJson);
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::TrackPurchase(const FString& Currency, const FString& Value, const FString& ItemId, const FString& ItemName, int32 Quantity, const FString& TransactionId)
{
	if (!bBlueprintPath)
	{
		return Sdk.TrackPurchase(Currency, Value, ItemId, ItemName, Quantity, TransactionId);
	}
	FReflectedCall Call(Sdk, TEXT("TrackPurchase"));
	Call.SetString(TEXT("Currency"), Currency);
	Call.SetString(TEXT("Value"), Value);
	Call.SetString(TEXT("ItemId"), ItemId);
	Call.SetString(TEXT("ItemName"), ItemName);
	Call.SetNumber(TEXT("Quantity"), Quantity);
	Call.SetString(TEXT("TransactionId"), TransactionId);
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::TrackProgression(EImmutableProgressionStatus Status, const FString& World, const FString& Level, const FString& Stage, int32 Score, float DurationSec)
{
	if (!bBlueprintPath)
	{
		return Sdk.TrackProgression(Status, World, Level, Stage, Score, DurationSec);
	}
	FReflectedCall Call(Sdk, TEXT("TrackProgression"));
	Call.SetNumber(TEXT("Status"), static_cast<int64>(Status));
	Call.SetString(TEXT("World"), World);
	Call.SetString(TEXT("Level"), Level);
	Call.SetString(TEXT("Stage"), Stage);
	Call.SetNumber(TEXT("Score"), Score);
	Call.SetFloat(TEXT("DurationSec"), DurationSec);
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::TrackResource(EImmutableResourceFlow Flow, const FString& Currency, float Amount, const FString& ItemType, const FString& ItemId)
{
	if (!bBlueprintPath)
	{
		return Sdk.TrackResource(Flow, Currency, Amount, ItemType, ItemId);
	}
	FReflectedCall Call(Sdk, TEXT("TrackResource"));
	Call.SetNumber(TEXT("Flow"), static_cast<int64>(Flow));
	Call.SetString(TEXT("Currency"), Currency);
	Call.SetFloat(TEXT("Amount"), Amount);
	Call.SetString(TEXT("ItemType"), ItemType);
	Call.SetString(TEXT("ItemId"), ItemId);
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::TrackAchievementUnlocked(const FString& AchievementId, const FString& AchievementName, EImmutableAchievementType AchievementType)
{
	if (!bBlueprintPath)
	{
		return Sdk.TrackAchievementUnlocked(AchievementId, AchievementName, AchievementType);
	}
	FReflectedCall Call(Sdk, TEXT("TrackAchievementUnlocked"));
	Call.SetString(TEXT("AchievementId"), AchievementId);
	Call.SetString(TEXT("AchievementName"), AchievementName);
	Call.SetNumber(TEXT("AchievementType"), static_cast<int64>(AchievementType));
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::TrackMilestoneReached(const FString& Name)
{
	if (!bBlueprintPath)
	{
		return Sdk.TrackMilestoneReached(Name);
	}
	FReflectedCall Call(Sdk, TEXT("TrackMilestoneReached"));
	Call.SetString(TEXT("Name"), Name);
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::Identify(const FString& UserId, EImmutableIdentityType IdentityType, const TMap<FString, FString>& Traits)
{
	if (!bBlueprintPath)
	{
		return Sdk.Identify(UserId, IdentityType, Traits);
	}
	FReflectedCall Call(Sdk, TEXT("Identify"));
	Call.SetString(TEXT("UserId"), UserId);
	Call.SetNumber(TEXT("IdentityType"), static_cast<int64>(IdentityType));
	Call.SetStringMap(TEXT("Traits"), Traits);
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::Alias(const FString& FromId, EImmutableIdentityType FromType, const FString& ToId, EImmutableIdentityType ToType)
{
	if (!bBlueprintPath)
	{
		return Sdk.Alias(FromId, FromType, ToId, ToType);
	}
	FReflectedCall Call(Sdk, TEXT("Alias"));
	Call.SetString(TEXT("FromId"), FromId);
	Call.SetNumber(TEXT("FromType"), static_cast<int64>(FromType));
	Call.SetString(TEXT("ToId"), ToId);
	Call.SetNumber(TEXT("ToType"), static_cast<int64>(ToType));
	return Finish(Call, true, RouteError);
}

bool FAudienceSdkCalls::HandleDeepLink(const FString& Url)
{
	if (!bBlueprintPath)
	{
		return Sdk.HandleDeepLink(Url);
	}
	FReflectedCall Call(Sdk, TEXT("HandleDeepLink"));
	Call.SetString(TEXT("Url"), Url);
	return Finish(Call, true, RouteError);
}

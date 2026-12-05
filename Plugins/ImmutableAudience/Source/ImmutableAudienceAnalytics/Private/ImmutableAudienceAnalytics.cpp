#include "AnalyticsEventAttribute.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "ImmutableAudienceSubsystem.h"
#include "Interfaces/IAnalyticsProvider.h"
#include "Interfaces/IAnalyticsProviderModule.h"
#include "Modules/ModuleManager.h"

namespace
{
// The subsystem lives in a game instance, and the analytics factory has no world context: take the first one.
UImmutableAudienceSubsystem* FindSubsystem()
{
	if (!GEngine || !IsInGameThread())
	{
		return nullptr;
	}
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (UGameInstance* Instance = Context.OwningGameInstance)
		{
			if (UImmutableAudienceSubsystem* Subsystem = Instance->GetSubsystem<UImmutableAudienceSubsystem>())
			{
				return Subsystem;
			}
		}
	}
	return nullptr;
}

/**
 * IAnalyticsProvider over UImmutableAudienceSubsystem. Sessions are owned by the SDK, so StartSession only makes sure
 * it is running and EndSession only flushes. Attribute values reach Audience as strings. SetUserID identifies the
 * user as a Custom id, which needs Full consent.
 */
class FImmutableAudienceAnalyticsProvider final : public IAnalyticsProvider
{
public:
	virtual bool StartSession(const TArray<FAnalyticsEventAttribute>&) override
	{
		UImmutableAudienceSubsystem* Audience = FindSubsystem();
		return Audience && (Audience->IsInitialized() || Audience->Init());
	}

	virtual void EndSession() override { FlushEvents(); }

	virtual FString GetSessionID() const override
	{
		const UImmutableAudienceSubsystem* Audience = FindSubsystem();
		return Audience ? Audience->GetSessionId() : FString();
	}

	virtual bool SetSessionID(const FString&) override { return false; }  // the SDK owns session ids

	virtual void FlushEvents() override
	{
		if (UImmutableAudienceSubsystem* Audience = FindSubsystem())
		{
			Audience->Flush();
		}
	}

	virtual void SetUserID(const FString& InUserID) override
	{
		UserID = InUserID;
		if (UImmutableAudienceSubsystem* Audience = FindSubsystem())
		{
			if (!InUserID.IsEmpty())
			{
				Audience->Identify(InUserID, EImmutableIdentityType::Custom, TMap<FString, FString>());
			}
		}
	}

	virtual FString GetUserID() const override { return UserID; }

	virtual void SetDefaultEventAttributes(TArray<FAnalyticsEventAttribute>&& Attributes) override { Defaults = MoveTemp(Attributes); }
	virtual TArray<FAnalyticsEventAttribute> GetDefaultEventAttributesSafe() const override { return Defaults; }
	virtual int32 GetDefaultEventAttributeCount() const override { return Defaults.Num(); }
	virtual FAnalyticsEventAttribute GetDefaultEventAttribute(int AttributeIndex) const override { return Defaults[AttributeIndex]; }

	virtual void RecordEvent(const FString& EventName, const TArray<FAnalyticsEventAttribute>& Attributes) override
	{
		UImmutableAudienceSubsystem* Audience = FindSubsystem();
		if (!Audience)
		{
			return;
		}
		TMap<FString, FString> Properties;
		for (const FAnalyticsEventAttribute& Attribute : Defaults)
		{
			Properties.Add(Attribute.GetName(), Attribute.GetValue());
		}
		for (const FAnalyticsEventAttribute& Attribute : Attributes)
		{
			Properties.Add(Attribute.GetName(), Attribute.GetValue());
		}
		Audience->Track(EventName, Properties);
	}

private:
	FString UserID;
	TArray<FAnalyticsEventAttribute> Defaults;
};
} // namespace

class FImmutableAudienceAnalyticsModule final : public IAnalyticsProviderModule
{
public:
	virtual TSharedPtr<IAnalyticsProvider> CreateAnalyticsProvider(const FAnalyticsProviderConfigurationDelegate&) const override
	{
		return MakeShared<FImmutableAudienceAnalyticsProvider>();
	}
};

IMPLEMENT_MODULE(FImmutableAudienceAnalyticsModule, ImmutableAudienceAnalytics)

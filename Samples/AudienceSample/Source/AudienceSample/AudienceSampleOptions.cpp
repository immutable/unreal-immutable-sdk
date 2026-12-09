#include "AudienceSampleOptions.h"

#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"

namespace
{
const TCHAR* const Section = TEXT("AudienceSample");

bool ParseConsent(const FString& Text, EImmutableConsentLevel& Out)
{
	if (Text.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		Out = EImmutableConsentLevel::None;
	}
	else if (Text.Equals(TEXT("anonymous"), ESearchCase::IgnoreCase))
	{
		Out = EImmutableConsentLevel::Anonymous;
	}
	else if (Text.Equals(TEXT("full"), ESearchCase::IgnoreCase))
	{
		Out = EImmutableConsentLevel::Full;
	}
	else
	{
		return false;
	}
	return true;
}
}  // namespace

FAudienceSampleOptions FAudienceSampleOptions::Load()
{
	FAudienceSampleOptions Options;
	FString Text;
	bool bValue = false;

	if (GConfig)
	{
		if (GConfig->GetString(Section, TEXT("PublishableKey"), Text, GGameIni))
		{
			Options.PublishableKey = Text.TrimStartAndEnd();
		}
		if (GConfig->GetString(Section, TEXT("BaseUrl"), Text, GGameIni))
		{
			Options.BaseUrl = Text.TrimStartAndEnd();
		}
		if (GConfig->GetBool(Section, TEXT("bTestMode"), bValue, GGameIni))
		{
			Options.bTestMode = bValue;
		}
		if (GConfig->GetBool(Section, TEXT("bAutoInit"), bValue, GGameIni))
		{
			Options.bAutoInit = bValue;
		}
		if (GConfig->GetString(Section, TEXT("Consent"), Text, GGameIni))
		{
			ParseConsent(Text.TrimStartAndEnd(), Options.Consent);
		}
	}

	// A key in an environment variable stays out of the process list and the CI log, which a command line does not.
	const FString FromEnvironment = FPlatformMisc::GetEnvironmentVariable(TEXT("AUDIENCE_TEST_PUBLISHABLE_KEY")).TrimStartAndEnd();
	if (!FromEnvironment.IsEmpty())
	{
		Options.PublishableKey = FromEnvironment;
	}

	const TCHAR* CommandLine = FCommandLine::Get();
	// The last argument keeps a URL's commas and brackets in the value.
	if (FParse::Value(CommandLine, TEXT("AudienceKey="), Text, false))
	{
		Options.PublishableKey = Text.TrimStartAndEnd();
	}
	if (FParse::Value(CommandLine, TEXT("AudienceBaseUrl="), Text, false))
	{
		Options.BaseUrl = Text.TrimStartAndEnd();
	}
	// Only an explicit false turns test mode off: FParse::Bool reads a typo as false, which would send live traffic.
	if (FParse::Value(CommandLine, TEXT("AudienceTestMode="), Text, false))
	{
		Options.bTestMode = !(Text.Equals(TEXT("false"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("0")) || Text.Equals(TEXT("off"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("no"), ESearchCase::IgnoreCase));
	}
	if (FParse::Value(CommandLine, TEXT("AudienceConsent="), Text, false))
	{
		ParseConsent(Text.TrimStartAndEnd(), Options.Consent);
	}
	if (FParse::Param(CommandLine, TEXT("AudienceAutoInit")))
	{
		Options.bAutoInit = true;
	}
	return Options;
}

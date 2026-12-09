#pragma once

#include "CoreMinimal.h"
#include "ImmutableAudienceTypes.h"

/** What the sample starts with: the key, the backend and the test flag. All of it can be changed in the Setup tab. */
struct FAudienceSampleOptions
{
	FString PublishableKey;
	FString BaseUrl;
	bool bTestMode = true;
	EImmutableConsentLevel Consent = EImmutableConsentLevel::Anonymous;
	/** Press Init as soon as the panel opens, so a script needs no click. */
	bool bAutoInit = false;

	/**
	 * Later sources win: the [AudienceSample] section of Game.ini, then the AUDIENCE_TEST_PUBLISHABLE_KEY environment
	 * variable (key only), then the command line: -AudienceKey= -AudienceBaseUrl= -AudienceTestMode=true|false
	 * -AudienceConsent=none|anonymous|full -AudienceAutoInit
	 */
	static FAudienceSampleOptions Load();
};

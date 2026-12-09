#pragma once

#include "CoreMinimal.h"

enum class EAudienceFieldKind : uint8
{
	Text,
	Number,
	Choice
};

struct FAudienceEventField
{
	FString Key;
	EAudienceFieldKind Kind = EAudienceFieldKind::Text;
	bool bOptional = false;
	/** For a Choice. An optional one also lists NotSetChoice first. */
	TArray<FString> Choices;
	/** Filled in so a click sends a valid event. */
	FString Default;
};

struct FAudienceEventSpec
{
	FString Name;
	const TCHAR* ButtonName = nullptr;
	TArray<FAudienceEventField> Fields;
};

/** What an optional Choice shows when nothing is picked. */
inline constexpr const TCHAR* NotSetChoice = TEXT("(not set)");

/**
 * The events Unity's sample sends from its Events tab, with the same field keys. The seven preset events have no
 * typed function in the SDK, so the panel sends them with Track and a string map.
 */
const TArray<FAudienceEventSpec>& GetAudienceEventCatalogue();

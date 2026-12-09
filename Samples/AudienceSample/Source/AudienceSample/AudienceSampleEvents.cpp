#include "AudienceSampleEvents.h"

#include "AudienceSampleNames.h"

namespace
{
FAudienceEventField TextField(const TCHAR* Key, bool bOptional, const TCHAR* Default = TEXT(""))
{
	FAudienceEventField Field;
	Field.Key = Key;
	Field.Kind = EAudienceFieldKind::Text;
	Field.bOptional = bOptional;
	Field.Default = Default;
	return Field;
}

FAudienceEventField NumberField(const TCHAR* Key, bool bOptional, const TCHAR* Default = TEXT(""))
{
	FAudienceEventField Field = TextField(Key, bOptional, Default);
	Field.Kind = EAudienceFieldKind::Number;
	return Field;
}

FAudienceEventField ChoiceField(const TCHAR* Key, const TArray<FString>& Choices, bool bOptional)
{
	FAudienceEventField Field;
	Field.Key = Key;
	Field.Kind = EAudienceFieldKind::Choice;
	Field.bOptional = bOptional;
	if (bOptional)
	{
		Field.Choices.Add(NotSetChoice);
	}
	Field.Choices.Append(Choices);
	Field.Default = Field.Choices[0];
	return Field;
}

FAudienceEventSpec Spec(const TCHAR* Name, const TCHAR* ButtonName, const TArray<FAudienceEventField>& Fields)
{
	FAudienceEventSpec Result;
	Result.Name = Name;
	Result.ButtonName = ButtonName;
	Result.Fields = Fields;
	return Result;
}
}  // namespace

const TArray<FAudienceEventSpec>& GetAudienceEventCatalogue()
{
	namespace Names = AudienceSampleNames;
	static TArray<FAudienceEventSpec> Catalogue;
	if (Catalogue.Num() > 0)
	{
		return Catalogue;
	}

	Catalogue.Add(Spec(TEXT("sign_up"), Names::BtnTypedSignUp, { TextField(TEXT("method"), true, TEXT("email")) }));
	Catalogue.Add(Spec(TEXT("sign_in"), Names::BtnTypedSignIn, { TextField(TEXT("method"), true, TEXT("email")) }));
	Catalogue.Add(Spec(TEXT("email_acquired"), Names::BtnTypedEmailAcquired, { TextField(TEXT("source"), true, TEXT("newsletter")) }));
	Catalogue.Add(Spec(TEXT("wishlist_add"), Names::BtnTypedWishlistAdd,
		{ TextField(TEXT("gameId"), false, TEXT("sample_game")), TextField(TEXT("source"), true), TextField(TEXT("platform"), true, TEXT("steam")) }));
	Catalogue.Add(Spec(TEXT("wishlist_remove"), Names::BtnTypedWishlistRemove, { TextField(TEXT("gameId"), false, TEXT("sample_game")) }));
	Catalogue.Add(Spec(TEXT("purchase"), Names::BtnTypedPurchase,
		{ TextField(TEXT("currency"), false, TEXT("USD")), TextField(TEXT("value"), false, TEXT("9.99")), TextField(TEXT("itemId"), true, TEXT("sword_01")),
		  TextField(TEXT("itemName"), true, TEXT("Sword")), NumberField(TEXT("quantity"), true, TEXT("1")), TextField(TEXT("transactionId"), true) }));
	Catalogue.Add(Spec(TEXT("progression"), Names::BtnTypedProgression,
		{ ChoiceField(TEXT("status"), { TEXT("start"), TEXT("complete"), TEXT("fail") }, false), TextField(TEXT("world"), true, TEXT("world_1")),
		  TextField(TEXT("level"), true, TEXT("level_3")), TextField(TEXT("stage"), true), NumberField(TEXT("score"), true, TEXT("1200")),
		  NumberField(TEXT("durationSec"), true, TEXT("42.5")) }));
	Catalogue.Add(Spec(TEXT("resource"), Names::BtnTypedResource,
		{ ChoiceField(TEXT("flow"), { TEXT("sink"), TEXT("source") }, false), TextField(TEXT("currency"), false, TEXT("gold")),
		  NumberField(TEXT("amount"), false, TEXT("10")), TextField(TEXT("itemType"), true, TEXT("consumable")), TextField(TEXT("itemId"), true, TEXT("potion_small")) }));
	Catalogue.Add(Spec(TEXT("achievement_unlocked"), Names::BtnTypedAchievementUnlocked,
		{ TextField(TEXT("achievementId"), false, TEXT("first_win")), TextField(TEXT("achievementName"), false, TEXT("First Win")),
		  ChoiceField(TEXT("achievementType"), { TEXT("onboarding"), TEXT("progression"), TEXT("mastery"), TEXT("social"), TEXT("collection") }, true) }));
	Catalogue.Add(Spec(TEXT("milestone_reached"), Names::BtnTypedMilestoneReached, { TextField(TEXT("name"), false, TEXT("level_10")) }));
	Catalogue.Add(Spec(TEXT("game_page_viewed"), Names::BtnTypedGamePageViewed,
		{ TextField(TEXT("gameId"), false, TEXT("sample_game")), TextField(TEXT("gameName"), true, TEXT("Sample Game")), TextField(TEXT("slug"), true, TEXT("sample-game")) }));
	Catalogue.Add(Spec(TEXT("link_clicked"), Names::BtnTypedLinkClicked,
		{ TextField(TEXT("url"), false, TEXT("https://example.com/sample")), TextField(TEXT("label"), true, TEXT("Sample link")), TextField(TEXT("source"), true),
		  TextField(TEXT("gameId"), true) }));
	return Catalogue;
}
